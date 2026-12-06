#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "platform/Shell.h"
#include "rm_engine/terrain/runtime/Cdlod.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <format>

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

std::filesystem::path ChunkPartFile(const std::filesystem::path& terrainFile, int x, int z) {
    std::filesystem::path folder = terrainFile;
    folder += Utf8ToWide(terrain::kPartsSuffix);
    return folder / PathFromUtf8(terrain::ChunkPartName(x, z) + terrain::kChunkPartExtension);
}

std::string BakedPartPath(const std::string& guid, int x, int z) {
    return std::format("Baked/{}{}{}/{}", guid, terrain::kTerrainExtension, terrain::kPartsSuffix, terrain::ChunkPartName(x, z));
}

std::function<std::optional<std::string>(const AssetRef&, int, int)> PartReader(std::function<std::filesystem::path(const AssetRef&)> file,
                                                                                std::function<std::optional<std::string>(std::string_view)> path) {
    if (!file && !path) return {};
    return [file = std::move(file), path = std::move(path)](const AssetRef& ref, int x, int z) -> std::optional<std::string> {
        if (file) {
            const std::filesystem::path at = file(ref);
            if (!at.empty()) {
                std::string err;
                return platform::ReadFileBytes(ChunkPartFile(at, x, z), &err);
            }
        }
        if (path) return path(BakedPartPath(ref.guid, x, z));
        return std::nullopt;
    };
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
    return a.width == b.width && a.depth == b.depth && a.heights == b.heights && a.holes == b.holes && a.layers == b.layers && a.weights == b.weights &&
           a.foliage == b.foliage && a.density == b.density && a.plants == b.plants;
}

}  // namespace

