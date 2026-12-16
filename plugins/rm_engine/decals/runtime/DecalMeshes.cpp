#include "rm_engine/decals/runtime/DecalMeshes.h"

#include "base/Log.h"
#include "core/asset/BakedImage.h"
#include "platform/Image.h"
#include "rm_engine/decals/runtime/Decal.h"
#include "rm_engine/decals/runtime/DecalCut.h"
#include "rm_engine/game_x_3d/runtime/Ground.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/space3d/runtime/MeshBake.h"
#include "rm_engine/space3d/runtime/MeshFile.h"
#include "rm_engine/space3d/runtime/Primitives.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <deque>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rm::decals {

namespace {

using game_production::Component;
using game_production::SceneEntity;
using game_x_3d::MeshRenderer;
using game_x_3d::WorldMeshesFrame;
using space3d::DrawMaterial;
using space3d::GpuMesh;
using space3d::Mat4;
using space3d::MeshDraw;

// 地面の格子の 1 マス (m) と、マスの数の上限 (一辺)。
constexpr float kGroundStep = 0.25f;
constexpr uint32_t kGroundCells = 48;
// 読めていないモデルがあった切り出しを、やり直す間隔 (秒)。
constexpr double kRetrySeconds = 0.25;
constexpr float kStampWaitSeconds = 5.f;  // スクリプトで貼った跡が、モデルを読み終わるのを待つ長さ
// 絵を見直す間隔 (秒。エディターだけ: ゲームでは変わらない)。
constexpr double kLookSeconds = 0.25;

// 切り出すメッシュの形 (自分の空間)。
struct Geometry {
    std::vector<Vec3> positions, normals;
    std::vector<uint32_t> indices;
    Vec3 min{0, 0, 0}, max{0, 0, 0};
};

std::shared_ptr<const Geometry> GeometryOf(const space3d::MeshData& m) {
    if (m.indices.size() < 3) return nullptr;
    auto g = std::make_shared<Geometry>();
    g->positions.reserve(m.vertices.size());
    g->normals.reserve(m.vertices.size());
    for (const space3d::MeshVertex& v : m.vertices) {
        g->positions.push_back(v.position);
        g->normals.push_back(v.normal);
    }
    g->indices = m.indices;
    g->min = m.min, g->max = m.max;
    return g;
}

// 箱を受ける物 (このフレームの部品「メッシュ」)。
struct Receiver {
    int entity = 0;
    Mat4 world;
    const GpuMesh* gpu = nullptr;           // 境界 (と、モデルが読み直されたか)
    const MeshRenderer* mesh = nullptr;
    space3d::Bounds bounds;                  // ワールド
};

bool Touches(const space3d::Bounds& a, const space3d::Bounds& b) {
    return a.max.x >= b.min.x && a.min.x <= b.max.x && a.max.y >= b.min.y && a.min.y <= b.max.y && a.max.z >= b.min.z && a.min.z <= b.max.z;
}

// 指紋 (FNV-1a 64)。
struct Print {
    uint64_t h = 1469598103934665603ull;
    void Bytes(const void* p, size_t n) {
        const auto* b = static_cast<const unsigned char*>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    }
    void Float(float v) { Bytes(&v, sizeof v); }
    void Int(int64_t v) { Bytes(&v, sizeof v); }
    void Matrix(const Mat4& m) { Bytes(m.m, sizeof m.m); }
};

Mat4 Scale(Vec3 s) {
    Mat4 m;
    m.m[0][0] = s.x, m.m[1][1] = s.y, m.m[2][2] = s.z;
    return m;
}

const Decal* DecalOf(const Component& c) { return c.Known() ? static_cast<const Decal*>(c.value.Get()) : nullptr; }

class DecalMeshes final : public game_x_3d::WorldMeshes {
public:
    void Prepare(const WorldMeshesFrame& f, std::vector<MeshDraw>& out, std::vector<space3d::BundleDraw>&, std::vector<space3d::PatchDraw>&) override {
        if (f.renderer.Id() != rendererId_) {  // (GPU を作り直した: 上げた物を捨てる)
            rendererId_ = f.renderer.Id();
            placed_.clear();
            stampGpu_.clear();
            for (auto& [guid, p] : pictures_) p = {};
        }
        pending_ = false;
        looks_.clear();
        receiversMade_ = false;
        modelsLoading_ = false;
        const std::string type = reflect::TypeOf<Decal>().name;
        std::set<int> seenPlaced;
        std::set<std::pair<const DecalStamps*, uint64_t>> seenStamps;
        for (const SceneEntity& e : f.scene.Entities()) {
            for (size_t i = 0;; ++i) {
                const Component* c = e.FindComponent(type, i);
                if (!c) break;
                const Decal* d = DecalOf(*c);
                if (!d || !(d->color.a > 0)) continue;
                const int key = e.data.id * 16 + static_cast<int>(std::min<size_t>(i, 15));
                const std::array<DrawMaterial, kFadeBands>* look = nullptr;
                if (d->placed) {
                    if (const Mat4* w = f.world(e.data.id)) {
                        seenPlaced.insert(key);
                        look = &LookOf(*d, f);
                        DrawPlaced(f, e, key, *d, *w, *look, out);
                    }
                }
                if (d->stamps && !d->stamps->list.empty()) {
                    if (!look) look = &LookOf(*d, f);
                    DrawStamps(f, *d, *look, seenStamps, out);
                }
            }
        }
        std::erase_if(placed_, [&](const auto& kv) { return !seenPlaced.contains(kv.first); });
        std::erase_if(stampGpu_, [&](const auto& kv) { return !seenStamps.contains(kv.first); });
        pending_ = pending_ || modelsLoading_;
    }
    bool Pending() const override { return pending_; }

private:
    struct Uploaded {
        int entity = 0;  // 0: 地面 (ワールドのまま)
        std::shared_ptr<const GpuMesh> gpu;
    };
    struct Placed {
        uint64_t print = 0;
        bool incomplete = false;  // 読めていないモデルがあった (しばらくしてやり直す)
        double triedAt = -1e9;
        std::vector<Uploaded> pieces;
    };
    struct StampGpu {
        std::shared_ptr<const StampCut> cut;  // 上げた元
        std::vector<Uploaded> pieces;
    };
    struct ModelGeometry {
        const GpuMesh* gpu = nullptr;  // この GPU のメッシュのときに読んだ (シーンビューが読み直すと変わる)
        std::shared_ptr<const Geometry> geometry;
    };
    struct Picture {
        std::string bytes;
        space3d::TextureRef texture;
        double lookedAt = -1e9;
        bool tried = false;
    };

