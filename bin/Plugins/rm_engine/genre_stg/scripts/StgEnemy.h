// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// STG の敵: 動き方 (真っすぐ・揺れながら・止まって撃って去る) と撃ち方 (自機を狙う・扇・輪) を欄で選ぶ。体力が 0 に
// なると「STG のゲーム」が得点・爆発・アイテムを出して消す (タグ StgEnemy。当たりは円)。ボスもこれで体力を持つ。
//   ほかのスクリプトから: if (auto* e = enemy.GetScript<rm::stg::StgEnemy>()) e->Damage(enemy, 5);
#pragma once

#include "RM.h"

namespace rm::stg {

RM_ENUM()
enum class StgMove {
    RM_ITEM(Label="真っすぐ") Straight,
    RM_ITEM(Label="揺れながら") Wave,
    RM_ITEM(Label="止まって撃って去る") StopAndGo,
    RM_ITEM(Label="動かない") None,
};

RM_ENUM()
enum class StgFire {
    RM_ITEM(Label="撃たない") None,
    RM_ITEM(Label="自機を狙う") Aimed,
    RM_ITEM(Label="扇 (自機へ)") Fan,
    RM_ITEM(Label="輪") Ring,
};

RM_SCRIPT(Label="STG の敵")
struct StgEnemy {
    RM_PROPERTY(Edit, Label="体力", Min=1, Max=1000000) int hp = 3;
    RM_PROPERTY(Edit, Label="当たりの半径 (m)", Min=0, Max=100) float radius = 0.35f;
    RM_PROPERTY(Edit, Label="得点", Min=0, Max=100000000) int score = 100;
    RM_PROPERTY(Edit, Label="動き方") StgMove move = StgMove::Straight;
    RM_PROPERTY(Edit, Label="速さ (m/s)", Tooltip="真っすぐ・揺れながら: この速さで進む / 止まって撃って去る: 止まった後に去る速さ") rm::Vec2 velocity{0, -2};
    RM_PROPERTY(Edit, Label="揺れの幅 (m)", Min=0, Max=100) float waveWidth = 1.2f;
    RM_PROPERTY(Edit, Label="揺れの速さ (往復/秒)", Min=0, Max=100) float waveSpeed = 0.5f;
    RM_PROPERTY(Edit, Label="止まる高さ (m)", Tooltip="止まって撃って去る: 上から降りてきて、この Y で止まる", Min=-1000, Max=1000) float stopY = 2.5f;
    RM_PROPERTY(Edit, Label="降りる速さ (m/s)", Min=0, Max=100) float enterSpeed = 2.5f;
    RM_PROPERTY(Edit, Label="止まる時間 (秒)", Min=0, Max=600) float stopTime = 3;
    RM_PROPERTY(Edit, Label="撃ち方") StgFire fire = StgFire::Aimed;
    RM_PROPERTY(Edit, Label="弾", Tooltip="撃つ弾の Prefab (STG の弾の付いた物)") rm::PrefabRef bullet;
    RM_PROPERTY(Edit, Label="弾の速さ (m/s)", Min=0, Max=100) float bulletSpeed = 3;
    RM_PROPERTY(Edit, Label="弾の数", Tooltip="扇と輪の本数", Min=1, Max=360) int bulletCount = 5;
    RM_PROPERTY(Edit, Label="扇の幅 (度)", Min=0, Max=360) float spread = 50;
    RM_PROPERTY(Edit, Label="輪を回す (度/回)", Tooltip="輪を撃つたびに、向きをこれだけずらす (渦のように)", Min=-360, Max=360) float ringTurn = 0;
    RM_PROPERTY(Edit, Label="撃つ間 (秒)", Min=0.02, Max=600) float fireInterval = 1.5f;
    RM_PROPERTY(Edit, Label="最初に撃つまで (秒)", Min=0, Max=600) float firstDelay = 0.8f;
    RM_PROPERTY(Edit, Label="落とすアイテム", Tooltip="倒されたときに出す Prefab (STG のアイテムの付いた物)。空: 落とさない") rm::PrefabRef dropItem;
    RM_PROPERTY(Edit, Label="落とす割合", Min=0, Max=1, Step=0.05) float dropChance = 1;
    RM_PROPERTY(Edit, Label="爆発", Tooltip="倒されたときに出す Prefab。空: 「STG のゲーム」の爆発") rm::PrefabRef explosion;
    RM_PROPERTY(Edit, Label="光らせる物", Tooltip="弾が当たると一瞬白くする物 (スプライトなど)。空: この物") rm::EntityRef body;

    RM_TRANSIENT() float time = 0;        // 出てからの秒
    RM_TRANSIENT() float fireTimer = 0;   // 次に撃つまで
    RM_TRANSIENT() float ringOffset = 0;  // 輪の今の向き
    RM_TRANSIENT() float startX = 0;      // 揺れの真ん中
    RM_TRANSIENT() int maxHp = 0;         // 始めの体力 (ボスのバー)
    RM_TRANSIENT() float flash = 0;       // 白く光る残りの秒
    RM_TRANSIENT() rm::Color baseColor;   // 光らせる物の元の色
    RM_TRANSIENT() int stage = 0;         // 止まって撃って去る: 0 降りる / 1 止まる / 2 去る
    RM_TRANSIENT() float stageTime = 0;
    RM_TRANSIENT() bool shield = false;   // 弾が効かない (ボスが入ってくる間)
    RM_TRANSIENT() bool dead = false;     // 倒れた (同じフレームで 2 回倒さない)
    RM_TRANSIENT() bool canFire = true;   // 撃ってよい (止まって撃って去る: 止まっている間だけ)

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
    // 弾が当たった: 体力を減らし、光らせる。true: 倒れた (体力が 0 以下。消すのは呼んだ側)。
    bool Damage(rm::Entity self, int amount);
};

}  // namespace rm::stg
