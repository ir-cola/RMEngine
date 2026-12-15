// シーンの物を斬る (SliceScene.h)。

#include "rm_engine/game_x_mesh_edit/runtime/SliceScene.h"

#include "base/Log.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/MadeMeshes.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_mesh_edit/runtime/Sliceable.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/space3d/runtime/MeshBake.h"
#include "rm_engine/space3d/runtime/MeshFile.h"
#include "rm_engine/space3d/runtime/Primitives.h"
#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace rm::game_x_mesh_edit {

using game_production::Component;
using game_production::Scene;
using game_production::SceneEntity;
using space3d::Mat4;
using space3d::MeshData;

namespace {

template <class T>
T* Part(Scene& scene, int id) {
    SceneEntity* e = scene.Find(id);
    Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}
template <class T>
const T* Part(const Scene& scene, int id) {
    const SceneEntity* e = scene.Find(id);
    const Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

Vec3 Unit(Vec3 v, Vec3 fallback) {
    const float l = space3d::Length(v);
    return std::isfinite(l) && l > 1e-12f ? space3d::operator*(v, 1 / l) : fallback;
}

// 行列の転置を (左上の 3x3 で) 掛ける (m[列][行])。法線を写すのに使う: ワールドへは逆行列の転置、戻すのは転置。
Vec3 MulTransposed(const Mat4& m, Vec3 v) {
    return {m.m[0][0] * v.x + m.m[0][1] * v.y + m.m[0][2] * v.z, m.m[1][0] * v.x + m.m[1][1] * v.y + m.m[1][2] * v.z,
            m.m[2][0] * v.x + m.m[2][1] * v.y + m.m[2][2] * v.z};
}
float Det3(const Mat4& m) {
    const Vec3 a{m.m[0][0], m.m[0][1], m.m[0][2]}, b{m.m[1][0], m.m[1][1], m.m[1][2]}, c{m.m[2][0], m.m[2][1], m.m[2][2]};
    return space3d::Dot(a, space3d::Cross(b, c));
}
void FlipWinding(MeshData& mesh) {
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
}
// 頂点を `points` で、法線を `normals` (転置で掛ける行列) で写す。鏡写しなら三角形の向きを戻す。
void Place(MeshData& mesh, const Mat4& points, const Mat4& normals, bool mirror) {
    for (space3d::MeshVertex& v : mesh.vertices) {
        v.position = space3d::TransformPoint(points, v.position);
        v.normal = Unit(MulTransposed(normals, v.normal), v.normal);
    }
    if (mirror) FlipWinding(mesh);
}

int CapMaterialOf(const MeshData& mesh) {
    for (size_t i = 0; i < mesh.materials.size(); ++i) {
        if (mesh.materials[i].name == mesh_edit::kCapMaterialName) return static_cast<int>(i);
    }
    return -1;
}

}  // namespace

std::optional<SliceSource> SourceOf(const Scene& scene, int entity, const ModelLoader& models, std::string* why) {
    auto fail = [&](const char* reason) -> std::optional<SliceSource> {
        if (why) *why = reason;
        return std::nullopt;
    };
    const auto* mr = Part<game_x_3d::MeshRenderer>(scene, entity);
    if (!mr) return fail("メッシュの部品がありません");
    if (!Part<space3d::Transform>(scene, entity)) return fail("Transform がありません");
    SliceSource out;
    if (mr->made != 0) {
        const game_x_3d::MadeMesh* made = game_x_3d::MadeMeshOf(scene, mr->made);
        if (!made || !made->mesh) return fail("その場で作った形が見つかりません");
        out.mesh = *made->mesh;
        out.model = made->source;
        out.modelMaterials = made->sourceMaterials;
        out.capMaterial = made->capMaterial;
        out.cuts = made->cuts;
    } else if (const auto shape = game_x_3d::ShapeOf(mr->shape)) {
        out.mesh = space3d::ShapeMesh(*shape, {mr->archThickness, mr->archSegments});
        space3d::MeshMaterial plain;
        plain.name = "形";
        plain.baseColor = game_x_3d::kPlainShapeColor;
        out.mesh.materials = {plain};
    } else {
        if (mr->model.Empty()) return fail("モデルが選ばれていません");
        auto mesh = models ? models(mr->model) : std::nullopt;
        if (!mesh) return fail("モデルを読めません");
        if (mesh->skin) return fail("骨で動くモデルは斬れません");
        out.mesh = std::move(*mesh);
        out.model = mr->model;
        out.modelMaterials = static_cast<int>(out.mesh.materials.size());
        out.capMaterial = CapMaterialOf(out.mesh);
    }
    out.mesh.skin.reset();
    out.mesh.clips.clear();
    out.mesh.clipFiles.clear();
    out.mesh.morphs.clear();
    out.mesh.morphDefaults.clear();
    if (out.mesh.indices.size() < 3) return fail("形に三角形がありません");
    space3d::ComputeBounds(out.mesh);
    return out;
}

WorldBlade BladeOfEntity(const Scene& scene, int entity, const SliceBlade& blade) {
    const Mat4 w = game_x_3d::WorldMatrixOf(scene, entity);
    WorldBlade out;
    out.blade.origin = space3d::TransformPoint(w, {0, 0, 0});
    out.blade.across = Unit(space3d::TransformDirection(w, {1, 0, 0}), {1, 0, 0});
    out.blade.normal = Unit(space3d::TransformDirection(w, {0, 1, 0}), {0, 1, 0});
    out.blade.line = mesh_edit::BladeLine(blade.blade);
    out.reach = blade.blade.length * 0.5f;
    out.depth = blade.depth * 0.5f;
    return out;
}

bool BladeTouches(const WorldBlade& blade, const Mat4& world, Vec3 min, Vec3 max) {
    const Vec3 u = Unit(blade.blade.across, {1, 0, 0});
    const Vec3 n = blade.blade.normal;
    const Vec3 v = Unit(space3d::operator-(n, space3d::operator*(u, space3d::Dot(n, u))), {0, 1, 0});
    const Vec3 w = space3d::Cross(u, v);
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (int i = 0; i < 8; ++i) {
        const Vec3 local{(i & 1) ? max.x : min.x, (i & 2) ? max.y : min.y, (i & 4) ? max.z : min.z};
        const Vec3 d = space3d::operator-(space3d::TransformPoint(world, local), blade.blade.origin);
        const float c[3] = {space3d::Dot(d, u), space3d::Dot(d, v), space3d::Dot(d, w)};
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], c[k]), hi[k] = std::max(hi[k], c[k]);
    }
    if (blade.reach > 0 && (hi[0] < -blade.reach || lo[0] > blade.reach)) return false;
    if (blade.depth > 0 && (hi[2] < -blade.depth || lo[2] > blade.depth)) return false;
    // まっすぐで傾いていない刃だけ、箱が面の片側にあれば斬らない (曲がった刃は斬ってみて決める)。
    const auto& line = blade.blade.line;
    if (line.empty() || (line.size() == 2 && line[0].y == line[1].y)) {
        const float at = line.empty() ? 0.0f : line[0].y;
        if (lo[1] > at || hi[1] < at) return false;
    }
    return true;
}

