// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// STG の弾: 速さのとおりに進み (曲がる弾も)、画面の外か時間で消える。自機の弾はタグ StgShot、敵の弾は StgBullet に
// なる (当たりは「STG のゲーム」が円と円で調べる)。撃つ側が Spawn の後に速さを決める:
//   if (auto* b = bullet.GetScript<rm::stg::StgBullet>()) b->velocity = rm::stg::FromDegrees(-90, 3);
#pragma once

#include "RM.h"

namespace rm::stg {

RM_SCRIPT(Label="STG の弾")
struct StgBullet {
    RM_PROPERTY(Edit, Label="速さ (m/s)", Tooltip="向きと速さ。撃つ側が決めます") rm::Vec2 velocity{0, 5};
    RM_PROPERTY(Edit, Label="曲がる (度/秒)", Tooltip="速さの向きを 1 秒にこれだけ回します (左回りが +)。0: 真っすぐ", Min=-3600, Max=3600) float turn = 0;
    RM_PROPERTY(Edit, Label="当たりの半径 (m)", Min=0, Max=10) float radius = 0.08f;
    RM_PROPERTY(Edit, Label="自機の弾", Tooltip="オン: 敵に当たる (タグ StgShot) / オフ: 自機に当たる (タグ StgBullet)") bool fromPlayer = false;
    RM_PROPERTY(Edit, Label="威力", Min=0, Max=10000) int damage = 1;
    RM_PROPERTY(Edit, Label="消えるまで (秒)", Min=0, Max=600) float life = 8;
    RM_PROPERTY(Edit, Label="進む向きを向く", Tooltip="Transform 2D の右 (+X) を進む向きへ回します") bool faceVelocity = true;

    RM_TRANSIENT() float time = 0;  // 出てからの秒

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::stg
