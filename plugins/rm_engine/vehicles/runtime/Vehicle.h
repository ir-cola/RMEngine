#pragma once
// 乗り物 - 部品「乗り物」(docs/VEHICLES.md・設計 docs/NEXT_DESIGN.md 13-6)。剛体 (動き方「動く」) とコライダーの付いた物に付ける。
//
//   車      Jolt の VehicleConstraint + WheeledVehicleController: タイヤ (位置・大きさ・ハンドル・駆動)・サスペンション・
//           エンジン (トルクと回転数)・ギア (自動 / 手で)・デフ・ブレーキ・横転しにくさ (アンチロールバー)
//
// 向きは乗り物から見て: 前 = +Z、上 = +Y、右 = +X (Transform と同じ)。位置は m で、Transform の大きさは掛けない。
// 運転は保存しない値 (forward ...) に入れる: スクリプトの rm::Vehicle::SetInput (sdk/RMVehicle.h) か、テンプレートの
// スクリプト「乗り物の操作」(scripts/VehicleDrive) がアクションから入れる。今の様子 (回転数・ギア・速さ) はシステムが書く。
// 純粋なデータ - 乗り物の世界 (VehicleWorld.h) がこれから Jolt の拘束を作る。

#include "base/Math.h"
#include "base/Ref.h"
#include "core/reflect/Reflect.h"

#include <vector>

namespace rm::vehicles {

RM_ENUM(Label="乗り物の種類")
enum class VehicleKind {
    RM_ITEM(Label="車") Car,
    RM_ITEM(Label="バイク") Motorcycle,  // 2026-12-11 (段階 ②)
};

RM_ENUM(Label="ギア")
enum class GearMode {
    RM_ITEM(Label="自動") Auto,
    RM_ITEM(Label="手で替える") Manual,
};

RM_STRUCT(Label="タイヤ")
struct VehicleWheel {
    RM_PROPERTY(Edit, Label="位置", Tooltip="乗り物から見た、サスペンションが伸びきった時のタイヤの中心 (m。止まると重さで少し沈みます)")
    Vec3 position{0, 0, 0};
    RM_PROPERTY(Edit, Label="半径 (m)", Min=0.01, Max=100) float radius = 0.35f;
    RM_PROPERTY(Edit, Label="幅 (m)", Min=0.01, Max=100) float width = 0.25f;
    RM_PROPERTY(Edit, Label="ハンドルで向きが変わる") bool steer = false;
    RM_PROPERTY(Edit, Label="エンジンで回る") bool drive = true;
    RM_PROPERTY(Edit, Label="ハンドブレーキが効く") bool handBrake = false;
    RM_PROPERTY(Edit, Label="見た目", Tooltip="タイヤの位置と回りを写す物 (乗り物の子の円柱など。軸が Y の形)。空: 写さない") EntityRef look;
};

RM_STRUCT(Label="乗り物")
struct Vehicle {
    RM_PROPERTY(Edit, Label="種類", Tooltip="車: 4 つ (いくつでも) のタイヤで走る / バイク: 前と後ろの 2 つのタイヤで、曲がるときに内へ倒れる (止まっていても倒れない)。種類を変えると、初めのままの欄はその種類の初めの値になります") VehicleKind kind = VehicleKind::Car;

    // --- タイヤとサスペンション -------------------------------------------------------------------------
    RM_PROPERTY(Edit, Label="タイヤ", Tooltip="乗り物から見た位置で。左右の同じ前後の位置のタイヤは 1 組 (デフ・横転しにくさ) になります")
    std::vector<VehicleWheel> wheels{
        {.position = {-0.8f, -0.25f, 1.3f}, .steer = true, .drive = true},
        {.position = {0.8f, -0.25f, 1.3f}, .steer = true, .drive = true},
        {.position = {-0.8f, -0.25f, -1.3f}, .drive = true, .handBrake = true},
        {.position = {0.8f, -0.25f, -1.3f}, .drive = true, .handBrake = true},
    };
    RM_PROPERTY(Edit, Label="ハンドルの角度 (度)", Tooltip="ハンドルをいっぱいに切った時のタイヤの向き", Min=0, Max=89) float maxSteerAngle = 30;
    RM_PROPERTY(Edit, Label="サスペンションの長さ (m)", Tooltip="付け根からタイヤの中心まで (伸びきった時)", Min=0.01, Max=10) float suspensionLength = 0.3f;
    RM_PROPERTY(Edit, Label="縮める幅 (m)", Tooltip="サスペンションが縮める長さ (長さより短く)", Min=0, Max=10) float suspensionTravel = 0.2f;
    RM_PROPERTY(Edit, Label="サスペンションの硬さ (Hz)", Tooltip="1 秒に揺れる回数。大きいほど硬い", Min=0.1, Max=20) float suspensionFrequency = 1.5f;
    RM_PROPERTY(Edit, Label="サスペンションの減衰", Tooltip="揺れの止まりやすさ。0: ずっと揺れる 〜 1: すぐ止まる", Min=0, Max=1) float suspensionDamping = 0.5f;
    RM_PROPERTY(Edit, Label="キャスター角 (度)", Tooltip="ハンドルで向きが変わるタイヤのサスペンション (フォーク) を後ろへ寝かせる角度。まっすぐ走りやすくなる", Min=0, Max=60, ShowIf="kind=Motorcycle")
    float caster = 30;
    RM_PROPERTY(Edit, Label="倒れる角度の上限 (度)", Tooltip="曲がるときに内へ倒れる角度の上限", Min=0, Max=80, ShowIf="kind=Motorcycle") float maxLean = 45;
    RM_PROPERTY(Edit, Label="タイヤのグリップ", Tooltip="タイヤの滑りにくさの倍率 (地面の剛体の摩擦も掛かります)", Min=0, Max=10) float tireGrip = 1;

