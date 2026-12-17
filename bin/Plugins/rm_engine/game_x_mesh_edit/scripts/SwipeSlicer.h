// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ゲーム制作 × 形の加工)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// マウスで斬る: どの物に付けてもよい (カメラなど)。斬るアクション (既定: Fire = マウスの左) を押したままマウスを動かして
// 離すと、その線をなぞる刃で、画面でその線に近い「タグ」の物を斬る (rm::Slice::Cut)。斬れるのは部品「斬れる」の付いた物。
// 刃はカメラから線の両端へ伸ばした面 (切り口の形は「切り口」で選ぶ)。
// 「投げ上げる間隔」ごとに、まだ斬っていないタグの物を 1 つ上へ投げる (剛体の「動く」物)。「やり直すキー」でシーンを読み直す。
#pragma once

#include "RM.h"

namespace rm::game_x_mesh_edit {

RM_ENUM()
enum class SwipeCut {
    RM_ITEM(Label="まっすぐ") Straight,
    RM_ITEM(Label="くの字") Bent,
    RM_ITEM(Label="波") Wave,
    RM_ITEM(Label="弧") Arc,
};

RM_SCRIPT(Label="マウスで斬る")
struct SwipeSlicer {
    RM_PROPERTY(Edit, Label="斬る物のタグ", Tooltip="斬る物のタグ (物の「タグ」の欄)。かけらも同じタグを持つので、また斬れます") std::string tag = "Sliceable";
    RM_PROPERTY(Edit, Label="斬るアクション", Tooltip="ゲームの設定の「入力」のアクションの名前。押したままなぞって、離すと斬る") std::string action = "Fire";
    RM_PROPERTY(Edit, Label="切り口") SwipeCut cut = SwipeCut::Straight;
    RM_PROPERTY(Edit, Label="切り口の高さ (m)", Tooltip="波: 山から谷まで / 弧: 膨らみ / くの字: 使わない", Min=0, Max=10) float height = 0.15f;
    RM_PROPERTY(Edit, Label="当たる幅 (px)", Tooltip="画面で、なぞった線からこれだけ離れた物まで斬る (物の真ん中で)", Min=1, Max=1000) float reach = 80.0f;
    RM_PROPERTY(Edit, Label="短すぎるなぞり (px)", Tooltip="これより短くなぞったときは斬らない", Min=0, Max=1000) float minSwipe = 30.0f;
    RM_PROPERTY(Edit, Label="投げ上げる間隔 (秒)", Tooltip="まだ斬っていないタグの物を 1 つ上へ投げる。0: 投げない", Min=0, Max=60) float throwEvery = 1.5f;
    RM_PROPERTY(Edit, Label="投げ上げる速さ (m/s)", Min=0, Max=100) float throwSpeed = 9.0f;
    RM_PROPERTY(Edit, Label="初めに斬る数", Tooltip="始まってすぐ、タグの物をこの数だけ縦に斬って見せる", Min=0, Max=100) int startCuts = 0;
    RM_PROPERTY(Edit, Label="やり直すキー", Tooltip="押すとシーンを初めから読み直す (キーの名前の 1 文字: A〜Z。空: なし)") std::string resetKey = "R";

    RM_TRANSIENT() bool dragging = false;
    RM_TRANSIENT() rm::Vec2 from{0, 0};
    RM_TRANSIENT() float throwTimer = 0;
    RM_TRANSIENT() int startTries = 0;
    RM_TRANSIENT() bool started = false;
    RM_TRANSIENT() int total = 0;  // 斬った回数 (ログ用)

    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::game_x_mesh_edit
