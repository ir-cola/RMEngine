#pragma once
// 画面分け・カメラの映す枠・映す絵 (docs/SPLIT_SCREEN.md)。
//
// ゲームの画面に何をどこに映すかを、ゲーム制作 (空間を知らない) が 1 か所で決める: シーンの設定「画面分け」(分け方と
// プレイヤーごとのカメラ)、カメラの部品の「映し方」(画面に重ねる枠・映す絵)。描き手 (3D・2D の空間のプラグイン) は
// できた一覧 (ScreenView) を順に描くだけ。UI のキャンバスの「プレイヤーの画面」も同じ枠 (PlayerAreas) を使う。
//
//   ScreenViews(scene, registry, ゲームのカメラ, 画面の大きさ)
//     ├ 映す絵 (カメラの「映す絵」): 先に描く (同じフレームの UI・マテリアルがその絵を読む)
//     ├ プレイヤーの画面 (画面分けの枠。分けない: 画面全体を 1P)
//     └ 重ねる枠 (カメラの「画面に重ねる」): 重ねる順 (同じなら階層の順) に、上へ
//
// 純粋 (シーンと数だけ)。tests/TestScreenViews.cpp でテストする。

#include "base/Math.h"
#include "base/Ref.h"
#include "core/reflect/Reflect.h"

#include <array>
#include <span>
#include <string>
#include <vector>

namespace rm {
class RuntimeRegistry;
}