std::optional<SlicedPieces> CutSource(const SliceSource& source, const Mat4& world, const mesh_edit::Blade& blade, float cutTile) {
    const auto inverse = space3d::Inverse(world);
    if (!inverse) return std::nullopt;
    const bool mirror = Det3(world) < 0;
    MeshData placed = source.mesh;
    Place(placed, world, *inverse, mirror);

    mesh_edit::SliceOptions options;
    options.capMaterial = source.capMaterial;
    options.capUvScale = cutTile > 1e-6f ? 1 / cutTile : 1;
    mesh_edit::SliceResult r = mesh_edit::Slice(placed, blade, options);
    if (!r.cut) return std::nullopt;
    if (!r.problem.empty()) log::Info("斬る: {}", r.problem);

    SlicedPieces out;
    out.frontVolume = std::fabs(mesh_edit::Volume(r.front));
    out.backVolume = std::fabs(mesh_edit::Volume(r.back));
    out.capMaterial = r.capMaterial;
    out.capped = r.capped;
    out.front = std::move(r.front);
    out.back = std::move(r.back);
    for (MeshData* m : {&out.front, &out.back}) {
        Place(*m, *inverse, world, mirror);
        // 新しく足した切り口は、元の 1 つ目の見た目の色 (絵は使わない: 切り口の UV は別の物)。
        const size_t cap = static_cast<size_t>(std::max(out.capMaterial, 0));
        if (source.capMaterial < 0 && out.capMaterial >= 0 && cap < m->materials.size() && !source.mesh.materials.empty()) {
            const space3d::MeshMaterial& first = source.mesh.materials[0];
            space3d::MeshMaterial& c = m->materials[cap];
            c.baseColor = first.baseColor;
            c.metallic = first.metallic;
            c.roughness = first.roughness;
            c.alpha = first.alpha;
        }
    }
    out.frontCenter = mesh_edit::Recenter(out.front);
    out.backCenter = mesh_edit::Recenter(out.back);
    return out;
}

