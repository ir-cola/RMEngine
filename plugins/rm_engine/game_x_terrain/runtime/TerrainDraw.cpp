#include "rm_engine/game_x_terrain/runtime/TerrainDraw.h"

#include "base/Log.h"
#include "base/Profiler.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace rm::game_x_terrain {

namespace {

constexpr double kLookSeconds = 0.25;   // エディター: アセットの中身を見直す間隔
constexpr double kForgetSeconds = 10.0;  // この間どの部品も使わない地形は GPU から外す

class TerrainMeshes final : public game_x_3d::WorldMeshes {
public:
    void Prepare(const game_x_3d::WorldMeshesFrame& f, std::vector<space3d::MeshDraw>& out) override {
        if (f.renderer.Id() != rendererId_) {  // (GPU を作り直した: 前のデバイスの上のものは使えない)
            loaded_.clear();
            rendererId_ = f.renderer.Id();
        }
        ++frame_;
        const std::string type = reflect::TypeOf<TerrainRenderer>().name;
        for (const game_production::SceneEntity& e : f.scene.Entities()) {
            const game_production::Component* c = e.FindComponent(type);
            if (!c || !c->Known()) continue;
            const auto& tr = *static_cast<const TerrainRenderer*>(c->value.Get());
            if (tr.terrain.Empty()) continue;
            const space3d::Mat4* w = f.world ? f.world(e.data.id) : nullptr;
            if (!w) continue;  // Transform が無い・オフ
            Loaded* l = Load(f, tr.terrain);
            if (!l || !l->data) continue;
            Draw(f, *l, Vec3{w->m[3][0], w->m[3][1], w->m[3][2]}, tr.castShadows, out);
        }
        std::erase_if(loaded_, [&](const auto& kv) { return f.now - kv.second.usedAt > kForgetSeconds; });
    }

private:
    struct Loaded {
        std::string bytes;  // 最後に読んだ中身
        std::shared_ptr<const terrain::TerrainData> data;
        std::vector<std::shared_ptr<const space3d::GpuMesh>> gpu;  // 区画ごと
        std::vector<uint64_t> gpuVersion;                          // ... を作った区画の版
        std::vector<space3d::DrawMaterial> look;                   // 層の見た目 (MeshDraw::materials が指す)
        uint64_t lookFrame = 0;
        double lookedAt = -1e9, usedAt = 0;
        bool looked = false, told = false;
    };

    // アセットの今の中身を解いたもの (エディターは kLookSeconds ごとに見直す)。null: 読めない (1 度だけ知らせる)。
    Loaded* Load(const game_x_3d::WorldMeshesFrame& f, const AssetRef& ref) {
        Loaded& l = loaded_[ref.guid];
        l.usedAt = f.now;
        if (l.looked && (!f.assetsChange || f.now - l.lookedAt < kLookSeconds)) return &l;
        l.looked = true;
        l.lookedAt = f.now;
        auto bytes = f.asset ? f.asset(ref) : std::nullopt;
        const std::string name = f.name ? f.name(ref) : ref.guid;
        if (!bytes) {
            if (!l.told) log::Warn("地形「{}」が見つからないので描きません", name);
            l.told = true;
            l.data.reset();
            l.bytes.clear();
            return &l;
        }
        if (*bytes == l.bytes) return &l;  // 変わっていない (読めなかったものも、変わるまで知らせ直さない)
        l.bytes = std::move(*bytes);
        RM_PROFILE("地形を解く", profile::Category::Draw);
        std::string err;
        auto data = terrain::ReadTerrain(l.bytes, &err);
        if (!data) {
            log::Warn("地形「{}」を読めないので描きません: {}", name, err);
            l.told = true;
            l.data.reset();
            return &l;
        }
        l.told = false;
        l.data = std::make_shared<const terrain::TerrainData>(std::move(*data));
        l.gpu.assign(l.data->chunks.size(), nullptr);
        l.gpuVersion.assign(l.data->chunks.size(), 0);
        log::Info("地形「{}」を読みました ({} x {} 区画・{:.1f} x {:.1f} m)", name, l.data->size.chunksX, l.data->size.chunksZ, l.data->Width(), l.data->Depth());
        return &l;
    }

    // 1 つの部品の地形: 区画ごとの MeshDraw (版の変わった区画だけメッシュを作り直す)。
    void Draw(const game_x_3d::WorldMeshesFrame& f, Loaded& l, Vec3 origin, bool shadows, std::vector<space3d::MeshDraw>& out) {
        const terrain::TerrainData& t = *l.data;
        if (l.lookFrame != frame_) {  // (同じ地形を置いた部品がいくつあっても、見た目はフレームに 1 回)
            l.lookFrame = frame_;
            l.look.clear();
            const terrain::TerrainLayer* layer = t.layers.empty() ? nullptr : &t.layers.front();
            const space3d::DrawMaterial* m = layer && !layer->material.Empty() && f.material ? f.material(layer->material) : nullptr;
            if (m) {
                space3d::DrawMaterial d = *m;
                // 絵 1 枚が地面の tile m 四方 (UV は地形全体で 0..1)。マテリアル自身の繰り返しも掛ける。
                const float tile = std::max(layer->tile, 0.01f);
                d.uvScale = {d.uvScale.x * t.Width() / tile, d.uvScale.y * t.Depth() / tile};
                l.look.push_back(std::move(d));
            }
        }
        const Color color = l.look.empty() ? f.plain : Color{1, 1, 1, 1};
        for (int cz = 0; cz < t.size.chunksZ; ++cz) {
            for (int cx = 0; cx < t.size.chunksX; ++cx) {
                const size_t i = static_cast<size_t>(cz * t.size.chunksX + cx);
                const uint64_t version = t.chunks[i]->version;
                if (l.gpuVersion[i] != version) {
                    l.gpuVersion[i] = version;
                    std::string err;
                    l.gpu[i] = f.renderer.Upload(terrain::ChunkMesh(t, cx, cz), &err);
                    if (!l.gpu[i]) log::Warn("地形の区画 ({}, {}) を GPU に上げられません: {}", cx, cz, err);
                }
                if (!l.gpu[i]) continue;
                const Vec3 corner = terrain::ChunkCorner(t, cx, cz);
                space3d::MeshDraw d;
                d.mesh = l.gpu[i].get();
                d.world.m[3][0] = origin.x + corner.x;
                d.world.m[3][1] = origin.y + corner.y;
                d.world.m[3][2] = origin.z + corner.z;
                d.color = color;
                d.castShadow = shadows;
                d.materials = l.look;
                out.push_back(d);
            }
        }
    }

    std::unordered_map<std::string, Loaded> loaded_;  // アセットの id ごと
    uint64_t rendererId_ = 0;
    uint64_t frame_ = 0;
};

}  // namespace

std::unique_ptr<game_x_3d::WorldMeshes> CreateTerrainMeshes() { return std::make_unique<TerrainMeshes>(); }

}  // namespace rm::game_x_terrain
