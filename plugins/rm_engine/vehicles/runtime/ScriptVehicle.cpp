// スクリプトの API の乗り物の部分 (sdk/RMVehicle.h / RMVehicleAbi.h)。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/vehicles/runtime/ScriptVehicle.h"

#include "rm_engine/vehicles/runtime/Ride.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"
#include "rm_engine/vehicles/runtime/sdk/RMVehicleAbi.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rm::vehicles {

namespace {

using game_production::ScriptWorld;

bool IdOk(uint64_t id) { return id != 0 && id <= static_cast<uint64_t>(std::numeric_limits<int>::max()); }

// その物の部品「乗り物」(1 つ目)。無い: null。
Vehicle* VehicleOf(void* ctx, uint64_t entity) {
    game_production::Scene* s = static_cast<ScriptWorld*>(ctx)->scene;
    if (!s || !IdOk(entity)) return nullptr;
    game_production::SceneEntity* e = s->Find(static_cast<int>(entity));
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Vehicle>().name) : nullptr;
    return c && c->Known() ? static_cast<Vehicle*>(c->value.Get()) : nullptr;
}

float Clean(float v, float lo, float hi) { return std::isfinite(v) ? std::clamp(v, lo, hi) : 0.0f; }

int SetInputApi(void* ctx, uint64_t entity, float forward, float right, float brake, float handBrake) {
    Vehicle* v = VehicleOf(ctx, entity);
    if (!v) return 0;
    v->forward = Clean(forward, -1, 1);
    v->right = Clean(right, -1, 1);
    v->brake = Clean(brake, 0, 1);
    v->handBrake = Clean(handBrake, 0, 1);
    return 1;
}

int SetGearApi(void* ctx, uint64_t entity, int32_t gear) {
    Vehicle* v = VehicleOf(ctx, entity);
    if (!v) return 0;
    v->wantGear = std::max(gear, -1);
    return 1;
}

int StateApi(void* ctx, uint64_t entity, RmVehicleState* out) {
    const Vehicle* v = VehicleOf(ctx, entity);
    if (out) *out = {};
    if (!v) return 0;
    if (out) {
        out->speed = v->speed;
        out->rpm = v->rpm;
        out->gear = v->gear;
        out->wheelsOnGround = v->wheelsOnGround;
        out->running = v->running ? 1 : 0;
        out->kind = static_cast<int32_t>(v->kind);
        out->throttle = v->throttle;
        out->altitude = v->altitude;
        out->driver = static_cast<uint64_t>(v->driver);
    }
    return 1;
}

int SetFlightApi(void* ctx, uint64_t entity, float throttle, float pitch, float roll, float yaw) {
    Vehicle* v = VehicleOf(ctx, entity);
    if (!v) return 0;
    v->throttle = Clean(throttle, 0, 1);
    v->pitch = Clean(pitch, -1, 1);
    v->roll = Clean(roll, -1, 1);
    v->yaw = Clean(yaw, -1, 1);
    return 1;
}

int BoardApi(void* ctx, uint64_t entity, uint64_t rider) {
    Vehicle* v = VehicleOf(ctx, entity);
    game_production::Scene* s = static_cast<ScriptWorld*>(ctx)->scene;
    if (!v || !IdOk(rider) || !s->Find(static_cast<int>(rider)) || v->driver != 0) return 0;
    if (static_cast<int>(rider) == v->wantDriver) return 1;
    if (v->wantDriver != 0 || VehicleOfRider(*s, static_cast<int>(rider)) != 0) return 0;
    v->wantDriver = static_cast<int>(rider);
    v->wantLeave = false;
    return 1;
}

int LeaveApi(void* ctx, uint64_t entity) {
    Vehicle* v = VehicleOf(ctx, entity);
    if (!v || (v->driver == 0 && v->wantDriver == 0)) return 0;
    v->wantDriver = 0;  // (乗る前なら、やめる)
    v->wantLeave = v->driver != 0;
    return 1;
}

uint64_t RidingInApi(void* ctx, uint64_t rider) {
    game_production::Scene* s = static_cast<ScriptWorld*>(ctx)->scene;
    if (!s || !IdOk(rider)) return 0;
    return static_cast<uint64_t>(VehicleOfRider(*s, static_cast<int>(rider)));
}

uint64_t NearestFreeApi(void* ctx, float x, float y, float z, float reach) {
    game_production::Scene* s = static_cast<ScriptWorld*>(ctx)->scene;
    if (!s || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(reach) || reach <= 0) return 0;
    return static_cast<uint64_t>(NearestFreeVehicle(*s, {x, y, z}, reach));
}

constexpr RmVehicleApi kTable{&SetInputApi, &SetGearApi, &StateApi, &SetFlightApi, &BoardApi, &LeaveApi, &RidingInApi, &NearestFreeApi};

}  // namespace

const game_production::ScriptApiPart& ScriptVehiclePart() {
    static const game_production::ScriptApiPart part{RM_PART_VEHICLE, RM_PART_VEHICLE_VERSION, &kTable};
    return part;
}

}  // namespace rm::vehicles
