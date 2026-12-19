#include "rm_engine/game_x_terrain/runtime/TerrainDraw.h"

#include "base/BackgroundQueue.h"
#include "base/Log.h"
#include "base/Profiler.h"
#include "core/asset/ImportSettings.h"
#include "platform/Pixels.h"
#include "rm_engine/game_x_3d/runtime/Sky.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/space3d/runtime/Impostor.h"
#include "rm_engine/space3d/runtime/Lighting.h"
#include "rm_engine/space3d/runtime/View.h"
#include "rm_engine/terrain/runtime/Cdlod.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/Lod.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain/runtime/TerrainMaps.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace rm::game_x_terrain {

namespace {

constexpr double kBuildBudgetMs = 2.0;  // 1 フレームに作る時間 (区画のメッシュはエディターだけ。草木と遠い木の絵はゲームも。残りは次のフレーム)
constexpr double kKindLookSeconds = 0.5;  // エディター: 草木の種類 (.rmfoliage) の中身を見直す間
constexpr double kModelWaitSeconds = 10.0;  // エディター: モデルが読めるのを待って描き直しを頼む間
constexpr double kImpostorRetakeSeconds = 2.0;  // 遠い木の絵を撮り直す間 (形や材質の絵が変わったとき。読み込み中に何度も撮らない)
constexpr double kStreamBudgetSeconds = 0.002;  // 書き出したゲーム: 1 フレームに区画のファイルを読む時間 (段階 10)
// 草: 区画を 1 辺この数の四角に分けて描く (四角ごとに、カメラに映るか・何本・葉の細かさを決める)。
constexpr int kGrassBlocks = 4;
// 葉の束 (草の「葉」) の細かさ: 葉 1 枚の段の数と、その細かさで描く距離 (四角まで m。最後は描く距離まで)。
constexpr int kBladeSegments[3] = {4, 2, 1};
constexpr float kBladeLodMeters[2] = {10.f, 30.f};
// 草木の生やす場所を作る作業スレッドの数 (PlantJob)。
constexpr unsigned kPlantThreads = 2;

// 区画 1 つ・種類 1 つの草木の生やす場所を作る作業 (作業スレッドで。大きい区画の細かい草は 1 つで数十 ms かかり、カメラが
// 動くと Play のコマが時々 40 ms を超えた - docs/FIX_LIST.md 5)。入力は主のスレッドが入れる (地形は区画の「変えない写し」を
// 並べた写し: 筆と同時でも読める - TerrainStore.h)。出力は作業スレッドが書き、終わったら done を立てる。GPU に置くのは主のスレッド。
struct PlantJob {
    std::shared_ptr<const terrain::TerrainData> terrain;
    terrain::FoliageFile kind;
    int cx = 0, cz = 0, id = 0, thin = 0;
    float amount = 1;
    bool tree = false;
    uint64_t key = 0;
    // 出力: 生やす場所 (乱数の順) とその箱。草は区画を kGrassBlocks x kGrassBlocks の四角に分けた GPU に置く列 (四角の中も乱数の順)
    // とその箱、木は遠い木の板の列 (parts[0])。
    std::vector<terrain::PlantPlace> places;
    Vec3 lo{}, hi{};
    std::array<std::vector<space3d::BundlePlace>, kGrassBlocks * kGrassBlocks> parts;
    std::array<Vec3, kGrassBlocks * kGrassBlocks> partLo{}, partHi{};
    std::atomic<bool> done{false};
};

// PlantJob の中身を作る (作業スレッドで。地形の写しと種類の写しだけを読む)。
void MakePlants(PlantJob& j) {
    const terrain::TerrainData& t = *j.terrain;
    j.places = terrain::ScatterChunk(t, j.cx, j.cz, j.id, j.kind, j.amount, j.thin);
    constexpr float kHuge = std::numeric_limits<float>::max(), kLow = std::numeric_limits<float>::lowest();
    j.lo = {kHuge, kHuge, kHuge};
    j.hi = {kLow, kLow, kLow};
    for (const terrain::PlantPlace& q : j.places) {
        j.lo = {std::min(j.lo.x, q.x), std::min(j.lo.y, q.y), std::min(j.lo.z, q.z)};
        j.hi = {std::max(j.hi.x, q.x), std::max(j.hi.y, q.y), std::max(j.hi.z, q.z)};
    }
    if (j.tree) {
        j.parts[0].reserve(j.places.size());
        for (const terrain::PlantPlace& q : j.places) j.parts[0].push_back({q.x, q.y, q.z, q.yaw, q.scale});
        return;
    }
    // 草: 区画の四角ごとに分ける。`tint`: 種類の「色のばらつき」(1 本ずつの色の掛け算: terrain::PlantTint)。
    const float span = t.size.cell * static_cast<float>(terrain::kChunkCells);
    const Vec3 corner = terrain::ChunkCorner(t, j.cx, j.cz);
    j.partLo.fill({kHuge, kHuge, kHuge});
    j.partHi.fill({kLow, kLow, kLow});
    for (const terrain::PlantPlace& q : j.places) {
        const int bx = std::clamp(static_cast<int>((q.x - corner.x) / span * kGrassBlocks), 0, kGrassBlocks - 1);
        const int bz = std::clamp(static_cast<int>((q.z - corner.z) / span * kGrassBlocks), 0, kGrassBlocks - 1);
        const size_t i = static_cast<size_t>(bz * kGrassBlocks + bx);
        const Vec3 c = terrain::PlantTint(q.x, q.z, j.kind.colorVariation);
        j.parts[i].push_back({q.x, q.y, q.z, q.yaw, q.scale, c.x, c.y, c.z});
        Vec3& bl = j.partLo[i];
        Vec3& bh = j.partHi[i];
        bl = {std::min(bl.x, q.x), std::min(bl.y, q.y), std::min(bl.z, q.z)};
        bh = {std::max(bh.x, q.x), std::max(bh.y, q.y), std::max(bh.z, q.z)};
    }
}

// 板 2 枚を十字に組んだ形 (幅 w・高さ h。根元が原点・上が +Y)。法線は上向き (どちらの面も同じ明るさ)。
space3d::MeshData BoardMesh(float w, float h) {
    space3d::MeshData m;
    const float a = 0.5f * w;
    auto quad = [&](Vec3 left, Vec3 right) {
        const auto base = static_cast<uint32_t>(m.vertices.size());
        const Vec3 corners[4] = {left, right, {right.x, h, right.z}, {left.x, h, left.z}};
        const Vec2 uvs[4] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
        for (int k = 0; k < 4; ++k) {
            space3d::MeshVertex v;
            v.position = corners[k];
            v.normal = {0, 1, 0};
            v.uv = uvs[k];
            m.vertices.push_back(v);
        }
        m.indices.insert(m.indices.end(), {base, base + 2, base + 1, base, base + 3, base + 2});
    };
    quad({-a, 0, 0}, {a, 0, 0});
    quad({0, 0, -a}, {0, 0, a});
    m.parts = {space3d::MeshPart{0, static_cast<uint32_t>(m.indices.size()), 0}};
    space3d::ComputeBounds(m);
    return m;
}

class TerrainMeshes final : public game_x_3d::WorldMeshes {
public:
    void Prepare(const game_x_3d::WorldMeshesFrame& f, std::vector<space3d::MeshDraw>& out, std::vector<space3d::BundleDraw>& bundles,
                 std::vector<space3d::PatchDraw>& patches) override {
        if (f.renderer.Id() != rendererId_) {  // (GPU を作り直した: 前のデバイスの上のものは使えない)
            built_.clear();
            boardQuad_.reset();
            bladeColors_.reset();
            bladeColorsTold_ = false;
            for (auto& [id, k] : kinds_) {
                for (auto& row : k.tuft) for (auto& m : row) m.reset();
                for (auto& row : k.coarse) for (auto& m : row) m.reset();
                k.tuftW = k.tuftH = 0;
                k.tuftBlades = 0;
                k.impostor.reset();
                k.impostorMaterials.clear();
                k.impostorOf = 0;
                k.impostorAt = -1e9;
            }
            rendererId_ = f.renderer.Id();
        }
        ++frame_;
        pending_ = false;
        retired_.clear();  // (前の Prepare が出したメッシュは、もう描き終わっている)
        retiredPlaces_.clear();
        retiredMaps_.clear();
        nodeLists_.clear();
        start_ = std::chrono::steady_clock::now();
        const std::string type = reflect::TypeOf<TerrainRenderer>().name;
        for (const game_production::SceneEntity& e : f.scene.Entities()) {
            const game_production::Component* c = e.FindComponent(type);
            if (!c || !c->Known()) continue;
            const auto& tr = *static_cast<const TerrainRenderer*>(c->value.Get());
            if (tr.terrain.Empty()) continue;
            const space3d::Mat4* w = f.world ? f.world(e.data.id) : nullptr;
            if (!w) continue;  // Transform が無い・オフ
            const TerrainStore::Reader read{f.asset, PartReader(f.assetFile, f.path)};
            StoredTerrain* s = Terrains().Get(tr.terrain, read, f.name, f.now, f.assetsChange);
            if (!s) continue;
            Built& b = built_[tr.terrain.guid];
            b.usedAt = f.now;
            const Vec3 origin{w->m[3][0], w->m[3][1], w->m[3][2]};
            if (!s->waiting.empty()) {  // 書き出したゲームの大きな地形: カメラに近い区画のファイルから読む (段階 10)
                const Vec3 eye = terrain::MakeLodView(f.view, f.projection, f.viewHeight, tr.detail).eye;
                TerrainStore::Stream(*s, read, Vec2{eye.x - origin.x, eye.z - origin.z}, kStreamBudgetSeconds);
            }
            Draw(f, *s, b, origin, tr, out, patches);
            Foliage(f, *s, b, origin, tr, out, bundles);
        }
        std::erase_if(built_, [&](const auto& kv) { return f.now - kv.second.usedAt > kForgetSeconds; });
        std::erase_if(kinds_, [&](const auto& kv) { return f.now - kv.second.usedAt > kForgetSeconds; });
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
        // 地形の絵 (高さ・穴・塗り分けの重み。terrain の TerrainMaps.h): 粗い絵と近くの区画の絵。区画ごとの粗い絵に詰めた版
        // (変わった区画の四角だけ書き直す)・詰めたときの層の番号の並びと高さの範囲 (変わったら全部作り直す)。
        std::shared_ptr<space3d::GpuTerrainMaps> maps;
        terrain::MapLayout layout;
        std::vector<uint64_t> mapVersion;
        std::vector<int> mapLayers;
        float mapLow = 0, mapHigh = 0;
        bool mapsFailed = false;  // 地形の絵を作れなかった (大きさが変わるまで作り直さない: 近くの区画のメッシュで描く)
        // 区画の絵 (配列の 1 枚ごと): 置いている区画 (-1: 空き)・書いたときの印 (terrain::PageKey)・最後に要ったフレーム。
        struct Page {
            int chunk = -1;
            uint64_t key = 0;
            uint64_t frame = 0;
        };
        std::vector<Page> pages;
        std::vector<int> pageOf;  // 区画ごとの区画の絵の番号 (-1: 無い)
        space3d::TerrainLook look;  // 見た目 (MeshDraw::terrain が指す。フレームに 1 回作る)
        uint64_t lookFrame = 0;
        double usedAt = 0;
        // CDLOD (段階 10): 節の高さの箱 (地形の絵と同じ版で直す)。
        terrain::PatchBounds bounds;
        Vec3 patchMin{}, patchMax{};  // 地形の空間で全部の節が入る箱
        // 草木: 区画ごと・種類ごとの生やす場所 ((区画の番号 << 32) | 種類の番号 で引く)。
        struct Plants {
            uint64_t key = 0;  // 作ったときの印 (ChunkMeshKey・種類の中身・草の濃さ)
            int thin = 0;      // 作ったときの粗い草の段 (terrain::GrassThinLevel。場所は先頭の 1 / 4^thin だけ)
            bool built = false;
            std::vector<terrain::PlantPlace> places;
            std::shared_ptr<const space3d::GpuPlaces> gpu;  // 木: GPU に置いた場所の列 (遠い木の板)
            Vec3 lo{}, hi{};                                 // 場所の箱 (地形の空間)
            double usedAt = 0;
            // 草: 区画を kGrassBlocks x kGrassBlocks の四角に分けた、GPU に置いた場所の列 (四角の中も乱数の順) とその箱。
            struct Block {
                std::shared_ptr<const space3d::GpuPlaces> gpu;
                uint32_t count = 0;
                Vec3 lo{}, hi{};
            };
            std::vector<Block> blocks;
            std::shared_ptr<PlantJob> job;  // 作業スレッドに頼んだ作り直し (null: 頼んでいない)
        };
        std::unordered_map<uint64_t, Plants> plants;
    };
    // 草木の種類 (.rmfoliage) 1 つ: 読んだ中身と、このフレームの形 (モデルか板) と材質。
    struct Kind {
        std::string bytes;  // 最後に読んだ中身
        std::optional<terrain::FoliageFile> file;
        uint64_t hash = 0;  // 中身の印 (変わったら生やす場所を作り直す)
        bool read = false, told = false, shown = false;  // shown: 「描きます」を記録に書いた
        double checkedAt = 0, usedAt = 0, waitingSince = -1;
        std::shared_ptr<const space3d::GpuMesh> board;  // 板の形 (boardW x boardH)
        float boardW = 0, boardH = 0;
        // 草の「葉」の束 (terrain::GrassTuftMesh。葉を減らす量 (terrain::GrassBladeCut) と kBladeSegments の細かさごと:
        // tuftW x tuftH・葉は terrain::GrassLodBlades 枚)。[0][0] (一番近い) は量によらず同じで、いつも作る。ほかは使うときに作る
        // (TuftOf / CoarseOf)。
        std::array<std::array<std::shared_ptr<const space3d::GpuMesh>, 3>, 3> tuft;
        std::array<std::array<std::shared_ptr<const space3d::GpuMesh>, terrain::kMaxGrassThin>, 3> coarse;  // 粗い草の束 (段 1 ..)
        bool tuftTold = false;  // 上げられないことを記録に書いた
        float tuftW = 0, tuftH = 0, tuftThick = 0;
        int tuftBlades = 0;
        bool blades = false;  // このフレームの形は葉の束 (遠いほど tuft の粗いもの)
        uint64_t frame = 0;  // mesh / materials を決めたフレーム
        std::shared_ptr<const space3d::GpuMesh> mesh;  // このフレームの形 (null: 描かない)
        std::vector<space3d::DrawMaterial> materials;
        // 遠い木の絵 (段階 9: Impostor.h)。impostorOf: 撮った形と材質の絵の印 (変われば撮り直す)。
        std::shared_ptr<const space3d::GpuTexture> impostor;
        std::vector<space3d::DrawMaterial> impostorMaterials;
        space3d::BoardShape boardShape;
        uint64_t impostorOf = 0;
        double impostorAt = -1e9;
        bool impostorTold = false;
    };

