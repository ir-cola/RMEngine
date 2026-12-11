#include "rm_engine/vehicles/runtime/Ride.h"

#include "base/Log.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"

#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rm::vehicles {

namespace {

using game_production::Component;
using game_production::Scene;
using game_production::SceneEntity;

// 乗っている間に預かっているもの (乗り物ごと)。
struct Seated {
    int rider = 0;
    int parent = 0;                   // 乗る前の親 (0: 一番上)
    std::vector<Component> body;      // 外した体の部品 (物理のキャラクター・剛体・コライダー)
    struct Paused {
        std::string type;  // 部品の型
        size_t nth = 0;    // その型の何番目
        bool was = true;   // 元の値
    };
    std::vector<Paused> paused;       // オフにしたスクリプトの enabled
};
struct Rides {
    std::unordered_map<int, Seated> seated;  // 乗り物 -> 預かったもの
};
Rides& RidesOf(Scene& scene) { return scene.PlayState<Rides>("rm_engine.vehicles.rides"); }

template <class T>
T* Comp(SceneEntity* e) {
    Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}
template <class T>
const T* Comp(const SceneEntity* e) {
    const Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

bool IsBodyPart(const Component& c) {
    return c.type == reflect::TypeOf<physics::Character>().name || c.type == reflect::TypeOf<physics::Rigidbody>().name ||
           c.type == reflect::TypeOf<physics::Collider>().name;
}

// スクリプトの「enabled」の欄 (bool)。無い: null。
bool* EnabledOf(Component& c) {
    const reflect::TypeDesc* t = c.Known() ? c.value.Type() : nullptr;
    if (!t || t->kind != reflect::TypeKind::Script) return nullptr;
    for (const reflect::FieldDesc& f : t->fields) {
        if (std::string_view(f.name) == "enabled" && f.value.type == reflect::FieldType::Bool && !f.array) return static_cast<bool*>(f.Get(c.value.Get()));
    }
    return nullptr;
}

Vec3 WorldPositionOf(const Scene& scene, int id) { return space3d::TransformPoint(game_x_3d::WorldMatrixOf(scene, id), {0, 0, 0}); }

}  // namespace

bool Board(Scene& scene, int vehicle, int rider) {
    SceneEntity* ve = scene.Find(vehicle);
    SceneEntity* re = scene.Find(rider);
    Vehicle* v = Comp<Vehicle>(ve);
    if (!v || !re || v->driver != 0 || scene.IsUnder(rider, vehicle) || scene.IsUnder(vehicle, rider)) return false;
    if (VehicleOfRider(scene, rider) != 0 && VehicleOfRider(scene, rider) != vehicle) return false;
    space3d::Transform* t = Comp<space3d::Transform>(re);
    if (!t) return false;
    Seated s;
    s.rider = rider;
    s.parent = re->data.parent;
    // 体の部品を預かる (外すと、物理は次の刻みでその物体を消す)。
    for (size_t i = 0; i < re->components.size();) {
        if (IsBodyPart(re->components[i])) {
            s.body.push_back(std::move(re->components[i]));
            re->components.erase(re->components.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    for (Component& c : re->components) {
        if (bool* on = EnabledOf(c)) {
            s.paused.push_back({c.type, re->NthOf(c), *on});
            *on = false;
        }
    }
    const int ids[] = {rider};
    scene.Move(ids, vehicle, Scene::kEnd);
    t = Comp<space3d::Transform>(scene.Find(rider));
    t->position = v->seat;
    t->rotation = {0, 0, 0};
    v->driver = rider;
    RidesOf(scene).seated[vehicle] = std::move(s);
    log::Info("乗り物: 「{}」が「{}」に乗りました", scene.Find(rider)->data.name, ve->data.name);
    return true;
}

int Leave(Scene& scene, int vehicle) {
    SceneEntity* ve = scene.Find(vehicle);
    Vehicle* v = Comp<Vehicle>(ve);
    Rides& rides = RidesOf(scene);
    const auto found = rides.seated.find(vehicle);
    if (v) v->driver = 0;
    if (found == rides.seated.end()) return 0;
    Seated s = std::move(found->second);
    rides.seated.erase(found);
    SceneEntity* re = scene.Find(s.rider);
    if (!re) return 0;  // (乗った人はもう無い)
    // 降りる位置 (ワールド) と、乗り物の前の向き (水平)。
    const space3d::Mat4 world = game_x_3d::WorldMatrixOf(scene, vehicle);
    const Vec3 at = space3d::TransformPoint(world, v ? v->exitAt : Vec3{0, 0, 0});
    const Vec3 o = space3d::TransformPoint(world, {0, 0, 0});
    const Vec3 ahead = space3d::TransformPoint(world, {0, 0, 1});
    const float yaw = std::atan2(ahead.x - o.x, ahead.z - o.z) * 180.0f / std::numbers::pi_v<float>;
    const int parent = s.parent != 0 && scene.Find(s.parent) && !scene.IsUnder(s.parent, s.rider) ? s.parent : 0;
    if (space3d::Transform* t = Comp<space3d::Transform>(re)) {
        space3d::WorldPlacement want = space3d::Decompose(game_x_3d::WorldMatrixOf(scene, s.rider), t->rotation);
        want.position = at;
        want.rotation = {0, std::isfinite(yaw) ? yaw : 0, 0};
        *t = space3d::FromWorld(*t, parent != 0 ? game_x_3d::WorldMatrixOf(scene, parent) : space3d::Mat4{}, want);
    }
    const int ids[] = {s.rider};
    scene.Move(ids, parent, Scene::kEnd);
    re = scene.Find(s.rider);
    for (Component& c : s.body) re->components.push_back(std::move(c));
    for (const Seated::Paused& p : s.paused) {
        Component* c = re->FindComponent(p.type, p.nth);
        if (bool* on = c ? EnabledOf(*c) : nullptr) *on = p.was;
    }
    log::Info("乗り物: 「{}」が「{}」から降りました", re->data.name, ve ? ve->data.name : std::string());
    return s.rider;
}

int VehicleOfRider(const Scene& scene, int rider) {
    if (rider == 0) return 0;
    for (const SceneEntity& e : scene.Entities()) {
        const Vehicle* v = Comp<Vehicle>(&e);
        if (v && (v->driver == rider || v->wantDriver == rider)) return e.data.id;
    }
    return 0;
}

int NearestFreeVehicle(const Scene& scene, Vec3 from, float reach) {
    int best = 0;
    float bestD = reach * reach;
    for (const SceneEntity& e : scene.Entities()) {
        const Vehicle* v = Comp<Vehicle>(&e);
        if (!v || v->driver != 0 || v->wantDriver != 0) continue;
        const Vec3 p = WorldPositionOf(scene, e.data.id);
        const float dx = p.x - from.x, dy = p.y - from.y, dz = p.z - from.z;
        const float d = dx * dx + dy * dy + dz * dz;
        if (d <= bestD) {
            bestD = d;
            best = e.data.id;
        }
    }
    return best;
}

void RunRides(game_production::SystemContext& ctx) {
    Scene& scene = ctx.scene;
    std::vector<int> leave, board, lost;
    for (const SceneEntity& e : scene.Entities()) {
        const Vehicle* v = Comp<Vehicle>(&e);
        if (!v) continue;
        if (v->driver != 0) {
            const SceneEntity* r = scene.Find(v->driver);
            if (!r || r->data.parent != e.data.id) lost.push_back(e.data.id);  // 消えた / スクリプトがほかへ動かした
        }
        if (v->wantLeave) leave.push_back(e.data.id);
        if (v->wantDriver != 0) board.push_back(e.data.id);
    }
    for (const int id : lost) {
        Vehicle* v = Comp<Vehicle>(scene.Find(id));
        RidesOf(scene).seated.erase(id);  // (預かった部品は、もう返す先が無い・違う)
        if (v) v->driver = 0;
    }
    for (const int id : leave) {
        if (Vehicle* v = Comp<Vehicle>(scene.Find(id))) v->wantLeave = false;
        Leave(scene, id);
    }
    for (const int id : board) {
        Vehicle* v = Comp<Vehicle>(scene.Find(id));
        if (!v) continue;
        const int rider = v->wantDriver;
        v->wantDriver = 0;
        if (!Board(scene, id, rider)) log::Warn("乗り物: 「{}」には乗れません (もう誰か乗っている・乗る人が無いか Transform が無い)", scene.Find(id)->data.name);
    }
}

}  // namespace rm::vehicles
