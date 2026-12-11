#pragma once
// 部品「道」と「道に沿って動く」(docs/PATH.md 2・3 章)。純粋なデータ: インスペクター・保存・Undo はリフレクションから。
//
//   道            Path          点の並び (道の物から見た位置) か円。道の物を動かす / 回すと道ごと動く
//   道に沿って動く PathFollower  動かしたい物に付けて、道の物を選ぶ。1 本の道を何体でも走れる
//
// 乗せる (動く床: PathFollower::carry) は docs/PATH.md 7 章、分岐と合流 (PathPoint::branch・Path::mergeTo) は 8 章。

#include "base/Math.h"
#include "base/Ref.h"
#include "core/reflect/Reflect.h"

#include <cstdint>
#include <string>
#include <vector>

namespace rm::path {

RM_ENUM(Label="道の形")
enum class PathShape {
    RM_ITEM(Label="線の道") Line,
    RM_ITEM(Label="輪の道") Loop,
    RM_ITEM(Label="円の道") Circle,
};

RM_STRUCT(Label="道の点")
struct PathPoint {
    RM_PROPERTY(Edit, Label="位置", Tooltip="道の物から見た位置 (Transform と同じ単位。2D は X と Y)。シーンビューでドラッグして動かせます")
    Vec3 position{0, 0, 0};
    RM_PROPERTY(Edit, Label="止まる (秒)", Tooltip="ここに着いたら、この秒だけ止まります", Min=0, Max=3600) float wait = 0;
    RM_PROPERTY(Edit, Label="速さの倍率", Tooltip="この点から次の点までの間、動く物の速さに掛けます (0.5: 半分の速さ)", Min=0.01, Max=100) float speed = 1;
    RM_PROPERTY(Edit, Label="イベント", Tooltip="ここに着いたら、動く物のスクリプトの OnEvent にこの名前を送ります。空: 送らない") std::string event;
    // 分岐 (段階 ③。docs/PATH.md 8 章): ここで待ち終えて (イベントを送った後で) 枝へ移るか決める。
    RM_PROPERTY(Edit, Label="枝", Tooltip="ここから分かれる道 (部品「道」を持つ別の物)。枝へ移ると、その道の始めから走ります。空: 分かれない")
    EntityRef branch;
    RM_PROPERTY(Edit, Label="切り替える変数", Tooltip="bool のグローバル変数の名前。on なら枝へ、off なら今の道のまま。空: スクリプトの rm::Path::SetRoute で決めたときだけ枝へ")
    std::string branchSwitch;
};

RM_STRUCT(Label="道")
struct Path {
    RM_PROPERTY(Edit, Label="形", Tooltip="線: 始めと終わりがある / 輪: 最後の点から最初の点へもつなぐ / 円: この物を中心に回る (回らせたい相手の子にすると、その周りを回ります)")
    PathShape shape = PathShape::Line;
    RM_PROPERTY(Edit, Label="点", Tooltip="道が通る点 (上から順)。2 つ以上", ShowIf="shape=Line|Loop")
    std::vector<PathPoint> points{PathPoint{{0, 0, 0}}, PathPoint{{4, 0, 0}}};
    RM_PROPERTY(Edit, Label="なめらか", Tooltip="点を曲線でつなぐ (外すと直線で、角で曲がります)", ShowIf="shape=Line|Loop") bool smooth = true;
    RM_PROPERTY(Edit, Label="半径", Tooltip="円の半径 (Transform と同じ単位)。3D は道の物の X-Z の面、2D は X-Y の面に描きます (道の物を回すと傾きます)", Min=0.001, Max=100000, ShowIf="shape=Circle")
    float radius = 3;
    // 合流 (段階 ③): 線の道の終わりに着いたら、ほかの道の点へ移る (枝の道を本線へ戻す)。
    RM_PROPERTY(Edit, Label="合流する道", Tooltip="終わりの点に着いたら、この道 (部品「道」を持つ物) の「合流する点」へ移って走り続けます。空: 動く物の「端に着いたら」のとおり", ShowIf="shape=Line")
    EntityRef mergeTo;
    RM_PROPERTY(Edit, Label="合流する点", Tooltip="合流する道の点の番号 (0 から)。着いた点でも、待つ・イベント・枝を行います", Min=0, Max=100000, ShowIf="shape=Line")
    int mergePoint = 0;
};

RM_ENUM(Label="端に着いたら")
enum class PathEnd {
    RM_ITEM(Label="止まる") Stop,
    RM_ITEM(Label="始めに戻る") Loop,
    RM_ITEM(Label="引き返す") PingPong,
};

RM_ENUM(Label="向きの合わせ方")
enum class PathFacing {
    RM_ITEM(Label="変えない") Keep,
    RM_ITEM(Label="進む方へ") Forward,
    RM_ITEM(Label="進む方へ (横だけ)") ForwardFlat,
    RM_ITEM(Label="道の中心") Center,
    RM_ITEM(Label="道の中心 (横だけ)") CenterFlat,
};

// 動く床に乗った物の運び方 (docs/PATH.md 7 章)。運ぶのは道 × 物理 (path_x_physics): 道の核は口で「動いた」と伝えるだけ。
RM_ENUM(Label="乗せ方")
enum class PathCarry {
    RM_ITEM(Label="なし") None,
    RM_ITEM(Label="物理で") Physics,
    RM_ITEM(Label="しっかり") Firm,
};

RM_STRUCT(Label="道に沿って動く")
struct PathFollower {
    RM_PROPERTY(Edit, Label="道", Tooltip="「道」の部品を持つ物。1 本の道を何体でも走れます") EntityRef path;
    RM_PROPERTY(Edit, Label="速さ", Tooltip="1 秒に進む長さ (Transform と同じ単位)。マイナス: 終わりから始めへ逆に進みます", Min=-100000, Max=100000)
    float speed = 2;
    RM_PROPERTY(Edit, Label="端に着いたら", Tooltip="止まる / 始めに戻る (輪と円の道はそのまま回り続けます) / 折り返す") PathEnd end = PathEnd::Loop;
    RM_PROPERTY(Edit, Label="始める所", Tooltip="Play の始めにいる所 (道の長さの割合。0: 始め、0.5: 真ん中)。何体も等間隔に並べるのに", Min=0, Max=1)
    float start = 0;
    RM_PROPERTY(Edit, Label="向きの合わせ方", Tooltip="変えない / 進む向き / 進む向きの横だけ (上下に傾かない) / 道の中心 (円なら真ん中) を向く / その横だけ。3D は前 (+Z)、2D は右 (+X) をその向きにします")
    PathFacing facing = PathFacing::Forward;
    RM_PROPERTY(Edit, Label="曲がる速さ", Tooltip="向きを変える速さ (1 秒に何回分近づくか)。0: すぐその向き。角でカクッとしないように", Min=0, Max=1000, ShowIf="facing=Forward|ForwardFlat|Center|CenterFlat")
    float turnSpeed = 0;
    RM_PROPERTY(Edit, Label="向きのずれ (度)", Tooltip="モデルの正面が +Z (2D は +X) でないときに足す回転 (X Y Z。2D は Z だけ)", ShowIf="facing=Forward|ForwardFlat|Center|CenterFlat")
    Vec3 facingOffset{0, 0, 0};
    RM_PROPERTY(Edit, Label="位置のずれ", Tooltip="道から離して置く (道の物の向きで。高さを足すなど)") Vec3 offset{0, 0, 0};
    RM_PROPERTY(Edit, Label="Play で始める", Tooltip="切ると、スクリプトの rm::Path::Play(物) で動き出します") bool playOnStart = true;
    RM_PROPERTY(Edit, Label="乗せる", Tooltip="動く床として、上に乗った物 (物理の剛体とキャラクター) を運ぶか。この物にコライダーが要ります。なし: 運ばない (床が下で滑る。上へは押し上げる) / 物理で: 摩擦と床の速さで運ぶ (押す力も自然。速い床・急に止まる床では滑ることがあります) / しっかり: 床が動いた分だけ同じに動かす (滑らない。横の物を押す力は弱い)")
    PathCarry carry = PathCarry::None;

