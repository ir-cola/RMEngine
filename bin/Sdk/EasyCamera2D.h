// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 簡易操作 × 2D)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 簡易カメラ (2D): ゲームのカメラ (部品「カメラ (2D)」のあるエンティティ) に付ける。
//   追う: 追う物を追う。遊び (この箱の中で動く間はカメラが動かない)・先読み (進む向きの先を多く映す)・
//         なめらかさ・横だけ / 縦だけ追う
//   固定: 動かない (東方のように画面が動かないゲーム)
//   動ける範囲: 画面の端が、この四角 (左下・右上) の外を映さない (ステージの端で止まる)
//   重力の場 (2D): 追う物が 点・線・面・外へ の場にいる間は、カメラが追う物の回転 (キャラクターなら上) へ遅れて回る。
//         ずらし・遊び・先読みもカメラの向きで (丸い星のまわりを歩くとき、足元がいつも画面の下)
// 追う物が空なら、自分の親。追う間はカメラは親から外れて、ワールドで動く (親が裏返っても一緒に回らない)。
#pragma once

#include "RM.h"
#include "RMEasy.h"

namespace rm::easy_controls {

RM_ENUM()
enum class EasyCamera2DKind {
    RM_ITEM(Label="追う") Follow,
    RM_ITEM(Label="固定") Fixed,
};

RM_SCRIPT(Label="簡易カメラ (2D)")
struct EasyCamera2D {
    RM_PROPERTY(Edit, Label="種類") EasyCamera2DKind kind = EasyCamera2DKind::Follow;
    RM_PROPERTY(Edit, Label="追う物", Tooltip="空: 自分の親") rm::EntityRef target;
    RM_PROPERTY(Edit, Label="ずらし (m)", Tooltip="追う物の位置 (足元) から、映す真ん中まで") rm::Vec2 offset{0, 1};
    RM_PROPERTY(Edit, Label="遊び (幅・高さ m)", Tooltip="追う物がこの箱の中で動く間はカメラが動かない。0: いつもぴったり追う", Min=0, Max=1000) rm::Vec2 deadZone{1, 2};
    RM_PROPERTY(Edit, Label="先読み (横・縦 m)", Tooltip="追う物が進む向きの先を、これだけ多く映す", Min=0, Max=100) rm::Vec2 lookAhead{2, 0};
    RM_PROPERTY(Edit, Label="先読みが動く時間 (秒)", Tooltip="向きを変えたとき、先読みが反対へ移るまでの遅れ", Min=0, Max=10) float lookAheadTime = 0.5f;
    RM_PROPERTY(Edit, Label="なめらかさ (秒)", Tooltip="追う遅れ。0: ぴったり", Min=0, Max=5) float smoothing = 0.12f;
    RM_PROPERTY(Edit, Label="上の向きを合わせる時間 (秒)", Tooltip="追う物が重力の場 (点・線・面・外へ) にいる間、カメラの回転が追う物の回転に追いつく遅れ。0: すぐ", Min=0, Max=10)
    float upTime = 0.5f;
    RM_PROPERTY(Edit, Label="ずれてよい角度 (度)", Tooltip="遅れて回るカメラが、合わせたい回転からこれより離れない。0: 上限なし", Min=0, Max=180)
    float maxUpAngle = 45.0f;
    RM_PROPERTY(Edit, Label="横に追う") bool followX = true;
    RM_PROPERTY(Edit, Label="縦に追う", Tooltip="オフ: 高さは最初のまま (横スクロールのゲームで、跳んでも画面が上下しない)") bool followY = true;
    RM_PROPERTY(Edit, Label="動ける範囲を使う", Tooltip="画面の端が、下の四角の外を映さない") bool useBounds = false;
    RM_PROPERTY(Edit, Label="動ける範囲の左下 (m)") rm::Vec2 boundsMin{-20, -10};
    RM_PROPERTY(Edit, Label="動ける範囲の右上 (m)") rm::Vec2 boundsMax{20, 10};

    RM_TRANSIENT() RmEntityId following = 0;  // 追っている物 (BeginPlay で決める)
    RM_TRANSIENT() rm::Vec2 focus{0, 0};      // 遊びの真ん中 (カメラが向かう点)
    RM_TRANSIENT() rm::Vec2 center{0, 0};     // 今のカメラの真ん中 (なめらかに focus を追う)
    RM_TRANSIENT() rm::Vec2 lead{0, 0};       // 今の先読みの分
    RM_TRANSIENT() rm::Vec2 leadSign{1, 0};   // 先読みの向き (+1 / -1。0: その軸は先読みしない)
    RM_TRANSIENT() rm::Vec2 lastTarget{0, 0}; // 前のフレームの追う点
    RM_TRANSIENT() rm::Vec2 start{0, 0};      // Play の始めのカメラの場所 (追わない軸はそのまま)
    RM_TRANSIENT() float angle = 0;           // 重力の場で回したカメラの角度 (度。Play の始めの回転に足す)
    RM_TRANSIENT() float startAngle = 0;      // Play の始めのカメラの回転
    RM_TRANSIENT() bool placed = false;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::easy_controls