SplitResult SplitEntity(Scene& scene, int entity, SlicedPieces pieces, const mesh_edit::Blade& blade,
                        const std::function<bool(std::string_view type)>& keepComponent, const PlacePiece& place) {
    SplitResult result;
    if (!scene.Find(entity)) return result;
    // 子がどちら側か (動かす前のワールドの位置で)。
    std::vector<int> frontKids, backKids;
    for (const int kid : scene.Children(entity)) {
        const Vec3 at = space3d::TransformPoint(game_x_3d::WorldMatrixOf(scene, kid), {0, 0, 0});
        (mesh_edit::SideOf(blade, at) > 0 ? frontKids : backKids).push_back(kid);
    }
    const std::vector<int> made = scene.Duplicate(std::span<const int>(&entity, 1));
    if (made.empty()) return result;
    const int copy = made[0];
    scene.Delete(scene.Children(copy));
    if (keepComponent) {
        if (SceneEntity* e = scene.Find(copy)) std::erase_if(e->components, [&](const Component& c) { return !keepComponent(c.type); });
    }
    auto centerAt = [&](int id, Vec3 center) {
        if (auto* t = Part<space3d::Transform>(scene, id)) t->position = space3d::TransformPoint(space3d::LocalMatrix(*t), center);
    };
    // 表: コピーを置いてから、表の子をワールドの位置のまま移す。そのあと元の物 (裏) を動かし、残った子を戻す。
    centerAt(copy, pieces.frontCenter);
    for (const int kid : frontKids) {
        game_x_3d::KeepWorld3D(scene, kid, copy);
        scene.Move(std::span<const int>(&kid, 1), copy, Scene::kEnd);
    }
    centerAt(entity, pieces.backCenter);
    for (const int kid : backKids) {
        if (auto* t = Part<space3d::Transform>(scene, kid)) t->position = space3d::operator-(t->position, pieces.backCenter);
    }
    if (place) {
        place(scene, entity, std::move(pieces.back), false);
        place(scene, copy, std::move(pieces.front), true);
    }
    result.front = copy;
    result.back = entity;
    return result;
}

// --- Play の中 ---------------------------------------------------------------------------------------

struct PlaySlicer {
    static constexpr const char* kKey = "rm_engine.game_x_mesh_edit.slicer";
    std::optional<game_production::AssetAccess> assets;  // システムが覚える (斬るのはスクリプトの中のこともある)
    std::unordered_map<std::string, std::shared_ptr<const MeshData>> models;  // 読んだモデル (読めない: null)
    std::unordered_set<int> warned;  // 斬れない理由を 1 度ログに出した物

