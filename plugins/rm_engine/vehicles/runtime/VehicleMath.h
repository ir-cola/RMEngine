#pragma once
// 乗り物 - 純粋な計算 (Jolt も描画も知らない。tests/TestVehicles.cpp)。
//
//   PedalsFor     運転の入力 (前後・ブレーキ) を、走っている向きに合わせる: 前へ走っている時に後ろへ押すとブレーキ
//   AxlesOf       タイヤを左右の組 (車軸) に分ける: デフ (エンジンの力を左右へ分ける) と横転しにくさ (アンチロールバー)
//   DefaultsOf / SwitchKind  種類ごとの初めの値・インスペクターで種類を変えた時に初めのままの欄を新しい種類の値に
//   SuspensionDirection / MountOf  サスペンションの向き (バイクのキャスター角) と付け根 (物理とシーンビューの線が同じ式を使う)
//   FlightOf      飛行機に毎刻み加える力と回す速さの変わり方 (推力・揚力・抗力・舵。遊びやすい / 本物に近い)

#include "base/Math.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"

#include <span>
#include <vector>

namespace rm::vehicles {

struct Pedals {
    float forward = 0;  // -1..1: エンジンへ (+: 前へ、-: バック)
    float brake = 0;    // 0..1
};

// `forward` (-1..1) と `brake` (0..1) の入力を、前向きの速さ `speed` (m/s) に合わせる。`lastForward`: 前に効かせた
// 前後の入力 (乗り物ごとに持つ。初めは 0)。走っている向きと逆に押したら、ほぼ止まるまではブレーキにする (止まったらバック /
// 前へ。Jolt の見本と同じ決まり)。
Pedals PedalsFor(float forward, float brake, float speed, float& lastForward);

// 左右の組 (車軸)。left / right: タイヤの番号 (-1: その側に無い)。左 = 乗り物から見て -X。
struct Axle {
    int left = -1;
    int right = -1;
};
// タイヤの位置 (乗り物から見た) を、前後の位置 (Z) が `tolerance` 以内で左右に分かれるもの同士の組にする。組にならない
// タイヤ (真ん中のタイヤ・バイク) は片側だけの組。前から順 (Z の大きい順)。
std::vector<Axle> AxlesOf(std::span<const Vec3> positions, float tolerance = 0.1f);

// 種類 `kind` の初めの値 (部品の既定の値は車のもの)。
Vehicle DefaultsOf(VehicleKind kind);
// インスペクターで種類を変えた (`before` -> `after`): 前の種類の初めの値のままの欄を、新しい種類の初めの値にする
// (自分で変えた欄はそのまま。種類が同じなら何もしない)。
void SwitchKind(const Vehicle& before, Vehicle& after);

// サスペンションが伸びる向き (乗り物から見た、長さ 1)。真下。バイクのハンドルで向きが変わるタイヤは、キャスター角だけ
// 前 (+Z) へ傾ける (下の端が前: フォーク)。
Vec3 SuspensionDirection(const Vehicle& v, const VehicleWheel& w);
// サスペンションの付け根 (乗り物から見た): タイヤの中心 (伸びきった時) から、伸びる向きの逆へ長さだけ。
Vec3 MountOf(const Vehicle& v, const VehicleWheel& w);

// 飛行機の今の様子 (どれも乗り物から見た向き: +X 右・+Y 上・+Z 前)。
struct FlightState {
    Vec3 velocity;         // 速さ (m/s)
    Vec3 angularVelocity;  // 回る速さ (rad/s。Jolt と同じ向き: +X で機首が下がる・+Y で右を向く・+Z で左へ傾く)
    Vec3 up{0, 1, 0};      // 世界の上 (長さ 1)
    float mass = 1;        // kg
    float gravity = 9.81f; // 重さの加速度の大きさ (m/s²。重力の倍率も掛けたもの)
    bool landed = false;   // 着地している: タイヤ (脚) が地面に触れてから、機首を上げるまで (遊びやすい: 浮かせない。2026-12-17)
};
// 加えるもの (乗り物から見た向き)。
struct FlightPush {
    Vec3 force;         // N (重力は物理が別に加える)
    Vec3 angularAccel;  // rad/s² (回す力は、物の慣性を掛けて加える)
};
// 部品の値と入力 (throttle・pitch・roll・yaw) から、1 刻みに加える力と角加速度。空気の密度は 1.225 kg/m³。
FlightPush FlightOf(const Vehicle& v, const FlightState& s);

}  // namespace rm::vehicles
