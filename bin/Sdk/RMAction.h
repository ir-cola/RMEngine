// RMAction.h - 横スクロールのアクションの計算 (プラグイン ジャンル: 横アクション が提供する)。箱と箱の当たり・踏んだか・
// 行ったり来たり・跳ねる・ふわふわ・落ちたか・残機と中間地点。
//
// テンプレートのスクリプト (横アクションのゲーム・敵・コイン・中間地点・ゴール) がこれを使う: 同じ式は 1 か所。自分の
// スクリプトからも使える (RM.h の後に):
//
//   #include "RM.h"
//   #include "RMAction.h"
//   if (rm::action::BoxHit(me, {0.35f, 0.5f}, enemy, {0.4f, 0.4f}))
//       if (rm::action::Stomped(me.y - 0.5f, vy, enemy.y)) { /* 踏んだ */ }
//
// 位置は箱の真ん中、half は箱の大きさの半分 (m)。どの関数も純粋 (エンジンを呼ばない)。
#pragma once

#include <algorithm>
#include <cmath>

namespace rm::action {

inline constexpr float kPi = 3.14159265358979323846f;

// 箱 a (真ん中 a・半分 ha) と箱 b が重なる (縁が触れるのも)。
inline bool BoxHit(Vec2 a, Vec2 ha, Vec2 b, Vec2 hb) {
    return std::abs(a.x - b.x) <= ha.x + hb.x && std::abs(a.y - b.y) <= ha.y + hb.y;
}

// 重なったときに「踏んだ」: 落ちている (縦の速さ vy が 0 以下) か、足 (feet) が相手の真ん中 (center) より上。
// 上っている途中で横から当たったのは踏んでいない。
inline bool Stomped(float feet, float vy, float center) { return vy <= 0.5f && feet >= center; }

// 行ったり来たり: x を dir (+1 / -1) へ speed で動かし、min / max に着いたら向きを変える。戻り値は新しい x (dir も変わる)。
inline float Patrol(float x, int& dir, float minX, float maxX, float speed, float dt) {
    if (maxX < minX) std::swap(minX, maxX);
    x += static_cast<float>(dir) * speed * dt;
    if (x >= maxX) {
        x = maxX;
        dir = -1;
    } else if (x <= minX) {
        x = minX;
        dir = 1;
    }
    return x;
}

// 跳ねる: period 秒ごとに height の高さまで跳ぶ (放物線)。t は始めてからの秒。戻り値は地面からの高さ。
inline float Hop(float t, float period, float height) {
    if (period <= 0 || height <= 0) return 0;
    const float u = std::fmod(std::max(t, 0.0f), period) / period;  // 0..1
    return 4 * height * u * (1 - u);
}

// ふわふわ: 上下に amplitude (m) を period 秒で 1 往復。
inline float Bob(float t, float period, float amplitude) {
    if (period <= 0) return 0;
    return std::sin(t / period * 2 * kPi) * amplitude;
}

// 下に落ちた (穴): 足が killY より下。
inline bool Fell(float feet, float killY) { return feet < killY; }

// 中間地点: 今までの中で一番右の物 (x が大きい) だけを覚える。戻り値: 新しい中間地点か。
inline bool BetterCheckpoint(float currentX, bool hasCurrent, float candidateX) { return !hasCurrent || candidateX > currentX; }

// やられた後: 残機 (lives) を 1 つ減らす。戻り値: まだ続けられる (減らす前に 1 以上あった)。
inline bool LoseLife(int& lives) {
    if (lives <= 0) {
        lives = 0;
        return false;
    }
    --lives;
    return true;
}

// 得点を 0 から 999999999 の間に収める (文字にするとき)。
inline int ClampScore(long long score) { return static_cast<int>(std::clamp(score, 0LL, 999999999LL)); }

}  // namespace rm::action