    // Play 中の値 (保存しない: PathWorld が持つ。docs/PATH.md 3 章)。
    RM_TRANSIENT() float distance = 0;   // 道の始めからの道のり
    RM_TRANSIENT() int dir = 1;          // 進む向き (+1 / -1。折り返し・逆走)
    RM_TRANSIENT() float waitLeft = 0;   // 点で待つ残りの秒
    RM_TRANSIENT() int atPoint = -1;     // 今いる (待つ・イベントを済ませた) 点。離れたら -1
    RM_TRANSIENT() bool started = false;
    RM_TRANSIENT() bool playing = false;
    RM_TRANSIENT() bool faced = false;   // facingNow が入っている
    RM_TRANSIENT() Vec3 facingNow{0, 0, 1};
    // 分岐と合流 (段階 ③。docs/PATH.md 8 章)。
    RM_TRANSIENT() int onPath = 0;        // 今走っている道の物 (0: 「道」のもの。枝・合流で移ると変わる。distance と atPoint はこの道の値)
    RM_TRANSIENT() bool routeSet = false;  // スクリプトが次の分岐を決めた (rm::Path::SetRoute。1 回使うと消える)
    RM_TRANSIENT() int route = 0;         // ... その行き先 (枝の道の物。0: 今の道のまま)
};

}  // namespace rm::path
