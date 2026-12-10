#include "rm_engine/tilemap_x_navigation/runtime/Register.h"

#include "base/Json.h"
#include "base/Log.h"
#include "core/paint/Runs.h"
#include "platform/Shell.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/tilemap/runtime/TileCollision.h"
#include "rm_engine/tilemap/runtime/TileGeometry.h"
#include "rm_engine/tilemap/runtime/Tileset.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>

namespace rm::tilemap_x_navigation {

namespace {

using game_production::Component;
using game_production::Scene;
using game_production::SceneEntity;
using game_x_navigation::NavGridData;
using game_x_navigation::NavShape;

constexpr size_t kMaxGridCells = 4'000'000;  // マス目 1 つの範囲の上限

// タイルごとの通れなさと費用 (タイルセット 1 つ分)。
struct Rules {
    std::set<uint32_t> blocked;            // 当たりの形のあるタイルと、タグ「通れない」
    std::set<uint32_t> tagged;             // タグ「通れない」(当たりの形が無くても壁)
    std::set<uint32_t> ladders;            // タグ「はしご」
    std::map<uint32_t, float> cost;        // 既定 (1) と違うもの
    float defaultCost = 1.f;
    tilemap::CollisionTable collision;
    bool ok = false;
};

float ParseCost(const std::string& s, float fallback) {
    float v = fallback;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    return r.ec == std::errc{} && std::isfinite(v) ? std::clamp(v, 1.f, 1000.f) : fallback;
}

std::optional<std::string> Bytes(const game_production::AssetAccess* assets, const AssetRef& ref) {
    if (!assets || ref.Empty()) return std::nullopt;
    if (assets->bytes) {
        if (auto b = assets->bytes(ref)) return b;
    }
    if (assets->file) {
        if (const auto f = assets->file(ref); !f.empty()) {
            std::string why;
            return platform::ReadFileBytes(f, &why);
        }
    }
    return std::nullopt;
}

class RuleCache {
public:
    explicit RuleCache(const game_production::AssetAccess* assets) : assets_(assets) {}
    const Rules& Of(const AssetRef& ref) {
        auto [it, fresh] = rules_.try_emplace(ref.guid);
        if (!fresh) return it->second;
        Rules& r = it->second;
        const auto bytes = Bytes(assets_, ref);
        std::string why;
        const auto set = bytes ? tilemap::ReadTileset(*bytes, &why) : std::nullopt;
        if (!set) {
            if (!ref.Empty()) log::Warn("ナビ: タイルセット ({}) を読めないので、その層はマス目に入りません", ref.guid);
            return r;
        }
        r.ok = true;
        r.collision = tilemap::CollisionTable(*set);
        if (const tilemap::TileField* f = tilemap::FindField(*set, kCostField)) r.defaultCost = ParseCost(f->defaultValue, 1.f);
        for (const tilemap::TileInfo& t : set->tiles) {
            const uint32_t key = tilemap::MakeTile(t.source, t.column, t.row);
            if (!key) continue;
            if (std::find(t.tags.begin(), t.tags.end(), kBlockedTag) != t.tags.end()) r.tagged.insert(key), r.blocked.insert(key);
            if (std::find(t.tags.begin(), t.tags.end(), kLadderTag) != t.tags.end()) r.ladders.insert(key);
            // 当たりの表にある形だけ (点が足りない「自分で描く」形は物理でもナビメッシュでも当たらない: マス目でだけ壁にしない。2026-12-04)
            if (r.collision.Find(key)) r.blocked.insert(key);
            for (const tilemap::TileDataValue& d : t.data) {
                if (d.name == kCostField) r.cost[key] = ParseCost(d.value, r.defaultCost);
            }
        }
        return r;
    }

private:
    const game_production::AssetAccess* assets_;
    std::map<std::string, Rules> rules_;
};

space2d::Mat3 WorldOf2D(const game_x_navigation::Worlds& worlds, int id) {
    const auto it = worlds.find(id);
    return game_x_navigation::Unlift(it != worlds.end() ? it->second : space3d::Mat4{});
}

// 層の乗るグリッド (親を順にたどって一番近い。無ければ層自身)。
int GridOwner(const Scene& scene, int entity) {
    const std::string grid = reflect::TypeOf<game_x_tilemap::TileGrid>().name;
    const SceneEntity* e = scene.Find(entity);
    for (int guard = 0; e && guard < 100000; ++guard) {
        if (const Component* c = e->FindComponent(grid); c && c->Known()) return e->data.id;
        e = e->data.parent != 0 ? scene.Find(e->data.parent) : nullptr;
    }
    return entity;
}

// 層の塗ってあるマス (区画を解いて 1 つずつ)。
template <class Fn>
void EachTile(const game_x_tilemap::TileLayer& layer, Fn&& fn) {
    if (layer.chunk != tilemap::kChunkSize) return;
    for (const tilemap::TileChunk& ch : layer.chunks) {
        const std::vector<tilemap::TileValue> cells = paint::DecodeRunsU32(ch.cells, tilemap::kChunkCells);
        for (size_t i = 0; i < cells.size(); ++i) {
            if (!tilemap::IsEmpty(cells[i])) fn(tilemap::CellOfIndex({ch.x, ch.y}, static_cast<int>(i)), cells[i]);
        }
    }
}

uint32_t KeyOf(tilemap::TileValue v) { return v & ~tilemap::kFlipMask; }

// タイルの層とグリッドの部品・位置を指紋に。
void HashTiles(const Scene& scene, const game_x_navigation::Worlds& worlds, navigation::Hasher& h) {
    const std::string layer = reflect::TypeOf<game_x_tilemap::TileLayer>().name, grid = reflect::TypeOf<game_x_tilemap::TileGrid>().name;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        for (const Component& c : t.entity->components) {
            if (c.type != layer && c.type != grid) continue;
            h.Int(t.activeInHierarchy ? 1 : 0);
            game_x_navigation::HashComponent(h, *t.entity, c, worlds);
        }
    }
}

void TilePrint(const Scene& scene, const game_x_navigation::Worlds& worlds, const game_production::AssetAccess* assets,
               const std::unordered_set<int>& skip, navigation::Hasher& h) {
    (void)skip;  // (タイルの層は動かない: 焼かない物の決まりは層の「当たり」と有効で見ている)
    HashTiles(scene, worlds, h);
    std::set<std::string> done;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const game_x_tilemap::TileLayer* l = game_x_tilemap::LayerOf(scene, t.entity->data.id);
        if (!l || !done.insert(l->tileset.guid).second) continue;
        // タイルセットのファイルの日付と大きさ (指紋は UI スレッドで何度も作るので、中身は読まない)。
        // ディスクに無い (書き出したゲーム) ときだけ中身。
        if (const auto file = assets && assets->file && !l->tileset.Empty() ? assets->file(l->tileset) : std::filesystem::path{}; !file.empty()) {
            std::error_code ec;
            const auto time = std::filesystem::last_write_time(file, ec);
            h.Int(ec ? 0 : static_cast<int64_t>(time.time_since_epoch().count()));
            const auto size = std::filesystem::file_size(file, ec);
            h.Int(ec ? 0 : static_cast<int64_t>(size));
        } else if (const auto bytes = Bytes(assets, l->tileset)) {
            h.Text(*bytes);
        }
    }
}

