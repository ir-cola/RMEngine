#pragma once
// ゲーム UI × 3D - 3D の世界に置く UI (HP バー・名札・看板。docs/WORLD_UI.md)。キャンバスのエンティティに Transform と部品
// 「3D の世界に置く」を付けると、そのキャンバスは画面ではなく 3D の世界の板になる (物の子にすれば一緒に動く)。中身は
// 画面の UI とまったく同じ (UI タブで作る・文字の表のキー・ボタンの OnClick)。
//
//   向き    カメラを向く / 縦に立ったまま (上下の軸だけ回す) / 向きを固定 (Transform の向き)
//   大きさ  画面の上でいつも同じ / 距離で小さくなる (1 単位の長さ) / 距離で小さくなるが下限と上限あり
//   隠れ方  いつも一番手前 / 物の後ろに隠れる / 隠れた部分を薄く出す。見える距離より遠いと消える
//
// 板の置き方は純粋 (PlaceBoard / BoardPoint): 描く側 (WorldUiDraw) とマウス (BoardHits) が同じ式を使う (憲法 2)。
// tests/TestWorldUi.cpp でテストする。

#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_ui/runtime/UiPlace.h"
#include "rm_engine/space3d/runtime/View.h"

#include <array>
#include <optional>
#include <vector>

