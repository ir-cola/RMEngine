#include "rm_engine/game_x_tilemap/runtime/ScriptTilemap.h"

#include "base/Log.h"
#include "core/paint/GridPaint.h"
#include "core/paint/Runs.h"
#include "rm_engine/game_x_2d/runtime/ScriptTransform2D.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/game_x_tilemap/runtime/TileStream.h"
#include "rm_engine/game_x_tilemap/runtime/sdk/RMTilemapAbi.h"
#include "rm_engine/tilemap/runtime/TileAuto.h"
#include "rm_engine/tilemap/runtime/TilePaint.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>

namespace rm::game_x_tilemap {

namespace {

using game_production::ScriptWorld;
using tilemap::Cell;
using tilemap::TileValue;

ScriptWorld& W(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }

TileLayer* LayerIn(void* ctx, uint64_t id) {
    ScriptWorld& w = W(ctx);
    if (!w.scene || id == 0 || id > static_cast<uint64_t>(std::numeric_limits<int>::max())) return nullptr;
    game_production::SceneEntity* e = w.scene->Find(static_cast<int>(id));
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<TileLayer>().name) : nullptr;
    return c && c->Known() ? static_cast<TileLayer*>(c->value.Get()) : nullptr;
}

// 塗れる層 (区画の大きさが今の物)。
TileLayer* Paintable(void* ctx, uint64_t id) {
    TileLayer* l = LayerIn(ctx, id);
    return l && l->chunk == tilemap::kChunkSize ? l : nullptr;
}

// 層のタイルセット: 同じフレームの間は読み直さない (スクリプトがマスごとに呼ぶ)。
struct SetCache {
    const ScriptWorld* world = nullptr;
    uint64_t frame = 0;
    std::string bytes;
    std::optional<tilemap::Tileset> set;
    std::optional<tilemap::AutoTable> autos;
};

const SetCache* SetOf(void* ctx, uint64_t id) {
    ScriptWorld& w = W(ctx);
    const TileLayer* l = LayerIn(ctx, id);
    if (!l || l->tileset.Empty() || !w.asset) return nullptr;
    static std::unordered_map<std::string, SetCache> cache;
    SetCache& c = cache[l->tileset.guid];
    if (c.world != &w || c.frame != w.frame) {
        c.world = &w;
        c.frame = w.frame;
        const auto bytes = w.asset(l->tileset);
        if (!bytes) {
            c.bytes.clear();
            c.set.reset();
            c.autos.reset();
        } else if (*bytes != c.bytes || !c.set) {
            c.bytes = *bytes;
            std::string why;
            c.set = tilemap::ReadTileset(*bytes, &why);
            c.autos.reset();
            if (!c.set && w.log) w.log(1, "RMTilemap: タイルセットを読めません: " + why);
        }
    }
    return c.set ? &c : nullptr;
}

const tilemap::TileInfo* InfoOf(const SetCache& c, TileValue v) {
    return tilemap::FindTile(*c.set, tilemap::SourceOf(v), tilemap::ColumnOf(v), tilemap::RowOf(v));
}

int CopyText(const std::string& s, char* out, int size) {
    if (out && size > 0) {
        const size_t n = std::min(s.size(), static_cast<size_t>(size - 1));
        std::memcpy(out, s.data(), n);
        out[n] = 0;
    }
    return static_cast<int>(std::min<size_t>(s.size(), static_cast<size_t>(std::numeric_limits<int>::max())));
}

// 外のファイルの区画 (大きなマップ) は、書き換える前・読む前に読んでおく。
bool Ready(void* ctx, TileLayer& l, Cell k) {
    ScriptWorld& w = W(ctx);
    if (EnsureChunk(l, k.x, k.y, [&](const std::string& path) { return w.dataFile ? w.dataFile(path) : std::nullopt; })) return true;
    if (w.told.insert("chunk:" + l.externalFolder).second && w.log) w.log(1, "RMTilemap: 区画のファイルを読めません: " + l.externalFolder);
    return false;
}

// 区画の中のマス (無い区画: 全部空)。
std::vector<TileValue> DecodeChunk(const TileLayer& l, Cell k) {
    const std::string text = tilemap::ChunkCells(l.chunks, k.x, k.y);
    if (text.empty()) return std::vector<TileValue>(tilemap::kChunkCells, 0);
    return paint::DecodeRunsU32(text, tilemap::kChunkCells);
}

void EncodeChunk(TileLayer& l, Cell k, const std::vector<TileValue>& values) {
    const bool empty = std::all_of(values.begin(), values.end(), [](TileValue v) { return tilemap::IsEmpty(v); });
    SetLayerChunk(l, k.x, k.y, empty ? std::string() : paint::EncodeRuns(std::span<const TileValue>(values)));
}

int Has(void* ctx, uint64_t id) { return LayerIn(ctx, id) ? 1 : 0; }

int CellAtWorld(void* ctx, uint64_t id, const float world[2], int32_t out[2]) {
    if (!LayerIn(ctx, id)) return 0;
    game_production::Scene& scene = *W(ctx).scene;
    const auto inv = space2d::Inverse(game_x_2d::WorldMatrix2D(scene, static_cast<int>(id)));
    if (!inv) return 0;
    const Cell c = tilemap::CellOfPoint(GridOf(scene, static_cast<int>(id)), space2d::TransformPoint(*inv, {world[0], world[1]}));
    out[0] = c.x;
    out[1] = c.y;
    return 1;
}

int CellCenterWorld(void* ctx, uint64_t id, const int32_t cell[2], float out[2]) {
    if (!LayerIn(ctx, id)) return 0;
    game_production::Scene& scene = *W(ctx).scene;
    const Vec2 local = tilemap::CenterOf(GridOf(scene, static_cast<int>(id)), {cell[0], cell[1]});
    const Vec2 p = space2d::TransformPoint(game_x_2d::WorldMatrix2D(scene, static_cast<int>(id)), local);
    out[0] = p.x;
    out[1] = p.y;
    return 1;
}

uint32_t Get(void* ctx, uint64_t id, const int32_t cell[2]) {
    TileLayer* l = Paintable(ctx, id);
    if (!l) return 0;
    const Cell c{cell[0], cell[1]};
    const Cell k = tilemap::ChunkOf(c);
    if (!Ready(ctx, *l, k)) return 0;
    const std::string text = tilemap::ChunkCells(l->chunks, k.x, k.y);
    if (text.empty()) return 0;
    const std::vector<TileValue> values = paint::DecodeRunsU32(text, tilemap::kChunkCells);
    return values[static_cast<size_t>(tilemap::IndexInChunk(c))];
}

int Set(void* ctx, uint64_t id, const int32_t cell[2], uint32_t value) {
    TileLayer* l = Paintable(ctx, id);
    if (!l) return 0;
    const Cell c{cell[0], cell[1]};
    const Cell k = tilemap::ChunkOf(c);
    if (!Ready(ctx, *l, k)) return 0;
    std::vector<TileValue> values = DecodeChunk(*l, k);
    TileValue& at = values[static_cast<size_t>(tilemap::IndexInChunk(c))];
    const TileValue want = tilemap::IsEmpty(value) ? 0 : value;
    if (at == want) return 0;
    at = want;
    EncodeChunk(*l, k, values);
    return 1;
}

int Fill(void* ctx, uint64_t id, const int32_t lo[2], const int32_t hi[2], uint32_t value) {
    TileLayer* l = Paintable(ctx, id);
    if (!l || lo[0] > hi[0] || lo[1] > hi[1]) return 0;
    const long long cells = (static_cast<long long>(hi[0]) - lo[0] + 1) * (static_cast<long long>(hi[1]) - lo[1] + 1);
    if (cells > static_cast<long long>(paint::kMaxPaintCells)) {
        if (W(ctx).log) W(ctx).log(1, "RMTilemap::Fill: 範囲が大きすぎます (一度に 100 万マスまで)");
        return 0;
    }
    const TileValue want = tilemap::IsEmpty(value) ? 0 : value;
    const Cell k0 = tilemap::ChunkOf({lo[0], lo[1]}), k1 = tilemap::ChunkOf({hi[0], hi[1]});
    int changed = 0;
    for (int ky = k0.y; ky <= k1.y; ++ky) {
        for (int kx = k0.x; kx <= k1.x; ++kx) {
            if (!Ready(ctx, *l, {kx, ky})) continue;
            std::vector<TileValue> values = DecodeChunk(*l, {kx, ky});
            bool dirty = false;
            for (int i = 0; i < tilemap::kChunkCells; ++i) {
                const Cell c = tilemap::CellOfIndex({kx, ky}, i);
                if (c.x < lo[0] || c.x > hi[0] || c.y < lo[1] || c.y > hi[1] || values[static_cast<size_t>(i)] == want) continue;
                values[static_cast<size_t>(i)] = want;
                dirty = true;
            }
            if (dirty) {
                EncodeChunk(*l, {kx, ky}, values);
                changed = 1;
            }
        }
    }
    return changed;
}

uint32_t TileNamed(void* ctx, uint64_t id, const char* name) {
    const SetCache* c = SetOf(ctx, id);
    if (!c || !name) return 0;
    for (const tilemap::TileInfo& t : c->set->tiles) {
        if (t.name == name) return tilemap::MakeTile(t.source, t.column, t.row);
    }
    if (W(ctx).told.insert(std::string("tile:") + name).second && W(ctx).log) W(ctx).log(1, std::string("RMTilemap: 名前「") + name + "」のタイルがありません");
    return 0;
}

int Name(void* ctx, uint64_t id, uint32_t value, char* out, int size) {
    const SetCache* c = SetOf(ctx, id);
    const tilemap::TileInfo* info = c ? InfoOf(*c, value) : nullptr;
    return CopyText(info ? info->name : std::string(), out, size);
}

int HasTag(void* ctx, uint64_t id, uint32_t value, const char* tag) {
    const SetCache* c = SetOf(ctx, id);
    const tilemap::TileInfo* info = c && !tilemap::IsEmpty(value) ? InfoOf(*c, value) : nullptr;
    return info && tag && std::find(info->tags.begin(), info->tags.end(), tag) != info->tags.end() ? 1 : 0;
}

int Data(void* ctx, uint64_t id, uint32_t value, const char* field, char* out, int size) {
    const SetCache* c = SetOf(ctx, id);
    if (!c || !field || tilemap::IsEmpty(value)) return CopyText({}, out, size);
    const tilemap::TileInfo info = tilemap::TileOrDefault(*c->set, tilemap::SourceOf(value), tilemap::ColumnOf(value), tilemap::RowOf(value));
    return CopyText(tilemap::TileData(*c->set, info, field), out, size);
}

// 名前の種類 (どの組でも)。
bool FindKind(const tilemap::Tileset& set, std::string_view name, int& setId, int& kind) {
    for (const tilemap::AutoSet& a : set.autoSets) {
        for (const tilemap::AutoKind& k : a.kinds) {
            if (k.name == name) {
                setId = a.id;
                kind = k.id;
                return true;
            }
        }
    }
    return false;
}

int Paint(void* ctx, uint64_t id, const int32_t cell[2], const char* kindName) {
    TileLayer* l = Paintable(ctx, id);
    const SetCache* c = SetOf(ctx, id);
    if (!l || !c || !kindName) return 0;
    int setId = 0, kind = 0;
    const bool erase = !*kindName;
    if (!erase && !FindKind(*c->set, kindName, setId, kind)) {
        if (W(ctx).told.insert(std::string("kind:") + kindName).second && W(ctx).log) {
            W(ctx).log(1, std::string("RMTilemap: オートタイルの種類「") + kindName + "」がありません");
        }
        return 0;
    }
    if (!c->autos) const_cast<SetCache*>(c)->autos = tilemap::AutoTable(*c->set);
    tilemap::AutoTable table = *c->autos;
    table.shape = GridOf(*W(ctx).scene, static_cast<int>(id)).shape;
    // まわりの区画だけを広げる (大きなマップでも軽い)。
    const Cell at{cell[0], cell[1]};
    const Cell k = tilemap::ChunkOf(at);
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (!Ready(ctx, *l, {k.x + dx, k.y + dy})) return 0;
        }
    }
    std::vector<tilemap::TileChunk> around;
    for (const tilemap::TileChunk& ch : l->chunks) {
        if (std::abs(ch.x - k.x) <= 1 && std::abs(ch.y - k.y) <= 1) around.push_back(ch);
    }
    tilemap::TileStore store;
    store.Load(around, l->chunk);
    tilemap::ChunkSet touched;
    const Cell cells[1] = {at};
    const bool changed = erase ? tilemap::EraseWithAuto(store, cells, table, touched) : tilemap::PaintAuto(store, cells, setId, kind, table, touched);
    if (!changed) return 0;
    for (const Cell& t : tilemap::ChunksOf(touched)) SetLayerChunk(*l, t.x, t.y, store.Encode(t));
    return 1;
}

