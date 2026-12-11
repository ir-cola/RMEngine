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

Vec3 SuspensionDirection(const Vehicle& v, const VehicleWheel& w) {
    if (v.kind != VehicleKind::Motorcycle || !w.steer) return {0, -1, 0};
    const float a = std::clamp(v.caster, 0.0f, 60.0f) * std::numbers::pi_v<float> / 180.f;
    return {0, -std::cos(a), std::sin(a)};
}

Vec3 MountOf(const Vehicle& v, const VehicleWheel& w) {
    const Vec3 d = SuspensionDirection(v, w);
    const float length = std::max(v.suspensionLength, 0.01f);
    return {w.position.x - d.x * length, w.position.y - d.y * length, w.position.z - d.z * length};
}

}  // namespace rm::vehicles