namespace rm::game_production {

class Scene;

RM_ENUM(Label="画面の分け方")
enum class SplitLayout {
    RM_ITEM(Label="分けない") One,
    RM_ITEM(Label="上下に 2 つ") TopBottom,
    RM_ITEM(Label="左右に 2 つ") LeftRight,
    RM_ITEM(Label="3 つ (右下は空き)") Three,
    RM_ITEM(Label="4 つ") Four,
};

// シーンの設定: 何人で 1 つの画面を分けるか。
RM_STRUCT(Label="画面分け")
struct SplitScreen {
    RM_PROPERTY(Edit, Label="分け方", Tooltip="2〜4 人で遊ぶとき、画面を分けてプレイヤーごとのカメラを映します (1P は左上・上、2P は右上・下 …)")
    SplitLayout layout = SplitLayout::One;
    RM_PROPERTY(Edit, Label="1P のカメラ", Tooltip="空: ゲームのカメラ (ゲームの設定の「最初のカメラ」・スクリプトの rm::SetCamera)", ShowIf="layout=TopBottom|LeftRight|Three|Four")
    EntityRef camera1;
    RM_PROPERTY(Edit, Label="2P のカメラ", Tooltip="カメラの部品を付けたエンティティ。空: その枠は黒いまま", ShowIf="layout=TopBottom|LeftRight|Three|Four")
    EntityRef camera2;
    RM_PROPERTY(Edit, Label="3P のカメラ", ShowIf="layout=Three|Four") EntityRef camera3;
    RM_PROPERTY(Edit, Label="4P のカメラ", ShowIf="layout=Four") EntityRef camera4;
    RM_PROPERTY(Edit, Label="境目の線", Tooltip="分けた画面の間を黒い線 (1 DIP) で区切ります", ShowIf="layout=TopBottom|LeftRight|Three|Four")
    bool divider = true;
    RM_PROPERTY(Edit, Label="細い枠は画角を広げる", Tooltip="左右に分けた縦長の枠などで、横に見える範囲がゲームの画面の形のときより狭くならないよう、縦に見える範囲を広げます (3D の画角・平行投影の大きさ・2D の見える大きさ)。カメラの値は変えません")
    bool widen = true;
};

// カメラの部品 (3D のカメラ・カメラ (2D)) が持つ「映し方」。どの画面にも出ないカメラ (ゲームのカメラでも、プレイヤーの
// カメラでもない) も、これで画面の上に重ねたり、絵に映したりできる。
RM_ENUM(Label="重ねる画面")
enum class InsetScreen {
    RM_ITEM(Label="画面全体") Whole,
    RM_ITEM(Label="1P の画面") Player1,
    RM_ITEM(Label="2P の画面") Player2,
    RM_ITEM(Label="3P の画面") Player3,
    RM_ITEM(Label="4P の画面") Player4,
};

RM_STRUCT(Label="映し方")
struct CameraOutput {
    RM_PROPERTY(Edit, Label="画面に重ねる", Tooltip="このカメラの絵を、下の枠の中にいつも映します (ミニマップ・バックミラー)。ほかのカメラの絵の上に描きます")
    bool inset = false;
    RM_PROPERTY(Edit, Label="枠の位置", Tooltip="枠の左上。重ねる画面の幅と高さに対する割合 (0〜1。右と下が +)", Min=0, Max=1, ShowIf="inset")
    Vec2 position{0.72f, 0.04f};
    RM_PROPERTY(Edit, Label="枠の大きさ", Tooltip="枠の幅と高さ。重ねる画面に対する割合 (0〜1)", Min=0, Max=1, ShowIf="inset") Vec2 size{0.25f, 0.25f};
    RM_PROPERTY(Edit, Label="重ねる順", Tooltip="重ねる枠どうしで、大きいほど上に描きます (同じなら階層の順)", Min=-1000, Max=1000, ShowIf="inset") int order = 0;
    RM_PROPERTY(Edit, Label="重ねる画面", Tooltip="画面を分けているとき、どのプレイヤーの画面の中に重ねるか。その画面が無いときは描きません", ShowIf="inset")
    InsetScreen screen = InsetScreen::Whole;
    RM_PROPERTY(Edit, Label="映す絵", Tooltip="映す絵 (.rmrt。アセットのパネルの右クリック →「作成」→「映す絵」) を選ぶと、そのカメラの絵をその絵に描きます。UI の画像・マテリアルの絵の欄でその絵を選ぶと出ます (監視カメラのモニター・ミニマップ)。画面には出しません (重ねる枠も)",
                AssetKind=".rmrt")
    AssetRef target;
};

inline constexpr int kMaxSplitPlayers = 4;
// 分けた画面のすき間と、カメラの無い枠の色 (ゲームの絵: エディターのテーマの色ではない)。
inline constexpr Color kSplitGapColor{0, 0, 0, 1};

// DIP の四角 (ゲームの画面の左上が 0)。
struct ViewArea {
    float x = 0, y = 0, w = 0, h = 0;
    bool operator==(const ViewArea&) const = default;
};

// 1 つのカメラを 1 つの所に描く頼み。
struct ScreenView {
    uint64_t camera = 0;  // 見るエンティティ (0: カメラの無いプレイヤーの枠 - 何も描かない)
    ViewArea area;        // 描く所 (ゲームの画面の DIP)。映す絵では使わない (絵全体)
    int player = -1;      // プレイヤーの画面 (0 = 1P ..)。-1: 重ねる枠・映す絵
    bool inset = false;   // 重ねる枠 (下の絵の上に描く: その枠だけを背景で塗る)
    // > 0: 枠の 幅 / 高さ がこれより小さい (縦長) とき、縦に見える範囲を広げる (WidenedFov / WidenedHeight)。
    float wideAspect = 0;
    std::string target;  // 映す絵のアセット id (空: 画面に)
    bool operator==(const ScreenView&) const = default;
};

// 分け方のプレイヤーの数 (分けない: 1)。
int PlayerCount(SplitLayout layout);
// ゲームの画面 `screen` (DIP) を分けたプレイヤーごとの枠 (PlayerCount 個)。境目の線: 内側の辺だけを 1 DIP ずつ削る
// (外の縁は削らない)。丸め: 枠の右 / 下の端は、次の枠の始まりと同じ式で決める (すき間も重なりもない)。
std::vector<ViewArea> SplitAreas(SplitLayout layout, Vec2 screen, bool divider);
// シーンの画面分けでのプレイヤーの枠 (null: 分けない = 画面全体が 1P)。UI のキャンバスの「プレイヤーの画面」も使う。
std::vector<ViewArea> PlayerAreas(const SplitScreen* split, Vec2 screen);
// 重ねる枠の場所: `parent` (重ねる画面) の中の `output` の枠 (はみ出す分は parent の中に切る)。
ViewArea InsetArea(const CameraOutput& output, const ViewArea& parent);
// 縦の画角 (度) を、枠 `aspect` (幅 / 高さ) が `wideAspect` より縦長のとき、横に見える角度が wideAspect のときと同じに
// なるまで広げる (Hor+)。170 度まで。wideAspect <= 0 か aspect >= wideAspect: そのまま。
float WidenedFov(float fovYDegrees, float wideAspect, float aspect);
// 平行投影・2D の見える大きさ (縦の半分) を同じ考えで広げる (横に見える長さを保つ)。
float WidenedHeight(float halfHeight, float wideAspect, float aspect);

// 画面に映り得るカメラ 1 つ (シーンの動いているエンティティで、カメラの部品があるもの。階層の順)。
struct CameraAt {
    uint64_t entity = 0;
    const CameraOutput* output = nullptr;  // null: 映し方の無いカメラの部品
};
// 描く一覧: 映す絵 → プレイヤーの画面 (1P ..) → 重ねる枠 (重ねる順、同じなら階層の順)。`gameCamera`: ゲームのカメラ
// (SystemContext::camera。分けないときと 1P のカメラが空のとき、これを映す - カメラかどうかは描き手が確かめる)。
// 分けたときのプレイヤーのカメラは `cameras` にあるものだけ (無い: その枠は 0)。
std::vector<ScreenView> PlanViews(const SplitScreen* split, uint64_t gameCamera, std::span<const CameraAt> cameras, Vec2 screen);
// シーンから: そのシーンの画面分けと、出ているカメラの部品 (ComponentInfo::output のあるもの) で PlanViews。
std::vector<ScreenView> ScreenViews(const Scene& scene, const RuntimeRegistry& registry, uint64_t gameCamera, Vec2 screen);

// その `view` の枠を、`screen` の DIP で描いている絵の (x, y, w, h) の所に置いたときの場所 (エディターのゲームビュー:
// ゲームの画面をパネルに合わせて拡大縮小する)。
ViewArea Placed(const ViewArea& area, Vec2 screen, float x, float y, float w, float h);

}  // namespace rm::game_production
