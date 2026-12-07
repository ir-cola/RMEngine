#pragma once
// 関節のエディターの、空間を知らない計算 (docs/PHYSICS_JOINTS.md 4 章)。純粋: 描かず、ファイルも触らない
// (テストは tests/TestJointEditor.cpp)。3D と 2D のシーンビューの道具 (JointTools.cpp) とインスペクターの
// 「今の位置から決める」(JointPanel.cpp) が使う。点と軸をワールドにする式は JointMath.h の 1 か所 (6 章)。
//
//   PlaceOfEntity / JointFrameOf      物のワールドの枠 (物理と同じ PlaceUnder で、親から順に)
//   ShownJoints                       選んでいる物の関節 (物と、その何番目か)
//   MakeJointPose / PoseInScene       関節 1 つの、このフレームのワールドの形 (点・相手・軸・扇の 0 度の向き)
//   JointLines                        それを線に (相手への線・軸の矢印・扇・円すい・スライダーの範囲・ばねのジグザグ)
//   HandleWorld / HandleLocal         ドラッグする印 (つなぐ点・ばねの相手の点) のワールド ↔ その物から見た位置
//   JointFromCurrentPlace             「今の位置から決める」の値

#include "base/Math.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/physics/runtime/Joint.h"
#include "rm_engine/physics/runtime/JointMath.h"
#include "rm_engine/physics/runtime/Shapes.h"

#include <optional>
#include <span>
#include <vector>