uint64_t GridVersion(const Scene& scene, const game_x_navigation::Worlds& worlds) {
    navigation::Hasher h;
    HashTiles(scene, worlds, h);
    return h.Value();
}

}  // namespace

void CollectTileWalls(const game_x_navigation::NavSourceContext& ctx, std::vector<NavShape>& out) {
    RuleCache rules(ctx.assets);
    for (const game_production::TreeEntry& t : ctx.scene.TreeOrder()) {
        if (ctx.stop.stop_requested()) return;
        const int id = t.entity->data.id;
        const game_x_tilemap::TileLayer* layer = game_x_tilemap::LayerOf(ctx.scene, id);
        // (当たりを切った層も、はしごのマスは見る)
        if (!t.activeInHierarchy || !layer || layer->chunk != tilemap::kChunkSize) continue;
        const Rules& r = rules.Of(layer->tileset);
        if (!r.ok) continue;
        const space2d::Mat3 world = WorldOf2D(ctx.worlds, id);
        const tilemap::GridGeometry grid = game_x_tilemap::GridOf(ctx.scene, id);
        NavShape s;
        s.entity = id;
        // `up`: すり抜け床の受け止める側 (グリッドの平面。(0, 0): 固い)。
        auto add = [&](const std::vector<Vec2>& local, Vec2 up) {
            std::vector<Vec2> poly;
            poly.reserve(local.size());
            for (const Vec2& p : local) poly.push_back(space2d::TransformPoint(world, p));
            s.polygons.push_back(std::move(poly));
            s.oneWayUps.push_back(up.x == 0 && up.y == 0 ? up : space2d::TransformDirection(world, up));
        };
        auto box = [&](Vec2 mn, Vec2 mx, Vec2 up) { add({mn, {mx.x, mn.y}, mx, {mn.x, mx.y}}, up); };  // (四角のマス目のまとめた箱)
        static const std::vector<tilemap::TileChunk> kNoChunks;
        for (const tilemap::TileChunk& ch : layer->collision ? layer->chunks : kNoChunks) {
            const std::vector<tilemap::TileValue> cells = paint::DecodeRunsU32(ch.cells, tilemap::kChunkCells);
            // すり抜け床のマスは受け止める側の向きごとに分けて (物理のタイルの当たりと同じ: tilemap::FlipDirection)、
            // ほかのマスとは別にまとめる。
            std::vector<Vec2> ups{{0, 0}};
            std::vector<int> of(cells.size(), 0);
            for (size_t i = 0; i < cells.size(); ++i) {
                const tilemap::TileInfo* info = tilemap::IsEmpty(cells[i]) ? nullptr : r.collision.Find(cells[i]);
                if (!info || !info->oneWay) continue;
                const Vec2 up = tilemap::FlipDirection({0, 1}, tilemap::FlipsOf(cells[i]));
                auto at = std::find_if(ups.begin(), ups.end(), [&](Vec2 u) { return u.x == up.x && u.y == up.y; });
                if (at == ups.end()) at = ups.insert(ups.end(), up);
                of[i] = static_cast<int>(at - ups.begin());
            }
            for (size_t k = 0; k < ups.size(); ++k) {
                std::vector<tilemap::TileValue> only = cells;
                if (ups.size() > 1) {
                    for (size_t i = 0; i < cells.size(); ++i) {
                        if (of[i] != static_cast<int>(k)) only[i] = 0;
                    }
                }
                const tilemap::ChunkCollision col = tilemap::CollideChunk(only, {ch.x, ch.y}, grid, r.collision);
                for (const tilemap::CollisionBox& b : col.boxes) box(b.min, b.max, ups[k]);
                for (const std::vector<Vec2>& p : col.polygons) add(p, ups[k]);
            }
            // タグ「通れない」(当たりの形が無くても壁): そのマス全部。
            if (r.tagged.empty()) continue;
            for (size_t i = 0; i < cells.size(); ++i) {
                if (tilemap::IsEmpty(cells[i]) || !r.tagged.count(KeyOf(cells[i]))) continue;
                const tilemap::Cell c = tilemap::CellOfIndex({ch.x, ch.y}, static_cast<int>(i));
                add(tilemap::OutlineOf(grid, c), {0, 0});
            }
        }
        // はしご (四角のマス目だけ): 縦に続くマスを 1 本の長方形に (区画をまたいでも)。
        if (!r.ladders.empty() && grid.shape == tilemap::GridShape::Square) {
            std::set<std::pair<int, int>> rungs;  // (x, y)
            EachTile(*layer, [&](tilemap::Cell c, tilemap::TileValue v) {
                if (r.ladders.count(KeyOf(v))) rungs.insert({c.x, c.y});
            });
            for (auto it = rungs.begin(); it != rungs.end();) {
                const auto [x, y0] = *it;
                int y1 = y0;
                while (std::next(it) != rungs.end() && *std::next(it) == std::pair{x, y1 + 1}) ++it, ++y1;
                ++it;
                const std::vector<Vec2> lo = tilemap::OutlineOf(grid, {x, y0}), hi = tilemap::OutlineOf(grid, {x, y1});
                float x0 = lo[0].x, x1 = x0, bottom = lo[0].y, top = bottom;
                for (const std::vector<Vec2>* o : {&lo, &hi}) {
                    for (const Vec2& p : *o) x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), bottom = std::min(bottom, p.y), top = std::max(top, p.y);
                }
                std::vector<Vec2> ladder;
                for (const Vec2& p : {Vec2{x0, bottom}, Vec2{x1, bottom}, Vec2{x1, top}, Vec2{x0, top}}) ladder.push_back(space2d::TransformPoint(world, p));
                s.ladders.push_back(std::move(ladder));
            }
        }
        if (!s.polygons.empty() || !s.ladders.empty()) out.push_back(std::move(s));
    }
}

