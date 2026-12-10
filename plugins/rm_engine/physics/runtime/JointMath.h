#pragma once
// 関節の点と軸をワールドにする / ワールドから戻す式 (docs/PHYSICS_JOINTS.md 6 章: 1 か所)。純粋。
// Play (物理ワールドが Jolt の関節を作る)・シーンビューの線・「今の位置から決める」・「鎖を作る」が同じこれを使う。
//
//   JointFrame   物のワールドの枠 (原点と 3 本の軸。大きさを含む: 点 = origin + x*p.x + y*p.y + z*p.z)
//   ToWorldPoint / ToWorldDirection / ToLocalPoint

#include "base/Math.h"

#include <cmath>
#include <optional>

namespace rm::physics {

struct JointFrame {
    Vec3 origin{0, 0, 0};
    Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
};

inline Vec3 JointAdd(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 JointSub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 JointMul(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float JointDot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 JointCross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// 長さ 1 に (短すぎる・NaN: nullopt)。
inline std::optional<Vec3> JointNormalized(Vec3 v) {
    const float len = std::sqrt(JointDot(v, v));
    if (!(len >= 1e-6f) || !std::isfinite(len)) return std::nullopt;
    return JointMul(v, 1.f / len);
}

// `axis` に垂直な長さ 1 の向き (どれか 1 つ。決まった選び方): 軸と一番向きの違う座標軸との外積。
// (2026-12-10 に関節の編集 (editor/JointEdit) からここへ移した: ランタイムの当たりの線の矢印も使う)
inline Vec3 PerpendicularTo(Vec3 axis) {
    const Vec3 pick = std::fabs(axis.x) < 0.6f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    return JointNormalized(JointCross(axis, pick)).value_or(Vec3{0, 0, 1});
}

// この物から見た点 → ワールド。
inline Vec3 ToWorldPoint(const JointFrame& f, Vec3 p) {
    return JointAdd(f.origin, JointAdd(JointAdd(JointMul(f.x, p.x), JointMul(f.y, p.y)), JointMul(f.z, p.z)));
}
// この物から見た向き → ワールドの向き (長さ 1。作れない: nullopt)。大きさの違う軸でも、向きは枠の軸で回したもの。
inline std::optional<Vec3> ToWorldDirection(const JointFrame& f, Vec3 d) {
    const auto ax = JointNormalized(f.x), ay = JointNormalized(f.y), az = JointNormalized(f.z);
    if (!ax || !ay || !az) return std::nullopt;
    return JointNormalized(JointAdd(JointAdd(JointMul(*ax, d.x), JointMul(*ay, d.y)), JointMul(*az, d.z)));
}
// ワールドの点 → この物から見た点 (枠の 3x3 の逆。潰れた枠: nullopt)。
inline std::optional<Vec3> ToLocalPoint(const JointFrame& f, Vec3 world) {
    const Vec3 d = JointSub(world, f.origin);
    const Vec3 c0 = JointCross(f.y, f.z), c1 = JointCross(f.z, f.x), c2 = JointCross(f.x, f.y);
    const float det = JointDot(f.x, c0);
    if (!(std::fabs(det) >= 1e-12f) || !std::isfinite(det)) return std::nullopt;
    return Vec3{JointDot(d, c0) / det, JointDot(d, c1) / det, JointDot(d, c2) / det};
}

}  // namespace rm::physics