    // --- 材質 ---
    const std::array<DrawMaterial, kFadeBands>& LookOf(const Decal& d, const WorldMeshesFrame& f) {
        DrawMaterial base;
        const DrawMaterial* own = (!d.material.Empty() && f.material) ? f.material(d.material) : nullptr;
        if (own) {
            base = *own;
        } else {
            base.texture = PictureOf(d.picture, f);
            base.roughness = d.roughness;
            base.metallic = 0;
        }
        base.alpha = space3d::AlphaMode::Blend;
        std::array<DrawMaterial, kFadeBands>& look = looks_.emplace_back();
        for (uint32_t k = 0; k < kFadeBands; ++k) {
            look[k] = base;
            look[k].color.a = base.color.a * BandAlpha(k);
        }
        return look;
    }

    space3d::TextureRef PictureOf(const AssetRef& ref, const WorldMeshesFrame& f) {
        if (ref.Empty() || !f.asset) return nullptr;
        Picture& p = pictures_[ref.guid];
        if (p.tried && (!f.assetsChange || f.now - p.lookedAt < kLookSeconds)) return p.texture;
        p.lookedAt = f.now;
        const std::optional<std::string> bytes = f.asset(ref);
        if (!bytes) {
            if (!p.tried) Tell(ref.guid + "?", std::format("デカールの絵 ({}) がありません", Named(ref, f)));
            p.tried = true;
            return p.texture;
        }
        if (p.tried && *bytes == p.bytes) return p.texture;
        p.tried = true;
        p.bytes = *bytes;
        p.texture = nullptr;
        std::string err;
        const auto baked = asset::ReadBakedImage(*bytes, &err);
        std::optional<platform::Image> image;
        if (baked) {
            const auto* data = reinterpret_cast<const uint8_t*>(baked->picture.data());
            image = platform::DecodeImage(platform::ThreadImagingFactory(), std::span(data, baked->picture.size()), platform::PixelOrder::Rgba, {2048, 2048}, &err);
        }
        if (image) {
            space3d::TextureSampling sampling;
            sampling.wrap = asset::TextureWrap::Clamp;  // (箱の端で反対の端の色がにじまない)
            if (baked && baked->info.sharp) sampling.filter = asset::TextureFilter::Sharp;
            p.texture = f.renderer.UploadTexture(*image, true, &err, sampling);
        }
        if (!p.texture) Tell(ref.guid + err, std::format("デカールの絵 ({}) を読めません: {}", Named(ref, f), err));
        return p.texture;
    }

