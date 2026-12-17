// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 簡易操作 × 2D)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 簡易移動 (2D 横から): マリオのように横から見るゲームの動き。部品「キャラクター」(物理) を、入力のアクションで
// 歩かせ・走らせ・跳ばせる。位置は書かない (動かすのはいつも物理のキャラクター)。Transform 2D のエンティティに付ける
// (位置が足元)。
//   ジャンプ: 高さで書く・押す長さで高さが変わる・コヨーテタイム・先行入力・空中ジャンプ (2 段ジャンプ)
//   壁ジャンプ (オフ): 空中で壁に触れている間にジャンプで、壁と反対へ跳ぶ。壁に向けて押す間はゆっくり滑り落ちる
//   下 + ジャンプ: すり抜け床 (コライダーの「片側からだけ当たる」・すり抜け床のタイル) を下へ降りる
//   左右反転: 進む向きへ Transform 2D の大きさ X の符号を変える (絵も子も一緒に裏返る)
//   重力の場 (2D): 上はキャラクターの上 (重力の反対)。右へ歩く = 上の右へ (丸い星のまわりを一周できる)。壁も上から見て横
//
//   ほかのスクリプトから:
//     if (auto* move = self.Get<rm::easy_controls::EasyMoveSide>()) {
//         move->enabled = false;            // 止める (会話の間など。重力はそのまま)
//         bool onGround = move->grounded;   // 地面にいる
//         int facing = move->facing;        // +1: 右を向いている、-1: 左
//     }
#pragma once

#include "RM.h"
#include "RMEasy.h"

#include <string>

namespace rm::easy_controls {

RM_SCRIPT(Label="簡易移動 (2D 横から)")
struct EasyMoveSide {
    RM_PROPERTY(Edit, Label="入力で動かす", Tooltip="オフ: 入力で動かない (止まる。重力と動く床はそのまま)") bool enabled = true;
    RM_PROPERTY(Edit, Label="歩く速さ (m/s)", Min=0, Max=100) float walkSpeed = 5.0f;
    RM_PROPERTY(Edit, Label="走る速さ (m/s)", Tooltip="走るのアクションを押している間", Min=0, Max=100) float runSpeed = 8.0f;
    RM_PROPERTY(Edit, Label="速くなるまで (秒)", Tooltip="止まっている所から一番速くなるまで。0: すぐ", Min=0, Max=10) float accelTime = 0.1f;
    RM_PROPERTY(Edit, Label="止まるまで (秒)", Tooltip="一番速い所から止まるまで。0: すぐ", Min=0, Max=10) float decelTime = 0.08f;
    RM_PROPERTY(Edit, Label="空中で動かせる割合", Tooltip="0: 空中では向きも速さも変えられない 〜 1: 地面と同じ", Min=0, Max=1) float airControl = 0.8f;
    RM_PROPERTY(Edit, Label="ジャンプの高さ (m)", Tooltip="押し続けたときの高さ。速さではなく高さで (重力から速さを出す)。0: 跳ばない", Min=0, Max=100) float jumpHeight = 3.0f;
    RM_PROPERTY(Edit, Label="押す長さで高さが変わる", Tooltip="上っている途中でジャンプを離すと、そこから「早く離したときの高さ」だけ上って落ちる") bool variableJump = true;
    RM_PROPERTY(Edit, Label="早く離したときの高さ (m)", Tooltip="押してすぐ離したときに上る高さ", Min=0, Max=100) float minJumpHeight = 1.0f;
    RM_PROPERTY(Edit, Label="空中でのジャンプの回数", Tooltip="1: 2 段ジャンプ", Min=0, Max=10) int airJumps = 0;
    RM_PROPERTY(Edit, Label="コヨーテタイム (秒)", Tooltip="崖から落ちた直後も、地面のジャンプができる時間", Min=0, Max=2) float coyoteTime = 0.1f;
    RM_PROPERTY(Edit, Label="先行入力 (秒)", Tooltip="着く前に押したジャンプを覚えておく時間", Min=0, Max=2) float jumpBuffer = 0.1f;
    RM_PROPERTY(Edit, Label="壁ジャンプ", Tooltip="空中で壁に触れている間にジャンプで、壁と反対へ跳ぶ") bool wallJump = false;
    RM_PROPERTY(Edit, Label="壁から離れる速さ (m/s)", Tooltip="壁ジャンプで横へ跳ぶ速さ (上へはジャンプの高さ)", Min=0, Max=100) float wallJumpPush = 6.0f;
    RM_PROPERTY(Edit, Label="壁ジャンプの後に操作が効かない時間 (秒)", Tooltip="すぐ壁へ戻らないように。0: すぐ効く", Min=0, Max=2) float wallJumpLock = 0.15f;
    RM_PROPERTY(Edit, Label="壁で滑り落ちる速さ (m/s)", Tooltip="空中で壁に向けて押している間、これより速くは落ちない。0: ゆっくりにしない", Min=0, Max=100) float wallSlideSpeed = 2.0f;
    RM_PROPERTY(Edit, Label="下 + ジャンプで降りる", Tooltip="すり抜け床 (片側からだけ当たるコライダー・すり抜け床のタイル) の上で、下を押しながらジャンプで下へ降りる") bool dropThrough = true;
    RM_PROPERTY(Edit, Label="進む向きへ左右反転", Tooltip="左へ進むと Transform 2D の大きさ X を - にする (絵も子も一緒に裏返る)") bool faceMove = true;
    RM_PROPERTY(Edit, Label="動く床に乗る", Tooltip="足元の物の動きと一緒に動く。オフ: 動く床の上でもその場に残ろうとする") bool ridePlatforms = true;
    RM_PROPERTY(Edit, Label="左右のアクション", Tooltip="ゲームの設定の「入力」のアクションの名前") std::string moveXAction = "MoveX";
    RM_PROPERTY(Edit, Label="上下のアクション", Tooltip="下 + ジャンプで降りるときの「下」") std::string moveYAction = "MoveY";
    RM_PROPERTY(Edit, Label="ジャンプのアクション") std::string jumpAction = "Jump";
    RM_PROPERTY(Edit, Label="走るのアクション", Tooltip="空: 走らない") std::string runAction = "Run";

    RM_TRANSIENT() bool grounded = false;  // 地面にいる (ほかのスクリプトが読む)
    RM_TRANSIENT() float speed = 0;        // 今の横の速さ (m/s。向きは含めない)
    RM_TRANSIENT() int facing = 1;         // 向き (+1: 右、-1: 左)
    RM_TRANSIENT() int wall = 0;           // 触れている壁 (+1: 右、-1: 左、0: なし。壁ジャンプがオンで空中のとき)
    RM_TRANSIENT() float velocityX = 0;    // 入力で決めた横の速さ (m/s)
    RM_TRANSIENT() rm::easy::JumpState jump;
    RM_TRANSIENT() bool rising = false;    // 跳んで上っている (押す長さで高さ: まだ離していない)
    RM_TRANSIENT() float lockTime = 0;     // 壁ジャンプの後、操作が効かない残りの秒
    RM_TRANSIENT() bool toldNoCharacter = false;  // キャラクターの部品が無いと知らせた
    RM_TRANSIENT() bool toldGround = false;       // 最初に地面に立ったと知らせた

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::easy_controls
