#pragma once
// 物理 - 部品 (データだけ: 物理ワールドが固定ステップごとに読む)。設計: TestEngine
// NewEngineBluePrint 5 (Rigidbody / Collider は部品)、9-f (設定だけ。物体は物理ワールドのもので、保存しない)。
//
//   剛体 (Rigidbody)      どう動くか: 動く (重力があり、他に押される) / 動かない / キネマティック (Transform
//                         でだけ動かし、他を押す); 質量、摩擦、反発、重力、回転の固定
//   コライダー (Collider)  3D での形: 箱 / 球 / カプセル / 円柱 / 円錐 / 四角錐 / メッシュ (その メッシュ部品 の
//                         モデルか形。動かない物はその三角形のまま、動く物はそれを包む凸の形 = 凸包: 2026-11-26)、
//                         トリガー (知らせるだけで、止めない)、エンティティから動かす
//   コライダー (2D)        平面での形: 箱 / 円 / カプセル / 直角三角形 / 半円 / 台形 / 凸の多角形 / 図形に合わせる
//                         (2026-12-11) - 平面に留まる物体 (Z は無く、Z まわりにだけ
//                         回る)
//   キャラクター          物体ではなく、歩く (坂、段差、地面) キャラクター
//
// コライダーがあって 剛体 が無いエンティティは、動かない物体 (床、壁)。大きさは、エンティティの
// Transform の拡縮 (ワールドでの拡縮: 親の分も含む) の倍。単位: m、kg、s。
// 純粋なデータ - 物理ワールド (PhysicsWorld.h) がこれから物体を作る。

#include "core/reflect/Reflect.h"

#include <vector>

