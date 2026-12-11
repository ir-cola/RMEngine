#include "rm_engine/vehicles/runtime/VehicleMath.h"

#include <algorithm>
#include <cmath>
#include <numeric>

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

}  // namespace rm::vehicles
