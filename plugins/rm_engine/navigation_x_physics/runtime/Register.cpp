#include "rm_engine/navigation_x_physics/runtime/Register.h"

#include "base/Log.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/OneWay.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/Shapes.h"
#include "rm_engine/space3d/runtime/MeshBake.h"
#include "rm_engine/space3d/runtime/MeshFile.h"
#include "rm_engine/space3d/runtime/Primitives.h"
#include "rm_engine/space3d/runtime/View.h"

#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <vector>

namespace rm::navigation_x_physics {

namespace {

using game_production::Component;
using game_production::SceneEntity;
using game_x_navigation::NavShape;

template <class T>
const T* Find(const SceneEntity& e) {
    const Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

std::vector<Vec3> Scaled(const space3d::MeshData& m, Vec3 s) {
    std::vector<Vec3> out;
    out.reserve(m.vertices.size());
    for (const space3d::MeshVertex& v : m.vertices) out.push_back({v.position.x * s.x, v.position.y * s.y, v.position.z * s.z});
    return out;
}

void ColliderPrint(const game_production::Scene& scene, const game_x_navigation::Worlds& worlds, const game_production::AssetAccess*,
                   const std::unordered_set<int>& skip, navigation::Hasher& h) {
    const std::string collider = reflect::TypeOf<physics::Collider>().name, body = reflect::TypeOf<physics::Rigidbody>().name,
                      character = reflect::TypeOf<physics::Character>().name;
    for (const SceneEntity& e : scene.Entities()) {
        if (skip.contains(e.data.id)) continue;  // (焼かない物: 動く剛体・キャラクターなど)
        if (!e.FindComponent(collider) && !e.FindComponent(body) && !e.FindComponent(character)) continue;
        // (コライダーの形が「メッシュ」なら、同じエンティティのメッシュの部品も形になる: 全部の部品を。メッシュの部品の
        // アーチの欄はアーチのときだけ: 欄を足す前に焼いたナビが「古い」にならない - 2026-12-11)
        static constexpr std::string_view kArch[] = {"archThickness", "archSegments"};
        const bool arch = physics::MeshOf(e).primitive == space3d::Shape::Arch;
        for (const Component& c : e.components) game_x_navigation::HashComponent(h, e, c, worlds, std::span(kArch).first(arch ? 0 : 2));
    }
}

bool OwnsCharacter(game_production::Scene& scene, int entity) {
    const SceneEntity* e = scene.Find(entity);
    return e && Find<physics::Character>(*e);
}

void MoveCharacter(game_production::Scene& scene, int entity, Vec3 velocity) { physics::WorldOf(scene).Move(scene, entity, velocity); }

bool CharacterBody(const game_production::Scene& scene, int entity, game_x_navigation::NavBody& out) {
    const SceneEntity* e = scene.Find(entity);
    const physics::Character* c = e ? Find<physics::Character>(*e) : nullptr;
    if (!c) return false;
    out.radius = c->radius, out.height = c->height, out.maxSlope = c->maxSlope, out.stepHeight = c->stepHeight;
    return true;
}

void Collider2DPrint(const game_production::Scene& scene, const game_x_navigation::Worlds& worlds, const game_production::AssetAccess*,
                     const std::unordered_set<int>& skip, navigation::Hasher& h) {
    const std::string collider = reflect::TypeOf<physics::Collider2D>().name, body = reflect::TypeOf<physics::Rigidbody>().name,
                      figure = std::string(physics::FigureTypeName());
    for (const SceneEntity& e : scene.Entities()) {
        if (skip.contains(e.data.id)) continue;
        const Component* cc = e.FindComponent(collider);
        if (!cc) continue;
        // 台形と凸の多角形の欄はその形のときだけ (欄を足す前に焼いたナビが「古い」にならない - 2026-12-11)。
        std::vector<std::string_view> unused;
        if (cc->Known()) {
            const auto& c2 = *static_cast<const physics::Collider2D*>(cc->value.Get());
            if (c2.shape != physics::Shape2D::Trapezoid) unused.insert(unused.end(), {"topRatio", "topShift"});
            if (c2.shape != physics::Shape2D::Polygon) unused.push_back("points");
        }
        for (const Component& c : e.components) {
            // (図形に合わせる: 同じ物の図形 (2D) も形になる)
            if (c.type == collider || c.type == body || c.type == figure) game_x_navigation::HashComponent(h, e, c, worlds, unused);
        }
    }
}

// 薄すぎる壁は、焼く箱の真ん中を通り抜けて消えるので、少し太らせる (焼く細かさの目安)。
constexpr float kMinHalfWall = 0.06f;

}  // namespace

void CollectColliders2D(const game_x_navigation::NavSourceContext& ctx, std::vector<NavShape>& out) {
    for (const SceneEntity& e : ctx.scene.Entities()) {
        if (ctx.stop.stop_requested()) return;
        const physics::Collider2D* c = Find<physics::Collider2D>(e);
        if (!c || c->trigger || Moves(e) || !game_x_navigation::IsFlat(e)) continue;
        const auto w = ctx.worlds.find(e.data.id);
        const physics::Pose pose = physics::PoseOf(game_x_navigation::Unlift(w != ctx.worlds.end() ? w->second : space3d::Mat4{}));
        const physics::ShapeDims d = physics::DimsOf(*c, pose.scale, &e);
        if (physics::NoShape(d)) continue;
        // 形の点 (物理と同じ寸法: 箱・円・カプセル・多角形)。中心はずらし、向きは姿勢の回転。
        std::vector<Vec2> local;
        auto arc = [&](Vec2 center, float r, float from, float turn, int steps) {
            for (int i = 0; i <= steps; ++i) {
                const float t = from + turn * static_cast<float>(i) / static_cast<float>(steps);
                local.push_back({center.x + std::cos(t) * r, center.y + std::sin(t) * r});
            }
        };
        constexpr float kPi = std::numbers::pi_v<float>;
        using Kind = physics::ShapeDims::Kind;
        if (d.kind == Kind::Box) {
            const float hx = std::max(d.half.x, kMinHalfWall), hy = std::max(d.half.y, kMinHalfWall);
            local = {{-hx, -hy}, {hx, -hy}, {hx, hy}, {-hx, hy}};
        } else if (d.kind == Kind::Sphere) {
            arc({0, 0}, std::max(d.radius, kMinHalfWall), 0, 2 * kPi * 23 / 24, 23);
        } else if (d.kind == Kind::Polygon) {
            local = d.polygon;
        } else {
            const float r = std::max(d.radius, kMinHalfWall);
            arc({0, d.halfHeight}, r, 0, kPi, 12);
            arc({0, -d.halfHeight}, r, kPi, kPi, 12);
        }
        NavShape s;
        s.entity = e.data.id;
        std::vector<Vec2> poly;
        for (const Vec2& p : local) {
            const Vec3 at = space3d::TransformDirection(pose.turn, {p.x + d.offset.x, p.y + d.offset.y, 0});
            poly.push_back({pose.position.x + at.x, pose.position.y + at.y});
        }
        s.polygons.push_back(std::move(poly));
        // すり抜け床・一方通行の壁: 受け止める側をワールドに (物理と同じ式。docs/ONE_WAY.md)。横から見るナビが見る。
        if (c->oneWay) {
            const Vec3 up = physics::OneWayUpWorld(physics::JointFrameOf(game_x_navigation::Unlift(w != ctx.worlds.end() ? w->second : space3d::Mat4{})), c->oneWayUp);
            s.oneWayUps.push_back({up.x, up.y});
        }
        out.push_back(std::move(s));
    }
}

bool Moves(const SceneEntity& e) {
    if (Find<physics::Character>(e)) return true;
    const physics::Rigidbody* b = Find<physics::Rigidbody>(e);
    return b && b->motion != physics::Motion::Static;
}

void CollectColliders(const game_x_navigation::NavSourceContext& ctx, std::vector<NavShape>& out) {
    std::map<std::tuple<int, int, int>, space3d::MeshData> primitives;  // 形ごと (アーチは欄ごと)
    std::map<std::string, std::optional<space3d::MeshData>> models;
    auto shape = [&](space3d::Shape s, space3d::ArchParams arch = {}) -> const space3d::MeshData& {
        if (s != space3d::Shape::Arch) arch = {};
        arch = space3d::Clamped(arch);
        auto [it, fresh] = primitives.try_emplace(std::tuple{static_cast<int>(s), static_cast<int>(std::lround(arch.thickness * 100.f)), arch.segments});
        if (fresh) it->second = space3d::ShapeMesh(s, arch);
        return it->second;
    };
    for (const SceneEntity& e : ctx.scene.Entities()) {
        if (ctx.stop.stop_requested()) return;
        const physics::Collider* c = Find<physics::Collider>(e);
        if (!c || c->trigger || Moves(e) || game_x_navigation::IsFlat(e)) continue;
        const auto w = ctx.worlds.find(e.data.id);
        const physics::Pose pose = physics::PoseOf(w != ctx.worlds.end() ? w->second : space3d::Mat4{});
        const physics::ShapeDims d = physics::DimsOf(*c, pose.scale);
        // 形の空間 (大きさを掛けた点) -> ワールド: 回して、ずらして、置く。
        space3d::Mat4 place = pose.turn;
        const Vec3 off = space3d::TransformPoint(pose.turn, d.offset);
        place.m[3][0] = pose.position.x + off.x, place.m[3][1] = pose.position.y + off.y, place.m[3][2] = pose.position.z + off.z;
        const space3d::MeshData* mesh = nullptr;
        Vec3 scale{1, 1, 1};
        using Kind = physics::ShapeDims::Kind;
        switch (d.kind) {
            case Kind::Box: mesh = &shape(space3d::Shape::Box), scale = {d.half.x * 2, d.half.y * 2, d.half.z * 2}; break;
            case Kind::Sphere: mesh = &shape(space3d::Shape::Sphere), scale = {d.radius * 2, d.radius * 2, d.radius * 2}; break;
            // (カプセルの形は直径 1・高さ 2: 横を半径に、縦を端から端に合わせる。丸い端は少しゆがむ)
            case Kind::Capsule: mesh = &shape(space3d::Shape::Capsule), scale = {d.radius * 2, d.halfHeight + d.radius, d.radius * 2}; break;
            case Kind::Cylinder: mesh = &shape(space3d::Shape::Cylinder, {}), scale = {physics::RadiiOf(d).x * 2, d.halfHeight * 2, physics::RadiiOf(d).y * 2}; break;
            case Kind::Cone: mesh = &shape(space3d::Shape::Cone, {}), scale = {physics::RadiiOf(d).x * 2, d.halfHeight * 2, physics::RadiiOf(d).y * 2}; break;
            case Kind::Polygon: break;  // (平面の形: 3D のコライダーには無い)
            case Kind::Pyramid: mesh = &shape(space3d::Shape::Pyramid), scale = {d.half.x * 2, d.half.y * 2, d.half.z * 2}; break;
            case Kind::Mesh: {
                const physics::MeshSource src = physics::MeshOf(e);
                scale = d.meshScale;
                if (src.primitive) {
                    mesh = &shape(*src.primitive, src.arch);
                } else if (!src.model.Empty()) {
                    auto [it, fresh] = models.try_emplace(src.model.guid);
                    if (fresh) {
                        std::string err;
                        if (ctx.assets && ctx.assets->file) {
                            if (const auto file = ctx.assets->file(src.model); !file.empty()) it->second = space3d::LoadMeshFile(file, &err);
                        }
                        if (!it->second && ctx.assets && ctx.assets->bytes) {
                            if (const auto bytes = ctx.assets->bytes(src.model)) it->second = space3d::ReadBakedMesh(*bytes, &err);
                        }
                        if (!it->second) log::Warn("ナビ: メッシュのコライダーのモデルを読めません ({}): {}", e.data.name, err.empty() ? std::string("モデルがありません") : err);
                    }
                    if (it->second) mesh = &*it->second;
                }
                break;
            }
        }
        if (!mesh || mesh->indices.size() < 3) continue;
        NavShape s;
        s.entity = e.data.id;
        game_x_navigation::AddMeshTo(s, Scaled(*mesh, scale), mesh->indices, place);
        out.push_back(std::move(s));
    }
}

void RegisterRuntime(RuntimeRegistry& registry) {
    // 焼く物「動かないコライダー」: 部品「ナビメッシュ」の「コライダーを焼く」で切り替える (欄の名前 colliders)。
    static const game_x_navigation::NavSourceInfo kColliders{"colliders", "動かないコライダー", "3d", &CollectColliders, &ColliderPrint, &Moves};
    registry.Contribute(game_x_navigation::kNavSourcePoint, kColliders);
    // 2D: 部品「ナビメッシュ 2D」の「コライダーを壁に」(同じ欄の名前 colliders)。
    static const game_x_navigation::NavSourceInfo kColliders2D{"colliders", "動かないコライダー (2D)", "2d", &CollectColliders2D, &Collider2DPrint, &Moves};
    registry.Contribute(game_x_navigation::kNavSourcePoint, kColliders2D);
    // 動く者を動かす道: キャラクター (坂・段差・押されるのが物理どおり)。向きはナビが回す (キャラクターは回転を持たない)。
    static const game_x_navigation::NavMoverInfo kMover{&OwnsCharacter, &MoveCharacter, 0, false, "「{}」はキャラクターで歩きます"};
    registry.Contribute(game_x_navigation::kNavMoverPoint, kMover);
    // 体の形: キャラクターの値 (型と違えば、インスペクターに印と「キャラクターに合わせる」)。
    static const game_x_navigation::NavBodyInfo kBody{"キャラクター", &CharacterBody};
    registry.Contribute(game_x_navigation::kNavBodyPoint, kBody);
}

}  // namespace rm::navigation_x_physics

RM_RUNTIME_ENTRY(rm_engine, navigation_x_physics, rm::navigation_x_physics::RegisterRuntime)
