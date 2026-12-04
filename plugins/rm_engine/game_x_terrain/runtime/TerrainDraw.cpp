#include "rm_engine/game_x_terrain/runtime/TerrainDraw.h"

#include "base/Log.h"
#include "base/Profiler.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <unordered_map>
#include <vector>

namespace rm::game_x_terrain {

namespace {

constexpr double kBuildBudgetMs = 2.0;  // エディター: 1 フレームに区画のメッシュを作る時間 (残りは次のフレーム)

class TerrainMeshes final : public game_x_3d::WorldMeshes {
public:
    void Prepare(const game_x_3d::WorldMeshesFrame& f, std::vector<space3d::MeshDraw>& out) override {
        if (f.renderer.Id() != rendererId_) {  // (GPU を作り直した: 前のデバイスの上のものは使えない)
            built_.clear();
            rendererId_ = f.renderer.Id();
        }
        ++frame_;
        pending_ = false;
        start_ = std::chrono::steady_clock::now();
        const std::string type = reflect::TypeOf<TerrainRenderer>().name;
        for (const game_production::SceneEntity& e : f.scene.Entities()) {
            const game_production::Component* c = e.FindComponent(type);
            if (!c || !c->Known()) continue;
            const auto& tr = *static_cast<const TerrainRenderer*>(c->value.Get());
            if (tr.terrain.Empty()) continue;
            const space3d::Mat4* w = f.world ? f.world(e.data.id) : nullptr;
            if (!w) continue;  // Transform が無い・オフ
            StoredTerrain* s = Terrains().Get(tr.terrain, f.asset, f.name, f.now, f.assetsChange);
            if (!s) continue;
            Built& b = built_[tr.terrain.guid];
            b.usedAt = f.now;
            Draw(f, *s, b, Vec3{w->m[3][0], w->m[3][1], w->m[3][2]}, tr.castShadows, out);
        }
        std::erase_if(built_, [&](const auto& kv) { return f.now - kv.second.usedAt > kForgetSeconds; });
    }
    bool Pending() const override { return pending_; }

private:
    // 1 つの地形の GPU のメッシュ (区画ごと)。
    struct Built {
        uint64_t generation = 0;                                   // 作った地形の全体の番号 (置き場の generation)
        std::vector<std::shared_ptr<const space3d::GpuMesh>> gpu;  // 区画ごと (null: 三角形が無い・上げられない)
        std::vector<uint64_t> key;                                 // ... を作った ChunkMeshKey (0: まだ)
        std::vector<uint64_t> version;                             // ... を作った時の区画自身の版 (筆の区画を先に作る)
        // 塗り分け: 重みの絵 (地形全体で 1 組)・その区画ごとの版 (変わった区画の四角だけ書き直す)・詰めたときの層の番号の
        // 並び (変わったら全部詰め直す)・見た目 (MeshDraw::terrain が指す。フレームに 1 回作る)。
        std::shared_ptr<space3d::GpuWeights> weights;
        std::vector<uint64_t> weightVersion;
        std::vector<int> weightLayers;
        space3d::TerrainLook look;
        uint64_t lookFrame = 0;
        uint64_t builtFrame = 0;                                   // メッシュを作り直したフレーム (フレームに 1 回)
        double usedAt = 0;
    };

    bool OverBudget() const {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_).count();
        return ms > kBuildBudgetMs;
    }

    // 重みの絵: 無い・大きさか層の並びが変わった: 全部作る。ほかは版の変わった区画の四角だけ書き直す (GpuWeights::Write)。
    void Weights(const game_x_3d::WorldMeshesFrame& f, const terrain::TerrainData& t, Built& b) {
        RM_PROFILE("地形の重みの絵", profile::Category::Draw);
        std::vector<int> ids;
        for (const terrain::TerrainLayer& l : t.layers) ids.push_back(l.id);
        const auto width = static_cast<uint32_t>(t.PointsX()), height = static_cast<uint32_t>(t.PointsZ());
        const size_t count = t.chunks.size();
        if (!b.weights || b.weights->width != width || b.weights->height != height || b.weightLayers != ids || b.weightVersion.size() != count) {
            std::vector<uint8_t> first, second;
            terrain::PackWeights(t, first, second);
            std::string err;
            b.weights = f.renderer.MakeWeights(width, height, first, second, &err);
            if (!b.weights) log::Warn("地形の塗り分けの絵を GPU に作れません: {}", err);
            b.weightLayers = std::move(ids);
            b.weightVersion.assign(count, 0);
            for (size_t i = 0; i < count; ++i) b.weightVersion[i] = t.chunks[i]->version;
            return;
        }
        for (size_t i = 0; i < count; ++i) {
            if (b.weightVersion[i] == t.chunks[i]->version) continue;
            b.weightVersion[i] = t.chunks[i]->version;
            std::vector<uint8_t> first, second;
            terrain::PackChunkWeights(t, static_cast<int>(i), first, second);
            const terrain::PointRect r = terrain::ChunkPointRect(t, static_cast<int>(i));
            b.weights->Write(static_cast<uint32_t>(r.x), static_cast<uint32_t>(r.z), static_cast<uint32_t>(r.width), static_cast<uint32_t>(r.depth), std::move(first),
                             std::move(second));
        }
    }

