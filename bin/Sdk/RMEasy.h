// RMEasy.h - 簡易操作の計算 (プラグイン 簡易操作 が提供する)。速くなる・止まる・ジャンプ (コヨーテタイム・
// 先行入力・空中ジャンプ)・高さからジャンプの速さ・カメラの向き・なめらかに追う。
//
// 簡易移動・簡易カメラ (3D と 2D) がこれを使う: 同じ式は 1 か所 (docs/NEXT_DESIGN.md 6-d の 4)。2D の分: 押す長さで
// ジャンプの高さ・壁で滑り落ちる・左右の向き・上から見る向き (4 / 8 方向)・箱の中に留める・カメラの遊びと動ける範囲・先読み。
// 自分のスクリプトからも使える (RM.h の後に):
//
//   #include "RM.h"
//   #include "RMEasy.h"
//   rm::Vec2 v = rm::easy::Accelerate(v, target, 7.0f, 0.1f, 0.08f, 1.0f, dt);
//   float up = rm::easy::JumpSpeed(1.2f, 9.81f);   // 1.2 m 跳ぶ速さ
//
// 角度は度。3D の向きはエンジンと同じ (左手系・+Z が前・Y が上。ヨーは Y のまわり、ピッチは + で下を向く)。
// どの関数も純粋 (エンジンを呼ばない)。角度と長さの道具は RMMath.h のもの (rm::Math::DeltaAngle ...) を使う。
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace rm::easy {

// --- 水平の速さ ---------------------------------------------------------------------------------------
// 水平の速さを `target` へ (簡易移動。3D: x = X、y = Z。上に垂直な面の中の 3D の速さは Accelerate3D: 重力で上が
// 変わるとき)。topSpeed: 一番速い速さ (m/s)。accelTime: 0 から
// topSpeed まで、decelTime: topSpeed から 0 までにかける秒 (0: すぐ)。目標の方が遅い (止まる・遅くなる) と
// decelTime の割合、速くなる・向きを変えると accelTime の割合。control: その割合に掛ける (空中で動かせる割合。
// 0: 変わらない)。
namespace detail {
template <class V>
inline V AccelerateIn(V velocity, V target, float topSpeed, float accelTime, float decelTime, float control, float dt) {
    if (!(dt > 0) || !(control > 0)) return velocity;
    const float share = std::min(control, 1.0f);
    const float time = Length(target) < Length(velocity) ? decelTime : accelTime;
    if (!(time > 0)) return MoveTowards(velocity, target, Length(target - velocity) * share);
    const float rate = std::max(topSpeed, 0.01f) / time;  // m/s²
    return MoveTowards(velocity, target, rate * share * dt);
}
}  // namespace detail
inline Vec2 Accelerate(Vec2 velocity, Vec2 target, float topSpeed, float accelTime, float decelTime, float control, float dt) {
    return detail::AccelerateIn(velocity, target, topSpeed, accelTime, decelTime, control, dt);
}
// 3D 版 (上に垂直な面の中の速さ。名前を分けるのは {} で呼んだときに 2D と迷わないため)。
inline Vec3 Accelerate3D(Vec3 velocity, Vec3 target, float topSpeed, float accelTime, float decelTime, float control, float dt) {
    return detail::AccelerateIn(velocity, target, topSpeed, accelTime, decelTime, control, dt);
}

// 高さ `height` (m) まで跳ぶのに要る上向きの速さ (m/s)。gravity: 重力の大きさ (m/s²。向きは問わない)。
inline float JumpSpeed(float height, float gravity) {
    const float g = std::fabs(gravity);
    return height > 0 && g > 0 ? std::sqrt(2.0f * g * height) : 0.0f;
}

// --- ジャンプ (コヨーテタイム・先行入力・空中ジャンプ) ----------------------------------------------------
struct JumpRules {
    float coyoteTime = 0.1f;  // 地面を離れてからも、地面のジャンプができる秒
    float bufferTime = 0.1f;  // 着く前に押したジャンプを覚えておく秒
    int airJumps = 0;         // 空中で跳べる回数 (1: 2 段ジャンプ)
    float groundLock = 0.1f;  // 跳んだ直後、物理がまだ「地面にいる」と言っても数えない秒 (2 回跳ばない)
};
struct JumpState {
    float sinceGround = 1e9f;  // 最後に地面にいてからの秒
    float sincePress = 1e9f;   // 最後にジャンプを押してからの秒 (使ったら大きく戻す)
    int airJumpsUsed = 0;
    float lock = 0;            // 残りの groundLock
};
enum class JumpKind { None, Ground, Air };
// 1 フレーム進める。grounded: 物理のキャラクターが地面にいる。pressed: このフレームにジャンプを押した。
// 跳ぶならその種類 (Ground: 地面・コヨーテタイム・先行入力。Air: 空中ジャンプを 1 回使った)。
inline JumpKind StepJump(JumpState& s, const JumpRules& r, bool grounded, bool pressed, float dt) {
    dt = std::max(dt, 0.0f);
    if (s.lock > 0) {
        s.lock -= dt;
        grounded = false;
    }
    if (grounded) {
        s.sinceGround = 0;
        s.airJumpsUsed = 0;
    } else {
        s.sinceGround += dt;
    }
    s.sincePress = pressed ? 0.0f : s.sincePress + dt;
    auto jumped = [&](JumpKind k) {
        s.sincePress = 1e9f;
        s.sinceGround = 1e9f;
        s.lock = r.groundLock;
        return k;
    };
    if (s.sincePress <= std::max(r.bufferTime, 0.0f) && s.sinceGround <= std::max(r.coyoteTime, 0.0f)) return jumped(JumpKind::Ground);
    if (pressed && s.airJumpsUsed < r.airJumps) {
        ++s.airJumpsUsed;
        return jumped(JumpKind::Air);
    }
    return JumpKind::None;
}

// --- 3D の向き (左手系・+Z が前) -------------------------------------------------------------------
// 水平の向き (x, z) のヨー (度。+Z が 0、+X が 90)。
inline float YawOf(float x, float z) { return std::atan2(x, z) * Math::Rad2Deg; }
// 入力 (inX: 右 +、inY: 前 +) を、ヨー `yaw` のカメラから見た水平の向き (x = X、y = Z) に。長さは 1 まで
// (斜めに倒したスティックや W + D が速くならない)。
inline Vec2 CameraRelative(float inX, float inY, float yaw) {
    const float y = yaw * Math::Deg2Rad, s = std::sin(y), c = std::cos(y);
    // 右 = (cos, -sin)、前 = (sin, cos)
    return ClampLength(Vec2{inX * c + inY * s, -inX * s + inY * c}, 1.0f);
}
// ヨーとピッチ (度。ピッチ + で下を向く) で見る向き (長さ 1)。Transform の回転 (pitch, yaw, 0) の +Z。
inline Vec3 Forward(float yaw, float pitch) {
    const float y = yaw * Math::Deg2Rad, p = pitch * Math::Deg2Rad;
    return {std::cos(p) * std::sin(y), -std::sin(p), std::cos(p) * std::cos(y)};
}
// 上下の角度を範囲に (lookUp: 見上げられる角度、lookDown: 見下ろせる角度。どちらも 0..89)。
inline float ClampPitch(float pitch, float lookUp, float lookDown) {
    return Math::Clamp(pitch, -Math::Clamp(lookUp, 0.0f, 89.0f), Math::Clamp(lookDown, 0.0f, 89.0f));
}

// --- 一人称のカメラと体の約束 (簡易カメラ → 簡易移動) ------------------------------------------------------
// FPS のカメラは毎フレーム、追う物 (体) へイベント kFirstPersonEvent を送る (number = カメラのヨー、度)。体の側は
// OnEvent で HearFirstPerson に渡し、次の Tick で TakeFirstPerson が「カメラと同じ向きを向く」かを答える。
// 型の名前を見ない約束なので、「自分のスクリプトにする」で写して名前を変えたカメラ (MyEasyCamera) や、自分で
// 書いたカメラでも、このイベントを送れば体が向きを合わせる:
//   rm::Events::SendTo(body, rm::easy::kFirstPersonEvent, yaw);
inline constexpr char kFirstPersonEvent[] = "rm.easy.FirstPerson";
struct FirstPersonLink {
    bool heard = false;   // 前の Tick から聞いた
    float yaw = 0;        // そのときのカメラのヨー (度)
    uint64_t camera = 0;  // 送ったカメラのエンティティ
};
// OnEvent で: 約束のイベントなら覚える (ほかのイベントは何もしない)。
inline void HearFirstPerson(FirstPersonLink& link, std::string_view event, double yaw, uint64_t sender) {
    if (event != kFirstPersonEvent) return;
    link.heard = true;
    link.yaw = static_cast<float>(yaw);
    link.camera = sender;
}
// Tick で: 前の Tick から一人称のカメラが送ってきたなら true とそのヨー (1 回だけ答える)。activeCamera: 今ゲームが
// 映しているカメラ (0: 分からない - 誰が送っても向く)。映していない FPS のカメラには向かない。
inline bool TakeFirstPerson(FirstPersonLink& link, uint64_t activeCamera, float* yaw) {
    const bool face = link.heard && (activeCamera == 0 || link.camera == activeCamera);
    if (face && yaw) *yaw = link.yaw;
    link.heard = false;
    return face;
}

// --- 視点となめらかに追う -------------------------------------------------------------------------------
// 視点を回す量 (度): マウス (前のフレームから動いた量) × 感度 + スティック (-1..1) × 回る速さ (度/秒) × dt。
inline float LookDelta(float mouse, float stick, float sensitivity, float stickSpeed, float dt) {
    return mouse * sensitivity + stick * stickSpeed * std::max(dt, 0.0f);
}
// 1 フレームに近づく割合 (0..1)。time: 残りが 1/e になるまでの秒 (0: すぐ = 1)。フレームの長さが変わっても
// 同じ速さで追う。
inline float SmoothFactor(float dt, float time) {
    if (!(time > 0)) return 1.0f;
    if (!(dt > 0)) return 0.0f;
    return 1.0f - std::exp(-dt / time);
}
// TPS のカメラを壁の手前へ: 追う点から球を投げて `hitDistance` で当たった (hit) なら、そこまで (少なくとも
// minDistance)。当たらなければ `distance` のまま。
inline float PullIn(float distance, bool hit, float hitDistance, float minDistance) {
    if (!hit) return distance;
    return Math::Clamp(hitDistance, std::min(minDistance, distance), distance);
}

// --- 2D: 横から見る移動 (簡易移動 (2D 横から)。平面の X が右、Y が上) ------------------------------------------
// 押す長さでジャンプの高さ: 上っている途中でジャンプを離したら、上向きの速さを「そこから minHeight (m) だけ上る速さ」
// まで落とす (すぐ離せば低く、押し続ければ JumpSpeed の高さまで)。下っている・もう遅いときはそのまま。
inline float CutJump(float upSpeed, float minHeight, float gravity) {
    const float cut = JumpSpeed(minHeight, gravity);
    return upSpeed > cut ? cut : upSpeed;
}
// 壁で滑り落ちる: 落ちる速さ (縦の速さが -) を maxFall (m/s) までにする。maxFall <= 0: 変えない。
inline float LimitFall(float verticalSpeed, float maxFall) {
    return maxFall > 0 && verticalSpeed < -maxFall ? -maxFall : verticalSpeed;
}
// 左右の向き (+1: 右、-1: 左)。入力 (input: -1..1) を倒している向き、なければ動いている向き (velocity: m/s)、
// どちらも小さければ今の向き (facing) のまま。
inline int FacingOf(int facing, float input, float velocity) {
    if (std::fabs(input) > 0.1f) return input > 0 ? 1 : -1;
    if (std::fabs(velocity) > 0.5f) return velocity > 0 ? 1 : -1;
    return facing < 0 ? -1 : 1;
}

// --- 2D: 上から見る移動 (簡易移動 (2D 上から)) ---------------------------------------------------------------------
// 入力 (inX: 右 +、inY: 上 +) の向き。directions: 4 (上下左右だけ。強く倒した方)・8 (斜めも。45 度ずつ)・ほか (そのまま)。
// 長さは 1 まで (斜めに倒しても速くならない)。少し倒したスティックの長さは残す (ゆっくり歩く)。
inline Vec2 TopDownDirection(float inX, float inY, int directions) {
    const Vec2 v = ClampLength(Vec2{inX, inY}, 1.0f);
    const float len = Length(v);
    if (len < 1e-4f) return {0, 0};
    if (directions == 4) return std::fabs(v.x) >= std::fabs(v.y) ? Vec2{v.x > 0 ? len : -len, 0} : Vec2{0, v.y > 0 ? len : -len};
    if (directions == 8) {
        const float step = Math::PI / 4;
        const float a = std::round(std::atan2(v.y, v.x) / step) * step;
        return Vec2{std::cos(a), std::sin(a)} * len;
    }
    return v;
}
// 箱の中に留める: 今 pos にいて velocity で dt 秒動くと、[lo, hi] の外へ出るなら、出ない所まで来る速さにする
// (外にいたら中へ戻る速さ)。箱が点より狭い軸は真ん中へ。剛体 (速さで動く) にも、Transform (位置を書く) にも使える。
inline Vec2 StayInside(Vec2 pos, Vec2 velocity, Vec2 lo, Vec2 hi, float dt) {
    if (!(dt > 0)) return velocity;
    auto axis = [&](float p, float v, float a, float b) {
        const float next = a <= b ? Math::Clamp(p + v * dt, a, b) : (a + b) * 0.5f;
        return (next - p) / dt;
    };
    return {axis(pos.x, velocity.x, lo.x, hi.x), axis(pos.y, velocity.y, lo.y, hi.y)};
}

// --- 2D: カメラ (簡易カメラ (2D)) ---------------------------------------------------------------------------------
// 遊び (デッドゾーン): 見る点 focus のまわりの箱 (大きさ zoneSize、幅・高さ) の中で target が動く間は focus を動かさず、
// 箱から出た分だけ focus を寄せる。zoneSize 0: いつも target。
inline Vec2 FollowDeadZone(Vec2 focus, Vec2 target, Vec2 zoneSize) {
    auto axis = [](float f, float t, float size) {
        const float half = std::max(size, 0.0f) * 0.5f;
        if (t > f + half) return t - half;
        if (t < f - half) return t + half;
        return f;
    };
    return {axis(focus.x, target.x, zoneSize.x), axis(focus.y, target.y, zoneSize.y)};
}
// 動ける範囲: カメラの真ん中 center を、見える範囲 (半分の大きさ halfExtent) が [lo, hi] の箱から出ない所に止める。
// 箱が見える範囲より狭い軸は、箱の真ん中に置く。
inline Vec2 ConfineCenter(Vec2 center, Vec2 halfExtent, Vec2 lo, Vec2 hi) {
    auto axis = [](float c, float half, float a, float b) {
        const float from = std::min(a, b) + half, to = std::max(a, b) - half;
        return from <= to ? Math::Clamp(c, from, to) : (a + b) * 0.5f;
    };
    return {axis(center.x, halfExtent.x, lo.x, hi.x), axis(center.y, halfExtent.y, lo.y, hi.y)};
}
// 先読みの向き (1 つの軸): 追う物がこのフレームに moved 動いた。minSpeed (m/s) より速ければその向き (+1 / -1)、
// そうでなければ今の向き (current) のまま (止まっても先読みが急に戻らない)。
inline float LeadSign(float current, float moved, float dt, float minSpeed) {
    if (!(dt > 0) || std::fabs(moved) / dt < minSpeed) return current;
    return moved > 0 ? 1.0f : -1.0f;
}

// --- 3D: 重力で上が変わるとき (星のまわりを歩く。docs/GRAVITY.md 3-c) -------------------------------------------------
// 上 (0, 1, 0) のときは、上の 2D の式 (CameraRelative・Forward …) と同じ答えになる。
// `v` を上 `up` (長さ 1) に垂直な面へ倒す (長さはそのまま。up と同じ向きの v: 0)。上が変わった後の歩く速さ。
inline Vec3 OnPlane(Vec3 v, Vec3 up) {
    const Vec3 flat = v - up * Dot(v, up);
    const float len = Length(flat);
    return len > 1e-6f ? flat * (Length(v) / len) : Vec3{0, 0, 0};
}
// 上が `from` から `to` へ回ったとき、`v` を同じだけ回す (一番小さい回転)。上に垂直な基準の前を、星の上で運ぶ。
inline Vec3 CarryAlong(Vec3 v, Vec3 from, Vec3 to) { return Quat::FromToRotation(from, to) * v; }
// 上 `up` に垂直な長さ 1 の前: `forward` を面に写す。潰れた (上と同じ向き) ら `fallback` を写す。それも潰れたら決まった向き。
inline Vec3 TangentForward(Vec3 forward, Vec3 up, Vec3 fallback) {
    for (const Vec3 v : {forward, fallback}) {
        const Vec3 flat = v - up * Dot(v, up);
        if (Length(flat) > 1e-4f) return Normalize(flat);
    }
    const Vec3 side = std::fabs(up.x) < 0.6f ? Vec3{1, 0, 0} : Vec3{0, 0, 1};
    return Normalize(Cross(side, up));
}
// 入力 (inX: 右 +、inY: 前 +) を、上 `up`・前 `forward` (上に垂直、長さ 1) の面の向きに。長さは 1 まで。
// up = (0, 1, 0)・forward = カメラのヨーの前 なら CameraRelative と同じ。
inline Vec3 PlaneRelative(float inX, float inY, Vec3 forward, Vec3 up) { return ClampLength(Cross(up, forward) * inX + forward * inY, 1.0f); }
// 上 `up` のまわりに、前 `forward` を `target` の向きへ最大 `maxDegrees` 回した前 (どちらも上に垂直として扱う)。
inline Vec3 TurnTowardsOnPlane(Vec3 forward, Vec3 target, Vec3 up, float maxDegrees) {
    const Vec3 f = TangentForward(forward, up, target), t = TangentForward(target, up, forward);
    const float angle = SignedAngle(f, t, up);
    const float step = Math::Clamp(angle, -std::max(maxDegrees, 0.0f), std::max(maxDegrees, 0.0f));
    return Normalize(Quat::AngleAxis(step, up) * f);
}
// 上 `up`・基準の前 `reference` (上に垂直) から、ヨーとピッチ (度。ピッチ + で下を向く) で見る向き (長さ 1)。
// up = (0, 1, 0)・reference = (0, 0, 1) なら Forward(yaw, pitch) と同じ。
inline Vec3 ForwardOnUp(Vec3 reference, Vec3 up, float yaw, float pitch) {
    const Vec3 f = Quat::AngleAxis(yaw, up) * TangentForward(reference, up, {0, 0, 1});
    return Normalize(Quat::AngleAxis(pitch, Cross(up, f)) * f);
}
// 遅れて追う点 (簡易カメラの「遅れの時間」と「離れてよい距離」): `pivot` を `target` へ遅れの時間 `time` で近づけ、まだ
// `maxDistance` (0: 上限なし) より離れていたら、その距離の所まで引き寄せる (速く動いても離れすぎない)。
inline Vec3 FollowWithin(Vec3 pivot, Vec3 target, float dt, float time, float maxDistance) {
    Vec3 p = Lerp(pivot, target, SmoothFactor(dt, time));
    const Vec3 lag = p - target;
    const float gap = Length(lag);  // (far は Windows のマクロ)
    if (maxDistance > 0 && gap > maxDistance) p = target + lag * (maxDistance / gap);
    return p;
}
// 遅れて回る上の向き (「上の向きを合わせる時間」と「ずれてよい角度」): `up` を `target` へ時間 `time` で回し (球面の補間)、
// まだ `maxDegrees` (0: 上限なし) よりずれていたら、その角度まで寄せる。どちらも長さ 1。
inline Vec3 TurnUpWithin(Vec3 up, Vec3 target, float dt, float time, float maxDegrees) {
    const float angle = Angle(up, target);
    if (!(angle > 1e-4f)) return target;
    float left = angle * (1.0f - SmoothFactor(dt, time));  // (残るずれ)
    if (maxDegrees > 0) left = std::min(left, maxDegrees);
    // target から up の方へ left だけ回した向き (up と target が反対向き: 決まった軸で)。
    Vec3 axis = Cross(target, up);
    if (Length(axis) < 1e-6f) axis = Cross(std::fabs(target.x) < 0.6f ? Vec3{1, 0, 0} : Vec3{0, 0, 1}, target);
    return Normalize(Quat::AngleAxis(left, axis) * target);
}
// 2D の遅れて回る角度 (簡易カメラ (2D) の回転。度): `angle` を `target` へ時間 `time` で回し (近い回り方で)、まだ `maxDegrees`
// (0: 上限なし) よりずれていたら、その角度まで寄せる。
inline float TurnAngleWithin(float angle, float target, float dt, float time, float maxDegrees) {
    float left = Math::DeltaAngle(target, angle) * (1.0f - SmoothFactor(dt, time));  // (target から見た残るずれ)
    if (maxDegrees > 0) left = Math::Clamp(left, -maxDegrees, maxDegrees);
    return target + left;
}

}  // namespace rm::easy
