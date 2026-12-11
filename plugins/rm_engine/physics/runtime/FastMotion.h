#pragma once
// 速い物が薄い壁を抜けないための式 (docs/NEXT_DESIGN.md 12 章。純粋: tests/TestPhysics.cpp が確かめる)。
// 物理ワールド (PhysicsWorld.cpp) はここの式だけで「抜けそうか」「何回に分けるか」を決める。
//
//   SpinLead         回る物の先が 1 刻みで動く長さ (回る速さ × 中心から一番遠い所まで × 刻みの秒)
//   SpinSubsteps     その刻みを姿勢で何個に分けて調べるか (0: 抜けそうでない = 調べない)
//   CollisionSteps   世界全体の当たりの細かさ (Jolt の collision steps)。抜けそうな物が多いフレームだけ上げる
//   ConeTipRadius    円錐の先の当たりの半径 (見た目は尖ったまま。内側の半径を 0 にしないため)

#include <algorithm>
#include <cmath>

namespace rm::physics {

inline constexpr int kMaxSpinSubsteps = 16;       // 段 2: 1 つの物を 1 刻みで何個の姿勢まで調べるか
inline constexpr int kMaxSpinBodies = 64;          // 段 2: 1 刻みで調べる物の数の上限 (残りは段 3 に任せる)
inline constexpr int kSpinCrowd = 8;              // 段 3: 抜けそうな物がこれより多いフレームだけ全体の細かさを上げる
inline constexpr int kMaxCollisionSteps = 4;      // 物理の設定「当たりの細かさの上限」の上限 (欄の Max と同じ。Jolt の刻みを増やしすぎない)
inline constexpr float kConeTipRatio = 0.01f;     // 円錐の先の当たりの半径 = 底の半径 × これ
inline constexpr float kMinThickness = 0.001f;    // 厚さ (内側の半径) がこれより薄い物は、これとして数える
inline constexpr float kMoveToSkin = 0.001f;      // MoveTo: 当たった所からこれだけ手前で止める (m)

// 回る物の先が 1 刻みで動く長さ。`angularSpeed`: ラジアン/秒、`reach`: 重心から形の一番遠い所まで、`dt`: 秒。
inline float SpinLead(float angularSpeed, float reach, float dt) {
    if (!(angularSpeed > 0) || !(reach > 0) || !(dt > 0)) return 0;
    return angularSpeed * reach * dt;
}

// 先の動き `lead` が厚さ `thickness` (形の内側の半径) より大きい = 抜けそう。そのとき、何個の姿勢に分けて調べるか
// (隣どうしの姿勢で先が厚さより多く離れないように。上限 `cap`)。抜けそうでなければ 0。
inline int SpinSubsteps(float lead, float thickness, int cap = kMaxSpinSubsteps) {
    const float t = std::max(thickness, kMinThickness);
    if (!(lead > t)) return 0;
    const float n = std::ceil(lead / t);
    return static_cast<int>(std::clamp(n, 2.f, static_cast<float>(std::max(cap, 2))));
}

// 世界全体の当たりの細かさ。抜けそうな物の数 `atRisk` が `crowd` より多いフレームだけ、一番抜けそうな物の
// 「先の動き ÷ 厚さ」(`worstRatio`) に合わせて 2〜`maxSteps` に上げる。`maxSteps` (物理の設定) が 1 なら上げない。
inline int CollisionSteps(int atRisk, float worstRatio, int maxSteps, int crowd = kSpinCrowd) {
    const int most = std::clamp(maxSteps, 1, kMaxCollisionSteps);
    if (most <= 1 || atRisk <= crowd) return 1;
    const float want = std::isfinite(worstRatio) ? std::ceil(worstRatio) : static_cast<float>(most);
    return static_cast<int>(std::clamp(want, 2.f, static_cast<float>(most)));
}

// 円錐の先の当たりの半径 (底の半径 `bottom` から)。
inline float ConeTipRadius(float bottom) { return std::max(bottom, 0.f) * kConeTipRatio; }

}  // namespace rm::physics