    std::optional<MeshData> Model(const AssetRef& ref) {
        auto [it, added] = models.try_emplace(ref.guid);
        if (added && assets) {
            std::string err;
            std::optional<MeshData> mesh;
            if (assets->file) {
                if (const auto file = assets->file(ref); !file.empty()) mesh = space3d::LoadMeshFile(file, &err);
            }
            if (!mesh && assets->bytes) {
                if (const auto bytes = assets->bytes(ref)) mesh = space3d::ReadBakedMesh(*bytes, &err);
            }
            if (mesh) it->second = std::make_shared<const MeshData>(std::move(*mesh));
            else log::Warn("斬る: モデル {} を読めません: {}", ref.guid, err);
        }
        if (!it->second) return std::nullopt;
        return *it->second;
    }
};

PlaySlicer& PlaySlicerOf(Scene& scene) { return scene.PlayState<PlaySlicer>(PlaySlicer::kKey); }

void RememberAssets(Scene& scene, const game_production::AssetAccess* assets) {
    PlaySlicer& s = PlaySlicerOf(scene);
    if (!s.assets && assets) s.assets = *assets;
}

SplitResult CutInPlay(Scene& scene, game_production::ScriptWorld* world, int entity, const WorldBlade& blade) {
    const Sliceable* found = Part<Sliceable>(scene, entity);
    if (!found || !Part<game_x_3d::MeshRenderer>(scene, entity)) return {};
    const Sliceable s = *found;  // (コピー: かけらを作るとエンティティの並びが動く)
    if (s.cuts >= s.maxCuts) return {};
    PlaySlicer& slicer = PlaySlicerOf(scene);
    std::string why;
    auto source = SourceOf(scene, entity, [&](const AssetRef& r) { return slicer.Model(r); }, &why);
    if (!source) {
        if (slicer.warned.insert(entity).second) {
            const SceneEntity* e = scene.Find(entity);
            log::Warn("斬る: {} は斬れません: {}", e ? e->data.name : std::string(), why);
        }
        return {};
    }
    const Mat4 w = game_x_3d::WorldMatrixOf(scene, entity);
    if (!BladeTouches(blade, w, source->mesh.min, source->mesh.max)) return {};
    auto pieces = CutSource(*source, w, blade.blade, s.cutTile);
    if (!pieces) return {};

    physics::PhysicsWorld* physicsWorld = physics::FindWorldOf(scene);
    std::optional<Vec3> velocity, spin;
    if (physicsWorld) {
        velocity = physicsWorld->Velocity(scene, entity);
        spin = physicsWorld->AngularVelocity(scene, entity);
    }
    const float frontVolume = pieces->frontVolume, backVolume = pieces->backVolume;
    const bool capped = pieces->capped;
    const int cap = pieces->capMaterial;

    // コピーに残す部品: 「スクリプトも写す」でなければ、プラグインの部品だけ (スクリプトはプラグインの部品の型ではない)。
    std::unordered_set<std::string> components;
    if (!s.copyScripts && world && world->registry) {
        for (const auto& c : world->registry->Contributions<game_production::ComponentInfo>(game_production::kComponentPoint)) {
            components.insert(std::string(c.item->type().name));
        }
    }
    auto keep = [&](std::string_view type) { return components.empty() || components.contains(std::string(type)); };

    game_x_3d::MadeMeshes& meshes = game_x_3d::MadeMeshesOf(scene);
    auto place = [&](Scene& sc, int id, MeshData mesh, bool) {
        auto* mr = Part<game_x_3d::MeshRenderer>(sc, id);
        if (!mr) return;
        game_x_3d::MadeMesh info;
        info.source = source->model;
        info.sourceMaterials = source->modelMaterials;
        info.capMaterial = cap;
        info.cuts = source->cuts + 1;
        mr->made = meshes.Add(std::move(mesh), std::move(info));
        // 切り口の見た目: 部品の「切り口のマテリアル」、無ければ 1 つ目の欄の見た目。
        if (cap >= 0) {
            const AssetRef look = !s.cutMaterial.Empty() ? s.cutMaterial : (!mr->materials.empty() ? mr->materials[0] : AssetRef{});
            if (!look.Empty()) {
                if (mr->materials.size() <= static_cast<size_t>(cap)) mr->materials.resize(static_cast<size_t>(cap) + 1);
                if (mr->materials[static_cast<size_t>(cap)].Empty()) mr->materials[static_cast<size_t>(cap)] = look;
            }
        }
    };
    const SplitResult r = SplitEntity(scene, entity, std::move(*pieces), blade.blade, keep, place);
    if (r.front == 0) return r;

    const float total = frontVolume + backVolume;
    const Vec3 n = Unit(blade.blade.normal, {0, 1, 0});
    for (const int id : {r.front, r.back}) {
        const bool front = id == r.front;
        if (auto* piece = Part<Sliceable>(scene, id)) {
            piece->cuts = s.cuts + 1;
            piece->age = 0;
        }
        if (auto* c = Part<physics::Collider>(scene, id)) c->shape = physics::Shape::Mesh;
        if (auto* body = Part<physics::Rigidbody>(scene, id)) {
            if (total > 1e-9f) body->mass = std::max(0.001f, body->mass * (front ? frontVolume : backVolume) / total);
            else body->mass = std::max(0.001f, body->mass * 0.5f);
            if (s.makeDynamic) body->motion = physics::Motion::Dynamic;
        }
    }
    if (physicsWorld) {
        const Vec3 base = velocity.value_or(Vec3{0, 0, 0});
        const Vec3 push = space3d::operator*(n, s.separate * 0.5f);
        physicsWorld->SetVelocity(scene, r.front, space3d::operator+(base, push));
        physicsWorld->SetVelocity(scene, r.back, space3d::operator-(base, push));
        if (spin) {
            physicsWorld->SetAngularVelocity(scene, r.front, *spin);
            physicsWorld->SetAngularVelocity(scene, r.back, *spin);
        }
    }
    // スクリプトへ: 両方の物に "Sliced" (e.entity = もう片方・e.number = 何回目)。
    if (world) {
        for (const auto& [self, other] : {std::pair{r.front, r.back}, std::pair{r.back, r.front}}) {
            game_production::QueuedEvent q;
            q.name = "Sliced";
            q.number = s.cuts + 1;
            q.entity = other;
            q.scope = 1;
            q.target = self;
            world->events.push_back(std::move(q));
        }
    }
    // 小さすぎるかけら (閉じた形だけ: 開いた形の体積は意味が無い)。
    if (capped && s.minVolume > 0) {
        for (const auto& [id, volume] : {std::pair{r.front, frontVolume}, std::pair{r.back, backVolume}}) {
            if (volume >= s.minVolume) continue;
            if (world) world->destroyAsked.push_back(id);
            else scene.Delete(std::span<const int>(&id, 1));
        }
    }
    meshes.Sweep(scene);
    return r;
}

int CutAllInPlay(Scene& scene, game_production::ScriptWorld* world, const WorldBlade& blade, int target, std::vector<SplitResult>* out) {
    std::vector<int> ids;
    if (target != 0) {
        if (Part<Sliceable>(scene, target)) ids.push_back(target);
    } else {
        game_production::ForEachComponent(scene, reflect::TypeOf<Sliceable>().name, [&](SceneEntity& e, Component&) {
            if (ids.empty() || ids.back() != e.data.id) ids.push_back(e.data.id);
        });
    }
    int count = 0;
    for (const int id : ids) {
        const SplitResult r = CutInPlay(scene, world, id, blade);
        if (r.front == 0) continue;
        ++count;
        if (out) out->push_back(r);
    }
    return count;
}

}  // namespace rm::game_x_mesh_edit
