#pragma once
// 物理 - 部品「関節」(docs/PHYSICS_JOINTS.md)。剛体の物に付け、「つなぐ相手」(別の剛体の物。空: 世界) とつなぐ。
// 1 つの物に何個でも付けてよい (両側に扉を吊る)。つないだ 2 つはぶつからない (欄で変えられる)。
//
//   固定           くっつける (動かない)
//   ヒンジ         軸のまわりにだけ回る (扉・シーソー・車輪)。角度の制限・モーター
//   ばね           2 つの点の間の長さを保とうとする (つり橋・サスペンション)
//   玉の関節       1 点でつながり、どの向きにも回る (振り子・鎖)。円すいの角度の制限
//   スライダー     軸の向きにだけ滑る (引き出し・ピストン)。長さの制限・モーター
//
// 点と軸は「この物から見た」値 (Transform と同じ単位・向き)。Play の始めに、その時の 2 つの位置で物理の関節を作る
// (相手の側の点は、その時に同じ場所にある点)。2D の物 (コライダー 2D) は平面の中だけ: ヒンジの軸はいつも奥行き (Z)。
// 純粋なデータ - 物理ワールド (PhysicsWorld.h) がこれから Jolt の関節 (Constraint) を作る。

#include "base/Math.h"
#include "base/Ref.h"
#include "core/reflect/Reflect.h"

namespace rm::physics {

RM_ENUM(Label="関節の種類")
enum class JointKind {
    RM_ITEM(Label="固定") Fixed,
    RM_ITEM(Label="ヒンジ") Hinge,
    RM_ITEM(Label="ばね") Spring,
    RM_ITEM(Label="玉の関節") Ball,
    RM_ITEM(Label="スライダー") Slider,
};

RM_ENUM(Label="モーター")
enum class JointMotor {
    RM_ITEM(Label="なし") None,
    RM_ITEM(Label="速さで動かす") Speed,
    RM_ITEM(Label="目標へ動かす") Target,
};

RM_STRUCT(Label="関節")
struct Joint {
    RM_PROPERTY(Edit, Label="関節の種類", Tooltip="固定: くっつける / ヒンジ: 軸のまわりにだけ回る / ばね: 2 つの点の間の長さを保とうとする / 玉の関節: 1 点でつながり、どの向きにも回る / スライダー: 軸の向きにだけ滑る")
    JointKind kind = JointKind::Hinge;
    RM_PROPERTY(Edit, Label="つなぐ相手", Tooltip="剛体を持つ物。空: 世界 (その場所に留める)") EntityRef other;
    RM_PROPERTY(Edit, Label="つなぐ点", Tooltip="この物から見た、関節の点 (シーンビューでドラッグできます)") Vec3 anchor{0, 0, 0};
    RM_PROPERTY(Edit, Label="軸", Tooltip="この物から見た、回る / 滑る向き (長さは何でもよい)。2D の物のヒンジはいつも奥行き (Z)", ShowIf="kind=Hinge|Ball|Slider")
    Vec3 axis{0, 1, 0};
    RM_PROPERTY(Edit, Label="制限する", Tooltip="ヒンジ: 回る角度を / スライダー: 滑る長さを、下と上の間にする", ShowIf="kind=Hinge|Slider") bool limit = false;
    RM_PROPERTY(Edit, Label="制限 (下)", Tooltip="ヒンジ: 度 / スライダー: Transform と同じ単位 (Play の始めの所が 0)", Min=-100000, Max=100000, ShowIf="kind=Hinge|Slider")
    float limitMin = -45;
    RM_PROPERTY(Edit, Label="制限 (上)", Tooltip="ヒンジ: 度 / スライダー: Transform と同じ単位 (Play の始めの所が 0)", Min=-100000, Max=100000, ShowIf="kind=Hinge|Slider")
    float limitMax = 45;
    RM_PROPERTY(Edit, Label="円すいの角度", Tooltip="軸から傾けられる角度 (度)。0: 制限なし", Min=0, Max=180, ShowIf="kind=Ball") float coneAngle = 0;
    RM_PROPERTY(Edit, Label="相手の点", Tooltip="ばねのもう一方の端 (相手から見た位置。相手が空なら世界の位置)", ShowIf="kind=Spring") Vec3 otherAnchor{0, 0, 0};
    RM_PROPERTY(Edit, Label="ばねの長さ", Tooltip="保とうとする長さ。0: Play の始めの 2 つの点の距離", Min=0, Max=100000, ShowIf="kind=Spring") float length = 0;
    RM_PROPERTY(Edit, Label="ばねの硬さ (Hz)", Tooltip="1 秒に揺れる回数。大きいほど硬い。0: 伸び縮みしない (棒)", Min=0, Max=1000, ShowIf="kind=Spring") float stiffness = 2;
    RM_PROPERTY(Edit, Label="ばねの減衰", Tooltip="揺れの止まりやすさ。0: ずっと揺れる 〜 1: すぐ止まる", Min=0, Max=1, ShowIf="kind=Spring") float damping = 0.3f;
    RM_PROPERTY(Edit, Label="モーター", Tooltip="ヒンジを回す / スライダーを動かす。速さで動かす: ずっと / 目標へ動かす: その角度 (長さ) まで", ShowIf="kind=Hinge|Slider")
    JointMotor motor = JointMotor::None;
    RM_PROPERTY(Edit, Label="モーターの速さ", Tooltip="ヒンジ: 度/秒 / スライダー: 1 秒の長さ。マイナスで逆", Min=-100000, Max=100000, ShowIf="motor=Speed")
    float motorSpeed = 90;
    RM_PROPERTY(Edit, Label="モーターの目標", Tooltip="ヒンジ: 度 / スライダー: 長さ (Play の始めの所が 0)", Min=-100000, Max=100000, ShowIf="motor=Target")
    float motorTarget = 0;
    RM_PROPERTY(Edit, Label="モーターの強さ", Tooltip="出せる力 (ヒンジ: N·m / スライダー: N)。重い物を動かすには大きく", Min=0, Max=10000000, ShowIf="motor=Speed|Target")
    float motorStrength = 1000;
    RM_PROPERTY(Edit, Label="壊れる力", Tooltip="これより強く引かれると外れます (N)。スクリプトの OnJointBreak に知らせます。0: 壊れない", Min=0, Max=100000000)
    float breakForce = 0;
    RM_PROPERTY(Edit, Label="つないだ物どうしでぶつかる", Tooltip="切る (ふつう): つないだ 2 つはぶつからない") bool collideConnected = false;

    // Play 中の値 (保存しない)。
    RM_TRANSIENT() bool broken = false;
};

}  // namespace rm::physics
