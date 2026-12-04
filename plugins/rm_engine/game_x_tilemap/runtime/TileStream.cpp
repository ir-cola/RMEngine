#include "rm_engine/game_x_tilemap/runtime/TileStream.h"

#include "base/Log.h"
#include "core/paint/Runs.h"
#include "core/reflect/Data.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/ScriptTransform2D.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/tilemap/runtime/TileCell.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace rm::game_x_tilemap {

namespace {

const std::string kEmptyChunk = "0*1024";

bool IsIndexed(const TileLayer& layer, int x, int y) {
    return std::any_of(layer.external.begin(), layer.external.end(), [&](const TileChunkRef& r) { return r.x == x && r.y == y; });
}

bool HasChunk(const TileLayer& layer, int x, int y) {
    return std::any_of(layer.chunks.begin(), layer.chunks.end(), [&](const tilemap::TileChunk& c) { return c.x == x && c.y == y; });
}

// --- シーンの JSON --------------------------------------------------------------------------
std::string GridType() { return reflect::TypeOf<TileGrid>().name; }
std::string LayerType() { return reflect::TypeOf<TileLayer>().name; }

json::Value* ComponentData(json::Value& entity, const std::string& type) {
    json::Value* comps = entity.Find("components");
    if (!comps || !comps->IsArray()) return nullptr;
    for (json::Value& c : comps->Items()) {
        if (c.Get("type").AsString() == type) return c.Find("data");
    }
    return nullptr;
}

// 層の乗るグリッド (親をたどって一番近い) が、区画を外に出すか。
bool GridExternal(std::unordered_map<int, json::Value*>& byId, json::Value& entity) {
    const std::string grid = GridType();
    json::Value* e = &entity;
    for (int guard = 0; e && guard < 100000; ++guard) {
        if (json::Value* data = ComponentData(*e, grid)) return data->Get("externalData").AsBool(false);
        const auto parent = byId.find(static_cast<int>(e->Get("parent").AsInt(0)));
        e = parent != byId.end() ? parent->second : nullptr;
    }
    return false;
}

template <class Fn>
void EachLayer(json::Value& doc, Fn&& fn) {
    json::Value* entities = doc.Find("entities");
    if (!entities || !entities->IsArray()) return;
    std::unordered_map<int, json::Value*> byId;
    for (json::Value& e : entities->Items()) byId[static_cast<int>(e.Get("id").AsInt(0))] = &e;
    const std::string layer = LayerType();
    for (json::Value& e : entities->Items()) {
        if (json::Value* data = ComponentData(e, layer)) fn(byId, e, *data);
    }
}

struct Ref {
    int x = 0, y = 0;
    std::string hash;
};

std::vector<Ref> RefsOf(const json::Value& data) {
    std::vector<Ref> out;
    for (const json::Value& r : data.Get("external").Items()) {
        out.push_back({static_cast<int>(r.Get("x").AsInt(0)), static_cast<int>(r.Get("y").AsInt(0)), r.Get("hash").AsString()});
    }
    return out;
}

json::Value RefsJson(const std::vector<Ref>& refs) {
    json::Value a = json::Value::MakeArray();
    for (const Ref& r : refs) {
        json::Value o = json::Value::MakeObject();
        o.Set("x", r.x);
        o.Set("y", r.y);
        o.Set("hash", r.hash);
        a.Push(std::move(o));
    }
    return a;
}

void Split(json::Value& doc, const std::string& folder, std::vector<game_production::SceneDataFile>& out) {
    EachLayer(doc, [&](std::unordered_map<int, json::Value*>& byId, json::Value& entity, json::Value& data) {
        const std::vector<Ref> kept = RefsOf(data);  // 読めずに残った区画
        const std::string was = data.Get("externalFolder").AsString();
        if (!GridExternal(byId, entity)) {
            for (const Ref& r : kept) out.push_back({ChunkFile(was, r.x, r.y), std::nullopt});
            return;
        }
        const std::string here = std::format("{}/{}", folder, entity.Get("id").AsInt(0));
        std::vector<Ref> refs;
        std::set<std::pair<int, int>> written;
        for (const json::Value& c : data.Get("chunks").Items()) {
            const int x = static_cast<int>(c.Get("x").AsInt(0)), y = static_cast<int>(c.Get("y").AsInt(0));
            const std::string cells = c.Get("cells").AsString();
            if (cells == kEmptyChunk) continue;
            out.push_back({ChunkFile(here, x, y), cells});
            refs.push_back({x, y, ChunkHash(cells)});
            written.insert({x, y});
        }
        for (const Ref& r : kept) {  // (読めなかった区画は、元のファイルのまま指し続ける)
            if (written.contains({r.x, r.y}) || was != here) continue;
            out.push_back({ChunkFile(was, r.x, r.y), std::nullopt});
            refs.push_back(r);
        }
        std::sort(refs.begin(), refs.end(), [](const Ref& a, const Ref& b) { return a.y < b.y || (a.y == b.y && a.x < b.x); });
        data.Set("chunks", json::Value::MakeArray());
        data.Set("externalFolder", here);
        data.Set("external", RefsJson(refs));
    });
}

void Join(json::Value& doc, const game_production::SceneDataRead& read, std::vector<std::string>& warnings) {
    EachLayer(doc, [&](std::unordered_map<int, json::Value*>&, json::Value& entity, json::Value& data) {
        const std::vector<Ref> refs = RefsOf(data);
        if (refs.empty()) return;
        const std::string folder = data.Get("externalFolder").AsString();
        std::vector<std::pair<std::pair<int, int>, std::string>> chunks;  // ((y, x), 文字)
        for (const json::Value& c : data.Get("chunks").Items()) {
            chunks.push_back({{static_cast<int>(c.Get("y").AsInt(0)), static_cast<int>(c.Get("x").AsInt(0))}, c.Get("cells").AsString()});
        }
        std::vector<Ref> missing;
        for (const Ref& r : refs) {
            const auto bytes = read(ChunkFile(folder, r.x, r.y));
            if (bytes) chunks.push_back({{r.y, r.x}, *bytes});
            else missing.push_back(r);
        }
        if (!missing.empty()) {
            warnings.push_back(std::format("タイルの層「{}」の区画 {} 個のファイル ({}) を読めません。ほかの区画は開き、読めない区画の指す先はそのまま残します",
                                           entity.Get("name").AsString(), missing.size(), folder));
        }
        std::sort(chunks.begin(), chunks.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        json::Value list = json::Value::MakeArray();
        for (const auto& [key, cells] : chunks) {
            json::Value o = json::Value::MakeObject();
            o.Set("x", key.second);
            o.Set("y", key.first);
            o.Set("cells", cells);
            list.Push(std::move(o));
        }
        data.Set("chunks", std::move(list));
        if (missing.empty()) {
            data.Set("external", json::Value::MakeArray());
            data.Set("externalFolder", "");
        } else {
            data.Set("external", RefsJson(missing));
        }
    });
}

void List(const json::Value& doc, std::vector<std::string>& out) {
    json::Value copy = doc;
    EachLayer(copy, [&](std::unordered_map<int, json::Value*>&, json::Value&, json::Value& data) {
        const std::string folder = data.Get("externalFolder").AsString();
        for (const Ref& r : RefsOf(data)) out.push_back(ChunkFile(folder, r.x, r.y));
    });
}

// --- 流し読み -------------------------------------------------------------------------------
struct Loaded {
    std::unordered_map<int, std::set<std::pair<int, int>>> failed;  // 層ごとの、読めなかった区画 (毎回は試さない)
    bool told = false;                                              // 初めて読んだことを 1 度だけコンソールに
    // 物ごとの、初めて見た場所と、そこから動いたことのある物 (動く物だけがまわりの区画を読ませる)。
    std::unordered_map<int, Vec2> placed;
    std::unordered_set<int> movers;
};

// 見る所: その場所と、まわりで読む区画の数。カメラは見える範囲 (`reach`: ワールドの半径。0: 区画の数だけ) も。
struct Focus {
    Vec2 at;
    int chunks = 0;
    float reach = 0;
};

// システムは絵の縦横の比を知らないので、横に広い画面 (2:1 まで) を見込む。
constexpr float kAssumedAspect = 2.f;

// カメラ `e` が見える範囲の半径 (ワールド。回っていても入るように対角線の半分)。2D のカメラでない: 0。
float CameraReach(const game_production::SceneEntity& e) {
    const game_production::Component* c = e.FindComponent(reflect::TypeOf<game_x_2d::Camera2D>().name);
    if (!c || !c->Known()) return 0;
    const Vec2 half = game_x_2d::HalfExtent(*static_cast<const game_x_2d::Camera2D*>(c->value.Get()), kAssumedAspect);
    return std::hypot(half.x, half.y);
}

// 中心 `at`・半径 `reach` の正方形 (ワールド) の角が入る区画が、区画 `k` から何区画か (多くて kMaxCameraChunks)。
int ReachChunks(const tilemap::GridGeometry& grid, const space2d::Mat3& inv, Vec2 at, float reach, tilemap::Cell k) {
    int n = 0;
    for (const Vec2 d : {Vec2{-reach, -reach}, Vec2{reach, -reach}, Vec2{reach, reach}, Vec2{-reach, reach}}) {
        const tilemap::Cell c = tilemap::ChunkOf(tilemap::CellOfPoint(grid, space2d::TransformPoint(inv, {at.x + d.x, at.y + d.y})));
        n = std::max({n, std::abs(c.x - k.x), std::abs(c.y - k.y)});
    }
    return std::min(n, kMaxCameraChunks);
}

}  // namespace

std::string ChunkHash(const std::string& cells) {
    uint64_t h = 1469598103934665603ull;
    for (const char c : cells) {
        h ^= static_cast<unsigned char>(c);
        h *= 1099511628211ull;
    }
    return std::format("{:016x}", h);
}

std::string ChunkFile(const std::string& folder, int x, int y) { return std::format("{}/{}_{}{}", folder, x, y, game_production::kSceneDataExtension); }

void SetLayerChunk(TileLayer& layer, int x, int y, std::string cells) {
    if (cells.empty() && IsIndexed(layer, x, y)) cells = kEmptyChunk;
    tilemap::SetChunkCells(layer.chunks, x, y, std::move(cells));
}

bool EnsureChunk(TileLayer& layer, int x, int y, const ChunkRead& read) {
    if (layer.external.empty() || HasChunk(layer, x, y) || !IsIndexed(layer, x, y)) return true;
    const auto bytes = read ? read(ChunkFile(layer.externalFolder, x, y)) : std::nullopt;
    if (!bytes) return false;
    tilemap::SetChunkCells(layer.chunks, x, y, *bytes);
    return true;
}

const game_production::SceneDataInfo& TileSceneData() {
    static const game_production::SceneDataInfo kData{&Split, &Join, &List};
    return kData;
}

void RunTileStream(game_production::SystemContext& ctx) {
    if (!ctx.assets || !ctx.assets->path) return;  // (エディターの Play: 全部読んである)
    const std::string layerType = LayerType();
    std::vector<int> layers;
    for (const game_production::SceneEntity& e : ctx.scene.Entities()) {
        const TileLayer* l = LayerOf(ctx.scene, e.data.id);
        if (l && !l->external.empty()) layers.push_back(e.data.id);
    }
    if (layers.empty()) return;
    // 見る所: カメラと、タイルでない動く物 (Transform 2D を持ち、初めて見た場所から動いたことのある物: まわりの当たりが
    // 要る)。動かない物 (置いただけのスプライト) は数えない: 数えると、マップ中に置いた飾りのまわりが全部読まれたままに
    // なり、区画を手放せなかった (2026-12-04)。
    Loaded& state = ctx.scene.PlayState<Loaded>("rm_engine.game_x_tilemap.stream");
    const std::string transform = reflect::TypeOf<space2d::Transform2D>().name, grid = GridType();
    std::vector<Focus> focus;
    for (const game_production::SceneEntity& e : ctx.scene.Entities()) {
        const game_production::Component* t = e.FindComponent(transform);
        if (!t || e.FindComponent(layerType) || e.FindComponent(grid)) continue;
        const space2d::Mat3 m = game_x_2d::WorldMatrix2D(ctx.scene, e.data.id);
        const Vec2 at = space2d::TransformPoint(m, {0, 0});
        const bool camera = ctx.camera == static_cast<uint64_t>(e.data.id);
        if (!camera && !state.movers.contains(e.data.id)) {
            const auto [it, first] = state.placed.try_emplace(e.data.id, at);
            if (first || (std::fabs(at.x - it->second.x) < 1e-3f && std::fabs(at.y - it->second.y) < 1e-3f)) continue;
            state.movers.insert(e.data.id);
            state.placed.erase(it);
        }
        focus.push_back({at, camera ? kCameraChunks : kMoverChunks, camera ? CameraReach(e) : 0.f});
    }
    const ChunkRead read = [&](const std::string& path) { return ctx.assets->path(path); };
    for (const int id : layers) {
        game_production::SceneEntity* e = ctx.scene.Find(id);
        auto& layer = *static_cast<TileLayer*>(e->FindComponent(layerType)->value.Get());
        const auto inv = space2d::Inverse(game_x_2d::WorldMatrix2D(ctx.scene, id));
        if (!inv) continue;
        const tilemap::GridGeometry grid2 = GridOf(ctx.scene, id);
        std::set<std::pair<int, int>> wanted, keep;  // keep: 手放さない (少し広く: 境目で読み直し続けない)
        for (const Focus& f : focus) {
            const tilemap::Cell k = tilemap::ChunkOf(tilemap::CellOfPoint(grid2, space2d::TransformPoint(*inv, f.at)));
            // カメラ: 見える範囲が入るだけ (ズームアウトしても画面の端が空にならない)。
            const int radius = f.reach > 0 ? std::max(f.chunks, ReachChunks(grid2, *inv, f.at, f.reach, k)) : f.chunks;
            for (int dy = -radius - 1; dy <= radius + 1; ++dy) {
                for (int dx = -radius - 1; dx <= radius + 1; ++dx) {
                    keep.insert({k.x + dx, k.y + dy});
                    if (std::abs(dx) <= radius && std::abs(dy) <= radius) wanted.insert({k.x + dx, k.y + dy});
                }
            }
        }
        std::map<std::pair<int, int>, const std::string*> index;
        for (const TileChunkRef& r : layer.external) index[{r.x, r.y}] = &r.hash;
        // 手放す: 遠くて、ファイルのままの区画。
        std::erase_if(layer.chunks, [&](const tilemap::TileChunk& c) {
            const auto it = index.find({c.x, c.y});
            return it != index.end() && !keep.contains({c.x, c.y}) && ChunkHash(c.cells) == *it->second;
        });
        // 読む。
        std::set<std::pair<int, int>> have;
        for (const tilemap::TileChunk& c : layer.chunks) have.insert({c.x, c.y});
        auto& failed = state.failed[id];
        size_t loaded = 0;
        for (const auto& k : wanted) {
            if (!index.contains(k) || have.contains(k) || failed.contains(k)) continue;
            if (!EnsureChunk(layer, k.first, k.second, read)) {
                failed.insert(k);
                log::Warn("タイル: 区画のファイル {} を読めません", ChunkFile(layer.externalFolder, k.first, k.second));
            } else {
                ++loaded;
            }
        }
        if (loaded && !state.told) {
            log::Info("タイル: 外のファイルから区画を {} 個読みました (カメラと動く物のまわりだけ)", loaded);
            state.told = true;
        }
    }
}

}  // namespace rm::game_x_tilemap
