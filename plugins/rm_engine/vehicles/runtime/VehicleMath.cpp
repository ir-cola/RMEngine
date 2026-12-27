#include "rm_engine/vehicles/runtime/VehicleMath.h"

#include "core/reflect/Data.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <string_view>

namespace rm::vehicles {

Pedals PedalsFor(float forward, float brake, float speed, float& lastForward) {
    Pedals p;
    p.forward = std::clamp(forward, -1.0f, 1.0f);
    p.brake = std::clamp(brake, 0.0f, 1.0f);
    if (lastForward * p.forward < 0) {
        // 向きを変えようとしている: まだ逆へ走っていればブレーキ (エンジンは使わない)。ほぼ止まっていれば向きを変える。
        if ((p.forward > 0 && speed < -0.1f) || (p.forward < 0 && speed > 0.1f)) {
            p.brake = std::max(p.brake, std::fabs(p.forward));
            p.forward = 0;
            return p;
        }
    }
    if (p.forward != 0) lastForward = p.forward;
    return p;
}

std::vector<Axle> AxlesOf(std::span<const Vec3> positions, float tolerance) {
    std::vector<int> order(positions.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return positions[static_cast<size_t>(a)].z > positions[static_cast<size_t>(b)].z; });
    std::vector<bool> used(positions.size(), false);
    std::vector<Axle> out;
    for (const int i : order) {
        if (used[static_cast<size_t>(i)]) continue;
        used[static_cast<size_t>(i)] = true;
        const Vec3 p = positions[static_cast<size_t>(i)];
        // 反対の側で前後の位置が一番近い、まだ組になっていないタイヤ。
        int best = -1;
        float bestGap = tolerance;
        for (const int j : order) {
            if (used[static_cast<size_t>(j)]) continue;
            const Vec3 q = positions[static_cast<size_t>(j)];
            if (std::fabs(p.x) < 1e-4f || std::fabs(q.x) < 1e-4f || (p.x < 0) == (q.x < 0)) continue;
            const float gap = std::fabs(p.z - q.z);
            if (gap <= bestGap) {
                best = j;
                bestGap = gap;
            }
        }
        Axle a;
        if (best >= 0) {
            used[static_cast<size_t>(best)] = true;
            a.left = p.x < 0 ? i : best;
            a.right = p.x < 0 ? best : i;
        } else if (p.x < 0) {
            a.left = i;
        } else {
            a.right = i;  // (真ん中のタイヤは右の側に置く)
        }
        out.push_back(a);
    }
    return out;
}

Vehicle DefaultsOf(VehicleKind kind) {
    Vehicle v;
    v.kind = kind;
    if (kind == VehicleKind::Motorcycle) {
        // (Jolt の見本 MotorcycleTest に近い値: 240 kg くらいのバイク)
        v.wheels = {
            {.position = {0, -0.45f, 0.75f}, .radius = 0.31f, .width = 0.1f, .steer = true, .drive = false},
            {.position = {0, -0.45f, -0.75f}, .radius = 0.31f, .width = 0.1f, .drive = true, .handBrake = true},
        };
        v.suspensionFrequency = 2.0f;
        v.engineTorque = 150;
        v.maxRpm = 10000;
        v.gearRatios = {2.27f, 1.63f, 1.3f, 1.09f, 0.96f, 0.88f};
        v.reverseRatio = 4.0f;
        v.shiftUpRpm = 8000;
        v.differentialRatio = 4.8f;
        v.brakeTorque = 500;
        v.handBrakeTorque = 500;
        v.antiRoll = 0;
        v.maxTilt = 60;
        v.seat = {0, -0.3f, -0.25f};
        v.exitAt = {1.0f, -0.5f, 0};
    } else if (kind == VehicleKind::Bicycle) {
        // 27 インチくらいのタイヤ・前後の間 1.05 m。重さは剛体 (自転車 15 kg + 人 65 kg くらい: 乗った人の体は物理で動かない)。
        // サスペンションは無いので短く硬く。こぐ力は「こぐ強さ」から (エンジンは使わない)。
        v.wheels = {
            {.position = {0, -0.35f, 0.52f}, .radius = 0.34f, .width = 0.04f, .steer = true, .drive = false},
            {.position = {0, -0.35f, -0.52f}, .radius = 0.34f, .width = 0.04f, .drive = true, .handBrake = true},
        };
        v.suspensionLength = 0.1f;
        v.suspensionTravel = 0.05f;
        v.suspensionFrequency = 3.0f;
        v.suspensionDamping = 0.7f;
        v.caster = 18;
        v.maxLean = 35;
        v.maxSpeed = 8;
        v.brakeTorque = 120;
        v.handBrakeTorque = 120;
        v.antiRoll = 0;
        v.seat = {0, -0.25f, -0.2f};
        v.exitAt = {0.9f, -0.6f, 0};
    } else if (kind == VehicleKind::Airplane) {
        // 着陸の脚: 前の 1 つでハンドル、後ろの 2 つ。エンジンでは回らない (推力で進む)。
        v.wheels = {
            {.position = {0, -1.0f, 2.2f}, .radius = 0.25f, .width = 0.15f, .steer = true, .drive = false},
            {.position = {-1.2f, -1.0f, -0.3f}, .radius = 0.25f, .width = 0.15f, .drive = false},
            {.position = {1.2f, -1.0f, -0.3f}, .radius = 0.25f, .width = 0.15f, .drive = false},
        };
        v.maxSteerAngle = 25;
        v.suspensionFrequency = 2.0f;
        v.brakeTorque = 800;
        v.centerOfMassDrop = 0;
        v.seat = {0, -0.2f, 0.8f};
        v.exitAt = {2.0f, -1.0f, 1.5f};
    }
    return v;
}

