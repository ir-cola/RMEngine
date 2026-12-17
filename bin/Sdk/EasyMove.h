// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 簡易操作 × 3D)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 簡易移動 (3D): 部品「キャラクター」(物理) を、入力のアクションで歩かせ・走らせ・跳ばせる。位置は書かない
// (動かすのはいつも物理のキャラクター)。カメラの向きに合わせて進み、進む向きへ回る。
// 重力の場 (物理) で上が傾くと (星のまわり)、前を上に垂直な面に写して歩く (docs/GRAVITY.md 3-c)。
//
//   ほかのスクリプトから:
//     if (auto* move = self.Get<rm::easy_controls::EasyMove>()) {
//         move->enabled = false;            // 止める (会話の間など。重力はそのまま)
//         bool onGround = move->grounded;   // 地面にいる
//         float speed = move->speed;        // 今の水平の速さ (m/s)
//     }
#pragma once

#include "RM.h"
#include "RMEasy.h"

#include <string>

namespace rm::easy_controls {

RM_SCRIPT(Label="簡易移動")
struct EasyMove {
    RM_PROPERTY(Edit, Label="入力で動かす", Tooltip="オフ: 入力で動かない (止まる。重力と動く床はそのまま)") bool enabled = true;
    RM_PROPERTY(Edit, Label="歩く速さ (m/s)", Min=0, Max=100) float walkSpeed = 4.0f;
    RM_PROPERTY(Edit, Label="走る速さ (m/s)", Tooltip="走るのアクションを押している間", Min=0, Max=100) float runSpeed = 7.0f;
    RM_PROPERTY(Edit, Label="速くなるまで (秒)", Tooltip="止まっている所から一番速くなるまで。0: すぐ", Min=0, Max=10) float accelTime = 0.1f;
    RM_PROPERTY(Edit, Label="止まるまで (秒)", Tooltip="一番速い所から止まるまで。0: すぐ", Min=0, Max=10) float decelTime = 0.08f;
    RM_PROPERTY(Edit, Label="空中で動かせる割合", Tooltip="0: 空中では向きも速さも変えられない 〜 1: 地面と同じ", Min=0, Max=1) float airControl = 0.5f;
    RM_PROPERTY(Edit, Label="ジャンプの高さ (m)", Tooltip="速さではなく高さで (重力から速さを出す)。0: 跳ばない", Min=0, Max=100) float jumpHeight = 1.2f;
    RM_PROPERTY(Edit, Label="空中でのジャンプの回数", Tooltip="1: 2 段ジャンプ", Min=0, Max=10) int airJumps = 0;
    RM_PROPERTY(Edit, Label="コヨーテタイム (秒)", Tooltip="崖から落ちた直後も、地面のジャンプができる時間", Min=0, Max=2) float coyoteTime = 0.1f;
    RM_PROPERTY(Edit, Label="先行入力 (秒)", Tooltip="着く前に押したジャンプを覚えておく時間", Min=0, Max=2) float jumpBuffer = 0.1f;
    RM_PROPERTY(Edit, Label="カメラの向きに合わせる", Tooltip="前 = 今のゲームのカメラの向き (水平だけ)。オフ: ワールドの +Z が前") bool cameraRelative = true;
    RM_PROPERTY(Edit, Label="進む向きへ回る速さ (度/秒)", Tooltip="0: 回らない", Min=0, Max=10000) float turnSpeed = 720.0f;
    RM_PROPERTY(Edit, Label="動く床に乗る", Tooltip="足元の物の動きと一緒に動く。オフ: 動く床の上でもその場に残ろうとする") bool ridePlatforms = true;
    RM_PROPERTY(Edit, Label="左右のアクション", Tooltip="ゲームの設定の「入力」のアクションの名前") std::string moveXAction = "MoveX";
    RM_PROPERTY(Edit, Label="前後のアクション") std::string moveYAction = "MoveY";
    RM_PROPERTY(Edit, Label="ジャンプのアクション") std::string jumpAction = "Jump";
    RM_PROPERTY(Edit, Label="走るのアクション", Tooltip="空: 走らない") std::string runAction = "Run";

    RM_TRANSIENT() bool grounded = false;  // 地面にいる (ほかのスクリプトが読む)
    RM_TRANSIENT() float speed = 0;        // 今の水平の速さ (m/s)
    RM_TRANSIENT() rm::Vec3 velocity;          // 入力で決めた水平の速さ (キャラクターの上に垂直な面の中)
    RM_TRANSIENT() rm::Vec3 moveRef{0, 0, 1};  // カメラが無いときの前 (上が傾くと一緒に運ぶ: 星の上でまっすぐ進む)
    RM_TRANSIENT() rm::Vec3 lastUp{0, 1, 0};   // 前のフレームのキャラクターの上
    RM_TRANSIENT() rm::easy::JumpState jump;
    RM_TRANSIENT() rm::easy::FirstPersonLink firstPersonLink;  // 一人称のカメラが知らせてきた向き (RMEasy.h)
    RM_TRANSIENT() bool toldNoCharacter = false;  // キャラクターの部品が無いと知らせた
    RM_TRANSIENT() bool toldGround = false;       // 最初に地面に立ったと知らせた

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
    void OnEvent(rm::Entity self, const rm::Event& e);
};

}  // namespace rm::easy_controls