int Kind(void* ctx, uint64_t id, uint32_t value, char* out, int size) {
    const SetCache* c = SetOf(ctx, id);
    const tilemap::TileInfo* info = c && !tilemap::IsEmpty(value) ? InfoOf(*c, value) : nullptr;
    if (!info || info->autoSet == 0) return CopyText({}, out, size);
    const tilemap::AutoSet* a = tilemap::FindAutoSet(*c->set, info->autoSet);
    // 角の見方のタイルは、角が全部同じならその種類。
    int kind = info->autoKind;
    if (kind == 0 && info->peering.size() == static_cast<size_t>(tilemap::kDirCount)) {
        const int first = info->peering[tilemap::kDirNE];
        if (first == info->peering[tilemap::kDirSE] && first == info->peering[tilemap::kDirSW] && first == info->peering[tilemap::kDirNW]) kind = first;
    }
    const tilemap::AutoKind* k = a ? tilemap::FindAutoKind(*a, kind) : nullptr;
    return CopyText(k ? k->name : std::string(), out, size);
}

constexpr RmTilemapApi kTable{&Has, &CellAtWorld, &CellCenterWorld, &Get, &Set, &Fill, &TileNamed, &Name, &HasTag, &Data, &Paint, &Kind};

}  // namespace

const game_production::ScriptApiPart& ScriptTilemapPart() {
    static const game_production::ScriptApiPart part{RM_PART_TILEMAP, RM_PART_TILEMAP_VERSION, &kTable};
    return part;
}

}  // namespace rm::game_x_tilemap
