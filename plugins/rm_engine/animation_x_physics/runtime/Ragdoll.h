#pragma once
// アニメーション × 物理 - 部品「ラグドール」(docs/RAGDOLL.md 3 章): 同じ物のアニメーターの骨ごとに、物理のカプセルと関節を作り、
// 「ラグドールにする」の間は物理で崩れる (骨の姿勢は体から: アニメーターの外から置く姿勢 AnimatorRun::drive)。外すと、その時の
// 姿勢からアニメーションへフェードで戻る。Play の間の体は RagdollWorld.h のシステムが作って持つ。

#include "core/reflect/Reflect.h"

#include <string>
#include <vector>

namespace rm::animation_x_physics {

RM_ENUM(Label="ラグドールの動き")
enum class RagdollMotion {
    RM_ITEM(Label="力を抜く") Limp,      // 関節は角度の制限だけ: 重力で崩れる
    RM_ITEM(Label="姿勢を追う") Powered,  // 関節のモーターでアニメーションの姿勢へ (パワード: 当たるとよろける)
};

// 1 本の骨の体 (カプセル) と、親の体との関節。角度の 0 は骨の休みの姿勢 (モデルのバインドの形)。
RM_STRUCT(Label="ラグドールの体")
struct RagdollPart {
    RM_PROPERTY(Edit, Label="骨", Tooltip="体を付ける骨 (同じ物の「メッシュ (3D モデル)」のモデルの骨から選びます)。親の体は、上の骨で一番近い体") std::string bone;
    RM_PROPERTY(Edit, Label="太さ (半径)", Tooltip="カプセルの半径 (m)", Min=0.005, Max=10, Step=0.005) float radius = 0.06f;
    RM_PROPERTY(Edit, Label="長さ", Tooltip="カプセルの端から端まで (m)。0: 自動 (次の体の骨まで。先の体は、骨の先の骨までか親の体の半分)", Min=0, Max=20, Step=0.01) float length = 0;
    RM_PROPERTY(Edit, Label="重さ (kg)", Min=0.01, Max=10000, Step=0.1) float mass = 5.f;
    RM_PROPERTY(Edit, Label="曲がる角度 (前後)", Tooltip="親の体に対して、前後に曲がる角度の上限 (度。下の「曲げの中心」から両側へ)", Min=0, Max=180, Step=1) float swing = 45.f;
    RM_PROPERTY(Edit, Label="曲げの中心", Tooltip="前後に曲がる範囲の真ん中 (度。休みの姿勢から。+: 前へ、-: 後ろへ)。肘は前 (+)・膝は後ろ (-) にずらすと、逆には曲がりません", Min=-180, Max=180, Step=1) float bendCenter = 0;
    RM_PROPERTY(Edit, Label="曲がる角度 (左右)", Tooltip="親の体に対して、左右に曲がる角度の上限 (度)", Min=0, Max=180, Step=1) float swingSide = 30.f;
    RM_PROPERTY(Edit, Label="ねじれ", Tooltip="骨の向きのまわりにねじれる角度の上限 (度。両側へ)", Min=0, Max=180, Step=1) float twist = 20.f;
};

RM_STRUCT(Label="ラグドール")
struct Ragdoll {
    RM_PROPERTY(Edit, Label="ラグドールにする", Tooltip="入れると、物理で崩れます (Play の間に入れても効きます。始めから入れておくと、最初から崩れています)。外すと、その時の姿勢からアニメーションへ戻ります。スクリプトの rm::Ragdoll::Enable / Disable もこの欄を書きます")
    bool active = false;
    RM_PROPERTY(Edit, Label="戻る秒数", Tooltip="外したとき、その時の姿勢からアニメーションへ移る秒数 (0: すぐ)", Min=0, Max=10, Step=0.05) float fadeBack = 0.4f;
    RM_PROPERTY(Edit, Label="この骨から下だけ", Tooltip="空: 全身。骨を選ぶと、その骨と下の骨の体だけが崩れます (上はアニメーションのまま。腕だけ・上半身だけ)")
    std::string fromBone;
    RM_PROPERTY(Edit, Label="動き", Tooltip="力を抜く: 重力で崩れます。姿勢を追う: 関節のモーターでアニメーションの姿勢を追います (当たるとよろけます)") RagdollMotion motion = RagdollMotion::Limp;
    RM_PROPERTY(Edit, Label="追う強さ", Tooltip="姿勢を追うときのモーターの強さ (0: 力を抜くのと同じ … 1: 強く追う)", Min=0, Max=1, Step=0.05, ShowIf="motion=Powered") float strength = 0.6f;
    RM_PROPERTY(Edit, Label="体の重さ (kg)", Tooltip="「骨から作る」とき (と、体の一覧が空のとき Play で自動に作るとき)、全部の体に分ける重さ", Min=0.1, Max=100000, Step=1) float totalMass = 70.f;
    RM_PROPERTY(Edit, Label="体の一覧", Tooltip="骨ごとのカプセルと関節。空なら、Play で骨から自動に作ります (上の「体の一覧」の ▾ の「骨から作る」で一覧に入れて直せます)")
    std::vector<RagdollPart> parts;
};

}  // namespace rm::animation_x_physics
