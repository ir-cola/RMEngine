// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 簡易操作 × 3D)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 簡易カメラ (3D): ゲームのカメラ (部品「カメラ」のあるエンティティ) に付ける。
//   FPS: 追う物の目の位置から、マウス (と右スティック) で見回す。体はカメラと同じ向きを向く (簡易移動)
//   TPS: 追う物の後ろから。壁があればその手前に寄る (物理の球を投げる)
//   固定: 動かない。「固定でも追う物を見る」なら、追う物の方を向き続ける
// 追う物が空なら、自分の親。Play の間はカメラは親から外れて、ワールドで動く (親が回っても揺れない)。
// FPS と TPS ではカーソルを隠して窓に閉じ込める (エディターの Play は Esc で放す。ゲームビューをクリックで戻る)。
// 重力の場 (物理) で、追う物が向き以外の場 (点・線・面・外へ) に引かれている間は、カメラの上を追う物の上へ遅れて回す
// (星のまわりを歩く。docs/GRAVITY.md 3-c)。そのほかは世界の上 (+Y)。
#pragma once

#include "RM.h"
#include "RMEasy.h"

#include <string>

namespace rm::easy_controls {

RM_ENUM()
enum class EasyCameraKind {
    RM_ITEM(Label="FPS (目の位置から)") FirstPerson,
    RM_ITEM(Label="TPS (後ろから)") ThirdPerson,
    RM_ITEM(Label="固定") Fixed,
};

RM_SCRIPT(Label="簡易カメラ")
struct EasyCamera {
    RM_PROPERTY(Edit, Label="種類") EasyCameraKind kind = EasyCameraKind::ThirdPerson;
    RM_PROPERTY(Edit, Label="追う物", Tooltip="空: 自分の親") rm::EntityRef target;
    RM_PROPERTY(Edit, Label="距離 (m)", Tooltip="TPS: 追う物からカメラまで", Min=0, Max=1000) float distance = 4.0f;
    RM_PROPERTY(Edit, Label="高さ (m)", Tooltip="追う物の足元から、目 (FPS) / 見る点 (TPS・固定) まで", Min=-100, Max=100) float height = 1.6f;
    RM_PROPERTY(Edit, Label="マウスの感度", Tooltip="マウスを 1 動かしたときに回る角度 (度)", Min=0, Max=10) float sensitivity = 0.15f;
    RM_PROPERTY(Edit, Label="スティックで回る速さ (度/秒)", Tooltip="アクション LookX / LookY (パッドの右スティック)", Min=0, Max=2000) float stickSpeed = 180.0f;
    RM_PROPERTY(Edit, Label="見上げる角度の上限 (度)", Min=0, Max=89) float lookUp = 70.0f;
    RM_PROPERTY(Edit, Label="見下ろす角度の上限 (度)", Min=0, Max=89) float lookDown = 70.0f;
    RM_PROPERTY(Edit, Label="上下を反転") bool invertY = false;
    RM_PROPERTY(Edit, Label="壁に埋まらない", Tooltip="TPS: 追う物からカメラへ球を投げ、当たったらその手前に寄る (物理が要る)") bool avoidWalls = true;
    RM_PROPERTY(Edit, Label="遅れの時間 (秒)", Tooltip="TPS・固定で位置を追う遅れ。0: ぴったり", Min=0, Max=5) float smoothing = 0.05f;
    RM_PROPERTY(Edit, Label="離れてよい距離 (m)", Tooltip="TPS: 遅れて追う点が、追う物からこれより離れない (速く動いても)。0: 上限なし", Min=0, Max=1000)
    float maxLag = 2.0f;
    RM_PROPERTY(Edit, Label="上の向きを合わせる時間 (秒)", Tooltip="FPS・TPS: 重力の場で上が変わったとき、カメラの上が追いつく遅れ。0: すぐ", Min=0, Max=10)
    float upTime = 0.5f;
    RM_PROPERTY(Edit, Label="ずれてよい角度 (度)", Tooltip="FPS・TPS: 遅れて回るカメラの上が、合わせたい上からこれより離れない。0: 上限なし", Min=0, Max=180)
    float maxUpAngle = 45.0f;
    RM_PROPERTY(Edit, Label="カーソルを固定する", Tooltip="FPS・TPS: カーソルを隠して窓に閉じ込める。オフ: 右ボタンを押している間だけマウスで回す") bool lockCursor = true;
    RM_PROPERTY(Edit, Label="固定でも追う物を見る") bool fixedLooksAt = true;
    RM_PROPERTY(Edit, Label="左右に見るアクション") std::string lookXAction = "LookX";
    RM_PROPERTY(Edit, Label="上下に見るアクション") std::string lookYAction = "LookY";

    RM_TRANSIENT() float yaw = 0;              // 今の向き (度。FPS では追う物にイベントで知らせる: RMEasy.h の kFirstPersonEvent)
    RM_TRANSIENT() float pitch = 0;
    RM_TRANSIENT() RmEntityId following = 0;   // 追っている物 (BeginPlay で決める)
    RM_TRANSIENT() rm::Vec3 pivot{0, 0, 0};    // なめらかに追う点
    RM_TRANSIENT() bool placed = false;        // pivot を置いた
    RM_TRANSIENT() rm::Vec3 up{0, 1, 0};       // 今のカメラの上 (重力の場で遅れて回る)
    RM_TRANSIENT() rm::Vec3 reference{0, 0, 1};  // ヨー 0 の前 (上に垂直。上が回るぶん一緒に運ぶ)

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
    void EndPlay(rm::Entity self);
};

}  // namespace rm::easy_controls