    // --- 受ける物 ---
    void MakeReceivers(const WorldMeshesFrame& f) {
        if (receiversMade_) return;
        receiversMade_ = true;
        receivers_.clear();
        const std::string type = reflect::TypeOf<MeshRenderer>().name;
        for (const SceneEntity& e : f.scene.Entities()) {
            const Component* c = e.FindComponent(type);
            if (!c || !c->Known()) continue;
            const auto* m = static_cast<const MeshRenderer*>(c->value.Get());
            if (!game_x_3d::MeshShown(*m)) continue;
            const Mat4* w = f.world(e.data.id);
            if (!w) continue;
            const GpuMesh* gpu = nullptr;
            if (const std::optional<space3d::Shape> shape = game_x_3d::ShapeOf(m->shape)) {
                gpu = f.renderer.ShapeOf(*shape, game_x_3d::ArchOf(*m));
            } else if (!m->model.Empty() && f.model) {
                if (const std::optional<game_x_3d::WorldModel> model = f.model(m->model)) {
                    gpu = model->mesh.get();
                } else {
                    modelsLoading_ = true;  // (まだ読んでいる: 後でやり直す)
                }
            }
            if (!gpu || gpu->skinned) continue;  // (骨で曲がるモデルには貼らない)
            Receiver r;
            r.entity = e.data.id;
            r.world = *w;
            r.gpu = gpu;
            r.mesh = m;
            r.bounds = space3d::WorldBounds(*w, gpu->min, gpu->max);
            receivers_.push_back(r);
        }
    }

    std::shared_ptr<const Geometry> GeometryFor(const Receiver& r, const WorldMeshesFrame& f) {
        if (const std::optional<space3d::Shape> shape = game_x_3d::ShapeOf(r.mesh->shape)) {
            const space3d::ArchParams arch = *shape == space3d::Shape::Arch ? game_x_3d::ArchOf(*r.mesh) : space3d::ArchParams{};
            const auto key = std::tuple{static_cast<int>(*shape), static_cast<int>(std::lround(arch.thickness * 100.f)), arch.segments};
            auto [it, fresh] = shapes_.try_emplace(key);
            if (fresh) it->second = GeometryOf(space3d::ShapeMesh(*shape, arch));
            return it->second;
        }
        ModelGeometry& g = models_[r.mesh->model.guid];
        if (g.gpu == r.gpu) return g.geometry;
        g.gpu = r.gpu;
        g.geometry = nullptr;
        std::string err;
        std::optional<space3d::MeshData> mesh;
        if (f.assetFile) {  // (エディター: ファイルを読む)
            if (const std::filesystem::path file = f.assetFile(r.mesh->model); !file.empty()) mesh = space3d::LoadMeshFile(file, &err);
        } else if (f.asset) {  // (ゲーム: 焼いた形)
            if (const auto bytes = f.asset(r.mesh->model)) mesh = space3d::ReadBakedMesh(*bytes, &err);
        }
        if (mesh) g.geometry = GeometryOf(*mesh);
        if (!g.geometry) Tell(r.mesh->model.guid + err, std::format("デカール: モデル ({}) の形を読めません: {}", Named(r.mesh->model, f), err.empty() ? std::string("三角形がありません") : err));
        return g.geometry;
    }

    // 箱の地面の高さを 5 か所 (角と真ん中) で見る (指紋)。
    void GroundPrint(const WorldMeshesFrame& f, const PreparedBox& box, Print& p) {
        if (!game_x_3d::HasGround(f.registry)) return;
        const space3d::Bounds& b = box.bounds;
        const Vec2 xz[5] = {{b.min.x, b.min.z}, {b.max.x, b.min.z}, {b.min.x, b.max.z}, {b.max.x, b.max.z}, {(b.min.x + b.max.x) * 0.5f, (b.min.z + b.max.z) * 0.5f}};
        std::optional<game_x_3d::GroundHere> here[5];
        game_x_3d::GroundAt(f.registry, f.scene, nullptr, xz, here);
        for (const auto& h : here) p.Float(h ? h->height : -1e30f);
    }