    // 遠い木の絵 (種類ごと・このレンダラーで。形か材質の絵が変わったら撮り直す: kImpostorRetakeSeconds に 1 回まで)。
    // 使える絵が無い: false (モデルで描く)。
    bool Impostor(const game_x_3d::WorldMeshesFrame& f, Kind& k) {
        if (!k.mesh || k.mesh->skinned) return false;
        if (!boardQuad_) {
            std::string err;
            boardQuad_ = f.renderer.Upload(space3d::BoardQuad(), &err);
            if (!boardQuad_) {
                if (!k.impostorTold) log::Warn("遠い木の板を GPU に上げられません: {}", err);
                k.impostorTold = true;
                return false;
            }
        }
        uint64_t of = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(k.mesh.get()));
        for (const space3d::DrawMaterial& m : k.materials) {
            of = (of ^ static_cast<uint64_t>(reinterpret_cast<uintptr_t>(m.texture.get()))) * 1099511628211ull;
            of = (of ^ std::bit_cast<uint32_t>(m.color.r) ^ (static_cast<uint64_t>(std::bit_cast<uint32_t>(m.color.g)) << 32)) * 1099511628211ull;
        }
        if (of == k.impostorOf || f.now - k.impostorAt < kImpostorRetakeSeconds) return k.impostor != nullptr;
        if (OverBudget()) {  // (次のフレームで。ゲームも: 起動の 1 フレームで全部作ると、窓が「応答なし」になった)
            pending_ = true;
            return k.impostor != nullptr;
        }
        k.impostorOf = of;
        k.impostorAt = f.now;
        std::string err;
        auto picture = f.renderer.BakeImpostor(*k.mesh, k.materials, space3d::kBoardDirections, space3d::kBoardCell, &err);
        if (!picture) {
            if (!k.impostorTold) log::Warn("遠い木の絵を撮れません (モデルのまま描きます): {}", err);
            k.impostorTold = true;
            return k.impostor != nullptr;
        }
        k.impostor = std::move(picture);
        space3d::DrawMaterial m;
        m.texture = k.impostor;
        m.alpha = space3d::AlphaMode::Mask;
        m.alphaCutoff = 0.5f;
        m.roughness = 1.f;
        k.impostorMaterials = {m};
        k.boardShape = space3d::BoardShapeOf(k.mesh->min, k.mesh->max);
        return true;
    }

