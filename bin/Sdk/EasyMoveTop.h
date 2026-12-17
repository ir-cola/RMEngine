// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 簡易操作 × 2D)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 簡易移動 (2D 上から): ゼルダの見下ろしや東方のように上から見るゲームの動き (重力なし)。Transform 2D のエンティティに付ける。
//   剛体 (物理) があれば、その速さを決めて動かす (壁で止まる。剛体の「重力の倍率」は 0・「回転の固定 Z」はオンにする)
//   剛体が無ければ、Transform 2D の位置を直に動かす (壁は通り抜ける。弾をよけるゲームなど)
//   向き: 自由 / 8 方向 / 4 方向。低速 (押している間ゆっくり。当たりの印を見せる)。画面の中に留める
//
//   ほかのスクリプトから:
//     if (auto* move = self.Get<rm::easy_controls::EasyMoveTop>()) {
//         move->enabled = false;      // 止める (会話の間など)
//         bool slow = move->slow;     // 低速で動いている
//         rm::Vec2 v = move->velocity;  // 今の速さ (m/s)
//     }
#pragma once

#include "RM.h"
#include "RMEasy.h"

#include <string>

namespace rm::easy_controls {

RM_ENUM()
enum class EasyDirections2D {
    RM_ITEM(Label="自由") Free,
    RM_ITEM(Label="8 方向") Eight,
    RM_ITEM(Label="4 方向") Four,
};

RM_ENUM()
enum class EasyFacing2D {
    RM_ITEM(Label="向きを変えない") None,
    RM_ITEM(Label="左右反転") FlipX,
    RM_ITEM(Label="進む向きへ回す") Rotate,
};

RM_SCRIPT(Label="簡易移動 (2D 上から)")
struct EasyMoveTop {
    RM_PROPERTY(Edit, Label="入力で動かす", Tooltip="オフ: 入力で動かない (止まる)") bool enabled = true;
    RM_PROPERTY(Edit, Label="速さ (m/s)", Min=0, Max=100) float moveSpeed = 4.0f;
    RM_PROPERTY(Edit, Label="速くなるまで (秒)", Tooltip="止まっている所から一番速くなるまで。0: すぐ", Min=0, Max=10) float accelTime = 0.05f;
    RM_PROPERTY(Edit, Label="止まるまで (秒)", Tooltip="一番速い所から止まるまで。0: すぐ", Min=0, Max=10) float decelTime = 0.05f;
    RM_PROPERTY(Edit, Label="動ける向き", Tooltip="自由: スティックの向きのまま / 8 方向: 斜めも 45 度ずつ / 4 方向: 上下左右だけ") EasyDirections2D directions = EasyDirections2D::Free;
    RM_PROPERTY(Edit, Label="進む向きを向く", Tooltip="左右反転: 左へ進むと Transform 2D の大きさ X を - に / 進む向きへ回す: 右 (+X) を進む向きへ") EasyFacing2D facing = EasyFacing2D::FlipX;
    RM_PROPERTY(Edit, Label="低速", Tooltip="低速のアクションを押している間、ゆっくり動く (東方のように細かくよける)") bool slowMode = false;
    RM_PROPERTY(Edit, Label="低速の速さ (m/s)", Min=0, Max=100) float slowSpeed = 1.8f;
    RM_PROPERTY(Edit, Label="低速のときに見せる物", Tooltip="当たりの印など。低速の間だけ有効にする (空: 何もしない)") rm::EntityRef slowMarker;
    RM_PROPERTY(Edit, Label="画面の中に留める", Tooltip="今のゲームのカメラ (2D) に映る範囲から出ない") bool keepOnScreen = false;
    RM_PROPERTY(Edit, Label="画面の端からの余白 (m)", Tooltip="画面の中に留めるとき、端からこれだけ内側まで", Min=0, Max=100) float screenMargin = 0.3f;
    RM_PROPERTY(Edit, Label="左右のアクション", Tooltip="ゲームの設定の「入力」のアクションの名前") std::string moveXAction = "MoveX";
    RM_PROPERTY(Edit, Label="上下のアクション") std::string moveYAction = "MoveY";
    RM_PROPERTY(Edit, Label="低速のアクション", Tooltip="最初は Run (Shift・パッドの左スティックの押し込み)") std::string slowAction = "Run";

    RM_TRANSIENT() rm::Vec2 velocity;            // 今の速さ (m/s。ほかのスクリプトが読む)
    RM_TRANSIENT() bool slow = false;            // 低速で動いている
    RM_TRANSIENT() bool markerShown = false;     // 低速の印を有効にしてある
    RM_TRANSIENT() int how = -1;                 // 動かし方 (-1: まだ、0: 剛体、1: Transform 2D)
    RM_TRANSIENT() bool toldCharacter = false;   // キャラクターでは動かせないと知らせた

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::easy_controls
