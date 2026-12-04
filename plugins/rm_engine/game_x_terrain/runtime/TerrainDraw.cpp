#include "rm_engine/game_x_terrain/runtime/TerrainDraw.h"

#include "base/Log.h"
#include "base/Profiler.h"
#include "rm_engine/game_x_3d/runtime/Sky.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/space3d/runtime/Impostor.h"
#include "rm_engine/space3d/runtime/View.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/Lod.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace rm::game_x_terrain {

namespace {

constexpr double kBuildBudgetMs = 2.0;  // エディター: 1 フレームに区画のメッシュを作る時間 (残りは次のフレーム)
constexpr double kKindLookSeconds = 0.5;  // エディター: 草木の種類 (.rmfoliage) の中身を見直す間
constexpr double kModelWaitSeconds = 10.0;  // エディター: モデルが読めるのを待って描き直しを頼む間
constexpr double kImpostorRetakeSeconds = 2.0;  // 遠い木の絵を撮り直す間 (形や材質の絵が変わったとき。読み込み中に何度も撮らない)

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
    void Prepare(const game_x_3d::WorldMeshesFrame& f, std::vector<space3d::MeshDraw>& out, std::vector<space3d::BundleDraw>& bundles) override {
        if (f.renderer.Id() != rendererId_) {  // (GPU を作り直した: 前のデバイスの上のものは使えない)
            built_.clear();
            boardQuad_.reset();
            for (auto& [id, k] : kinds_) {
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
            const Vec3 origin{w->m[3][0], w->m[3][1], w->m[3][2]};
            Draw(f, *s, b, origin, tr, out);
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
        // 塗り分け: 重みの絵 (地形全体で 1 組)・その区画ごとの版 (変わった区画の四角だけ書き直す)・詰めたときの層の番号の
        // 並び (変わったら全部詰め直す)・見た目 (MeshDraw::terrain が指す。フレームに 1 回作る)。
        std::shared_ptr<space3d::GpuWeights> weights;
        std::vector<uint64_t> weightVersion;
        std::vector<int> weightLayers;
        space3d::TerrainLook look;
        uint64_t lookFrame = 0;
        double usedAt = 0;
        // 草木: 区画ごと・種類ごとの生やす場所 ((区画の番号 << 32) | 種類の番号 で引く)。
        struct Plants {
            uint64_t key = 0;  // 作ったときの印 (ChunkMeshKey・種類の中身・草の濃さ)
            bool built = false;
            std::vector<terrain::PlantPlace> places;
            std::shared_ptr<const space3d::GpuPlaces> gpu;  // 草: GPU に置いた場所の列
            Vec3 lo{}, hi{};                                 // 場所の箱 (地形の空間)
            double usedAt = 0;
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
        if (f.assetsChange && OverBudget()) {  // (エディター: 次のフレームで)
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
                          kind.shape == terrain::FoliageShape::Tree ? "木" : "草", kind.model.Empty() ? "板" : "モデル");
            }
        }
        return k.mesh ? &k : nullptr;
    }

    // 1 つの部品の地形の草木: 種類ごと・描く距離の中の区画ごとに、生やす場所 (無い・古い: 作る。エディターは区画のメッシュと
    // 同じ時間の中で) から、木は MeshDraw、草は草の束。遠い区画は先頭から一部だけ。
    void Foliage(const game_x_3d::WorldMeshesFrame& f, const StoredTerrain& s, Built& b, Vec3 origin, const TerrainRenderer& tr,
                 std::vector<space3d::MeshDraw>& out, std::vector<space3d::BundleDraw>& bundles) {
        const terrain::TerrainData& t = s.data;
        if (t.foliage.empty() || b.chunks.size() != t.chunks.size()) return;
        RM_PROFILE("地形の草木", profile::Category::Draw);
        const terrain::LodView view = terrain::MakeLodView(f.view, f.projection, f.viewHeight, tr.detail);
        const float span = t.size.cell * static_cast<float>(terrain::kChunkCells);
        const bool budget = f.assetsChange;
        const terrain::GrassSway sway = terrain::SwayOf(game_x_3d::WindOf(f.registry, f.scene), tr.grassSway);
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
            for (size_t i = 0; i < t.chunks.size(); ++i) {
                const int cx = static_cast<int>(i) % t.size.chunksX, cz = static_cast<int>(i) / t.size.chunksX;
                const ChunkState& c = b.chunks[i];
                // カメラから区画の箱 (草木の高さまで) まで。
                const Vec3 corner = space3d::operator+(origin, terrain::ChunkCorner(t, cx, cz));
                const float dx = std::max({corner.x - view.eye.x, 0.f, view.eye.x - (corner.x + span)});
                const float dy = std::max({origin.y + c.lod.low - view.eye.y, 0.f, view.eye.y - (origin.y + c.lod.high + reach)});
                const float dz = std::max({corner.z - view.eye.z, 0.f, view.eye.z - (corner.z + span)});
                const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (!(d < distance)) continue;
                const uint64_t slot = (static_cast<uint64_t>(i) << 32) | static_cast<uint32_t>(fo.id);
                Built::Plants& p = b.plants[slot];
                p.usedAt = f.now;
                const uint64_t key = terrain::ChunkMeshKey(t, cx, cz) ^ (k->hash * 0x9E3779B97F4A7C15ull) ^ std::bit_cast<uint32_t>(amount);
                if (!p.built || p.key != key) {
                    if (budget && OverBudget()) {
                        pending_ = true;
                        if (!p.built) continue;  // (前の場所のまま描く)
                    } else {
                        p.key = key;
                        p.built = true;
                        p.places = terrain::ScatterChunk(t, cx, cz, fo.id, kind, amount);
                        if (p.gpu) retiredPlaces_.push_back(std::move(p.gpu));
                        p.lo = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
                        p.hi = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
                        for (const terrain::PlantPlace& q : p.places) {
                            p.lo = {std::min(p.lo.x, q.x), std::min(p.lo.y, q.y), std::min(p.lo.z, q.z)};
                            p.hi = {std::max(p.hi.x, q.x), std::max(p.hi.y, q.y), std::max(p.hi.z, q.z)};
                        }
                        if (!p.places.empty()) {  // (木も: 遠い木の板)
                            std::vector<space3d::BundlePlace> gpu;
                            gpu.reserve(p.places.size());
                            for (const terrain::PlantPlace& q : p.places) gpu.push_back({q.x, q.y, q.z, q.yaw, q.scale});
                            std::string err;
                            p.gpu = f.renderer.UploadPlaces(gpu, &err);
                            if (!p.gpu) log::Warn("草の置き場所を GPU に置けません: {}", err);
                        }
                    }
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
                } else if (p.gpu) {
                    space3d::BundleDraw bd;
                    bd.mesh = k->mesh.get();
                    bd.places = p.gpu.get();
                    bd.count = n;
                    bd.world = place;
                    bd.materials = k->materials;
                    bd.min = {p.lo.x - side, p.lo.y - reach, p.lo.z - side};
                    bd.max = {p.hi.x + side, p.hi.y + reach, p.hi.z + side};
                    bd.sway = sway.bend;
                    bd.swaySpeed = sway.speed;
                    bd.swayTop = std::max(k->mesh->max.y, 0.01f);
                    bd.time = static_cast<float>(std::fmod(f.seconds, 3600.0));
                    bundles.push_back(bd);
                }
            }
        }
        std::erase_if(b.plants, [&](const auto& kv) { return f.now - kv.second.usedAt > kForgetSeconds; });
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
    std::vector<std::shared_ptr<const space3d::GpuPlaces>> retiredPlaces_;  // (草の置き場所も同じ)
    std::unordered_map<std::string, Kind> kinds_;  // 草木の種類 (アセットの id ごと)
    std::shared_ptr<const space3d::GpuMesh> boardQuad_;  // 遠い木の板 (Impostor.h の BoardQuad)
    std::chrono::steady_clock::time_point start_;
};

}  // namespace

std::unique_ptr<game_x_3d::WorldMeshes> CreateTerrainMeshes() { return std::make_unique<TerrainMeshes>(); }

}  // namespace rm::game_x_terrain
