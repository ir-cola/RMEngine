#pragma once
// ゲーム制作 × 形の加工 - 部品「斬れる」と「刃」(設計 docs/SLICE.md 5 章)。純粋なデータ: 斬るのは SliceScene.h。
//
//   斬れる  メッシュ (3D モデル) の付いた物に付ける。Play の中ではこれを持つ物だけが斬れる (スクリプト・刃)。
//           エディターの試し斬りは、これが無い物も斬れる (有れば切り口のマテリアルなどを使う)
//   刃      置いた物の向きの面で斬る: X = 線の向き・Y = 表 (かけらの「表」の側)・Z = 刃を伸ばす向き。
//           Play の中ではスクリプトの rm::Slice::CutWith(刃) で斬る。エディターでは部品の「試し斬り」→「斬る」

#include "base/Ref.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/mesh_edit/runtime/Slice.h"

namespace rm::game_x_mesh_edit {

RM_ENUM(Label="かけらの残し方")
enum class PieceKeep {
    RM_ITEM(Label="ずっと残す") Keep,
    RM_ITEM(Label="時間で消す") Fade,
};

RM_STRUCT(Label="斬れる")
struct Sliceable {
    RM_PROPERTY(Edit, Label="切り口のマテリアル", Tooltip="切り口 (斬った面のふた) の見た目 (.rmmat)。空: 元の形の 1 つ目の見た目のまま", AssetKind=".rmmat")
    AssetRef cutMaterial;
    RM_PROPERTY(Edit, Label="切り口の模様の大きさ", Tooltip="切り口の UV: この長さ (m) で模様 1 つ", Min=0.001, Max=1000) float cutTile = 1;
    RM_PROPERTY(Edit, Label="斬れる回数", Tooltip="何回目のかけらまで斬れるか (1: 1 回斬ったら、かけらはもう斬れない)", Min=1, Max=32) int maxCuts = 4;
    RM_PROPERTY(Edit, Label="小さすぎるかけらを消す体積", Tooltip="斬ってこれより小さく (m³) なったかけらは、すぐ消します。0: 消さない", Min=0, Max=1000) float minVolume = 0;
    RM_PROPERTY(Edit, Label="かけらの残し方") PieceKeep keep = PieceKeep::Keep;
    RM_PROPERTY(Edit, Label="消えるまでの秒", Tooltip="斬ってから消え始めるまで", Min=0, Max=3600, ShowIf="keep=Fade") float lifetime = 5;
    RM_PROPERTY(Edit, Label="薄くなる秒", Tooltip="透けていって消えるまで (0: すぐ消える)", Min=0, Max=60, ShowIf="keep=Fade") float fadeTime = 1;
    RM_PROPERTY(Edit, Label="離す速さ", Tooltip="斬った 2 つを、切り口から離れる向きにこの速さ (m/s) で押す (剛体の「動く」物だけ)", Min=0, Max=100) float separate = 1;
    RM_PROPERTY(Edit, Label="斬ったら動く", Tooltip="剛体が「動かない」「キネマティック」の物も、斬ったら両方を「動く」にします (吊った果物・置いた丸太)") bool makeDynamic = true;
    RM_PROPERTY(Edit, Label="スクリプトも写す", Tooltip="新しくできたかけらにも、同じスクリプトを付けます (切ると、かけらはスクリプトなし)。どちらのスクリプトにも OnEvent \"Sliced\" が届きます") bool copyScripts = false;

    // Play の中だけ (保存しない)。
    RM_TRANSIENT() int cuts = 0;       // 何回斬ってできたかけらか (0: 斬っていない元の物)
    RM_TRANSIENT() float age = -1;     // 斬ってからの秒 (-1: 斬っていない・-2: 消すと頼んだ)
    RM_TRANSIENT() float fadeFrom = -1;  // 薄くなり始めたときのメッシュの色の透明度 (-1: まだ)
};

RM_STRUCT(Label="刃")
struct SliceBlade {
    RM_PROPERTY(Edit, Label="刃の形") mesh_edit::BladeParams blade;
    RM_PROPERTY(Edit, Label="刃の奥行き", Tooltip="刃の Z の向きの幅 (m)。この幅と線の長さ (X) の四角に入る物だけを斬ります。0: Z の向きはどこまでも", Min=0, Max=10000)
    float depth = 1;
    RM_PROPERTY(Edit, Label="斬る物", Tooltip="この物だけを斬る。空: 刃の面に入る物すべて (Play では「斬れる」の付いた物だけ)") EntityRef target;
};

}  // namespace rm::game_x_mesh_edit