void SwitchKind(const Vehicle& before, Vehicle& after) {
    if (before.kind == after.kind) return;
    const reflect::TypeDesc& type = reflect::TypeOf<Vehicle>();
    const Vehicle from = DefaultsOf(before.kind);
    const Vehicle to = DefaultsOf(after.kind);
    const uint64_t edited = reflect::Diff(type, &before, &from);
    for (size_t i = 0; i < type.fields.size(); ++i) {
        const reflect::FieldDesc& f = type.fields[i];
        if (std::string_view(f.name) == "kind" || (edited >> i) & 1) continue;
        reflect::LoadField(f, &after, reflect::SaveField(f, &to, nullptr), nullptr, nullptr);
    }
}

namespace {

constexpr float kAir = 1.225f;  // 空気の密度 (kg/m³)
constexpr float kDegToRad = std::numbers::pi_v<float> / 180.f;

float Len(Vec3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

// 本物に近い: 迎え角 (rad) に対する揚力係数。15 度までまっすぐ増え、それを超えると失速して下がる。
float LiftCoefficient(float aoa) {
    constexpr float kZero = 0.2f, kSlope = 5.0f, kStall = 15 * kDegToRad;
    const float a = std::fabs(aoa);
    if (a <= kStall) return kZero + kSlope * aoa;
    const float top = kZero + kSlope * kStall;
    return std::copysign(top * std::max(0.2f, 1 - (a - kStall) / 0.5f), aoa);
}

}  // namespace

FlightPush FlightOf(const Vehicle& v, const FlightState& s) {
    FlightPush out;
    const Vec3 vel = s.velocity;
    const float speed = Len(vel);
    const float throttle = std::clamp(v.throttle, 0.0f, 1.0f);
    const float pitch = std::clamp(v.pitch, -1.0f, 1.0f), roll = std::clamp(v.roll, -1.0f, 1.0f), yaw = std::clamp(v.yaw, -1.0f, 1.0f);
    // 推力と抗力: 推力いっぱいで最高速度になる抗力 (速さの 2 乗)。
    const float maxSpeed = std::max(v.maxSpeed, 1.0f);
    const float drag = std::max(v.thrust, 0.0f) / (maxSpeed * maxSpeed);
    out.force = {-drag * speed * vel.x, -drag * speed * vel.y, throttle * std::max(v.thrust, 0.0f) - drag * speed * vel.z};
    // 舵で目指す回る速さ (+pitch: 機首を上げる = -X、+roll: 右へ傾く = -Z、+yaw: 右を向く = +Y)。
    Vec3 want{-pitch * v.pitchRate * kDegToRad, yaw * v.yawRate * kDegToRad, -roll * v.rollRate * kDegToRad};
    const float forward = std::max(vel.z, 0.0f);
    if (v.flightMode == FlightMode::Arcade) {
        // 遊びやすい: 浮く速さで重さを支えきる (傾けても沈まない)。機首の向きへ速さを寄せる。手を離すと傾きが戻り、
        // 傾けた側へ自然に向きを変える。舵の効きは速さに比例 (止まっていると効かない)。
        // 着地している間 (機首を上げるまで) は浮かせない: 揚力なし (重さはタイヤが受ける)・速さを寄せる力は上へ向けない。脚で
        // 立つと機首が少し上を向くので、前は浮く速さを超えたところで勝手に浮き、着陸で触れても跳ねて、重さを支えきる揚力で
        // そのまま浮き上がった (10 m。2026-12-17)。
        const bool hold = s.landed && pitch <= 0;
        const float a = std::clamp(forward / std::max(v.liftSpeed, 0.1f), 0.0f, 1.0f);
        const float lift = hold ? 0.0f : s.mass * s.gravity * a * a / std::max(s.up.y, 0.5f);
        out.force.y += lift;
        constexpr float kAlign = 2.0f;
        out.force.x -= s.mass * kAlign * a * vel.x;
        out.force.y += hold ? std::min(0.0f, -s.mass * kAlign * a * vel.y) : -s.mass * kAlign * a * vel.y;
        if (std::fabs(roll) < 0.05f) want.z += -2.0f * s.up.x;  // (右へ傾いている = 世界の上が左: 左へ戻す)
        want.y += -1.0f * s.up.x;                                  // (右へ傾くと右へ向く)
        constexpr float kResponse = 4.0f;
        // 浮く速さより遅くて浮いている間: 回るのを止める力を残し (舵の効きと一緒に 0 に近づけると、勢いだけで回り続けた。
        // 2026-12-27)、機首を落ちていく向きへ戻す (速さが戻れば、また舵が効く)。
        const float damp = s.landed ? a : std::max(a, 0.4f);
        const float drop = s.landed ? 0.0f : 4.0f * (1 - a) * std::min(speed / std::max(v.liftSpeed, 0.1f), 1.0f);
        const float aoa = speed > 0.5f ? std::atan2(-vel.y, vel.z) : 0.0f;
        const float slip = forward > 0.5f ? std::atan2(vel.x, vel.z) : 0.0f;
        out.angularAccel = {kResponse * (a * want.x - damp * s.angularVelocity.x) + drop * aoa,
                            kResponse * (a * want.y - damp * s.angularVelocity.y) + drop * slip,
                            kResponse * (a * want.z - damp * s.angularVelocity.z)};
        return out;
    }
    // 本物に近い: 翼の迎え角から揚力 (速さの向きに直角、機体の上下の面の中)・揚力に伴う抗力・横滑りを止める力。
    const float area = std::max(v.wingArea, 0.01f);
    const float yz = std::sqrt(vel.y * vel.y + vel.z * vel.z);
    const float q = 0.5f * kAir * yz * yz;
    const float aoa = yz > 0.5f ? std::atan2(-vel.y, vel.z) : 0.0f;
    const float cl = LiftCoefficient(aoa);
    if (yz > 0.5f) {
        const float lift = q * area * cl;
        out.force.y += lift * vel.z / yz;
        out.force.z += -lift * vel.y / yz;
        const float induced = q * area * 0.05f * cl * cl;
        out.force.y -= induced * vel.y / yz;
        out.force.z -= induced * vel.z / yz;
    }
    out.force.x -= 0.5f * kAir * speed * vel.x * area * 0.5f;
    // 舵の効きと空気の安定 (迎え角・横滑りを戻す) は動圧に比例: 失速の速さくらい (揚力係数 1 で重さを支える速さ) で 1。
    const float ref = 2 * s.mass * s.gravity / (kAir * area);
    const float k = std::clamp(yz * yz / std::max(ref, 1e-3f), 0.0f, 4.0f);
    const float slip = forward > 0.5f ? std::atan2(vel.x, vel.z) : 0.0f;
    constexpr float kResponse = 3.0f, kStability = 2.0f;
    out.angularAccel = {k * (kResponse * (want.x - s.angularVelocity.x) + kStability * aoa),
                        k * (kResponse * (want.y - s.angularVelocity.y) + kStability * slip),
                        k * kResponse * (want.z - s.angularVelocity.z)};
    return out;
}

float PedalForceOf(const Vehicle& v, float pedal, float speed, bool driven) {
    const float power = std::max(v.pedalPower, 0.0f), most = std::max(v.pedalForce, 0.0f);
    const float top = std::max(v.maxSpeed, 0.1f);
    const float k = power / (top * top * top);
    pedal = std::clamp(pedal, -1.0f, 1.0f);
    float push = 0;
    if (driven && pedal > 0) {
        push = pedal * std::min(most, power / std::max(speed, 0.1f));
    } else if (driven && pedal < 0 && v.backSpeed > 0) {
        push = pedal * most * std::clamp((v.backSpeed + speed) / v.backSpeed, 0.0f, 1.0f);
    }
    return push - k * speed * std::fabs(speed);
}

bool BicycleHolds(BicycleSupport support, const BicycleRide& ride) {
    const bool fast = std::fabs(ride.speed) >= kBalanceSpeed;
    switch (support) {
        case BicycleSupport::TrainingWheels: return true;
        case BicycleSupport::FootDown: return fast || ride.ridden || !ride.wasRidden;
        case BicycleSupport::Real: return fast || (ride.ridden && ride.pedaling);
    }
    return true;
}

float CadenceOf(float wheelSpin, bool pedaling) {
    if (!pedaling) return 0;
    return std::fabs(wheelSpin) * 60.0f / (2 * std::numbers::pi_v<float>) / kChainRatio;
}

Vec3 SuspensionDirection(const Vehicle& v, const VehicleWheel& w) {
    if ((v.kind != VehicleKind::Motorcycle && v.kind != VehicleKind::Bicycle) || !w.steer) return {0, -1, 0};
    const float a = std::clamp(v.caster, 0.0f, 60.0f) * std::numbers::pi_v<float> / 180.f;
    return {0, -std::cos(a), std::sin(a)};
}

Vec3 MountOf(const Vehicle& v, const VehicleWheel& w) {
    const Vec3 d = SuspensionDirection(v, w);
    const float length = std::max(v.suspensionLength, 0.01f);
    return {w.position.x - d.x * length, w.position.y - d.y * length, w.position.z - d.z * length};
}

}  // namespace rm::vehicles