namespace rm::game_ui_x_3d {

RM_ENUM(Label="板の向き")
enum class BoardFacing {
    RM_ITEM(Label="カメラを向く") Camera,
    RM_ITEM(Label="縦に立ったまま") Upright,
    RM_ITEM(Label="向きを固定") Fixed,
};

RM_ENUM(Label="板の大きさ")
enum class BoardSize {
    RM_ITEM(Label="画面の上でいつも同じ") Screen,
    RM_ITEM(Label="距離で小さくなる") World,
    RM_ITEM(Label="距離で小さくなる (下限と上限あり)") Clamped,
};

RM_ENUM(Label="隠れ方")
enum class BoardDepth {
    RM_ITEM(Label="いつも一番手前") OnTop,
    RM_ITEM(Label="物の後ろに隠れる") Hidden,
    RM_ITEM(Label="隠れた部分を薄く出す") Faded,
};

RM_STRUCT(Label="3D の世界に置く")
struct UiWorld {
    RM_PROPERTY(Edit, Label="板の向き", Tooltip="カメラを向く: いつも正面を見せる (HP バー・名札) / 縦に立ったまま: 上下の軸だけ回してカメラを向く (立て札) / 向きを固定: Transform の向きのまま (壁の掲示板)")
    BoardFacing facing = BoardFacing::Camera;
    RM_PROPERTY(Edit, Label="板の大きさ", Tooltip="画面の上でいつも同じ: 遠くても同じドットの大きさ / 距離で小さくなる: 「1 単位の長さ」の大きさの物として世界にある / 下限と上限あり: 遠くても「下限」より小さくならず、近くても「上限」より大きくならない")
    BoardSize size = BoardSize::Clamped;
    RM_PROPERTY(Edit, Label="1 単位の長さ (m)", Tooltip="キャンバスの 1 単位 (基準の解像度の 1) が世界の何メートルか。400 x 100 のキャンバスで 0.005 なら 2 m x 0.5 m", Min=0.00001, Max=100, ShowIf="size=World|Clamped")
    float unit = 0.005f;
    RM_PROPERTY(Edit, Label="画面の上の大きさ (倍)", Tooltip="高さ 1080 の画面で、キャンバスの 1 単位を何ドットにするか (画面の大きさに合わせて伸びる)。下限と上限もこれに掛ける", Min=0.01, Max=100, ShowIf="size=Screen|Clamped")
    float screenScale = 1.f;
    RM_PROPERTY(Edit, Label="小さくなる下限 (倍)", Tooltip="遠くでも「画面の上の大きさ」のこの倍より小さくならない", Min=0, Max=100, ShowIf="size=Clamped")
    float minScale = 0.5f;
    RM_PROPERTY(Edit, Label="大きくなる上限 (倍)", Tooltip="近くでも「画面の上の大きさ」のこの倍より大きくならない", Min=0, Max=100, ShowIf="size=Clamped")
    float maxScale = 1.5f;
    RM_PROPERTY(Edit, Label="付く点", Tooltip="板のどの点を Transform の位置に置くか (0〜1。左上が 0, 0、真ん中が 0.5, 0.5、下の真ん中が 0.5, 1)", Min=0, Max=1)
    Vec2 pivot{0.5f, 1.f};
    RM_PROPERTY(Edit, Label="隠れ方", Tooltip="いつも一番手前: 壁の向こうでも見える (押せる) / 物の後ろに隠れる: 手前の物に隠される / 隠れた部分を薄く出す: 隠れた所だけ薄く (押せない)")
    BoardDepth depth = BoardDepth::Hidden;
    RM_PROPERTY(Edit, Label="隠れた所の濃さ", Tooltip="隠れた部分を薄く出すときの濃さ (0: 見えない、1: そのまま)", Min=0, Max=1, ShowIf="depth=Faded")
    float hiddenAlpha = 0.3f;
    RM_PROPERTY(Edit, Label="見える距離 (m)", Tooltip="カメラからこれより遠いと消えます (近づくと終わりの 1 割で薄く出てくる)。0: どこまでも見える", Min=0, Max=1000000)
    float maxDistance = 0.f;
    RM_PROPERTY(Edit, Label="カメラへ寄せる (m)", Tooltip="めり込み防止: 板を描く所だけカメラの方へ寄せます (見える大きさは変わらない)。壁や体に埋まって欠けるとき", Min=0, Max=100)
    float push = 0.f;
    RM_PROPERTY(Edit, Label="絵の細かさ (倍)", Tooltip="板の絵のピクセルの細かさ。近くでぼやけるときに上げる (絵が大きくなり重くなる)", Min=0.25, Max=4)
    float quality = 1.f;
};

// 板 (キャンバスの箱) が世界のどこにあるか。
struct Board {
    // 左上・右上・右下・左下 = キャンバスの単位の (0, 0)・(W, 0)・(W, H)・(0, H)。
    std::array<Vec3, 4> corners{};
    float alpha = 1;     // 見える距離の近くで薄くなる分 (1: そのまま)
    float distance = 0;  // カメラから付く点まで (m)
};

// 世界の行列 `world` (Transform。大きさは使わない) に付いた、`canvas` 単位の大きさの板を、`view` / `projection` の
// カメラから見るときの形。見えない (カメラの後ろ・見える距離より遠い・大きさ 0): nullopt。
// 大きさの式: 高さ 1080 の画面で 1 単位 = 画面の上の大きさ ドット (= NDC で 2 x 倍 / 1080)。
std::optional<Board> PlaceBoard(const UiWorld& w, const space3d::Mat4& world, Vec2 canvas, const space3d::Mat4& view,
                                const space3d::Mat4& projection);

// 光線が板の平面に当たった所 (キャンバスの単位)。
struct BoardTouch {
    Vec2 at{0, 0};
    float distance = 0;   // 光線の原点から (m)
    bool inside = false;  // 板の中
};
// 当たらない (平行・後ろ): nullopt。
std::optional<BoardTouch> BoardPoint(const Board& board, Vec2 canvas, const space3d::Ray& ray);

// エンティティの部品 (無い・使えない: null)。
const UiWorld* WorldOf(const game_production::SceneEntity& e);
// 3D の世界に置くキャンバス: キャンバスと「3D の世界に置く」の両方を持つ (UiPlaceInfo::owns)。
bool OwnsCanvas(const game_production::SceneEntity& canvas);
// キャンバスの単位の大きさ (基準の解像度。どちらも 1 以上)。
Vec2 CanvasSize(const game_production::SceneEntity& canvas);

// マウスを通る光線が当たる板 (UiPlaceInfo::hits)。カメラは `f.camera` (無い・3D のカメラでない: 何も足さない)。
// 隠れているかは、前のフレームの絵の深度 (PointerDepth) で見る。
void BoardHits(const game_ui::UiPlaceFrame& f, std::vector<game_ui::UiPlaceHit>& out);

// --- マウスの下の深度 (描く側が絵の深度を読み、マウスが読む) ------------------------------------------
// ゲームの絵 (エディターのゲームビュー・書き出したゲーム) の、マウスの所の深度。描く側 (WorldUiDraw) が GPU から 1 点だけ
// 読み戻し (数フレーム遅れる)、BoardHits が「板が手前の物の後ろか」を見るのに使う。1 つのプロセスに 1 つ (ゲームの
// 絵は 1 枚)。
struct PointerDepth {
    Vec2 at{0, 0};            // 読んだ所 (絵の 0..1。左上が 0, 0)
    space3d::Mat4 inverseViewProjection;  // 読んだ絵のカメラの (深度を世界の点に戻す)
    float depth = 1;          // 0 (近い面) .. 1 (遠い面 = 何も無い)
    bool valid = false;
};
// マウスの所 (絵の 0..1) を頼む: 次に描くゲームの絵がそこを読む。
void AskPointerDepth(Vec2 at);
// 頼まれている所 (無い: nullopt)。
std::optional<Vec2> AskedPointerDepth();
void SetPointerDepth(const PointerDepth& d);
PointerDepth LastPointerDepth();
// 光線の原点から、読んだ深度の点までの距離 (`at` の近くで読んだもの: 0.02 以内)。無い・何も無い: nullopt。
std::optional<float> SceneDistance(const PointerDepth& d, const space3d::Ray& ray, Vec2 at);

}  // namespace rm::game_ui_x_3d
