// RMStg.h - シューティング (STG) の計算 (プラグイン ジャンル: STG が提供する)。当たり (円と円)・狙う向き・
// 扇と輪の弾の向き・自機のパワーごとのショット・画面の外・波の出る時刻・ボスの段階・点滅。
//
// テンプレートのスクリプト (STG のゲーム・自機・敵・ボス・弾) がこれを使う: 同じ式は 1 か所。自分のスクリプトからも
// 使える (RM.h の後に):
//
//   #include "RM.h"
//   #include "RMStg.h"
//   for (float a : rm::stg::FanAngles(rm::stg::AimDegrees(me, player), 5, 60)) Shoot(rm::stg::FromDegrees(a, 3));
//
// 角度は度 (右 = 0、上 = 90。2D の Transform 2D の回転と同じ)。どの関数も純粋 (エンジンを呼ばない)。
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace rm::stg {

inline constexpr float kPi = 3.14159265358979323846f;

// 円 a (半径 ra) と円 b (半径 rb) が重なる (縁が触れるのも)。
inline bool CircleHit(Vec2 a, float ra, Vec2 b, float rb) {
    const float dx = a.x - b.x, dy = a.y - b.y, r = ra + rb;
    return dx * dx + dy * dy <= r * r;
}

// from から to を向く角度 (度)。同じ所なら下 (-90: 縦の STG で自機の方)。
inline float AimDegrees(Vec2 from, Vec2 to) {
    const float dx = to.x - from.x, dy = to.y - from.y;
    if (dx * dx + dy * dy < 1e-12f) return -90.0f;
    return std::atan2(dy, dx) * 180.0f / kPi;
}

// 角度 (度) の向きに speed の速さ。
inline Vec2 FromDegrees(float degrees, float speed) {
    const float r = degrees * kPi / 180.0f;
    return {std::cos(r) * speed, std::sin(r) * speed};
}

// 速さ v を degrees だけ回す (左回りが +)。曲がる弾。
inline Vec2 Turn(Vec2 v, float degrees) {
    const float r = degrees * kPi / 180.0f, c = std::cos(r), s = std::sin(r);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

// 扇: center を真ん中に、spread 度の幅に count 本 (端から端まで同じ間)。1 本なら center だけ。0 以下なら無し。
inline std::vector<float> FanAngles(float center, int count, float spread) {
    std::vector<float> out;
    if (count <= 0) return out;
    if (count == 1) return {center};
    const float step = spread / static_cast<float>(count - 1);
    for (int i = 0; i < count; ++i) out.push_back(center - spread * 0.5f + step * static_cast<float>(i));
    return out;
}

// 輪: 360 度を count 本で等分 (offset 度から)。
inline std::vector<float> RingAngles(int count, float offset) {
    std::vector<float> out;
    for (int i = 0; i < count; ++i) out.push_back(offset + 360.0f * static_cast<float>(i) / static_cast<float>(count));
    return out;
}

// 自機のショット 1 本: 自機から見た横のずれ (m) と角度 (度。90 = 真上)。
struct Shot {
    float x = 0;
    float angle = 90;
};
// パワー (1〜4) ごとのショット。1: 1 本 / 2: 2 本 / 3: 3 本 (左右が少し開く) / 4: 5 本。範囲の外は端に。
inline std::vector<Shot> PlayerShots(int power) {
    switch (std::clamp(power, 1, 4)) {
        case 1: return {{0, 90}};
        case 2: return {{-0.12f, 90}, {0.12f, 90}};
        case 3: return {{-0.15f, 90}, {0.15f, 90}, {0, 90}, {-0.2f, 100}, {0.2f, 80}};
        default: return {{-0.15f, 90}, {0.15f, 90}, {-0.2f, 98}, {0.2f, 82}, {-0.25f, 106}, {0.25f, 74}};
    }
}

// p が箱 [min, max] から margin より外へ出た (画面の外で消す)。
inline bool Outside(Vec2 p, Vec2 min, Vec2 max, float margin) {
    return p.x < min.x - margin || p.x > max.x + margin || p.y < min.y - margin || p.y > max.y + margin;
}

// p を箱 [min, max] の中に収める (自機が動ける所)。
inline Vec2 ClampInside(Vec2 p, Vec2 min, Vec2 max) {
    return {std::clamp(p.x, min.x, std::max(min.x, max.x)), std::clamp(p.y, min.y, std::max(min.y, max.y))};
}

// 波の k 体目 (0 から) を出す時刻: 波の時刻 + 間 × k。
inline float SpawnTime(float waveTime, float interval, int k) { return waveTime + std::max(interval, 0.0f) * static_cast<float>(k); }

// 時刻 now までに出しておく数 (0〜count)。spawned: もう出した数。
inline int DueCount(float now, float waveTime, float interval, int count) {
    int n = 0;
    while (n < count && SpawnTime(waveTime, interval, n) <= now) ++n;
    return n;
}

// ボスの段階 (0 から phases - 1): 体力が減るほど先へ。体力が満タンで 0、0 に近いほど最後。
inline int BossPhase(float hp, float maxHp, int phases) {
    if (phases <= 1 || !(maxHp > 0)) return 0;
    const float lost = 1.0f - std::clamp(hp / maxHp, 0.0f, 1.0f);
    return std::min(phases - 1, static_cast<int>(lost * static_cast<float>(phases)));
}

// 点滅 (無敵の間): 1 秒に rate 回、見える / 見えないを切り替える。time: 点滅を始めてからの秒。
inline bool BlinkVisible(float time, float rate) {
    if (!(rate > 0)) return true;
    return static_cast<int>(std::floor(time * rate * 2.0f)) % 2 == 0;
}

// 揺れ: 中心 center から幅 width で、1 秒に speed 往復 (sin)。
inline float Sway(float center, float width, float speed, float time) { return center + width * std::sin(time * speed * 2.0f * kPi); }

}  // namespace rm::stg