    // 箱 `box` に入る物を切り出す (貼った物の空間で)。読めていないモデルがあれば *incomplete。
    StampCut Cut(const WorldMeshesFrame& f, const PreparedBox& box, bool ground, bool* incomplete) {
        MakeReceivers(f);
        StampCut cut;
        if (incomplete) *incomplete = modelsLoading_;
        for (const Receiver& r : receivers_) {
            if (!Touches(r.bounds, box.bounds)) continue;
            const std::shared_ptr<const Geometry> g = GeometryFor(r, f);
            if (!g) continue;
            DecalPiece piece;
            if (CutMesh(box, g->positions, g->normals, g->indices, r.world, g->min, g->max, piece) == 0) continue;
            const std::optional<Mat4> toTarget = space3d::Inverse(r.world);
            if (!toTarget) continue;
            cut.pieces.push_back({r.entity, ToMeshData(piece, &*toTarget)});
        }
        if (ground && game_x_3d::HasGround(f.registry)) {
            const GroundGrid grid = GroundGridOf(box, kGroundStep, kGroundCells);
            const uint32_t n = grid.cells + 1;
            std::vector<Vec2> xz;
            xz.reserve(static_cast<size_t>(n) * n);
            for (uint32_t j = 0; j < n; ++j) {
                for (uint32_t i = 0; i < n; ++i) xz.push_back(grid.Point(i, j));
            }
            std::vector<std::optional<game_x_3d::GroundHere>> here(xz.size());
            game_x_3d::GroundAt(f.registry, f.scene, nullptr, xz, here);
            std::vector<float> heights(xz.size(), 0.f);
            std::vector<Vec3> normals(xz.size(), Vec3{0, 1, 0});
            std::vector<uint8_t> has(xz.size(), 0);
            for (size_t k = 0; k < here.size(); ++k) {
                if (!here[k]) continue;
                heights[k] = here[k]->height;
                normals[k] = here[k]->normal;
                has[k] = 1;
            }
            DecalPiece piece;
            if (CutGround(box, grid, heights, normals, has, piece) > 0) cut.pieces.push_back({0, ToMeshData(piece, nullptr)});
        }
        return cut;
    }

    std::vector<Uploaded> Upload(const WorldMeshesFrame& f, const StampCut& cut) {
        std::vector<Uploaded> list;
        for (const StampCut::Piece& piece : cut.pieces) {
            std::string err;
            auto gpu = f.renderer.Upload(piece.mesh, &err);
            if (!gpu) {
                Tell("upload" + err, std::format("デカール: GPU に上げられません: {}", err));
                continue;
            }
            list.push_back({piece.entity, std::move(gpu)});
        }
        return list;
    }

    void Emit(const WorldMeshesFrame& f, const std::vector<Uploaded>& pieces, const Decal& d, float alpha, const std::array<DrawMaterial, kFadeBands>& look,
              std::vector<MeshDraw>& out) {
        if (!(alpha > 0)) return;
        for (const Uploaded& u : pieces) {
            MeshDraw m;
            if (u.entity != 0) {
                const Mat4* w = f.world(u.entity);
                if (!w) continue;  // (貼った物が消えた・オフ)
                m.world = *w;
            }
            m.mesh = u.gpu.get();
            m.color = {d.color.r, d.color.g, d.color.b, d.color.a * alpha};
            m.castShadow = false;
            m.materials = look;
            out.push_back(m);
        }
    }

    void DrawPlaced(const WorldMeshesFrame& f, const SceneEntity& e, int key, const Decal& d, const Mat4& entityWorld,
                    const std::array<DrawMaterial, kFadeBands>& look, std::vector<MeshDraw>& out) {
        DecalBox spec;
        spec.world = entityWorld * Scale(d.size);
        spec.fadeStart = d.fadeStart;
        spec.fadeEnd = d.fadeEnd;
        spec.lift = LiftOf(d);
        Placed& p = placed_[key];
        const std::optional<PreparedBox> box = decals::Prepare(spec);  // (WorldMeshes::Prepare と別)
        if (!box) {
            p = {};
            return;
        }
        // 指紋: 箱と欄。止まっているエディターでは、箱に触れる物 (場所と形) も。地面の高さはいつも (地形を読んだ・削った)。
        Print print;
        print.Matrix(spec.world);
        print.Float(spec.fadeStart), print.Float(spec.fadeEnd), print.Float(spec.lift), print.Int(d.ground ? 1 : 0);
        if (d.ground) GroundPrint(f, *box, print);
        // (動いている間は、物が動いても切り出し直さない: 跡はその物と動く)
        const bool editing = f.assetsChange && !Playing(f);
        if (editing) {
            MakeReceivers(f);
            for (const Receiver& r : receivers_) {
                if (!Touches(r.bounds, box->bounds)) continue;
                print.Int(r.entity);
                print.Matrix(r.world);
                print.Bytes(&r.gpu, sizeof r.gpu);
            }
        }
        const bool retry = p.incomplete && f.now - p.triedAt >= kRetrySeconds;
        if (print.h != p.print || retry) {
            bool incomplete = false;
            const StampCut cut = Cut(f, *box, d.ground, &incomplete);
            p.print = print.h;
            p.incomplete = incomplete;
            p.triedAt = f.now;
            p.pieces = Upload(f, cut);
            if (!f.assetsChange && !cut.pieces.empty() && told_.insert("placed" + std::to_string(key)).second) {
                size_t triangles = 0;
                for (const auto& piece : cut.pieces) triangles += piece.mesh.indices.size() / 3;
                log::Info("デカール: 「{}」を {} 個の物に貼りました (三角形 {} 個)", e.data.name, cut.pieces.size(), triangles);
            }
        }
        if (p.incomplete) pending_ = true;
        Emit(f, p.pieces, d, 1.f, look, out);
    }