bool TerrainStore::Load(StoredTerrain& s, const AssetRef& ref, std::string_view bytes, const Reader& read, std::string* error, bool* parts) {
    if (parts) *parts = false;
    std::vector<ChunkCache> oldFiles = std::move(s.files);
    s.files.clear();
    s.unknowns = {};
    s.waiting.clear();
    terrain::TerrainData before = std::move(s.data);
    s.data = {};
    if (terrain::IsBakedTerrain(bytes)) {  // 書き出したゲーム: 焼いた形 (書かない)
        bool split = false;
        auto data = terrain::ReadBakedTerrain(bytes, error, &split);
        if (!data) return false;
        s.data = std::move(*data);
        s.editable = false;
        if (split) {  // (区画は粗い高さの代わりの物: Stream が読む)
            s.waiting.resize(s.data.chunks.size());
            for (size_t i = 0; i < s.waiting.size(); ++i) s.waiting[i] = static_cast<int>(i);
        }
    } else {
        reflect::Unknowns unknowns;
        const auto file = terrain::ReadTerrainFile(bytes, error, &unknowns);
        if (!file) return false;
        if (file->chunks.empty()) {
            // 区画は別のファイル (段階 10): 印が前と同じ区画は読まない。
            if (!read.part) {
                if (parts) *parts = true;
                if (error) *error = "区画のファイルを読む方法がありません";
                return false;
            }
            auto head = terrain::DecodeTerrainHeader(*file, error);
            if (!head) return false;
            const size_t n = head->chunks.size();
            const std::vector<uint64_t> stamps = terrain::DecodeStamps(file->stamps, n);
            const bool reuse = SameSize(before.size, head->size) && before.chunks.size() == n && oldFiles.size() == n;
            s.files.resize(n);
            for (size_t i = 0; i < n; ++i) {
                const int cx = static_cast<int>(i) % head->size.chunksX, cz = static_cast<int>(i) / head->size.chunksX;
                if (reuse && stamps[i] != 0 && oldFiles[i].stamp == stamps[i] && before.chunks[i] && oldFiles[i].version == before.chunks[i]->version) {
                    head->chunks[i] = before.chunks[i];
                    s.files[i] = std::move(oldFiles[i]);
                    continue;
                }
                const std::string name = terrain::ChunkPartName(cx, cz) + terrain::kChunkPartExtension;
                const auto part = read.part(ref, cx, cz);
                if (!part) {
                    if (error) *error = std::format("区画のファイル {} がありません", name);
                    return false;
                }
                std::string why;
                ChunkCache& cache = s.files[i];
                const auto cf = terrain::ReadChunkPart(*part, &why, &cache.unknowns);
                if (!cf) {
                    if (error) *error = std::format("区画のファイル {} を読めません: {}", name, why);
                    return false;
                }
                if (cf->x != cx || cf->z != cz) {
                    if (error) *error = std::format("区画のファイル {} の中身が別の区画 ({}, {}) です", name, cf->x, cf->z);
                    return false;
                }
                auto c = terrain::DecodeChunk(*head, *cf, error);
                if (!c) return false;
                cache.version = c->version;
                cache.stamp = ContentHash(*part);
                head->chunks[i] = std::move(c);
            }
            s.data = std::move(*head);
        } else {
            auto data = terrain::DecodeTerrain(*file, error);
            if (!data) return false;
            s.data = std::move(*data);
            // ファイルの区画の形をそのまま覚える (変わるまで、書くときにこれを使い回す)。
            s.files.resize(s.data.chunks.size());
            for (const terrain::TerrainChunkFile& cf : file->chunks) {
                const size_t i = static_cast<size_t>(cf.z * s.data.size.chunksX + cf.x);
                s.files[i].version = s.data.chunks[i]->version;
                s.files[i].file = cf;
            }
        }
        s.unknowns = std::move(unknowns);
        s.editable = true;
    }
    // 大きさが同じ: 中身の同じ区画は前の写し (版) のまま (層だけ変えたときに、メッシュと当たりを作り直さない)。
    const bool same = !before.chunks.empty() && SameSize(before.size, s.data.size) && before.chunks.size() == s.data.chunks.size();
    if (same) {
        for (size_t i = 0; i < s.data.chunks.size(); ++i) {
            if (s.data.chunks[i] == before.chunks[i] || !before.chunks[i] || !SameChunk(*before.chunks[i], *s.data.chunks[i])) continue;
            if (i < s.files.size() && s.files[i].version == s.data.chunks[i]->version) s.files[i].version = before.chunks[i]->version;
            s.data.chunks[i] = before.chunks[i];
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
    bool parts = false;
    if (!Load(s, ref, *bytes, read, &err, &parts)) {
        if (parts) {  // (区画のファイルを読めない読み方: 知らせずに、読める読み方を待つ)
            s.loaded = false;
            s.hash = 0;
            s.ok = false;
            return nullptr;
        }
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
    if (!Load(s, ref, bytes, {}, error, nullptr)) {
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

void TerrainStore::Replace(StoredTerrain& s, terrain::TerrainData data) {
    const bool same = SameSize(s.data.size, data.size) && s.data.chunks.size() == data.chunks.size();
    s.data = std::move(data);
    s.files.resize(s.data.chunks.size());  // (版の違う区画は書くときに作り直す)
    s.waiting.clear();
    if (!same) s.generation = NextGeneration();
    s.loads = NextGeneration();
}

std::string TerrainStore::Write(StoredTerrain& s, const PartWriter& write) {
    const terrain::TerrainData& d = s.data;
    terrain::TerrainFile f;
    f.cell = d.size.cell;
    f.chunksX = d.size.chunksX;
    f.chunksZ = d.size.chunksZ;
    f.low = d.size.low;
    f.high = d.size.high;
    f.layers = d.layers;
    f.foliage = d.foliage;
    s.files.resize(d.chunks.size());
    if (write) {
        // 区画のファイル (段階 10): 版の変わった区画・まだ書いていない区画だけを書く。
        std::vector<uint64_t> stamps(d.chunks.size(), 0);
        int failed = 0;
        for (size_t i = 0; i < d.chunks.size(); ++i) {
            const terrain::TerrainChunk& c = *d.chunks[i];
            ChunkCache& e = s.files[i];
            if (e.version != c.version || e.stamp == 0) {
                const std::string bytes = terrain::WriteChunkPart(terrain::EncodeChunk(d, c), &e.unknowns);
                if (write(c.x, c.z, bytes)) {
                    e.version = c.version;
                    e.stamp = ContentHash(bytes);
                } else {
                    e.version = 0;  // (次に書くときにもう 1 度)
                    e.stamp = 0;
                    ++failed;
                }
            }
            e.file = {};  // (見出しの中には書かない: 覚えない)
            stamps[i] = e.stamp;
        }
        if (failed > 0) log::Warn("地形の区画のファイルを {} 個書けませんでした (次に書くときにもう 1 度書きます)", failed);
        f.stamps = terrain::EncodeStamps(stamps);
    } else {
        f.chunks.reserve(d.chunks.size());
        for (size_t i = 0; i < d.chunks.size(); ++i) {
            const terrain::TerrainChunk& c = *d.chunks[i];
            ChunkCache& e = s.files[i];
            if (e.version != c.version || e.file.heights.empty()) {  // (変わった区画だけ作り直す)
                e.version = c.version;
                e.stamp = 0;
                e.file = terrain::EncodeChunk(d, c);
            }
            f.chunks.push_back(e.file);
        }
    }
    std::string bytes = terrain::WriteTerrainFile(f, &s.unknowns);
    s.hash = ContentHash(bytes);
    return bytes;
}

int TerrainStore::Stream(StoredTerrain& s, const Reader& read, Vec2 focus, double budgetSeconds) {
    if (s.waiting.empty()) {
        s.streamRead = {};
        return 0;
    }
    if (!read.part) return 0;
    s.streamRead = read;
    const terrain::TerrainData& d = s.data;
    const float span = d.size.cell * static_cast<float>(terrain::kChunkCells);
    auto distance = [&](int i) {
        const float x = (static_cast<float>(i % d.size.chunksX) + 0.5f) * span - focus.x;
        const float z = (static_cast<float>(i / d.size.chunksX) + 0.5f) * span - focus.y;
        return x * x + z * z;
    };
    // 遠い物を前に (近い物を後ろから取る)。
    std::sort(s.waiting.begin(), s.waiting.end(), [&](int a, int b) { return distance(a) > distance(b); });
    const AssetRef ref{s.guid};
    const auto start = std::chrono::steady_clock::now();
    int done = 0;
    while (!s.waiting.empty()) {
        const int i = s.waiting.back();
        s.waiting.pop_back();
        const int cx = i % d.size.chunksX, cz = i / d.size.chunksX;
        const auto bytes = read.part(ref, cx, cz);
        auto chunk = bytes ? terrain::ReadBakedChunk(*bytes, d.size, cx, cz) : nullptr;
        if (chunk) {
            s.data.chunks[static_cast<size_t>(i)] = std::move(chunk);
        } else {
            log::Warn("地形の区画 {} を読めません (粗い高さのままにします)", terrain::ChunkPartName(cx, cz));
        }
        ++done;
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() >= budgetSeconds) break;
    }
    if (s.waiting.empty()) s.streamRead = {};
    return done;
}

void TerrainStore::LoadAround(StoredTerrain& s, Vec2 at, float radius) {
    int x0 = 0, z0 = 0, x1 = -1, z1 = -1;
    if (s.waiting.empty() || !terrain::ChunksNear(s.data, at.x, at.y, radius, x0, z0, x1, z1)) return;
    auto inside = [&](int i) {
        const int cx = i % s.data.size.chunksX, cz = i / s.data.size.chunksX;
        return cx >= x0 && cx <= x1 && cz >= z0 && cz <= z1;
    };
    if (!s.streamRead.part) {
        std::erase_if(s.waiting, inside);
        return;
    }
    const Reader read = s.streamRead;  // (Stream が書き換える)
    for (size_t guard = s.waiting.size(); guard > 0 && std::any_of(s.waiting.begin(), s.waiting.end(), inside); --guard) Stream(s, read, at, 0);
}

int TerrainStore::UndoPlayEdits() {
    int undone = 0;
    for (auto& [guid, s] : entries_) {
        if (!s->beforePlay) continue;
        std::vector<int> waiting = std::move(s->waiting);
        Replace(*s, std::move(*s->beforePlay));
        s->waiting = std::move(waiting);
        s->beforePlay.reset();
        ++undone;
    }
    return undone;
}

TerrainStore& Terrains() {
    static TerrainStore store;
    return store;
}

}  // namespace rm::game_x_terrain