namespace rm::physics {

// --- シーンの中の関節 ---------------------------------------------------------------------------

// エンティティのいる所 (一番上の親から順に PlaceUnder。物理が Play で使うのと同じ)。無い・自分も親も位置を持たない: nullopt。
std::optional<EntityPlace> PlaceOfEntity(const game_production::Scene& scene, int entity);
// ワールドの行列の枠 (3D: Mat4 の行。2D: 平面の X-Y、Z はそのまま奥行き)。
JointFrame JointFrameOf(const EntityPlace& place);
// 関節の相手のエンティティ (空・ありえない番号: 0 = 世界)。
int JointOtherId(const Joint& joint);
// エンティティの `nth` 番目の部品「関節」(無い・使えない: null)。
const Joint* JointOn(const game_production::Scene& scene, int entity, int nth);

// シーンビューに出す関節 1 つ: その物と、その物の何番目の関節か。
struct JointRef {
    int entity = 0;
    int nth = 0;
    bool operator==(const JointRef&) const = default;
};
// 選んでいる物の関節を、選んだ順・部品の順に。
std::vector<JointRef> ShownJoints(const game_production::Scene& scene, std::span<const int> selection);

// --- 関節 1 つのワールドの形 -----------------------------------------------------------------------

struct JointPose {
    JointKind kind = JointKind::Hinge;
    bool flat = false;                 // 2D の物 (平面の中): ヒンジ・玉の軸はいつも奥行き (Z) で、描かない
    JointFrame self;                   // この物の枠
    std::optional<JointFrame> other;   // 相手の物の枠 (世界: nullopt)
    Vec3 anchor{0, 0, 0};              // つなぐ点 (ワールド)
    Vec3 otherAnchor{0, 0, 0};         // ばねの相手の点 (ワールド。相手が世界ならそのまま)
    Vec3 axis{0, 1, 0};                // 軸 (ワールド、長さ 1。2D のヒンジ・玉: Z。2D のスライダー: 平面の中)
    Vec3 arm{1, 0, 0};                 // 扇の 0 度の向き (軸に垂直、長さ 1): つなぐ点から、この物の真ん中へ
    bool limit = false;
    float limitMin = 0, limitMax = 0;  // ヒンジ: 度 / スライダー: 長さ
    float coneAngle = 0;               // 玉: 度 (0: 制限なし)
};
// 関節 `joint` を、この物の枠 `self` と相手の枠 `other` (世界: nullopt) で置いた形。
JointPose MakeJointPose(const Joint& joint, const JointFrame& self, bool flat, const std::optional<JointFrame>& other);
// シーンの中のエンティティ `entity` の関節 `joint` の形 (値はドラッグ中の物でもよい)。この物が位置を持たない: nullopt。
// 相手が見つからない・位置を持たない: 世界として扱う。
std::optional<JointPose> PoseInScene(const game_production::Scene& scene, int entity, const Joint& joint);

// 線の種類 (描く色を道具が決める)。
enum class JointLinePart {
    Link,    // この物の真ん中 → つなぐ点、つなぐ点 → 相手の真ん中 (薄く)
    Axis,    // 軸の矢印
    Limit,   // 角度の制限の扇・玉の円すい・スライダーの範囲
    Spring,  // ばねのジグザグ
};
struct JointLine {
    Vec3 a{0, 0, 0}, b{0, 0, 0};
    JointLinePart part = JointLinePart::Link;
};
// 関節の線 (印はのぞく: 道具が画面に向けて描く)。`size`: 軸の矢印・扇の半径のワールドの長さ (画面で同じ大きさにする)。
// `view`: 見ている向き (3D のばねのジグザグを画面に向けるため。2D: {0, 0, 1})。
void JointLines(const JointPose& pose, float size, Vec3 view, std::vector<JointLine>& out);

// 軸 `axis` (長さ 1) のまわりに `v` を `degrees` 回したもの (右手の向き: 2D の Z なら反時計回り)。
Vec3 RotateAround(Vec3 v, Vec3 axis, float degrees);
// `axis` に垂直な長さ 1 の向き (どれか 1 つ。決まった選び方)。
Vec3 PerpendicularTo(Vec3 axis);
// `center` のまわりの円弧の点: `from` (軸に垂直、長さ 1) を `fromDeg` から `toDeg` まで回した所 (半径 `radius`)。
// 7.5 度ごと (少なくとも 1 区間・多くても 48 区間)。回す幅は 360 度まで。
std::vector<Vec3> ArcPoints(Vec3 center, Vec3 axis, Vec3 from, float radius, float fromDeg, float toDeg);
// `a` → `b` のばねのジグザグの折れ線の点 (端の 1 割はまっすぐ。`side` の向きに幅 `width` で `teeth` 回折る)。
// 短すぎる: a と b の 2 点。
std::vector<Vec3> ZigzagPoints(Vec3 a, Vec3 b, Vec3 side, float width, int teeth);

// --- ドラッグする印 -------------------------------------------------------------------------------

// 印 1 つ: どの関節の、どちらの点か。
struct JointHandle {
    JointRef joint;
    bool otherEnd = false;  // false: つなぐ点 / true: ばねの相手の点
    bool operator==(const JointHandle&) const = default;
};
// 印のワールドの位置。
Vec3 HandleWorld(const JointPose& pose, bool otherEnd);
// ワールドの `world` に印を動かしたときの、その点の値 (つなぐ点: この物から見た位置。ばねの相手の点: 相手から見た位置、
// 相手が世界ならワールドそのもの)。枠がつぶれている: nullopt。
std::optional<Vec3> HandleLocal(const JointPose& pose, bool otherEnd, Vec3 world);

// --- 今の位置から決める ---------------------------------------------------------------------------

struct JointPlacement {
    Vec3 anchor{0, 0, 0};
    Vec3 otherAnchor{0, 0, 0};
    float length = 0;
};
// インスペクターの「今の位置から決める」:
//   ばね以外  つなぐ点を 2 つの物の真ん中に (相手が世界: この物の所に)。相手の点 (ばねに変えたとき使う) も同じワールドの所に
//   ばね      2 つの端はそのまま、長さを今の 2 つの端の距離に (端を真ん中に重ねると長さが 0 になるため)
// 枠がつぶれている: nullopt。
std::optional<JointPlacement> JointFromCurrentPlace(const Joint& joint, const JointFrame& self, const std::optional<JointFrame>& other);

}  // namespace rm::physics
