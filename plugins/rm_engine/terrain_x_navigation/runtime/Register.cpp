#include "rm_engine/terrain_x_navigation/runtime/Register.h"

#include "platform/Shell.h"
#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/game_x_navigation/runtime/NavPorts.h"
#include "rm_engine/game_x_terrain/runtime/TerrainGround.h"
#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain_x_navigation/runtime/TerrainNav.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rm::terrain_x_navigation {

namespace {

using game_x_navigation::NavShape;

// UI スレッドで写した地形 (作業スレッドの collect が読む)。区画は変えない写しの shared_ptr なので、コピーは軽い。
struct HeldTerrain {
    int entity = 0;
    Vec3 origin{0, 0, 0};
    terrain::TerrainData data;
    std::vector<std::pair<int, terrain::FoliageFile>> trees;  // 当たりのある木の種類
};
using Held = std::vector<HeldTerrain>;

// 当たりのある木の種類 (読めない種類は飛ばす)。
std::vector<std::pair<int, terrain::FoliageFile>> TreeKinds(const terrain::TerrainData& t, const game_x_terrain::TerrainStore::Reader& read) {
    std::vector<std::pair<int, terrain::FoliageFile>> out;
    if (!read) return out;
    for (const terrain::TerrainFoliage& fo : t.foliage) {
        if (fo.kind.Empty()) continue;
        const std::optional<std::string> bytes = read(fo.kind);
        std::optional<terrain::FoliageFile> kind = bytes ? terrain::ReadFoliageFile(*bytes, nullptr) : std::nullopt;
        if (!kind || kind->shape != terrain::FoliageShape::Tree || !kind->collision) continue;
        out.emplace_back(fo.id, std::move(*kind));
    }
    return out;
}

std::shared_ptr<const void> Hold(const game_production::Scene& scene, const game_production::AssetAccess* assets) {
    const auto read = game_x_terrain::ReaderOf(assets);
    auto held = std::make_shared<Held>();
    for (const game_x_terrain::PlacedTerrain& p : game_x_terrain::PlacedTerrains(scene, read)) {
        HeldTerrain h;
        h.entity = p.entity;
        h.origin = p.origin;
        h.data = p.stored->data;
        h.trees = TreeKinds(h.data, read);
        held->push_back(std::move(h));
    }
    if (held->empty()) return nullptr;
    return held;
}

void Collect(const game_x_navigation::NavSourceContext& ctx, std::vector<NavShape>& out) {
    const auto* held = static_cast<const Held*>(ctx.held);
    if (!held) return;
    const game_x_navigation::NavSettings* settings = ctx.scene.Setting<game_x_navigation::NavSettings>();
    const std::vector<game_x_navigation::NavAreaKind> defaults = settings ? std::vector<game_x_navigation::NavAreaKind>{} : game_x_navigation::DefaultAreaKinds();
    const std::span<const game_x_navigation::NavAreaKind> areas = settings ? std::span<const game_x_navigation::NavAreaKind>(settings->areas) : defaults;
    for (const HeldTerrain& h : *held) {
        if (ctx.stop.stop_requested()) return;
        NavShape shape;
        shape.entity = h.entity;
        AddGround(h.data, h.origin, ctx.bounds, LayerAreaCodes(h.data, areas), shape);
        AddTrunks(h.data, h.origin, ctx.bounds, h.trees, shape);
        if (!shape.indices.empty()) out.push_back(std::move(shape));
    }
}

// 草木の種類のファイルの中身の印 (パス・日付・大きさが同じ間は読み直さない。UI のスレッドだけ)。日付そのものは混ぜない:
// 見本を新しいプロジェクトに写すと日付が変わり、焼いた物が「古い」になるため。読めない: 0。
uint64_t KindContent(const terrain::TerrainFoliage& fo, const game_production::AssetAccess* assets) {
    if (!assets || fo.kind.Empty()) return 0;
    if (assets->file) {
        struct Seen {
            int64_t time = 0;
            uint64_t size = 0, hash = 0;
        };
        static std::unordered_map<std::string, Seen> seen;
        const std::filesystem::path file = assets->file(fo.kind);
        std::error_code ec;
        if (!file.empty() && std::filesystem::exists(file, ec)) {
            const int64_t time = static_cast<int64_t>(std::filesystem::last_write_time(file, ec).time_since_epoch().count());
            const uint64_t size = std::filesystem::file_size(file, ec);
            Seen& s = seen[file.string()];
            if (s.hash != 0 && s.time == time && s.size == size) return s.hash;
            std::string err;
            const auto bytes = platform::ReadFileBytes(file, &err);
            s = {time, size, bytes ? game_x_terrain::ContentHash(*bytes) | 1 : 0};
            return s.hash;
        }
    }
    if (assets->bytes) {
        if (const auto bytes = assets->bytes(fo.kind)) return game_x_terrain::ContentHash(*bytes) | 1;
    }
    return 0;
}

// 区画の中身の印 (版ごとに 1 回だけ数える。UI のスレッドだけ)。
uint64_t ContentOf(const terrain::TerrainChunk& c) {
    static std::unordered_map<uint64_t, uint64_t> memo;
    if (const auto it = memo.find(c.version); it != memo.end()) return it->second;
    if (memo.size() > 65536) memo.clear();
    return memo[c.version] = terrain::ChunkContentHash(c);
}

// 地形 1 つの、区画の中身より外の指紋 (場所・大きさ・層とそのエリアの名前・木の種類)。`kinds`: 木の種類のファイルの中身も
// 見る (null: 番号と ID だけ。ゲームの中は種類のファイルが変わらない)。層にエリアの名前があれば true。
bool HeadPrint(const game_x_terrain::PlacedTerrain& p, const game_production::AssetAccess* kinds, navigation::Hasher& h) {
    const terrain::TerrainData& t = p.stored->data;
    bool named = false;
    h.Int(p.entity);
    for (const float f : {p.origin.x, p.origin.y, p.origin.z, t.size.cell, t.size.low, t.size.high}) h.Float(f);
    h.Int(t.size.chunksX), h.Int(t.size.chunksZ);
    for (const terrain::TerrainLayer& l : t.layers) {
        h.Int(l.id);
        h.Text(l.area);
        named = named || !l.area.empty();
    }
    // 木の種類: ファイルの中身が変わった (上書きした) ときも古い。
    for (const terrain::TerrainFoliage& fo : t.foliage) {
        h.Int(fo.id);
        h.Text(fo.kind.guid);
        if (kinds) h.Int(static_cast<int64_t>(KindContent(fo, kinds)));
    }
    return named;
}

// 層のエリアの名前を合わせる先 (エリアの種類の名前と番号)。
void AreaKindsPrint(const game_production::Scene& scene, navigation::Hasher& h) {
    if (const auto* s = scene.Setting<game_x_navigation::NavSettings>()) {
        for (const game_x_navigation::NavAreaKind& a : s->areas) h.Int(a.id), h.Text(a.name);
    }
}

void Print(const game_production::Scene& scene, const game_x_navigation::Worlds&, const game_production::AssetAccess* assets,
           const std::unordered_set<int>& skip, navigation::Hasher& h) {
    // (置き場に読んである物だけでなく、まだなら読む: 焼くときの hold と同じ地形を見る)
    const auto placed = game_x_terrain::PlacedTerrains(scene, game_x_terrain::ReaderOf(assets));
    bool named = false;
    for (const game_x_terrain::PlacedTerrain& p : placed) {
        if (skip.contains(p.entity)) continue;
        named = HeadPrint(p, assets, h) || named;
        for (const auto& c : p.stored->data.chunks) h.Int(static_cast<int64_t>(ContentOf(*c)));
    }
    // 層のエリアの名前を合わせる先が変わったときも。
    if (named) AreaKindsPrint(scene, h);
}

// ゲームの中で変わった所 (口 source の changes): スクリプトが変えた区画 (置き場の editedAt) の箱。区画を読んだ (Stream) だけの
// 物は数えない。場所・大きさ・層・木の種類が変わった・地形が増えた / 減った: true (箱で言えない)。
struct Seen {
    std::string guid;
    uint64_t generation = 0, edits = 0, head = 0;
};
struct ChangeState {
    std::unordered_map<int, Seen> terrains;  // エンティティ -> 前に見た物
    bool primed = false;
};

bool Changes(const game_production::Scene& scene, const game_production::AssetAccess* assets, std::shared_ptr<void>& state,
             std::vector<navigation::NavBounds>& out) {
    if (!state) state = std::make_shared<ChangeState>();
    ChangeState& st = *static_cast<ChangeState*>(state.get());
    std::unordered_map<int, Seen> now;
    bool all = false;
    for (const game_x_terrain::PlacedTerrain& p : game_x_terrain::PlacedTerrains(scene, game_x_terrain::ReaderOf(assets))) {
        const game_x_terrain::StoredTerrain& s = *p.stored;
        navigation::Hasher h;
        if (HeadPrint(p, nullptr, h)) AreaKindsPrint(scene, h);
        const Seen seen{s.guid, s.generation, s.edits, h.Value()};
        const auto it = st.terrains.find(p.entity);
        if (st.primed) {
            if (it == st.terrains.end() || it->second.guid != seen.guid || it->second.generation != seen.generation || it->second.head != seen.head) {
                all = true;
            } else if (seen.edits != it->second.edits) {
                const terrain::TerrainData& t = s.data;
                const float span = t.size.cell * static_cast<float>(terrain::kChunkCells);
                for (size_t i = 0; i < s.editedAt.size() && i < t.chunks.size(); ++i) {
                    if (s.editedAt[i] <= it->second.edits) continue;
                    const float cx = static_cast<float>(static_cast<int>(i) % t.size.chunksX), cz = static_cast<float>(static_cast<int>(i) / t.size.chunksX);
                    // (区画の点を変えると、その点に触れる隣のマスの三角形も変わる: 1 マス広く)
                    out.push_back({{p.origin.x + cx * span - t.size.cell, p.origin.y + t.size.low, p.origin.z + cz * span - t.size.cell},
                                   {p.origin.x + (cx + 1) * span + t.size.cell, p.origin.y + t.size.high, p.origin.z + (cz + 1) * span + t.size.cell}});
                }
            }
        }
        now[p.entity] = seen;
    }
    if (st.primed && now.size() != st.terrains.size()) all = true;
    st.terrains = std::move(now);
    st.primed = true;
    return all;
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    static const game_x_navigation::NavSourceInfo kTerrain{
        .id = "terrain", .name = "地形", .space = "3d", .collect = &Collect, .fingerprint = &Print, .hold = &Hold, .changes = &Changes};
    registry.Contribute(game_x_navigation::kNavSourcePoint, kTerrain);
}

}  // namespace rm::terrain_x_navigation

RM_RUNTIME_ENTRY(rm_engine, terrain_x_navigation, rm::terrain_x_navigation::RegisterRuntime)