    bool OverBudget() const {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_).count();
        return ms > kBuildBudgetMs;
    }

    // 塗り分けの見た目: 層ごとのマテリアル (無い・読めない: 灰色) と繰り返しの大きさ。
    static void Look(const game_x_3d::WorldMeshesFrame& f, const terrain::TerrainData& t, Built& b) {
        space3d::TerrainLook& look = b.look;
        look.maps = b.maps;
        look.count = static_cast<uint32_t>(std::clamp<size_t>(t.layers.size(), 1, space3d::kTerrainLayers));
        look.triplanar = 0;
        space3d::DrawMaterial plain;  // (マテリアルの無い物の色: 画面の色を線形の光に)
        plain.color = {space3d::ScreenToLinear(f.plain.r), space3d::ScreenToLinear(f.plain.g), space3d::ScreenToLinear(f.plain.b), 1};
        for (size_t k = 0; k < space3d::kTerrainLayers; ++k) {
            const terrain::TerrainLayer* layer = k < t.layers.size() ? &t.layers[k] : nullptr;
            const space3d::DrawMaterial* m = layer && !layer->material.Empty() && f.material ? f.material(layer->material) : nullptr;
            look.layers[k] = m ? *m : plain;
            look.tile[k] = layer ? std::max(layer->tile, 0.01f) : 4.f;
            if (layer && layer->triplanar) look.triplanar |= 1u << k;
        }
    }

    // 草木の種類: 中身を読み (エディターは kKindLookSeconds ごとに見直す)、このフレームの形と材質を決める。描けない: null。
    Kind* KindOf(const game_x_3d::WorldMeshesFrame& f, const AssetRef& ref) {
        if (ref.Empty()) return nullptr;
        Kind& k = kinds_[ref.guid];
        k.usedAt = f.now;
        if (!k.read || (f.assetsChange && f.now - k.checkedAt >= kKindLookSeconds)) {
            k.read = true;
            k.checkedAt = f.now;
            const std::optional<std::string> bytes = f.asset ? f.asset(ref) : std::nullopt;
            if (!bytes) {
                if (!k.told) log::Warn("草木の種類「{}」が見つからないので描きません", f.name ? f.name(ref) : ref.guid);
                k.told = true;
                k.file.reset();
                k.bytes.clear();
            } else if (*bytes != k.bytes || !k.file) {
                k.bytes = *bytes;
                std::string err;
                k.file = terrain::ReadFoliageFile(k.bytes, &err);
                k.hash = std::hash<std::string>{}(k.bytes);
                if (!k.file && !k.told) log::Warn("草木の種類「{}」を読めないので描きません: {}", f.name ? f.name(ref) : ref.guid, err);
                k.told = !k.file;
                k.frame = 0;  // (形を決め直す)
            }
        }
        if (!k.file) return nullptr;
        if (k.frame != frame_) {
            k.frame = frame_;
            k.mesh.reset();
            k.materials.clear();
            k.blades = false;
            const terrain::FoliageFile& kind = *k.file;
            if (!kind.model.Empty()) {
                if (const std::optional<game_x_3d::WorldModel> m = f.model ? f.model(kind.model) : std::nullopt) {
                    k.mesh = m->mesh;
                    k.materials = m->materials;
                    k.waitingSince = -1;
                } else if (f.assetsChange) {  // (エディター: 読み込み中かもしれない。しばらく描き直しを頼む)
                    if (k.waitingSince < 0) k.waitingSince = f.now;
                    if (f.now - k.waitingSince < kModelWaitSeconds) pending_ = true;
                }
            } else if (kind.shape == terrain::FoliageShape::Grass && kind.grassMake == terrain::GrassMake::Blades) {
                // 草の葉: 曲がった葉の束を作る (絵を切り抜かない: 縁は形のまま滑らか)。色は葉の色 x 葉の色の絵。
                const float w = std::max(kind.boardWidth, 0.01f), h = std::max(kind.boardHeight, 0.01f);
                const int n = std::clamp(kind.blades, 1, terrain::kMaxBlades);
                if (k.tuftW != w || k.tuftH != h || k.tuftBlades != n || k.tuftThick != kind.bladeThickness) {
                    k.tuftW = w;
                    k.tuftH = h;
                    k.tuftBlades = n;
                    k.tuftThick = kind.bladeThickness;
                    for (auto& row : k.tuft) {
                        for (auto& m : row) {
                            if (m) retired_.push_back(std::move(m));
                        }
                    }
                    for (auto& row : k.coarse) {
                        for (auto& m : row) {
                            if (m) retired_.push_back(std::move(m));
                        }
                    }
                    k.tuftTold = false;
                    TuftOf(f.renderer, k, terrain::GrassBladeCut::None, 0);
                }
                k.mesh = k.tuft[0][0];
                k.blades = true;
                space3d::DrawMaterial m;
                m.color = {space3d::ScreenToLinear(kind.bladeColor.r), space3d::ScreenToLinear(kind.bladeColor.g), space3d::ScreenToLinear(kind.bladeColor.b), 1};
                m.texture = BladeColors(f);
                m.roughness = 0.85f;
                k.materials = {m};
            } else {
                const float w = std::max(kind.boardWidth, 0.01f), h = std::max(kind.boardHeight, 0.01f);
                if (!k.board || k.boardW != w || k.boardH != h) {
                    if (k.board) retired_.push_back(std::move(k.board));
                    std::string err;
                    k.board = f.renderer.Upload(BoardMesh(w, h), &err);
                    k.boardW = w;
                    k.boardH = h;
                    if (!k.board) log::Warn("草木の板を GPU に上げられません: {}", err);
                }
                k.mesh = k.board;
                space3d::DrawMaterial m;  // (マテリアルが無い: 草の緑)
                m.color = {0.18f, 0.42f, 0.1f, 1};
                if (const space3d::DrawMaterial* board = !kind.board.Empty() && f.material ? f.material(kind.board) : nullptr) m = *board;
                if (m.alpha == space3d::AlphaMode::Opaque) {  // (板は絵の透けた所を切り抜く)
                    m.alpha = space3d::AlphaMode::Mask;
                    m.alphaCutoff = 0.5f;
                }
                k.materials = {m};
            }
            if (k.mesh && !k.shown) {
                k.shown = true;
                log::Info("草木の種類「{}」を描きます ({}・{})", f.name ? f.name(ref) : ref.guid,
                          kind.shape == terrain::FoliageShape::Tree ? "木" : "草", !kind.model.Empty() ? "モデル" : k.blades ? "葉" : "板");
            }
        }
        return k.mesh ? &k : nullptr;
    }

    // 葉の色の絵 (terrain::GrassBladePixels。全部の種類で 1 枚): 無い: 作る。作れない: null (葉の色だけで描く)。
    space3d::TextureRef BladeColors(const game_x_3d::WorldMeshesFrame& f) {
        if (!bladeColors_ && !bladeColorsTold_) {
            platform::Image image;
            image.width = static_cast<uint32_t>(terrain::kBladeTints);
            image.height = static_cast<uint32_t>(terrain::kBladeRows);
            image.pixels = terrain::GrassBladePixels();
            std::string err;
            bladeColors_ = f.renderer.UploadTexture(image, true, &err, space3d::TextureSampling{asset::TextureFilter::Smooth, asset::TextureWrap::Clamp, false});
            if (!bladeColors_) log::Warn("草の葉の色の絵を GPU に上げられません: {}", err);
            bladeColorsTold_ = !bladeColors_;
        }
        return bladeColors_;
    }

    // 作業スレッドが作った生やす場所 (PlantJob) を使う: 前の物を外し、GPU に置く (草は区画の四角ごと・木は遠い木の板の列)。
    void UsePlants(const game_x_3d::WorldMeshesFrame& f, Built::Plants& p, PlantJob& j) {
        RM_PROFILE("地形の草木: GPU に置く", profile::Category::Draw);
        p.key = j.key;
        p.built = true;
        p.thin = j.thin;
        p.places = std::move(j.places);
        p.lo = j.lo;
        p.hi = j.hi;
        if (p.gpu) retiredPlaces_.push_back(std::move(p.gpu));
        for (Built::Plants::Block& bl : p.blocks) retiredPlaces_.push_back(std::move(bl.gpu));
        p.blocks.clear();
        if (p.places.empty()) return;
        std::string err;
        if (j.tree) {
            p.gpu = f.renderer.UploadPlaces(j.parts[0], &err);
            if (!p.gpu) log::Warn("草の置き場所を GPU に置けません: {}", err);
            return;
        }
        for (size_t i = 0; i < j.parts.size(); ++i) {
            if (j.parts[i].empty()) continue;
            Built::Plants::Block bl;
            bl.gpu = f.renderer.UploadPlaces(j.parts[i], &err);
            if (!bl.gpu) {
                log::Warn("草の置き場所を GPU に置けません: {}", err);
                continue;
            }
            bl.count = static_cast<uint32_t>(j.parts[i].size());
            bl.lo = j.partLo[i];
            bl.hi = j.partHi[i];
            p.blocks.push_back(std::move(bl));
        }
    }

    // 葉の束: 葉を減らす量 `cut`・細かさの段 `lod` (0..2: kBladeSegments) の物 (無ければ作って GPU に上げる)。null: 上げられない。
    const space3d::GpuMesh* TuftOf(space3d::Renderer& renderer, Kind& k, terrain::GrassBladeCut cut, int lod) {
        lod = std::clamp(lod, 0, 2);
        const size_t c = lod == 0 ? 0 : static_cast<size_t>(cut);  // (一番近い段は量によらず同じ)
        auto& slot = k.tuft[c][static_cast<size_t>(lod)];
        if (!slot) {
            const int n = terrain::GrassLodBlades(k.tuftBlades, lod, cut);
            std::string err;
            slot = renderer.Upload(terrain::GrassTuftMesh(k.tuftW, k.tuftH, n, kBladeSegments[lod], k.tuftThick * terrain::GrassLodWiden(k.tuftBlades, n)), &err);
            if (!slot && !k.tuftTold) log::Warn("草の葉を GPU に上げられません: {}", err);
            k.tuftTold = k.tuftTold || !slot;
        }
        return slot.get();
    }
    // 粗い草の束 (段 `level` 1..kMaxGrassThin): 葉を減らす量 `cut` の、一番遠い細かさの段 (2) の葉の数で。
    const space3d::GpuMesh* CoarseOf(space3d::Renderer& renderer, Kind& k, terrain::GrassBladeCut cut, int level) {
        level = std::clamp(level, 1, terrain::kMaxGrassThin);
        auto& slot = k.coarse[static_cast<size_t>(cut)][static_cast<size_t>(level - 1)];
        if (!slot) {
            const int n = terrain::GrassLodBlades(k.tuftBlades, 2, cut);
            std::string err;
            slot = renderer.Upload(terrain::GrassTuftMesh(k.tuftW, k.tuftH, n, 1, k.tuftThick * terrain::GrassLodWiden(k.tuftBlades, n), static_cast<float>(2u << (level - 1))), &err);
            if (!slot && !k.tuftTold) log::Warn("草の葉を GPU に上げられません: {}", err);
            k.tuftTold = k.tuftTold || !slot;
        }
        return slot.get();
    }

    // 1 つの部品の地形の草木: 種類ごと・描く距離の中の区画ごとに、生やす場所 (無い・古い: 作業スレッドに頼み、できるまでは前の
    // 場所のまま描く。近い区画から作る) から、木は MeshDraw、草は草の束。遠い区画は先頭から一部だけ。
    void Foliage(const game_x_3d::WorldMeshesFrame& f, const StoredTerrain& s, Built& b, Vec3 origin, const TerrainRenderer& tr,
                 std::vector<space3d::MeshDraw>& out, std::vector<space3d::BundleDraw>& bundles) {
        const terrain::TerrainData& t = s.data;
        if (t.foliage.empty() || b.chunks.size() != t.chunks.size() || b.bounds.levels < 2) return;
        RM_PROFILE("地形の草木", profile::Category::Draw);
        const terrain::LodView view = terrain::MakeLodView(f.view, f.projection, f.viewHeight, tr.detail);
        const float span = t.size.cell * static_cast<float>(terrain::kChunkCells);
        const terrain::GrassSway sway = terrain::SwayOf(terrain::GrassWind(game_x_3d::WindOf(f.registry, f.scene), tr.grassWind, tr.grassWindDirection), tr.grassSway);
        const terrain::GrassBladeCut cut = GrassCutOf(tr.grassFewerFar, f.grass);  // (遠くの草の葉を減らす量)
        std::shared_ptr<const terrain::TerrainData> snapshot;  // 作業スレッドに渡す地形の写し (頼むときに 1 つ作る)
        space3d::Mat4 place;  // 地形の空間 -> ワールド (場所だけ)
        place.m[3][0] = origin.x;
        place.m[3][1] = origin.y;
        place.m[3][2] = origin.z;
        for (const terrain::TerrainFoliage& fo : t.foliage) {
            Kind* k = KindOf(f, fo.kind);
            if (!k) continue;
            const terrain::FoliageFile& kind = *k->file;
            const bool tree = kind.shape == terrain::FoliageShape::Tree;
            const float distance = tree ? tr.treeDistance : tr.grassDistance;
            if (!(distance > 0)) continue;
            const float amount = tree ? 1.f : std::clamp(std::isfinite(tr.grassAmount) ? tr.grassAmount : 1.f, 0.f, 1.f);
            const float reach = std::max(std::fabs(k->mesh->max.y), std::fabs(k->mesh->min.y)) * std::max({kind.scaleMin, kind.scaleMax, 1.f});
            const float side = std::max({std::fabs(k->mesh->min.x), std::fabs(k->mesh->max.x), std::fabs(k->mesh->min.z), std::fabs(k->mesh->max.z)}) *
                               std::max({kind.scaleMin, kind.scaleMax, 1.f});
            int x0 = 0, z0 = 0, x1 = -1, z1 = -1;  // (描く距離の中にかかる区画の四角だけを見る: 大きな地形でも速く)
            if (!terrain::ChunksNear(t, view.eye.x - origin.x, view.eye.z - origin.z, distance, x0, z0, x1, z1)) continue;
            for (int cz = z0; cz <= z1; ++cz) for (int cx = x0; cx <= x1; ++cx) {
                const size_t i = static_cast<size_t>(cz * t.size.chunksX + cx);
                // カメラから区画の箱 (草木の高さまで) まで。区画の高さ = 段 1 の節の箱 (節 1 つ = 区画 1 つ)。
                const terrain::PatchBounds::Level& one = b.bounds.level[1];
                const float low = one.low[i], high = one.high[i];
                const Vec3 corner = space3d::operator+(origin, terrain::ChunkCorner(t, cx, cz));
                const float dx = std::max({corner.x - view.eye.x, 0.f, view.eye.x - (corner.x + span)});
                const float dy = std::max({origin.y + low - view.eye.y, 0.f, view.eye.y - (origin.y + high + reach)});
                const float dz = std::max({corner.z - view.eye.z, 0.f, view.eye.z - (corner.z + span)});
                const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (!(d < distance)) continue;
                const uint64_t slot = (static_cast<uint64_t>(i) << 32) | static_cast<uint32_t>(fo.id);
                Built::Plants& p = b.plants[slot];
                p.usedAt = f.now;
                const uint64_t key = terrain::ChunkMeshKey(t, cx, cz) ^ (k->hash * 0x9E3779B97F4A7C15ull) ^ std::bit_cast<uint32_t>(amount);
                // 粗い草の段: 区画の一番近い所の段で作る (遠い区画は少しだけ作る)。近づいて足りない・2 段以上離れて余る: 作り直す。
                const int thin = k->blades ? terrain::GrassThinLevel(d, tr.grassCoarseFrom) : 0;
                // 作業スレッドが作り終えた: GPU に置く (コマの時間を使い切っていれば次のコマに)。頼んだ後に地形・段が変わっていても
                // 前の物より新しいので使い、下でもう一度頼む (筆で塗っている間も草が付いてくる)。
                if (p.job && p.job->done.load(std::memory_order_acquire)) {
                    if (!p.built || !OverBudget()) {
                        UsePlants(f, p, *p.job);
                        p.job.reset();
                    } else {
                        pending_ = true;
                    }
                }
                if (!p.built || p.key != key || thin < p.thin || thin > p.thin + 1) {
                    // (区画 1 つで数十 ms かかることがある: 作業スレッドで。生えるのが数フレーム遅れるだけ。前は主のスレッドで作り、
                    // 時間で区切っても 1 つの区画がコマを 40 ms にした - docs/FIX_LIST.md 5)
                    pending_ = true;
                    if (!p.job) {
                        if (!snapshot) snapshot = std::make_shared<const terrain::TerrainData>(t);
                        auto job = std::make_shared<PlantJob>();
                        job->terrain = snapshot;
                        job->kind = kind;
                        job->cx = cx;
                        job->cz = cz;
                        job->id = fo.id;
                        job->thin = thin;
                        job->amount = amount;
                        job->tree = tree;
                        job->key = key;
                        p.job = job;
                        plantJobs_.Post(d, [job] {
                            MakePlants(*job);
                            job->done.store(true, std::memory_order_release);
                        });
                    }
                    if (!p.built) continue;  // (前の場所のまま描く)
                }
                const uint32_t n = terrain::FarCount(static_cast<uint32_t>(p.places.size()), d, distance);
                if (n == 0) continue;
                const float boardFrom = tree ? tr.treeBoardDistance : 0.f;
                if (tree && boardFrom > 0 && d >= boardFrom && p.gpu && Impostor(f, *k)) {
                    // 遠い区画の木: 撮った絵の板 (影は落とさない)。
                    space3d::BundleDraw bd;
                    bd.mesh = boardQuad_.get();
                    bd.places = p.gpu.get();
                    bd.count = n;
                    bd.world = place;
                    bd.materials = k->impostorMaterials;
                    bd.min = {p.lo.x - side, p.lo.y - reach, p.lo.z - side};
                    bd.max = {p.hi.x + side, p.hi.y + reach, p.hi.z + side};
                    bd.boardDirections = space3d::kBoardDirections;
                    bd.board = k->boardShape;
                    bundles.push_back(bd);
                } else if (tree) {
                    for (uint32_t j = 0; j < n; ++j) {
                        terrain::PlantPlace q = p.places[j];
                        q.x += origin.x;
                        q.y += origin.y;
                        q.z += origin.z;
                        space3d::MeshDraw md;
                        md.mesh = k->mesh.get();
                        md.world = terrain::PlantMatrix(q);
                        md.materials = k->materials;
                        md.castShadow = tr.castShadows;
                        out.push_back(md);
                    }
                } else {
                    // 草: 区画の四角ごとに。四角までの距離で、何本 (遠いほど少なく) と葉の束の細かさを決める。
                    const float ex = view.eye.x - origin.x, ey = view.eye.y - origin.y, ez = view.eye.z - origin.z;  // (地形の空間)
                    for (const Built::Plants::Block& bl : p.blocks) {
                        const float gx = std::max({bl.lo.x - side - ex, 0.f, ex - (bl.hi.x + side)});
                        const float gy = std::max({bl.lo.y - ey, 0.f, ey - (bl.hi.y + reach)});
                        const float gz = std::max({bl.lo.z - side - ez, 0.f, ez - (bl.hi.z + side)});
                        const float gap = std::sqrt(gx * gx + gy * gy + gz * gz);
                        const int level = std::max(k->blades ? terrain::GrassThinLevel(gap, tr.grassCoarseFrom) : 0, p.thin);
                        const uint32_t count = terrain::FarCount(terrain::ThinCount(bl.count, level - p.thin), gap, distance);
                        if (count == 0) continue;
                        const space3d::GpuMesh* mesh = k->mesh.get();
                        if (k->blades) {
                            const int lod = gap < kBladeLodMeters[0] ? 0 : gap < kBladeLodMeters[1] ? 1 : 2;
                            if (const space3d::GpuMesh* m = level > 0 ? CoarseOf(f.renderer, *k, cut, level) : TuftOf(f.renderer, *k, cut, lod)) mesh = m;
                        }
                        const float wide = level > 0 ? side * static_cast<float>(1 << level) : side;  // (粗い束は広い)
                        space3d::BundleDraw bd;
                        bd.mesh = mesh;
                        bd.places = bl.gpu.get();
                        bd.count = count;
                        bd.world = place;
                        bd.materials = k->materials;
                        bd.min = {bl.lo.x - wide, bl.lo.y - reach, bl.lo.z - wide};
                        bd.max = {bl.hi.x + wide, bl.hi.y + reach, bl.hi.z + wide};
                        bd.sway = sway.bend;
                        bd.swaySpeed = sway.speed;
                        bd.swayTop = std::max(k->mesh->max.y, 0.01f);  // (細かさによらず同じ: 葉の先は同じ高さ)
                        bd.time = static_cast<float>(std::fmod(f.seconds, 3600.0));
                        bundles.push_back(bd);
                    }
                }
            }
        }
        std::erase_if(b.plants, [&](const auto& kv) { return f.now - kv.second.usedAt > kForgetSeconds; });
    }

    // 地形の絵と CDLOD の節の箱 (段階 10 とその残り「区画ごとの絵」): 無い・大きさか層の並びか高さの範囲が変わった・穴が初めて
    // できた: 全部作る (粗い絵を詰め、区画の絵は空)。ほかは版の変わった区画の粗い点の四角だけ書き直す (GpuTerrainMaps::WriteCoarse)。
    // 区画の絵は Pages が目のまわりに置く。
    void Maps(const game_x_3d::WorldMeshesFrame& f, const terrain::TerrainData& t, Built& b) {
        RM_PROFILE("地形の絵", profile::Category::Draw);
        const size_t count = t.chunks.size();
        std::vector<int> ids;
        for (const terrain::TerrainLayer& l : t.layers) ids.push_back(l.id);
        const terrain::MapLayout layout = terrain::LayoutOf(t);
        const auto width = static_cast<uint32_t>(t.PointsX()), height = static_cast<uint32_t>(t.PointsZ());
        bool all = (b.maps && (b.maps->size.width != width || b.maps->size.height != height)) || b.mapVersion.size() != count ||
                   b.mapLow != t.size.low || b.mapHigh != t.size.high || b.mapLayers != ids || b.bounds.levels == 0 || (!b.maps && !b.mapsFailed);
        if (!all && b.maps && !b.maps->size.holes) {
            for (size_t i = 0; i < count && !all; ++i) all = b.mapVersion[i] != t.chunks[i]->version && !t.chunks[i]->holes.empty();
        }
        if (all) {
            space3d::TerrainMapsSize size;
            size.width = width;
            size.height = height;
            size.stride = static_cast<uint32_t>(layout.stride);
            size.pages = layout.paged ? static_cast<uint32_t>(std::min<size_t>(terrain::kMaxPages, count)) : 0;
            size.holes = terrain::AnyHoles(t);
            std::vector<uint16_t> heights;
            std::vector<uint8_t> holes, first, second;
            terrain::PackCoarse(t, layout, {0, 0, layout.coarseX, layout.coarseZ}, size.holes, heights, holes, first, second);
            if (b.maps) retiredMaps_.push_back(std::move(b.maps));
            std::string err;
            b.maps = f.renderer.MakeTerrainMaps(size, heights, holes, first, second, &err);
            b.mapsFailed = !b.maps;
            if (!b.maps) log::Warn("地形の絵を GPU に作れません (近くだけ区画のメッシュで描きます): {}", err);
            b.layout = layout;
            b.mapLayers = std::move(ids);
            b.pages.assign(size.pages, {});
            b.pageOf.assign(count, -1);
            b.bounds = terrain::BuildPatchBounds(t);
            b.mapLow = t.size.low;
            b.mapHigh = t.size.high;
            b.mapVersion.assign(count, 0);
            for (size_t i = 0; i < count; ++i) b.mapVersion[i] = t.chunks[i]->version;
        } else {
            for (size_t i = 0; i < count; ++i) {
                if (b.mapVersion[i] == t.chunks[i]->version) continue;
                b.mapVersion[i] = t.chunks[i]->version;
                if (b.maps) {
                    const terrain::PointRect r = terrain::CoarseRectOf(t, b.layout, static_cast<int>(i));
                    std::vector<uint16_t> heights;
                    std::vector<uint8_t> holes, first, second;
                    terrain::PackCoarse(t, b.layout, r, b.maps->size.holes, heights, holes, first, second);
                    b.maps->WriteCoarse(static_cast<uint32_t>(r.x), static_cast<uint32_t>(r.z), static_cast<uint32_t>(r.width), static_cast<uint32_t>(r.depth),
                                        std::move(heights), std::move(holes), std::move(first), std::move(second));
                }
                terrain::UpdatePatchBounds(b.bounds, t, static_cast<int>(i));
            }
        }
        // 全部の節が入る箱 (一番上の段の節の箱を合わせた物)。
        float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
        if (b.bounds.levels > 0) {
            const terrain::PatchBounds::Level& top = b.bounds.level.back();
            for (size_t k = 0; k < top.low.size(); ++k) {
                lo = std::min(lo, top.low[k]);
                hi = std::max(hi, top.high[k]);
            }
        }
        if (lo > hi) lo = hi = 0;
        b.patchMin = {0, lo, 0};
        b.patchMax = {t.Width(), hi, t.Depth()};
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

    // 区画の絵 (段階 10 の残り): 目 (地形の空間の x, z) のまわりの要る区画 (terrain::WantedPages) に配列の 1 枚を置く。空きが
    // 無ければ、このフレームに要らない一番古い物を使い回す。中身の印 (terrain::PageKey) が変わった物は書き直す。エディターは
    // 1 フレームに kBuildBudgetMs まで (残りは粗い絵のまま描き、次のフレームに)。
    void Pages(const game_x_3d::WorldMeshesFrame& f, const terrain::TerrainData& t, Built& b, const terrain::LodView& view, Vec3 origin) {
        if (!b.maps || b.pages.empty()) return;
        RM_PROFILE("地形の区画の絵", profile::Category::Draw);
        const float orthoHalf = view.pixelsPerMeter > 0 ? static_cast<float>(f.viewHeight) / view.pixelsPerMeter : 0.f;
        const float range = terrain::PageRange(t, view, b.layout, orthoHalf);
        const std::vector<int> wanted = terrain::WantedPages(t, view.eye.x - origin.x, view.eye.z - origin.z, range, b.pages.size());
        for (const int chunk : wanted) {  // (要る物は使い回さない)
            if (const int page = b.pageOf[static_cast<size_t>(chunk)]; page >= 0) b.pages[static_cast<size_t>(page)].frame = frame_;
        }
        const bool budget = f.assetsChange;
        for (const int chunk : wanted) {
            const int cx = chunk % t.size.chunksX, cz = chunk / t.size.chunksX;
            int page = b.pageOf[static_cast<size_t>(chunk)];
            const uint64_t key = terrain::PageKey(t, cx, cz);
            if (page >= 0 && b.pages[static_cast<size_t>(page)].key == key) continue;
            if (budget && OverBudget()) {
                pending_ = true;
                return;
            }
            if (page < 0) {  // 空き、無ければこのフレームに要らない一番古い物
                for (size_t k = 0; k < b.pages.size(); ++k) {
                    const Built::Page& p = b.pages[k];
                    if (p.chunk < 0) {
                        page = static_cast<int>(k);
                        break;
                    }
                    if (p.frame == frame_) continue;
                    if (page < 0 || p.frame < b.pages[static_cast<size_t>(page)].frame) page = static_cast<int>(k);
                }
                if (page < 0) return;  // (全部このフレームに要る: 残りは粗い絵)
                Built::Page& p = b.pages[static_cast<size_t>(page)];
                if (p.chunk >= 0) {
                    b.pageOf[static_cast<size_t>(p.chunk)] = -1;
                    b.maps->SetPage(static_cast<uint32_t>(p.chunk % t.size.chunksX), static_cast<uint32_t>(p.chunk / t.size.chunksX), space3d::GpuTerrainMaps::kNoPage);
                }
                p.chunk = chunk;
                b.pageOf[static_cast<size_t>(chunk)] = page;
            }
            Built::Page& p = b.pages[static_cast<size_t>(page)];
            p.key = key;
            p.frame = frame_;
            std::vector<uint16_t> heights;
            std::vector<uint8_t> holes, first, second;
            terrain::PackPage(t, cx, cz, b.maps->size.holes, heights, holes, first, second);
            b.maps->WritePage(static_cast<uint32_t>(page), std::move(heights), std::move(holes), std::move(first), std::move(second));
            b.maps->SetPage(static_cast<uint32_t>(cx), static_cast<uint32_t>(cz), static_cast<uint32_t>(page));
        }
    }

    // 1 つの部品の地形 (段階 10 から):
    //   絵    CDLOD (terrain::SelectPatches の節を PatchDraw 1 つで)。地形の広さによらず、描く数は段の数 x 数十
    //   影    カメラの近く (影の届く kShadowDistance + 区画 1 つ) の区画だけ、区画ごとの段 (terrain::ChooseLevel) の
    //         メッシュを影だけの MeshDraw (picture = false) で。天候 (雨と雪が当たる形) もこれを使う
    // 区画のメッシュは、無い・古い (まわり 3 x 3 の版 ChunkMeshKey が変わった) ときだけ作る。エディターは 1 フレームに
    // kBuildBudgetMs まで (筆で中身の変わった区画が先。残りは、ほかの段か前のメッシュのまま描き、次のフレームに: Pending)。
    // 10 秒使わない段は捨てる。
    void Draw(const game_x_3d::WorldMeshesFrame& f, const StoredTerrain& s, Built& b, Vec3 origin, const TerrainRenderer& tr,
              std::vector<space3d::MeshDraw>& out, std::vector<space3d::PatchDraw>& patches) {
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
            b.mapVersion.clear();  // (地形の絵と節の箱も全部作り直す)
        }
        if (b.lookFrame != frame_) {  // (同じ地形を置いた部品がいくつあっても、見た目はフレームに 1 回)
            b.lookFrame = frame_;
            Maps(f, t, b);
            Look(f, t, b);
        }
        const terrain::LodView view = terrain::MakeLodView(f.view, f.projection, f.viewHeight, tr.detail);
        space3d::Mat4 place;  // 地形の空間 -> ワールド (場所だけ)
        place.m[3][0] = origin.x;
        place.m[3][1] = origin.y;
        place.m[3][2] = origin.z;
        Pages(f, t, b, view, origin);
        if (b.maps) {
            RM_PROFILE("地形の節を選ぶ", profile::Category::Draw);
            const std::vector<terrain::PatchPick> picks = terrain::SelectPatches(b.bounds, t, origin, view, space3d::FrustumOf(f.projection * f.view));
            std::vector<space3d::PatchNode>& nodes = nodeLists_.emplace_back();
            nodes.reserve(picks.size());
            for (const bool full : {true, false}) {  // (32 マスの節を先に)
                for (const terrain::PatchPick& p : picks) {
                    if ((p.quads == terrain::kPatchQuads) != full) continue;
                    nodes.push_back({static_cast<float>(p.x), static_cast<float>(p.z), static_cast<float>(p.step), static_cast<float>(p.quads), p.morphStart,
                                     p.morphEnd, 0, 0});
                }
            }
            space3d::PatchDraw pd;  // (節が無くても出す: 呼ぶ側が地形の高さの範囲を知る - 真上の地図)
            pd.maps = b.maps.get();
            pd.look = &b.look;
            pd.world = place;
            pd.cell = t.size.cell;
            pd.low = t.size.low;
            pd.high = t.size.high;
            pd.nodes = nodes;
            pd.min = b.patchMin;
            pd.max = b.patchMax;
            patches.push_back(pd);
        }
        RM_PROFILE("地形の区画のメッシュ", profile::Category::Draw);
        const float span = t.size.cell * static_cast<float>(terrain::kChunkCells);
        const float nearRadius = space3d::kShadowDistance + span;
        // 近くの区画と、その段 (測りはメッシュの印が変わったときだけ測り直す)。平行投影 (真上の地図) は横の距離だけで。
        std::vector<size_t> nearby;
        std::vector<int> want;
        std::vector<uint64_t> keys;
        int x0 = 0, z0 = 0, x1 = -1, z1 = -1;
        if (terrain::ChunksNear(t, view.eye.x - origin.x, view.eye.z - origin.z, nearRadius, x0, z0, x1, z1)) {
            for (int cz = z0; cz <= z1; ++cz) {
                for (int cx = x0; cx <= x1; ++cx) {
                    const size_t i = static_cast<size_t>(cz * t.size.chunksX + cx);
                    ChunkState& c = b.chunks[i];
                    const uint64_t key = terrain::ChunkMeshKey(t, cx, cz);
                    if (c.lodKey != key) {
                        c.lod = terrain::MeasureChunk(t, cx, cz);
                        c.lodKey = key;
                    }
                    const Vec3 corner = space3d::operator+(origin, terrain::ChunkCorner(t, cx, cz));
                    const Vec3 lo{corner.x, origin.y + c.lod.low - c.lod.skirt, corner.z}, hi{corner.x + span, origin.y + c.lod.high, corner.z + span};
                    const float dx = std::max({lo.x - view.eye.x, 0.f, view.eye.x - hi.x});
                    const float dy = view.orthographic ? 0.f : std::max({lo.y - view.eye.y, 0.f, view.eye.y - hi.y});
                    const float dz = std::max({lo.z - view.eye.z, 0.f, view.eye.z - hi.z});
                    if (!(dx * dx + dy * dy + dz * dz <= nearRadius * nearRadius)) continue;
                    nearby.push_back(i);
                    keys.push_back(key);
                    want.push_back(terrain::ChooseLevel(c.lod, lo, hi, view));
                }
            }
        }
        // 作る: 1 回目は区画自身の中身が変わった物 (筆の下)、2 回目はほか (まわりが変わった・段が変わった)。
        const bool budget = f.assetsChange;  // (ゲームは 1 回読むだけ: 要る物をすぐ作る)
        bool built = false;
        for (const bool own : {true, false}) {
            for (size_t n = 0; n < nearby.size(); ++n) {
                const size_t i = nearby[n];
                ChunkState& c = b.chunks[i];
                const Level& l = c.levels[static_cast<size_t>(want[n])];
                if (l.built && l.key == keys[n]) continue;
                if (own != (c.builtVersion != t.chunks[i]->version)) continue;
                if (budget && built && OverBudget()) {
                    pending_ = true;
                    break;
                }
                Build(f, t, b, i, want[n], keys[n]);
                built = true;
            }
        }
        for (size_t n = 0; n < nearby.size(); ++n) {
            const size_t i = nearby[n];
            ChunkState& c = b.chunks[i];
            // 描く段: 選んだ段。まだ作れていなければ、今の中身の一番近い段、それも無ければ前の中身の一番近い段。
            // (見つけた段のメッシュが null: その段は三角形が無い = 全部が穴。描かない)
            const space3d::GpuMesh* mesh = nullptr;
            bool found = false;
            for (const bool current : {true, false}) {
                for (int d = 0; d < terrain::kLodLevels && !found; ++d) {
                    for (const int l : {want[n] - d, want[n] + d}) {
                        if (found || l < 0 || l >= terrain::kLodLevels) continue;
                        Level& level = c.levels[static_cast<size_t>(l)];
                        if (!level.built || (current && level.key != keys[n])) continue;
                        level.usedAt = f.now;
                        mesh = level.gpu.get();
                        found = true;
                    }
                }
                if (found) break;
            }
            if (!mesh) continue;
            const Vec3 corner = terrain::ChunkCorner(t, static_cast<int>(i) % t.size.chunksX, static_cast<int>(i) / t.size.chunksX);
            space3d::MeshDraw d;
            d.mesh = mesh;
            d.world.m[3][0] = origin.x + corner.x;
            d.world.m[3][1] = origin.y + corner.y;
            d.world.m[3][2] = origin.z + corner.z;
            d.castShadow = tr.castShadows;
            d.picture = !b.maps;  // (地形の絵が作れなかった: 区画のメッシュで絵も描く - 近くだけ)
            d.terrain = &b.look;   // (色は層の材質: 物の色は白のまま)
            out.push_back(d);
        }
        // 10 秒使わない段は捨てる (近くから外れた区画も)。
        for (ChunkState& c : b.chunks) {
            for (Level& level : c.levels) {
                if (level.built && f.now - level.usedAt > kForgetSeconds) {
                    if (level.gpu) retired_.push_back(std::move(level.gpu));
                    level = Level{};
                }
            }
        }
    }

    std::unordered_map<std::string, Built> built_;  // アセットの id ごと
    uint64_t rendererId_ = 0;
    uint64_t frame_ = 0;
    bool pending_ = false;  // 作り残した区画がある (次のフレームも描いてほしい)
    // 作り直して外したメッシュ: 次の Prepare まで持つ (同じフレームに先の部品が `out` に入れたかもしれない: 同じ地形を置いた
    // 2 つ目の部品が段を作り直すと、1 つ目の部品が描くメッシュを消してしまう - 2026-12-04)。
    std::vector<std::shared_ptr<const space3d::GpuMesh>> retired_;
    std::vector<std::shared_ptr<const space3d::GpuPlaces>> retiredPlaces_;  // (草の置き場所も同じ)
    std::vector<std::shared_ptr<space3d::GpuTerrainMaps>> retiredMaps_;     // (地形の絵も同じ)
    std::deque<std::vector<space3d::PatchNode>> nodeLists_;  // このフレームの PatchDraw::nodes が指す物 (次の Prepare まで)
    std::unordered_map<std::string, Kind> kinds_;  // 草木の種類 (アセットの id ごと)
    std::shared_ptr<const space3d::GpuMesh> boardQuad_;  // 遠い木の板 (Impostor.h の BoardQuad)
    space3d::TextureRef bladeColors_;  // 草の葉の色の絵 (BladeColors)
    bool bladeColorsTold_ = false;     // (作れなかった: もう作らない)
    std::chrono::steady_clock::time_point start_;
    BackgroundQueue plantJobs_{kPlantThreads};  // 草木の生やす場所を作る (PlantJob)
};

}  // namespace

std::unique_ptr<game_x_3d::WorldMeshes> CreateTerrainMeshes() { return std::make_unique<TerrainMeshes>(); }

terrain::GrassBladeCut GrassCutOf(bool fewerFar, game_x_3d::GraphicsQuality grass) {
    if (!fewerFar) return terrain::GrassBladeCut::None;
    switch (grass) {
        case game_x_3d::GraphicsQuality::High: return terrain::GrassBladeCut::None;
        case game_x_3d::GraphicsQuality::Low: return terrain::GrassBladeCut::More;
        default: return terrain::GrassBladeCut::Some;
    }
}

}  // namespace rm::game_x_terrain
