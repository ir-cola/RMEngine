#include "rm_engine/game_x_terrain/runtime/TerrainDraw.h"

#include "base/Log.h"
#include "base/Profiler.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/space3d/runtime/View.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
#include "rm_engine/terrain/runtime/Lod.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <algorithm>
#include <array>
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
        retired_.clear();  // (前の Prepare が出したメッシュは、もう描き終わっている)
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
            Draw(f, *s, b, Vec3{w->m[3][0], w->m[3][1], w->m[3][2]}, tr, out);
        }
        std::erase_if(built_, [&](const auto& kv) { return f.now - kv.second.usedAt > kForgetSeconds; });
    }
    bool Pending() const override { return pending_; }

private:
    // 区画 1 つの段 1 つの GPU のメッシュ。
    struct Level {
        std::shared_ptr<const space3d::GpuMesh> gpu;  // null: 三角形が無い (全部が穴)・上げられない
        uint64_t key = 0;                             // 作ったときの ChunkMeshKey
        bool built = false;
        double usedAt = 0;                            // 最後に描いた時 (10 秒使わなければ捨てる)
    };
    // 区画 1 つ: 段ごとのメッシュと、細かさの測り (terrain::MeasureChunk。メッシュの印 lodKey が変わったら測り直す)。
    struct ChunkState {
        std::array<Level, terrain::kLodLevels> levels;
        terrain::ChunkLod lod;
        uint64_t lodKey = 0;
        uint64_t builtVersion = 0;  // 最後にメッシュを作った時の区画自身の版 (筆の区画を先に作る)
    };
    // 1 つの地形の GPU のメッシュ (区画ごと)。
    struct Built {
        uint64_t generation = 0;  // 作った地形の全体の番号 (置き場の generation)
        std::vector<ChunkState> chunks;
        // 塗り分け: 重みの絵 (地形全体で 1 組)・その区画ごとの版 (変わった区画の四角だけ書き直す)・詰めたときの層の番号の
        // 並び (変わったら全部詰め直す)・見た目 (MeshDraw::terrain が指す。フレームに 1 回作る)。
        std::shared_ptr<space3d::GpuWeights> weights;
        std::vector<uint64_t> weightVersion;
        std::vector<int> weightLayers;
        space3d::TerrainLook look;
        uint64_t lookFrame = 0;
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

    // 区画 i の段 `level` のメッシュを作り直す (前のメッシュは次の Prepare まで残す: もう `out` に入れたかもしれない)。
    void Build(const game_x_3d::WorldMeshesFrame& f, const terrain::TerrainData& t, Built& b, size_t i, int level, uint64_t key) {
        const int cx = static_cast<int>(i) % t.size.chunksX, cz = static_cast<int>(i) / t.size.chunksX;
        ChunkState& c = b.chunks[i];
        Level& l = c.levels[static_cast<size_t>(level)];
        if (l.gpu) retired_.push_back(std::move(l.gpu));
        l.key = key;
        l.built = true;
        l.usedAt = f.now;
        c.builtVersion = t.chunks[i]->version;
        const space3d::MeshData mesh = terrain::ChunkMesh(t, cx, cz, level, c.lod.skirt);
        if (mesh.indices.empty()) return;  // (全部が穴)
        std::string err;
        l.gpu = f.renderer.Upload(mesh, &err);
        if (!l.gpu) log::Warn("地形の区画 ({}, {}) を GPU に上げられません: {}", cx, cz, err);
    }

    // 1 つの部品の地形: 区画ごとに段を選び (terrain::ChooseLevel)、その段の MeshDraw。段のメッシュが無い・古い (まわり 3 x 3 の
    // 版 ChunkMeshKey が変わった) ときだけ作る。エディターは 1 フレームに kBuildBudgetMs まで (筆で中身の変わった区画が先。
    // 残りは、ほかの段か前のメッシュのまま描き、次のフレームに: Pending)。10 秒使わない段は捨てる。
    void Draw(const game_x_3d::WorldMeshesFrame& f, const StoredTerrain& s, Built& b, Vec3 origin, const TerrainRenderer& tr,
              std::vector<space3d::MeshDraw>& out) {
        const terrain::TerrainData& t = s.data;
        const size_t count = t.chunks.size();
        if (b.generation != s.generation || b.chunks.size() != count) {
            b.generation = s.generation;
            for (ChunkState& c : b.chunks) {
                for (Level& l : c.levels) {
                    if (l.gpu) retired_.push_back(std::move(l.gpu));
                }
            }
            b.chunks.assign(count, ChunkState{});
            b.weightVersion.clear();  // (重みの絵も全部作り直す)
        }
        if (b.lookFrame != frame_) {  // (同じ地形を置いた部品がいくつあっても、見た目はフレームに 1 回)
            b.lookFrame = frame_;
            Weights(f, t, b);
            Look(f, t, b);
        }
        RM_PROFILE("地形の区画のメッシュ", profile::Category::Draw);
        const terrain::LodView view = terrain::MakeLodView(f.view, f.projection, f.viewHeight, tr.detail);
        const float span = t.size.cell * static_cast<float>(terrain::kChunkCells);
        // 区画ごとの段 (測りはメッシュの印が変わったときだけ測り直す)。
        std::vector<int> want(count);
        std::vector<uint64_t> keys(count);
        for (size_t i = 0; i < count; ++i) {
            const int cx = static_cast<int>(i) % t.size.chunksX, cz = static_cast<int>(i) / t.size.chunksX;
            ChunkState& c = b.chunks[i];
            keys[i] = terrain::ChunkMeshKey(t, cx, cz);
            if (c.lodKey != keys[i]) {
                c.lod = terrain::MeasureChunk(t, cx, cz);
                c.lodKey = keys[i];
            }
            const Vec3 corner = space3d::operator+(origin, terrain::ChunkCorner(t, cx, cz));
            const Vec3 lo{corner.x, origin.y + c.lod.low - c.lod.skirt, corner.z}, hi{corner.x + span, origin.y + c.lod.high, corner.z + span};
            want[i] = terrain::ChooseLevel(c.lod, lo, hi, view);
        }
        // 作る: 1 回目は区画自身の中身が変わった物 (筆の下)、2 回目はほか (まわりが変わった・段が変わった)。
        const bool budget = f.assetsChange;  // (ゲームは 1 回読むだけ: 要る物をすぐ作る)
        bool built = false;
        for (const bool own : {true, false}) {
            for (size_t i = 0; i < count; ++i) {
                ChunkState& c = b.chunks[i];
                const Level& l = c.levels[static_cast<size_t>(want[i])];
                if (l.built && l.key == keys[i]) continue;
                if (own != (c.builtVersion != t.chunks[i]->version)) continue;
                if (budget && built && OverBudget()) {
                    pending_ = true;
                    break;
                }
                Build(f, t, b, i, want[i], keys[i]);
                built = true;
            }
        }
        for (size_t i = 0; i < count; ++i) {
            ChunkState& c = b.chunks[i];
            // 描く段: 選んだ段。まだ作れていなければ、今の中身の一番近い段、それも無ければ前の中身の一番近い段。
            // (見つけた段のメッシュが null: その段は三角形が無い = 全部が穴。描かない)
            const space3d::GpuMesh* mesh = nullptr;
            bool found = false;
            for (const bool current : {true, false}) {
                for (int d = 0; d < terrain::kLodLevels && !found; ++d) {
                    for (const int l : {want[i] - d, want[i] + d}) {
                        if (found || l < 0 || l >= terrain::kLodLevels) continue;
                        Level& level = c.levels[static_cast<size_t>(l)];
                        if (!level.built || (current && level.key != keys[i])) continue;
                        level.usedAt = f.now;
                        mesh = level.gpu.get();
                        found = true;
                    }
                }
                if (found) break;
            }
            // 10 秒使わない段は捨てる。
            for (Level& level : c.levels) {
                if (level.built && f.now - level.usedAt > kForgetSeconds) {
                    if (level.gpu) retired_.push_back(std::move(level.gpu));
                    level = Level{};
                }
            }
            if (!mesh) continue;
            const Vec3 corner = terrain::ChunkCorner(t, static_cast<int>(i) % t.size.chunksX, static_cast<int>(i) / t.size.chunksX);
            space3d::MeshDraw d;
            d.mesh = mesh;
            d.world.m[3][0] = origin.x + corner.x;
            d.world.m[3][1] = origin.y + corner.y;
            d.world.m[3][2] = origin.z + corner.z;
            d.castShadow = tr.castShadows;
            d.terrain = &b.look;  // (色は層の材質: 物の色は白のまま)
            out.push_back(d);
        }
    }

    std::unordered_map<std::string, Built> built_;  // アセットの id ごと
    uint64_t rendererId_ = 0;
    uint64_t frame_ = 0;
    bool pending_ = false;  // 作り残した区画がある (次のフレームも描いてほしい)
    // 作り直して外したメッシュ: 次の Prepare まで持つ (同じフレームに先の部品が `out` に入れたかもしれない: 同じ地形を置いた
    // 2 つ目の部品が段を作り直すと、1 つ目の部品が描くメッシュを消してしまう - 2026-12-04)。
    std::vector<std::shared_ptr<const space3d::GpuMesh>> retired_;
    std::chrono::steady_clock::time_point start_;
};

}  // namespace

std::unique_ptr<game_x_3d::WorldMeshes> CreateTerrainMeshes() { return std::make_unique<TerrainMeshes>(); }

}  // namespace rm::game_x_terrain