namespace rm::physics {

RM_ENUM(Label="動き方")
enum class Motion {
    RM_ITEM(Label="動く") Dynamic,
    RM_ITEM(Label="動かない") Static,
    RM_ITEM(Label="キネマティック") Kinematic,
};

// シーン自身のもの (game_production::SceneSettingInfo: シーン - 階層の一番上の行 - を選ぶと
// インスペクターに出る)。シーンごとに自分の重力を持つ。(2026-11-17 より前はゲーム設定の 重力 だった:
// その値はプロジェクトファイルに残るが、使わない。)
RM_STRUCT(Label="物理")
struct PhysicsSettings {
    RM_PROPERTY(Edit, Label="重力", Tooltip="m/s²。世界の向きで (Y が上)。2D のゲームは X と Y を使います") Vec3 gravity{0, -9.81f, 0};
    // 2026-12-10 (docs/NEXT_DESIGN.md 12 章の段 3)。前のプロジェクトは欄が無いので 1 (今までと同じ動き)。
    RM_PROPERTY(Edit, Label="当たりの細かさの上限", Tooltip="速く動く・回る物が多いフレームだけ、当たりを何回に分けて調べるかを上げる上限。1: 上げない (軽い)。上げると、そのフレームは重くなる", Min=1, Max=4)
    int maxCollisionSteps = 1;
};

RM_STRUCT(Label="剛体")
struct Rigidbody {
    RM_PROPERTY(Edit, Label="動き方", Tooltip="動く: 重力で落ち、ぶつかると押される / 動かない: 床や壁 / キネマティック: Transform (スクリプト) で動かし、ほかを押す")
    Motion motion = Motion::Dynamic;
    RM_PROPERTY(Edit, Label="質量 (kg)", Min=0.001, Max=1000000) float mass = 1.f;
    RM_PROPERTY(Edit, Label="摩擦", Tooltip="0: つるつる 〜 1: すべりにくい (ぶつかった 2 つを掛けた値の平方根)", Min=0, Max=10) float friction = 0.5f;
    RM_PROPERTY(Edit, Label="跳ね返り", Tooltip="0: 跳ねない 〜 1: そのまま跳ね返る (2 つの大きい方)", Min=0, Max=1) float bounciness = 0.f;
    RM_PROPERTY(Edit, Label="重力の倍率", Tooltip="シーンの「重力」に掛けます (0: 浮く)", Min=-100, Max=100) float gravityScale = 1.f;
    RM_PROPERTY(Edit, Label="回転の固定 X", Icon="RotationLock") bool lockRotationX = false;
    RM_PROPERTY(Edit, Label="回転の固定 Y", Icon="RotationLock") bool lockRotationY = false;
    RM_PROPERTY(Edit, Label="回転の固定 Z", Icon="RotationLock", Tooltip="2D の物は Z だけが回るので、これで回らなくなります") bool lockRotationZ = false;
    // 2026-12-10 (docs/NEXT_DESIGN.md 12 章)。既定は今までの Jolt の上限と同じ。
    RM_PROPERTY(Edit, Label="回る速さの上限 (度/秒)", Tooltip="これより速くは回りません。剣やプロペラが速く回りすぎて薄い壁を抜けるときに下げます", Min=1, Max=100000)
    float maxAngularSpeed = 2700.f;
};

RM_ENUM(Label="形")
enum class Shape {
    RM_ITEM(Label="箱") Box,
    RM_ITEM(Label="球") Sphere,
    RM_ITEM(Label="カプセル") Capsule,
    RM_ITEM(Label="メッシュ") Mesh,
    RM_ITEM(Label="円柱") Cylinder,
    RM_ITEM(Label="円錐") Cone,      // 2026-11-26
    RM_ITEM(Label="四角錐") Pyramid,  // 2026-11-26
};

RM_STRUCT(Label="コライダー")
struct Collider {
    RM_PROPERTY(Edit, Label="形", Tooltip="メッシュ: 同じエンティティのメッシュ (3D モデル) の形 (モデルか、箱・円錐などの形)。動かない物はその三角形のまま、動く物はそれを包む凸の形 (へこみは埋まります) で当たります。形を選び直すと、メッシュの形に合った大きさになります")
    Shape shape = Shape::Box;
    RM_PROPERTY(Edit, Label="箱の大きさ", Tooltip="箱の幅・高さ・奥行き。四角錐: 底の幅・高さ・底の奥行き (Transform の大きさを掛けます)", Min=0.001, Max=100000) Vec3 size{1, 1, 1};
    RM_PROPERTY(Edit, Label="半径", Tooltip="球・カプセル・円柱・円錐 (円錐は底の半径)", Min=0.001, Max=100000) float radius = 0.5f;
    RM_PROPERTY(Edit, Label="高さ", Tooltip="カプセル: 端から端まで (Y の向き。半径の 2 倍より短いと球)。円柱: 上の面から下の面まで。円錐: 底から先まで", Min=0.001, Max=100000) float height = 2.f;
    RM_PROPERTY(Edit, Label="ずらし", Tooltip="エンティティの中心から形の中心まで (エンティティの向きで)") Vec3 offset{0, 0, 0};
    RM_PROPERTY(Edit, Label="トリガー", Tooltip="ぶつからずに通り抜け、出入りをスクリプトに知らせます (OnTriggerEnter / OnTriggerExit)") bool trigger = false;
    // 2026-12-10 (docs/NEXT_DESIGN.md 12 章)。前のプロジェクトは欄が無いのでオン。
    RM_PROPERTY(Edit, Label="両面で当たる", Tooltip="メッシュの三角形の裏からも当たります (片面のモデルの板・壁を裏から抜けない)。動かない物のメッシュだけに効きます。切ると三角形が半分になり少し軽くなります", ShowIf="shape=Mesh")
    bool doubleSided = true;
    // 2026-12-08 (docs/ONE_WAY.md)。
    RM_PROPERTY(Edit, Label="片側からだけ当たる", Tooltip="片側から来た物だけを受け止め、ほかの向きからは通り抜けます (すり抜け床・一方通行の壁)。トリガーには効きません") bool oneWay = false;
    RM_PROPERTY(Edit, Label="受け止める側", Tooltip="受け止める側の向き (この物から見て。物と一緒に回ります。長さは何でもよい)。上 (0, 1, 0): 上から乗れる床", ShowIf="oneWay") Vec3 oneWayUp{0, 1, 0};
    // 2026-12-08 (docs/AUDIO_MIXER.md 8 章。物理は使わない: 音の「壁でこもる」が光線で読む)。
    RM_PROPERTY(Edit, Label="音を通す強さ", Tooltip="音源の「壁でこもる」で、この物の向こうの音がどれだけ届くか。0: 厚い壁 (通さない)、0.5: 薄い板・ふすま、1: 音には無いのと同じ (柵・網)", Min=0, Max=1, Step=0.01) float soundPass = 0;
};

RM_ENUM(Label="形 (2D)")
enum class Shape2D {
    RM_ITEM(Label="箱") Box,
    RM_ITEM(Label="円") Circle,
    RM_ITEM(Label="カプセル") Capsule,
    // 2026-12-11 (docs/NEXT_DESIGN.md 3-c)。点は space2d の Figure.h (図形 (2D) と同じ式)。
    RM_ITEM(Label="直角三角形") RightTriangle,
    RM_ITEM(Label="半円") SemiCircle,
    RM_ITEM(Label="台形") Trapezoid,
    RM_ITEM(Label="凸の多角形") Polygon,
    RM_ITEM(Label="図形に合わせる") Figure,
};

RM_STRUCT(Label="コライダー (2D)")
struct Collider2D {
    RM_PROPERTY(Edit, Label="形", Tooltip="直角三角形は直角が左下、半円は平らな辺が下 (向きは Transform 2D の回転と、負の大きさで鏡に映して変えます)。図形に合わせる: 同じ物の「図形 (2D)」と同じ形で当たります")
    Shape2D shape = Shape2D::Box;
    RM_PROPERTY(Edit, Label="箱の大きさ", Tooltip="箱・直角三角形・台形の幅と高さ (台形は下の辺と高さ。Transform 2D の大きさを掛けます)", Min=0.001, Max=100000) Vec2 size{1, 1};
    RM_PROPERTY(Edit, Label="半径", Tooltip="円とカプセルと半円", Min=0.001, Max=100000) float radius = 0.5f;
    RM_PROPERTY(Edit, Label="高さ", Tooltip="カプセルの端から端まで (Y の向き)", Min=0.001, Max=100000) float height = 2.f;
    // 2026-12-11。台形と凸の多角形の欄 (図形 (2D) と同じ意味)。
    RM_PROPERTY(Edit, Label="上の辺の割合", Tooltip="上の辺の長さ ÷ 下の辺の長さ (0: 三角形、1: 平行四辺形)", Min=0, Max=1, Step=0.01, ShowIf="shape=Trapezoid") float topRatio = 0.5f;
    RM_PROPERTY(Edit, Label="上の辺のずれ", Tooltip="上の辺を右へずらす量 (下の辺の長さに対する割合。0: 左右対称)", Min=-0.5, Max=0.5, Step=0.01, ShowIf="shape=Trapezoid") float topShift = 0.f;
    RM_PROPERTY(Edit, Label="点", Tooltip="エンティティから見た点 (Transform 2D の大きさを掛け、ずらしを足します)。へこんだ点は使いません (全部を包む凸の形で当たります)", ShowIf="shape=Polygon")
    std::vector<Vec2> points{{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.2f}, {0.f, 0.5f}, {-0.5f, 0.2f}};
    RM_PROPERTY(Edit, Label="ずらし", Tooltip="エンティティの中心から形の中心まで (エンティティの向きで)") Vec2 offset{0, 0};
    RM_PROPERTY(Edit, Label="トリガー", Tooltip="ぶつからずに通り抜け、出入りをスクリプトに知らせます (OnTriggerEnter / OnTriggerExit)") bool trigger = false;
    // 2026-12-08 (docs/ONE_WAY.md)。
    RM_PROPERTY(Edit, Label="片側からだけ当たる", Tooltip="片側から来た物だけを受け止め、ほかの向きからは通り抜けます (すり抜け床・一方通行の壁)。トリガーには効きません") bool oneWay = false;
    RM_PROPERTY(Edit, Label="受け止める側", Tooltip="受け止める側の向き (この物から見て。物と一緒に回ります。長さは何でもよい)。上 (0, 1): 上から乗れる床", ShowIf="oneWay") Vec2 oneWayUp{0, 1};
    RM_PROPERTY(Edit, Label="音を通す強さ", Tooltip="音源の「壁でこもる」で、この物の向こうの音がどれだけ届くか。0: 厚い壁 (通さない)、0.5: 薄い板・ふすま、1: 音には無いのと同じ (柵・網)", Min=0, Max=1, Step=0.01) float soundPass = 0;
};

RM_STRUCT(Label="キャラクター")
struct Character {
    RM_PROPERTY(Edit, Label="半径", Tooltip="体 (カプセル) の太さ", Min=0.01, Max=100) float radius = 0.3f;
    RM_PROPERTY(Edit, Label="高さ", Tooltip="体の足から頭まで。エンティティの位置が足元", Min=0.05, Max=100) float height = 1.8f;
    RM_PROPERTY(Edit, Label="登れる坂 (度)", Tooltip="これより急な坂は登れず、すべり落ちます", Min=0, Max=89) float maxSlope = 45.f;
    RM_PROPERTY(Edit, Label="登れる段差", Tooltip="この高さまでの段は歩いて上がります", Min=0, Max=10) float stepHeight = 0.3f;
    RM_PROPERTY(Edit, Label="重力の倍率", Min=-100, Max=100) float gravityScale = 1.f;
    RM_PROPERTY(Edit, Label="質量 (kg)", Tooltip="ほかの物を押す強さ", Min=0.1, Max=100000) float mass = 70.f;
};

}  // namespace rm::physics