    // --- エンジンとギア -----------------------------------------------------------------------------------
    RM_PROPERTY(Edit, Label="エンジンのトルク (N·m)", Min=0, Max=1000000) float engineTorque = 500;
    RM_PROPERTY(Edit, Label="一番低い回転数", Tooltip="アイドリング (rpm)", Min=0, Max=100000) float minRpm = 1000;
    RM_PROPERTY(Edit, Label="一番高い回転数", Tooltip="rpm", Min=1, Max=100000) float maxRpm = 6000;
    RM_PROPERTY(Edit, Label="ギア", Tooltip="自動: 回転数でギアを替える / 手で替える: スクリプトの rm::Vehicle::SetGear で") GearMode gearMode = GearMode::Auto;
    RM_PROPERTY(Edit, Label="ギア比", Tooltip="1 速から順に (大きいほど力が強く遅い)") std::vector<float> gearRatios{2.66f, 1.78f, 1.3f, 1.0f, 0.74f};
    RM_PROPERTY(Edit, Label="バックのギア比", Min=0.01, Max=100) float reverseRatio = 2.9f;
    RM_PROPERTY(Edit, Label="上げる回転数", Tooltip="自動: この回転数を超えると 1 つ上のギアへ", Min=1, Max=100000, ShowIf="gearMode=Auto") float shiftUpRpm = 4000;
    RM_PROPERTY(Edit, Label="下げる回転数", Tooltip="自動: この回転数より下がると 1 つ下のギアへ", Min=0, Max=100000, ShowIf="gearMode=Auto") float shiftDownRpm = 2000;
    RM_PROPERTY(Edit, Label="デフの比", Tooltip="ギアの後ろからタイヤまでの減速 (大きいほど力が強く遅い)", Min=0.01, Max=100) float differentialRatio = 3.42f;

    // --- ブレーキと姿勢 -----------------------------------------------------------------------------------
    RM_PROPERTY(Edit, Label="ブレーキの強さ (N·m)", Tooltip="1 つのタイヤにかかるトルク", Min=0, Max=1000000) float brakeTorque = 1500;
    RM_PROPERTY(Edit, Label="ハンドブレーキの強さ (N·m)", Tooltip="「ハンドブレーキが効く」タイヤにだけ", Min=0, Max=1000000) float handBrakeTorque = 4000;
    RM_PROPERTY(Edit, Label="横転しにくさ (N/m)", Tooltip="左右の組のタイヤの沈みをそろえる強さ (アンチロールバー)。0: なし", Min=0, Max=1000000) float antiRoll = 1000;
    RM_PROPERTY(Edit, Label="重心を下げる (m)", Tooltip="重心をコライダーの中心からこれだけ下げます (ひっくり返りにくい)", Min=-100, Max=100) float centerOfMassDrop = 0.3f;
    RM_PROPERTY(Edit, Label="傾きの上限 (度)", Tooltip="上向きからこれより傾かない (ひっくり返らない)。180: 制限なし", Min=1, Max=180) float maxTilt = 180;

    // --- 運転 (保存しない。rm::Vehicle::SetInput か「乗り物の操作」が入れる) -------------------------------
    RM_TRANSIENT() float forward = 0;    // -1..1: アクセル (+) / バック (-)。走っている向きと逆に押すとブレーキ
    RM_TRANSIENT() float right = 0;      // -1..1: ハンドル (+: 右)
    RM_TRANSIENT() float brake = 0;      // 0..1
    RM_TRANSIENT() float handBrake = 0;  // 0..1
    RM_TRANSIENT() int wantGear = 0;     // 手で替える: 入れたいギア (1.. 前・-1 バック・0 ニュートラル)
    RM_TRANSIENT() float lastForward = 0;  // (前の向きの入力。逆に押したらブレーキにする: PedalsFor)
    // --- 今の様子 (システムが書く。rm::Vehicle::State) ---
    RM_TRANSIENT() float rpm = 0;
    RM_TRANSIENT() int gear = 0;
    RM_TRANSIENT() float speed = 0;      // 前向きの速さ (m/s。バックは -)
    RM_TRANSIENT() int wheelsOnGround = 0;
    RM_TRANSIENT() bool running = false;  // 物理の中に乗り物がある (剛体・コライダー・タイヤがそろった)
};

}  // namespace rm::vehicles