    void DrawStamps(const WorldMeshesFrame& f, const Decal& d, const std::array<DrawMaterial, kFadeBands>& look,
                    std::set<std::pair<const DecalStamps*, uint64_t>>& seen, std::vector<MeshDraw>& out) {
        for (DecalStamp& s : d.stamps->list) {
            if (!s.cut) {
                DecalBox spec;
                spec.world = s.box;
                spec.fadeStart = d.fadeStart;
                spec.fadeEnd = d.fadeEnd;
                spec.lift = LiftOf(d) + 0.0005f * static_cast<float>(s.serial % 8);  // (重なった跡どうしが混ざらない)
                const std::optional<PreparedBox> box = decals::Prepare(spec);  // (WorldMeshes::Prepare と別)
                auto cut = std::make_shared<StampCut>();
                bool incomplete = false;
                if (box) *cut = Cut(f, *box, d.ground, &incomplete);
                // 読めていないモデルがあるうちは跡を決めない (空のまま決めると、読み終わっても貼られない)。
                // 次のフレームで切り出し直す。置いたデカールの「しばらくしてやり直す」と同じ考え。
                // ずっと読めないモデル (消えたアセット) でほかの跡まで止まらないよう、待つのは貼ってから kStampWaitSeconds まで。
                if (incomplete && s.age < kStampWaitSeconds) {
                    pending_ = true;
                    continue;
                }
                s.cut = cut;
                if (!f.assetsChange && told_.insert("stamp").second) {
                    log::Info("デカール: スクリプトで貼りました (最初の 1 つ: {} 個の物)", cut->pieces.size());
                }
            }
            const auto key = std::pair{d.stamps.get(), s.serial};
            seen.insert(key);
            StampGpu& g = stampGpu_[key];
            if (g.cut != s.cut) {
                g.cut = s.cut;
                g.pieces = Upload(f, *s.cut);
            }
            Emit(f, g.pieces, d, StampAlpha(s.age, d.life, d.fadeOut), look, out);
        }
    }

    static bool Playing(const WorldMeshesFrame& f) { return f.seconds > 0; }

    std::string Named(const AssetRef& ref, const WorldMeshesFrame& f) const { return f.name ? f.name(ref) : ref.guid; }
    void Tell(const std::string& key, const std::string& message) {
        if (told_.insert(key).second) log::Warn("{}", message);
    }

    uint64_t rendererId_ = 0;
    bool pending_ = false;
    bool receiversMade_ = false;
    bool modelsLoading_ = false;
    std::vector<Receiver> receivers_;
    std::unordered_map<int, Placed> placed_;  // デカールの部品 (エンティティ x 16 + 何番目) ごと
    std::map<std::pair<const DecalStamps*, uint64_t>, StampGpu> stampGpu_;
    std::unordered_map<std::string, ModelGeometry> models_;  // モデルの id ごと
    std::map<std::tuple<int, int, int>, std::shared_ptr<const Geometry>> shapes_;
    std::unordered_map<std::string, Picture> pictures_;  // 絵の id ごと
    std::deque<std::array<DrawMaterial, kFadeBands>> looks_;  // このフレームの材質 (MeshDraw::materials が指す)
    std::set<std::string> told_;
};

}  // namespace

std::unique_ptr<game_x_3d::WorldMeshes> CreateDecalMeshes() { return std::make_unique<DecalMeshes>(); }

}  // namespace rm::decals