    // 塗り分けの見た目: 層ごとのマテリアル (無い・読めない: 灰色) と繰り返しの大きさ。
    static void Look(const game_x_3d::WorldMeshesFrame& f, const terrain::TerrainData& t, Built& b) {
        space3d::TerrainLook& look = b.look;
        look.weights = b.weights;
        look.count = static_cast<uint32_t>(std::clamp<size_t>(t.layers.size(), 1, space3d::kTerrainLayers));
        space3d::DrawMaterial plain;  // (マテリアルの無い物の色: 画面の色を線形の光に)
        plain.color = {space3d::ScreenToLinear(f.plain.r), space3d::ScreenToLinear(f.plain.g), space3d::ScreenToLinear(f.plain.b), 1};
        for (size_t k = 0; k < space3d::kTerrainLayers; ++k) {
            const terrain::TerrainLayer* layer = k < t.layers.size() ? &t.layers[k] : nullptr;
            const space3d::DrawMaterial* m = layer && !layer->material.Empty() && f.material ? f.material(layer->material) : nullptr;
            look.layers[k] = m ? *m : plain;
            look.tile[k] = layer ? std::max(layer->tile, 0.01f) : 4.f;
        }
    }

    // 区画 i のメッシュを作り直す。
    void Build(const game_x_3d::WorldMeshesFrame& f, const terrain::TerrainData& t, Built& b, size_t i, uint64_t key) {
        const int cx = static_cast<int>(i) % t.size.chunksX, cz = static_cast<int>(i) / t.size.chunksX;
        b.key[i] = key;
        b.version[i] = t.chunks[i]->version;
        const space3d::MeshData mesh = terrain::ChunkMesh(t, cx, cz);
        if (mesh.indices.empty()) {  // (全部が穴)
            b.gpu[i].reset();
            return;
        }
        std::string err;
        b.gpu[i] = f.renderer.Upload(mesh, &err);
        if (!b.gpu[i]) log::Warn("地形の区画 ({}, {}) を GPU に上げられません: {}", cx, cz, err);
    }

    // 1 つの部品の地形: 区画ごとの MeshDraw。ChunkMeshKey の変わった区画だけメッシュを作り直す。エディターは 1 フレームに
    // kBuildBudgetMs まで (筆で中身の変わった区画が先。残りは前のメッシュのまま描き、次のフレームに: Pending)。
    void Draw(const game_x_3d::WorldMeshesFrame& f, const StoredTerrain& s, Built& b, Vec3 origin, bool shadows, std::vector<space3d::MeshDraw>& out) {
        const terrain::TerrainData& t = s.data;
        const size_t count = t.chunks.size();
        if (b.generation != s.generation || b.gpu.size() != count) {
            b.generation = s.generation;
            b.gpu.assign(count, nullptr);
            b.key.assign(count, 0);
            b.version.assign(count, 0);
            b.weightVersion.clear();  // (重みの絵も全部作り直す)
        }
        if (b.lookFrame != frame_) {  // (同じ地形を置いた部品がいくつあっても、見た目はフレームに 1 回)
            b.lookFrame = frame_;
            Weights(f, t, b);
            Look(f, t, b);
        }
        // メッシュを作り直すのも、同じ地形についてフレームに 1 回 (同じ地形を置いた 2 つ目の部品が作り直すと、
        // 1 つ目の部品がもう `out` に入れたメッシュを消してしまう: 消したメッシュを描いていた - 2026-12-04)。
        if (b.builtFrame != frame_) {
            b.builtFrame = frame_;
            RM_PROFILE("地形の区画のメッシュ", profile::Category::Draw);
            const bool budget = f.assetsChange;  // (ゲームは 1 回読むだけ: 全部をすぐ作る)
            std::vector<uint64_t> keys(count);
            for (size_t i = 0; i < count; ++i) {
                keys[i] = terrain::ChunkMeshKey(t, static_cast<int>(i) % t.size.chunksX, static_cast<int>(i) / t.size.chunksX);
            }
            // 1 回目: 区画自身の中身が変わった物 (筆の下)。2 回目: まわりの区画が変わった物 (縁と法線だけ)。
            bool built = false;
            for (const bool own : {true, false}) {
                for (size_t i = 0; i < count; ++i) {
                    if (b.key[i] == keys[i]) continue;
                    if (own != (b.version[i] != t.chunks[i]->version)) continue;
                    if (budget && built && OverBudget()) {
                        pending_ = true;
                        break;
                    }
                    Build(f, t, b, i, keys[i]);
                    built = true;
                }
            }
        }
        for (size_t i = 0; i < count; ++i) {
            if (!b.gpu[i]) continue;
            const Vec3 corner = terrain::ChunkCorner(t, static_cast<int>(i) % t.size.chunksX, static_cast<int>(i) / t.size.chunksX);
            space3d::MeshDraw d;
            d.mesh = b.gpu[i].get();
            d.world.m[3][0] = origin.x + corner.x;
            d.world.m[3][1] = origin.y + corner.y;
            d.world.m[3][2] = origin.z + corner.z;
            d.castShadow = shadows;
            d.terrain = &b.look;  // (色は層の材質: 物の色は白のまま)
            out.push_back(d);
        }
    }

    std::unordered_map<std::string, Built> built_;  // アセットの id ごと
    uint64_t rendererId_ = 0;
    uint64_t frame_ = 0;
    bool pending_ = false;  // 作り残した区画がある (次のフレームも描いてほしい)
    std::chrono::steady_clock::time_point start_;
};

}  // namespace

std::unique_ptr<game_x_3d::WorldMeshes> CreateTerrainMeshes() { return std::make_unique<TerrainMeshes>(); }

}  // namespace rm::game_x_terrain
