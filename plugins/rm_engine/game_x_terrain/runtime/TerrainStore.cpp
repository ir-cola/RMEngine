#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"

#include "base/Log.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"

#include <algorithm>
#include <cstring>

namespace rm::game_x_terrain {

uint64_t ContentHash(std::string_view bytes) {
    constexpr uint64_t kPrime = 1099511628211ull;
    uint64_t h = 1469598103934665603ull;
    const char* p = bytes.data();
    const size_t n = bytes.size();
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {  // (8 バイトずつ: 1 バイトずつより速い。2 MB で 1 ms もかからない)
        uint64_t w = 0;
        std::memcpy(&w, p + i, 8);
        h = (h ^ w) * kPrime;
        h ^= h >> 32;
    }
    for (; i < n; ++i) h = (h ^ static_cast<unsigned char>(p[i])) * kPrime;
    return (h ^ static_cast<uint64_t>(n)) * kPrime;
}

namespace {

uint64_t NextGeneration() {
    static uint64_t next = 0;
    return ++next;
}

}  // namespace

namespace {

bool SameSize(const terrain::TerrainSize& a, const terrain::TerrainSize& b) {
    return a.cell == b.cell && a.chunksX == b.chunksX && a.chunksZ == b.chunksZ && a.low == b.low && a.high == b.high;
}

bool SameChunk(const terrain::TerrainChunk& a, const terrain::TerrainChunk& b) {
    return a.width == b.width && a.depth == b.depth && a.heights == b.heights && a.holes == b.holes && a.layers == b.layers && a.weights == b.weights;
}

}  // namespace

bool TerrainStore::Load(StoredTerrain& s, std::string_view bytes, std::string* error) {
    s.files.clear();
    s.unknowns = {};
    terrain::TerrainData before = std::move(s.data);
    s.data = {};
    std::optional<terrain::TerrainFile> file;
    if (terrain::IsBakedTerrain(bytes)) {  // 書き出したゲーム: 焼いた形 (書かない)
        auto data = terrain::ReadBakedTerrain(bytes, error);
        if (!data) return false;
        s.data = std::move(*data);
        s.editable = false;
    } else {
        reflect::Unknowns unknowns;
        file = terrain::ReadTerrainFile(bytes, error, &unknowns);
        if (!file) return false;
        auto data = terrain::DecodeTerrain(*file, error);
        if (!data) return false;
        s.data = std::move(*data);
        s.unknowns = std::move(unknowns);
        s.editable = true;
    }
    // 大きさが同じ: 中身の同じ区画は前の写し (版) のまま (層だけ変えたときに、メッシュと当たりを作り直さない)。
    const bool same = !before.chunks.empty() && SameSize(before.size, s.data.size) && before.chunks.size() == s.data.chunks.size();
    if (same) {
        for (size_t i = 0; i < s.data.chunks.size(); ++i) {
            if (SameChunk(*before.chunks[i], *s.data.chunks[i])) s.data.chunks[i] = before.chunks[i];
        }
    }
    if (file) {
        // ファイルの区画の形をそのまま覚える (変わるまで、書くときにこれを使い回す)。
        s.files.resize(s.data.chunks.size());
        for (const terrain::TerrainChunkFile& cf : file->chunks) {
            const size_t i = static_cast<size_t>(cf.z * s.data.size.chunksX + cf.x);
            s.files[i] = {s.data.chunks[i]->version, cf};
        }
    }
    if (!same) s.generation = NextGeneration();
    s.loads = NextGeneration();
    return true;
}

StoredTerrain* TerrainStore::Get(const AssetRef& ref, const Reader& read, const Namer& name, double now, bool recheck, bool force) {
    now_ = now;
    if (now - sweptAt_ >= 1.0 || now < sweptAt_) {  // 使われない地形を捨てる (1 秒に 1 回見る)
        sweptAt_ = now;
        std::erase_if(entries_, [&](const auto& kv) { return kv.first != ref.guid && now - kv.second->usedAt > kForgetSeconds; });
    }
    if (ref.Empty()) return nullptr;
    auto& slot = entries_[ref.guid];
    if (!slot) {
        slot = std::make_unique<StoredTerrain>();
        slot->guid = ref.guid;
    }
    StoredTerrain& s = *slot;
    s.usedAt = now;
    if (s.loaded && !force && (!recheck || now - s.lookedAt < kLookSeconds)) return s.ok ? &s : nullptr;
    const bool first = !s.loaded;
    s.loaded = true;
    s.lookedAt = now;
    auto shown = [&] { return name ? name(ref) : ref.guid; };
    auto bytes = read ? read(ref) : std::nullopt;
    if (!bytes) {
        if (!s.told) log::Warn("地形「{}」が見つかりません (消されたか、アセットの外のファイル)", shown());
        s.told = true;
        s.ok = false;
        s.hash = 0;
        s.data = {};
        s.files.clear();
        return nullptr;
    }
    const uint64_t hash = ContentHash(*bytes);
    if (!first && hash == s.hash && (s.ok || s.told)) return s.ok ? &s : nullptr;  // 変わっていない (読めない物も知らせ直さない)
    s.hash = hash;
    std::string err;
    if (!Load(s, *bytes, &err)) {
        log::Warn("地形「{}」を読めません: {}", shown(), err);
        s.told = true;
        s.ok = false;
        s.data = {};
        s.files.clear();
        return nullptr;
    }
    s.told = false;
    s.ok = true;
    log::Info("地形「{}」を読みました ({} x {} 区画・{:.1f} x {:.1f} m)", shown(), s.data.size.chunksX, s.data.size.chunksZ, s.data.Width(), s.data.Depth());
    return &s;
}

StoredTerrain* TerrainStore::Loaded(const AssetRef& ref) {
    const auto it = entries_.find(ref.guid);
    if (it == entries_.end() || !it->second->loaded || !it->second->ok) return nullptr;
    it->second->usedAt = now_;
    return it->second.get();
}

bool TerrainStore::Adopt(const AssetRef& ref, std::string_view bytes, std::string* error) {
    if (ref.Empty()) return false;
    auto& slot = entries_[ref.guid];
    if (!slot) {
        slot = std::make_unique<StoredTerrain>();
        slot->guid = ref.guid;
        slot->usedAt = now_;
    }
    StoredTerrain& s = *slot;
    s.loaded = true;
    s.lookedAt = now_;
    s.hash = ContentHash(bytes);
    if (!Load(s, bytes, error)) {
        s.ok = false;
        s.told = true;
        s.data = {};
        s.files.clear();
        return false;
    }
    s.ok = true;
    s.told = false;
    return true;
}

std::string TerrainStore::Write(StoredTerrain& s) {
    const terrain::TerrainData& d = s.data;
    terrain::TerrainFile f;
    f.cell = d.size.cell;
    f.chunksX = d.size.chunksX;
    f.chunksZ = d.size.chunksZ;
    f.low = d.size.low;
    f.high = d.size.high;
    f.layers = d.layers;
    s.files.resize(d.chunks.size());
    f.chunks.reserve(d.chunks.size());
    for (size_t i = 0; i < d.chunks.size(); ++i) {
        const terrain::TerrainChunk& c = *d.chunks[i];
        if (s.files[i].first != c.version) s.files[i] = {c.version, terrain::EncodeChunk(d, c)};  // (変わった区画だけ作り直す)
        f.chunks.push_back(s.files[i].second);
    }
    std::string bytes = terrain::WriteTerrainFile(f, &s.unknowns);
    s.hash = ContentHash(bytes);
    return bytes;
}

TerrainStore& Terrains() {
    static TerrainStore store;
    return store;
}

}  // namespace rm::game_x_terrain