void CollectGrids(const Scene& scene, const game_x_navigation::Worlds& worlds, const game_production::AssetAccess* assets,
                  std::vector<NavGridData>& out) {
    struct Layer {
        int id;
        const game_x_tilemap::TileLayer* layer;
    };
    std::map<int, std::vector<Layer>> grids;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        if (!t.activeInHierarchy) continue;
        const int id = t.entity->data.id;
        if (const game_x_tilemap::TileLayer* l = game_x_tilemap::LayerOf(scene, id)) grids[GridOwner(scene, id)].push_back({id, l});
    }
    RuleCache rules(assets);
    for (const auto& [owner, layers] : grids) {
        NavGridData g;
        g.key = owner;
        g.toWorld = WorldOf2D(worlds, owner);
        g.cell = game_x_tilemap::GridCellSize(scene, layers.front().id);
        const tilemap::GridGeometry shape = game_x_tilemap::GridOf(scene, layers.front().id);
        // ひし形 (ずらしたひし形) は、四角のマス目を斜めに伸ばした物なので、マス目のナビがそのまま使える。
        // 六角は隣が 6 つなので、マス目のナビには使えない (ナビメッシュの壁は使える)。
        if (tilemap::IsHex(shape.shape)) {
            static std::set<int> told;
            if (told.insert(owner).second) log::Info("ナビ: 六角のタイルマップはマス目のナビに使いません (ナビメッシュ 2D の壁にはなります)");
            continue;
        }
        const bool diamond = shape.shape != tilemap::GridShape::Square;
        const space2d::Mat3 gridWorld = g.toWorld;  // グリッドの平面
        if (diamond) {  // マス目の空間 (u, v) → グリッドの平面 (真ん中が 番号 + 0.5)
            const Vec2 o = tilemap::IsoLatticeToPlane(shape, {0, 0}), u = tilemap::IsoLatticeToPlane(shape, {1, 0}), v = tilemap::IsoLatticeToPlane(shape, {0, 1});
            g.toWorld = gridWorld * space2d::Mat3{u.x - o.x, u.y - o.y, v.x - o.x, v.y - o.y, o.x, o.y};  // (列ごと: u の向き・v の向き・原点)
            g.cell = {1, 1};
        }
        const auto inv = space2d::Inverse(gridWorld);
        if (!inv) continue;
        struct Mark {
            int x, y;
            bool blocked;
            float cost;
        };
        std::vector<Mark> marks;
        for (const Layer& l : layers) {
            const Rules& r = rules.Of(l.layer->tileset);
            if (!r.ok) continue;
            // 層のマスの真ん中を、グリッドの平面のマスに (層をずらしても合う)。
            const space2d::Mat3 toGrid = *inv * WorldOf2D(worlds, l.id);
            const tilemap::GridGeometry own = game_x_tilemap::GridOf(scene, l.id);
            EachTile(*l.layer, [&](tilemap::Cell c, tilemap::TileValue v) {
                const Vec2 p = space2d::TransformPoint(toGrid, tilemap::CenterOf(own, c));
                const uint32_t key = KeyOf(v);
                tilemap::Cell at = tilemap::CellOfPoint(shape, p);
                if (shape.shape == tilemap::GridShape::Staggered) at = tilemap::StaggeredToIso(at);
                Mark m{at.x, at.y, false, 1.f};
                if (l.layer->collision) {  // (通れなさと費用は当たりを作る層から)
                    m.blocked = r.blocked.count(key) > 0;
                    const auto it = r.cost.find(key);
                    m.cost = it != r.cost.end() ? it->second : r.defaultCost;
                }
                marks.push_back(m);
            });
        }
        if (marks.empty()) continue;
        int x0 = marks.front().x, y0 = marks.front().y, x1 = x0, y1 = y0;
        for (const Mark& m : marks) x0 = std::min(x0, m.x), y0 = std::min(y0, m.y), x1 = std::max(x1, m.x), y1 = std::max(y1, m.y);
        const size_t w = static_cast<size_t>(x1 - x0) + 1, h = static_cast<size_t>(y1 - y0) + 1;
        if (w > kMaxGridCells || h > kMaxGridCells || w * h > kMaxGridCells) {
            log::Warn("ナビ: タイルマップが広すぎるので、マス目に使いません ({} x {} マス)", w, h);
            continue;
        }
        g.x0 = x0, g.y0 = y0, g.width = static_cast<int>(w), g.height = static_cast<int>(h);
        g.cost.assign(w * h, 0.f);
        std::vector<char> blocked(w * h, 0);
        for (const Mark& m : marks) {
            const size_t i = static_cast<size_t>(m.y - y0) * w + static_cast<size_t>(m.x - x0);
            g.cost[i] = std::max({g.cost[i], m.cost, 1.f});
            if (m.blocked) blocked[i] = 1;
        }
        for (size_t i = 0; i < blocked.size(); ++i) {
            if (blocked[i]) g.cost[i] = 0;
        }
        out.push_back(std::move(g));
    }
}

void RegisterRuntime(RuntimeRegistry& registry) {
    // ナビメッシュ 2D の壁 (部品の「タイルを壁に」。欄の名前 tiles)。
    static const game_x_navigation::NavSourceInfo kTiles{"tiles", "タイル", "2d", &CollectTileWalls, &TilePrint};
    registry.Contribute(game_x_navigation::kNavSourcePoint, kTiles);
    // マス目 (マス目の動く者・rm::NavGrid)。
    static const game_x_navigation::NavGridInfo kGrid{"タイルマップ", &CollectGrids, &GridVersion};
    registry.Contribute(game_x_navigation::kNavGridPoint, kGrid);
}

}  // namespace rm::tilemap_x_navigation

RM_RUNTIME_ENTRY(rm_engine, tilemap_x_navigation, rm::tilemap_x_navigation::RegisterRuntime)
