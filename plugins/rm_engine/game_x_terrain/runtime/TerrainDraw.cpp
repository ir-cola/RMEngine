#include "rm_engine/game_x_terrain/runtime/TerrainDraw.h"

#include "base/Log.h"
#include "base/Profiler.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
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
        std::vector<space3d::DrawMaterial> look;                   // 層の見た目 (MeshDraw::materials が指す)
        uint64_t lookFrame = 0;
        double usedAt = 0;
    };

    bool OverBudget() const {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_).count();
        return ms > kBuildBudgetMs;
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
        }
        if (b.lookFrame != frame_) {  // (同じ地形を置いた部品がいくつあっても、見た目はフレームに 1 回)
            b.lookFrame = frame_;
            b.look.clear();
            const terrain::TerrainLayer* layer = t.layers.empty() ? nullptr : &t.layers.front();
            const space3d::DrawMaterial* m = layer && !layer->material.Empty() && f.material ? f.material(layer->material) : nullptr;
            if (m) {
                space3d::DrawMaterial d = *m;
                // 絵 1 枚が地面の tile m 四方 (UV は地形全体で 0..1)。マテリアル自身の繰り返しも掛ける。
                const float tile = std::max(layer->tile, 0.01f);
                d.uvScale = {d.uvScale.x * t.Width() / tile, d.uvScale.y * t.Depth() / tile};
                b.look.push_back(std::move(d));
            }
        }
        {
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
        const Color color = b.look.empty() ? f.plain : Color{1, 1, 1, 1};
        for (size_t i = 0; i < count; ++i) {
            if (!b.gpu[i]) continue;
            const Vec3 corner = terrain::ChunkCorner(t, static_cast<int>(i) % t.size.chunksX, static_cast<int>(i) / t.size.chunksX);
            space3d::MeshDraw d;
            d.mesh = b.gpu[i].get();
            d.world.m[3][0] = origin.x + corner.x;
            d.world.m[3][1] = origin.y + corner.y;
            d.world.m[3][2] = origin.z + corner.z;
            d.color = color;
            d.castShadow = shadows;
            d.materials = b.look;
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
