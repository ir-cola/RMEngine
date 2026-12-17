// RMAction3D.h - 3D アクションの計算 (プラグイン ジャンル: 3D アクション が提供する)。前の扇に当たる・追いかける速さ・
// 向き・弾き飛ばす向き・体力・ボスの段階。
//
// テンプレートのスクリプト (3D アクションのゲーム・敵・ボス) がこれを使う: 同じ式は 1 か所。自分のスクリプトからも使える
// (RM.h の後に):
//
//   #include "RM.h"
//   #include "RMAction3D.h"
//   if (rm::action3d::InFront(me, forward, enemy, 2.2f, 0.3f)) ...   // 前 2.2 m の扇の中
//   rm::Vec3 v = rm::action3d::Chase(me, player, 3.0f, 1.4f);         // 1.4 m まで近づく速さ
//
// 位置は 3D の世界の位置。向きと距離は上から見た (x と z の) 値で、高さ (y) は見ない。どの関数も純粋 (エンジンを呼ばない)。
#pragma once

#include <algorithm>
#include <cmath>

namespace rm::action3d {

inline constexpr float kPi = 3.14159265358979323846f;

// 上から見た距離。
inline float FlatDistance(Vec3 a, Vec3 b) {
    const float dx = a.x - b.x, dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

// from から to への上から見た向き (長さ 1。同じ所: 0)。
inline Vec3 FlatDirection(Vec3 from, Vec3 to) {
    const float dx = to.x - from.x, dz = to.z - from.z;
    const float len = std::sqrt(dx * dx + dz * dz);
    if (len < 1e-6f) return {0, 0, 0};
    return {dx / len, 0, dz / len};
}

// 前の扇に入っている: 上から見て range 以内で、前 (forward) との内積が minDot 以上 (1: 真ん前だけ・0: 横まで・-1: 全部)。
// 高さは height 以内 (上下に離れすぎた物には当たらない)。
inline bool InFront(Vec3 me, Vec3 forward, Vec3 target, float range, float minDot, float height = 2.0f) {
    if (std::fabs(target.y - me.y) > height) return false;
    const float d = FlatDistance(me, target);
    if (d > range) return false;
    if (d < 1e-4f) return true;
    const Vec3 f = FlatDirection({0, 0, 0}, forward);
    const Vec3 t = FlatDirection(me, target);
    return f.x * t.x + f.z * t.z >= minDot;
}

// 追いかける速さ (上から見て): stop より近いと止まる (0)。
inline Vec3 Chase(Vec3 from, Vec3 to, float speed, float stop) {
    if (FlatDistance(from, to) <= stop) return {0, 0, 0};
    const Vec3 d = FlatDirection(from, to);
    return {d.x * speed, 0, d.z * speed};
}

// to を向く Y の回転 (度。前 = +Z が 0、+X が 90)。同じ所: fallback。
inline float YawTo(Vec3 from, Vec3 to, float fallback = 0) {
    const float dx = to.x - from.x, dz = to.z - from.z;
    if (dx * dx + dz * dz < 1e-10f) return fallback;
    return std::atan2(dx, dz) * 180.0f / kPi;
}

// 角度 a から b へ、最大 step 度だけ回した角度 (近い回り方で)。
inline float TurnToward(float a, float b, float step) {
    float d = std::fmod(b - a, 360.0f);
    if (d > 180.0f) d -= 360.0f;
    if (d < -180.0f) d += 360.0f;
    if (std::fabs(d) <= step) return a + d;
    return a + (d > 0 ? step : -step);
}

// 弾き飛ばす速さ: from から target へ (上から見て) power、上へ up。
inline Vec3 Knockback(Vec3 from, Vec3 target, float power, float up) {
    const Vec3 d = FlatDirection(from, target);
    return {d.x * power, up, d.z * power};
}

// 体力を減らす (0 より下にしない)。0 になったら true。
inline bool Hurt(int& hp, int damage) {
    hp = std::max(0, hp - std::max(0, damage));
    return hp == 0;
}

// 回復 (上限まで)。実際に増えた分を返す。
inline int Heal(int& hp, int maxHp, int amount) {
    const int before = hp;
    hp = std::min(maxHp, hp + std::max(0, amount));
    return hp - before;
}

// ボスの段階 (1 から): 体力の割合が下がるほど上がる。2 段: 半分以下で 2。
inline int BossPhase(int hp, int maxHp, int phases = 2) {
    if (maxHp <= 0 || phases <= 1) return 1;
    const float left = static_cast<float>(hp) / static_cast<float>(maxHp);
    const int p = 1 + static_cast<int>((1.0f - left) * static_cast<float>(phases));
    return std::clamp(p, 1, phases);
}

// 点滅: 無敵の間は 1 秒に rate 回 (見える / 見えない)。無敵でなければ見える。
inline bool BlinkVisible(float invincible, float rate = 12.0f) {
    if (invincible <= 0) return true;
    return static_cast<int>(invincible * rate) % 2 == 0;
}

}  // namespace rm::action3d
