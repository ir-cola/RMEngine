#pragma once
// エディターの部品: 核の UI の土台 (ui::Context) + エディターのテーマ。
//
// ImGui のように使う - 1 回の呼び出しで 1 つのものを描き、ユーザーが何をしたかを返す:
//
//   if (w::Button(c, "save", r, Tr(L"保存"), w::ButtonKind::Primary)) Save();
//   if (w::Selectable(c, "row", r, selected).clicked) Select();
//   if (w::CollapsingHeader(c, "hdr", r, title, open)) ...;
//   if (w::IconButton(c, "more", r, w::Icon::Dots)) OpenMenu();
//
// 画面上の箱はすべて下の Surface のどれか、リストの行はすべて DrawRow、タブはすべて DrawTab、
// アイコンはすべて DrawIcon - それぞれ描き方は 1 本 (憲法 3)。画面は自分で四角を塗らない:
// 新しい見た目はここで 1 回作れば、どこにでも出る。色とグラデーションは Theme.h から来る。

#include "editor/widgets/Theme.h"
#include "ui/Context.h"

namespace rm::platform {
class Gfx;
}

#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::editor::w {

enum class ButtonKind { Primary, Secondary, Ghost };

// --- 面 ------------------------------------------------------------------------------------
enum class Surface {
    Panel,          // パネル / カード / リスト: 穏やかなグラデーション、枠
    Raised,         // ボタン / 見出し: 盛り上がったグラデーション、上に明るい線、枠
    Hovered,        // マウスが乗った Raised
    Pressed,        // 押し込まれた Raised (グラデーションを逆にする)
    Sunken,         // テキストフィールド / チェックのない箱: 上のほうが暗い
    Accent,         // 主役のボタン / チェックのある箱
    AccentHovered,
    AccentPressed,
    Selected,       // 選んだ項目
    Popup,          // メニュー / ツールチップ / ダイアログ: やわらかい影、盛り上がったグラデーション、枠
};
void DrawSurface(ui::Context& c, const ui::Rect& r, Surface s, float radius = theme::Radius);
// 枠 (theme::EdgeOuter / EdgeInner) のあるパネル: 暗い線は r の 1px 外側に引くので、1px 離れた 2 つの
// パネルは 1 本の暗い継ぎ目を共有する。角ごとに別々の半径 - ほかに接する所は四角。
void DrawPanelFrame(ui::Context& c, const ui::Rect& r, ui::Corners radii);

// --- テーマの絵: いつも内容の後ろ ---------------------------------------------------------
// テーマパックのコードが描く (kOrnamentPoint で受け付ける。同じプラグインのテーマファイルが
// `name` で 1 つ指す - "ornament")。
struct OrnamentInfo {
    const char* name;
    // ウィンドウ全体の絵 (`floating`: 独立したパネルのウィンドウ - 明るめの絵)。ウィンドウの背景に描き、
    // その後、各パネルとバーの塗りの後にもう一度描く (それに切り取って)。
    void (*window)(ui::Context& c, const ui::Rect& window, bool floating);
    // パネル自身の地 (夏: 砂の粒)。パネルを塗った後、ウィンドウの絵より先に描く (絵が上になる)。null でもよい。
    void (*panel)(ui::Context& c, const ui::Rect& r, float corner);
    // パネルとバーの上にもう一度描く絵 (null: `window` を r で切り取って描く)。動く絵 (MovingBackdrop.h) は
    // ここで、同じフレームの絵を r に弱く足す (2026-11-26)。
    void (*surface)(ui::Context& c, const ui::Rect& r, float corner, bool floating) = nullptr;
    // マウスを乗せた物・選んだ物の枠を光らせる (null: ふつうの見た目)。ボタン・メニューの項目・行・タブ・カードが、
    // 乗せている間と選んでいる間に呼ぶ。描いたときは、その物のアクセントの印 (行の棒・タブの下線・カードの枠) は
    // 描かない (2026-11-26: ゲーミングの虹)。
    void (*glow)(ui::Context& c, const ui::Rect& r, float corner) = nullptr;
};
inline constexpr char kOrnamentPoint[] = "core.theme_ornament";
// フレームの最初、ウィンドウをクリアした後: 背景にテーマの絵を描く。
void DrawBackdrop(ui::Context& c, bool floating);
// 塗ったばかりの面にもう一度絵を描く (DrawPanelFrame / DrawBar がやる)。`r` に切り取る。
// (`panelThings`) 先にパックのパネル用の地 (夏: 砂の粒) も描く - バーには描かない。
void DrawBackdropOn(ui::Context& c, const ui::Rect& r, float corner = 0, bool panelThings = true);
// 箱を描かない間のボタン (メニューの項目・薄いボタン・絵だけのボタン・選んでいないタブ) の場所: テーマの絵はそこには描かない (2026-11-26: 文字の後ろの絵で
// ボタンが見づらかった)。ボタンを描く関数が毎フレーム呼ぶ。絵を描くのはボタンより先なので、前のフレームの場所を使う。
void KeepOrnamentOff(ui::Context& c, const ui::Rect& r);
// テーマの絵の上に直に置く文字 (Hub の見出し・説明など、箱の無い所): 文字のある所だけに半透明の板を敷いて
// 読めるようにする (絵は板の周りに見えたまま)。テーマの絵が無いときは、ふつうの文字と同じ。箱の上の文字には使わない。
void PlateText(ui::Context& c, const ui::Rect& r, std::wstring_view text, const ui::TextStyle& ts);
// 今のテーマが光る枠 (OrnamentInfo::glow) を持っていれば `r` に描いて true。
bool DrawThemeGlow(ui::Context& c, const ui::Rect& r, float corner);

// ウィンドウの枠の帯 (メニューバー、ステータスバー、サイドバー): 穏やかなグラデーション、枠なし。
void DrawBar(ui::Context& c, const ui::Rect& r, ui::Color base);

// --- アイコン: 線で描くので、どの大きさでも箱の真ん中に収まる ---------------------------------
enum class Icon {
    Close, Dots, DotsVertical, ChevronDown, ChevronRight, ChevronUp, ChevronLeft, Check, Dash, Object, Cube, Square, Plus, Grip, Play, Pause, Step, Stop,
    // Menu: 横線 3 本 (ハンバーガー: 隠した一覧を出す - 細いヘルプの左上)
    Menu,
    // エンティティが何か (階層、シーンビューの印)
    // Point: 場所だけのもの (点のある輪 - シーンビューの空のエンティティの印);
    // Effect: きらめき (パーティクル); Scene: 層 (シーン - 階層の一番上の行)
    Camera, Light, Point, Effect, Scene,
    // ファイルが何か (アセットパネル、参照フィールド)
    Folder, File, Image, Audio, Font, Text,
    // ここから下は絵だけ (resources/icons/。どの絵かは IconAtlas.cpp の表)。
    // 道具 (シーンビューの左の列) と、インスペクターの項目の前 (RM_PROPERTY の Icon="...")
    Cursor, Move, Rotate, Scale, Grid, RotationLock,
    // 知らせ (色付きの絵: 渡した色の透明さだけを使う)
    Warning, Error,
    // 絵はあるが、まだどこにも出していない物
    Back, Undo, Redo, Lock, Unlock, Search, Trash, Color, Settings, Help, Human, Prefab,
    BoneMoveX, BoneMoveY, BoneMoveZ, BoneRotateX, BoneRotateY, BoneRotateZ,
    // 線で描く印 (絵が無い): 描く道具 - 筆・消しゴム・ペン (点をつないで囲む)。気候のタブの地図の左の列
    Brush, Eraser, Pen,
    // 経路を試す (ナビのタブの地図の左の列): 2 つの点と、その間を曲がって結ぶ線。
    Route,
    // タイルの道具 (2D のシーンビューの帯): 四角で塗る (角に点のある四角)・スポイト (マスのタイルを取る)・
    // 塗りつぶし (傾けたバケツとしずく)・さいころ (ランダムの筆)。
    TileRect, Picker, Fill, Dice,
    // 虫 (デバッガーをつなぐ。ゲーム制作の再生ボタンの隣)
    Bug,
    // 絵のソフト (docs/PAINT.md): 目 (表示している / 隠している)・直線・図形 (四角と丸)・手のひら (表示を動かす)・
    // グラデーション (濃さの変わる縦の線の並んだ四角)・四角の範囲選択 (点線の四角)・投げ縄 (点線の輪とひも)・
    // 変形 (角につまみのある四角)
    Eye, EyeOff, Line, Shapes, Hand, Gradient, SelectRect, Lasso, Transform,
    // 入れ替える (追いかけ合う 2 本の曲がった矢印: 描く色ともう 1 つの色)
    Swap,
    // 別の窓に出す (四角から右上へ出る矢印) / 元の場所に戻す (四角へ入る矢印)
    PopOut, PopIn,
};
// `size`: 絵のアイコンの一辺 (DIP)。0 = 四角に合わせる (短い辺の 8 割。16 まで)。線で描く印は四角に合わせる。
void DrawIcon(ui::Context& c, const ui::Rect& r, Icon icon, ui::Color color, float size = 0);
// 絵のアイコンを読む GPU (App が 1 回)。読むのは初めて描くとき。GPU を作り直したら読み直す。
void InitIcons(platform::Gfx& gfx);

// --- ボタン ----------------------------------------------------------------------------------
bool Button(ui::Context& c, std::string_view id, const ui::Rect& r, std::wstring_view label,
            ButtonKind kind = ButtonKind::Secondary, bool enabled = true);
// 選べる決まった値のボタン (新しい絵の大きさのテンプレート): 左に名前、右に薄く中身 (大きさ)。`selected`: 今の値と同じ。
bool PresetButton(ui::Context& c, std::string_view id, const ui::Rect& r, std::wstring_view name, std::wstring_view detail, bool selected);
// `label` の Button がちょうど入る幅 (太字でも: Primary とほかを切り替えても幅が変わらない)。
float ButtonWidth(ui::Context& c, std::wstring_view label);
// アイコンのある小さな四角のボタン (Ghost の見た目: マウスの下のときだけ面が出る)。
bool IconButton(ui::Context& c, std::string_view id, const ui::Rect& r, Icon icon, bool enabled = true);
// `on` の間、押し込まれたままの (アクセントの) アイコンボタン - 動いている間のゲームの ▶。
// `tooltip` (省略可) はマウスの下に出る。
bool IconToggle(ui::Context& c, std::string_view id, const ui::Rect& r, Icon icon, bool on, bool enabled = true,
                std::wstring_view tooltip = {});
// IconToggle と同じ顔で、絵の代わりに線の形 (`outline`: 0..1 の点の並び。閉じた形。真ん中の正方形に入れて描く)。
// 絵の図形の道具の「どの形か」のボタン。
bool OutlineToggle(ui::Context& c, std::string_view id, const ui::Rect& r, std::span<const Vec2> outline, bool on,
                   std::wstring_view tooltip = {});
// 道具を選ぶ正方形のボタン (シーンビューの左の列: グリッド配置・選択・移動・回転・拡縮)。`on` の間は
// 押し込まれたまま (アクセント)。真ん中にアイコン (名前は `tooltip` で出す)。右クリックも返す
// (グリッド配置: 幅の箱を開く)。
ui::Context::ButtonResult ToolSquare(ui::Context& c, std::string_view id, const ui::Rect& r, Icon icon, bool on,
                                     std::wstring_view tooltip = {});
// 1 本の浮かんだ帯に横に並んだ、いくつかの選択肢の 1 つ (シーンビューの 移動 / 回転 / 拡大縮小):
// 選んだものがアクセントの色。クリックされた番号を返す。なければ -1。`tooltips` (省略可、
// ラベルごとに 1 つ) はマウスの下に出る。
int Segmented(ui::Context& c, std::string_view id, const ui::Rect& r, std::span<const std::wstring_view> labels, int selected,
              std::span<const std::wstring_view> tooltips = {});
// `labels` の Segmented がちょうど入る幅 (どの区切りも一番長いラベルの幅: 選んだ太字でも切れない)。
float SegmentedWidth(ui::Context& c, std::span<const std::wstring_view> labels);

// --- 行 (リスト、ツリー、メニュー、サイドバー) -----------------------------------------------
struct RowLook {
    bool selected = false;
    bool hovered = false;
    bool focused = true;  // リストがキーを受け取っている: 選んだ行にアクセントの棒が出る
    bool flat = false;    // 四角で、端から端まで: 線で区切ったリストの行 (Hub のページ、プロジェクトの一覧)
};
void DrawRow(ui::Context& c, const ui::Rect& r, RowLook look);
// 並べ替えのドラッグで落とす所の線 (高さ `y` の横線。RowDrag.h の DropSlot の行の上端)。
void DrawInsertLine(ui::Context& c, float x, float y, float width);
// 並びの 1 つのタイル (アセット パネルの右側): 選んだもの / マウスの下のものの面。行と同じ色で、
// 棒の代わりに、キーを受け取っている間は選んだタイルをアクセントで縁取る。
void DrawTile(ui::Context& c, const ui::Rect& r, bool selected, bool hovered, bool focused = true);
// ドラッグしているもの (ツリーの行、アセットのタイル) の札を、マウスの横に (フレームの終わりに、
// すべての上に)。`inside`: 自分の中に落とせる所の上 - 受け取る所が無くても縁取る。
void DragTag(ui::Context& c, std::wstring text, bool inside);
// クリックできる行 (ImGui の Selectable)。行を描く。行の上にあるものは呼び出し側が描く。
ui::Context::ButtonResult Selectable(ui::Context& c, std::string_view id, const ui::Rect& r, bool selected, bool flat = false);
// テーマの見本の 1 つ分: その色と、区切りの下の方に出す短い名前 (空: 出さない)、左の区切りの線を引くか。
struct ThemeSlice {
    const theme::Palette* palette = nullptr;
    std::wstring_view label;
    bool line = true;
};
// 選ぶテーマ 1 つ (テーマの画面): そのテーマ自身の色で描いた小さなウィンドウと、その下に名前。
// `slices` が 2 つ以上: 見本を縦に等しく区切り、それぞれをその色で描く ("PC の設定に合わせる" は 黒｜白、
// "季節で切り替える" は 春｜夏｜秋｜冬)。選んだものはアクセントで縁取ってチェックを付ける。
ui::Context::ButtonResult ThemeCard(ui::Context& c, std::string_view id, const ui::Rect& r, std::span<const ThemeSlice> slices,
                                    std::wstring_view name, bool selected);
// サイドバーのページへのリンク: 平らな行 (行の間の線は呼び出し側が描く)。クリックされたら true。
bool NavItem(ui::Context& c, std::string_view id, const ui::Rect& r, std::wstring_view label, bool selected);

// --- タブと見出し ----------------------------------------------------------------------------
void DrawTab(ui::Context& c, const ui::Rect& r, bool selected, bool hovered);
// 折りたためる節 (ImGui の CollapsingHeader): クリックされると `open` を反転して true を返す。
// `reserveRight` は、呼び出し側がその上に描くボタンのために右に余白を残す。
bool CollapsingHeader(ui::Context& c, std::string_view id, const ui::Rect& r, std::wstring_view title, bool& open,
                      float reserveRight = 0.f);

// --- ドロップダウンリストの顔 (リスト自体は呼び出し側が開く MenuPopup) --------------------
// `icon`: 文字の前の絵 (参照フィールド: どの種類のファイルか)。
ui::Context::ButtonResult ComboBox(ui::Context& c, std::string_view id, const ui::Rect& r, std::wstring_view text, bool enabled = true,
                                   std::optional<Icon> icon = std::nullopt);

// どこまで進んだか: 沈んだ溝を、`fraction` (0..1) までアクセントで塗る。
void ProgressBar(ui::Context& c, const ui::Rect& r, float fraction);

// --- プロファイラ (デバッグの窓) --------------------------------------------------------------
// 積み上げ棒: 1 本が 1 フレーム。`columns[i]` の値を下から順に `colors` の色で積む。`top` が上端の値、
// `guides` は横線。`selected` の棒は縁取る。押された棒の番号 (無ければ -1) を返す。
inline constexpr size_t kBarParts = 6;
struct BarColumn {
    float v[kBarParts] = {};
};
int StackedBars(ui::Context& c, std::string_view id, const ui::Rect& r, std::span<const BarColumn> columns,
                std::span<const ui::Color> colors, float top, std::span<const float> guides, int selected);
// 色の四角と名前を横に並べた凡例。使った幅を返す。
float Legend(ui::Context& c, const ui::Rect& r, std::span<const std::pair<ui::Color, std::wstring>> items);
// 木の表の 1 行: 字下げ (`depth`)、子があれば開閉の印、色の印 (`mark`。透明なら無し)、名前、右側の数の列
// (`columns`、1 列の幅 `columnW`)。行を押すと true (開閉は呼び出し側)。
bool TreeRow(ui::Context& c, std::string_view id, const ui::Rect& r, int depth, bool hasChildren, bool open, ui::Color mark,
             std::wstring_view name, std::span<const std::wstring> columns, float columnW, bool header = false);
// 時間の帯: `lane` の段に、`start` から `length` の箱 (0 .. total を r の横幅に)。`guides` は縦線。
// マウスの下の箱の番号 (無ければ -1) を返す。
struct TimeBlock {
    float start = 0, length = 0;
    int lane = 0;
    ui::Color color;
    std::wstring label;
};
inline constexpr float kTimeLaneH = 20;
int Timeline(ui::Context& c, const ui::Rect& r, std::span<const TimeBlock> blocks, float total, std::span<const float> guides);

// リストの事実 1 つ (デバッグパネル): 名前が左に薄く (`labelWidth`)、値が右に。
// `lit`: 値をアクセントで (押されているボタン、オンになっているもの)。
void InfoRow(ui::Context& c, const ui::Rect& r, std::wstring_view label, std::wstring_view value, float labelWidth, bool lit = false);
// 同じで、値を危険の色にしたもの (目立たせたいエラー: 失敗したビルド)。
void InfoRowDanger(ui::Context& c, const ui::Rect& r, std::wstring_view label, std::wstring_view value, float labelWidth);
// ファイルフォルダーの形のウィンドウ (ゲーム制作の デバッグ): シートの上に立つタブ。選んでいない
// タブを描き、次にシート、最後に選んだタブを描く - それはシートの色でシートにつながる (間に線がない)。
// FolderTab: クリックされたら true。squareTopLeft: 最初のタブを選んでいる (その下のシートの角は
// タブ側なので丸くしない)。
bool FolderTab(ui::Context& c, std::string_view id, const ui::Rect& r, std::wstring_view label, bool selected, float radius);
void DrawFolderSheet(ui::Context& c, const ui::Rect& r, float radius, bool squareTopLeft);

// 時間に沿った値、新しいものが右 (デバッグパネルのフレーム時間): `a` はアクセントの線、
// `b` (空でもよい) は警告の色の線、下が 0 で上が `top` (それより高いものは切る);
// `guides`: その値の所に横切る薄い線。
void LineGraph(ui::Context& c, const ui::Rect& r, std::span<const float> a, std::span<const float> b, float top, std::span<const float> guides);

// --- 線とヒント ------------------------------------------------------------------------------
void Separator(ui::Context& c, float x, float y, float width);
// 色見本 (インスペクターの色の欄、気候の種類の行): `color` (ユーザーのデータの色) の角の丸い四角と縁。
void DrawSwatch(ui::Context& c, const ui::Rect& r, ui::Color color);
// 透明の所の市松模様 (絵のキャンバス・色見本の後ろ)。`cell`: ます目の一辺 (DIP)。
void DrawChecker(ui::Context& c, const ui::Rect& r, float cell = 8.f);
// 透明度のある色見本 (後ろに市松)。
void DrawAlphaSwatch(ui::Context& c, const ui::Rect& r, ui::Color color);
// 色を選ぶボタン (絵のソフトの道具の列: 描く色・もう 1 つの色・透明)。`on`: 使っている色 (アクセントの縁)。
ui::Context::ButtonResult SwatchButton(ui::Context& c, std::string_view id, const ui::Rect& r, ui::Color color, bool on, std::wstring_view tooltip = {});
// 色を選ぶ (絵のソフトの「色」): 左に 彩度 (横) と明るさ (縦) の四角、右に色相の帯と透明度の帯 (縦)。
// h・s・v・a は 0..1 (h は一周)。ドラッグの間ずっと変わり、変わったフレームで true。色相は呼ぶ側が持つ
// (灰色にしても色相を忘れない)。高さは r.h、四角は高さに合わせた正方形 (幅が足りなければ幅に)。
bool ColorPicker(ui::Context& c, std::string_view id, const ui::Rect& r, float& h, float& s, float& v, float& a);

// 絵のキャンバス (絵のソフト): 絵の後ろの面。
void DrawCanvasBack(ui::Context& c, const ui::Rect& r);
// 絵 (`bitmap`) を `r` に: 後ろに市松、縁に線。flipH / flipV: 見た目だけ裏返す (表示の反転)。
// crisp: ピクセルをぼかさない (大きく拡大したとき: ドット絵が見える)。
void DrawCanvasPicture(ui::Context& c, const ui::Rect& r, ID2D1Bitmap* bitmap, bool crisp, bool flipH, bool flipV);
// 筆の大きさの輪 (マウスの所。どの色の絵の上でも見えるよう、暗い縁と明るい線の 2 重)。
void DrawBrushCursor(ui::Context& c, float cx, float cy, float radius);
// 紐で引く (絵の線の補正) の紐: 筆の所 (bx, by) からペンの所 (px, py) までの線と、ペンの所の小さな点。
void DrawStringGuide(ui::Context& c, float bx, float by, float px, float py);
// グラデーションの始めと終わり (確定するまで動かせる): 2 点を結ぶ線と、丸いつまみ 2 つ (`hot`: 0 / 1 のつまみを
// 明るく。-1: なし)。
void DrawGradientHandles(ui::Context& c, float x0, float y0, float x1, float y1, int hot);
// 選んでいる範囲の点線 (線分 x0, y0, x1, y1 の並び。画面の座標)。黒と白の点線で、`phase` (ピクセル) ずらすと動いて見える。
void DrawMarchingAnts(ui::Context& c, std::span<const float> segments, float phase);
// 変形の枠: 4 つの角 (左上・右上・右下・左下。画面の座標) を結ぶ線と、角と辺の真ん中の 8 つの四角いつまみ
// (`hot`: 明るくするつまみ 0..7 = 左上・右上・右下・左下・上・右・下・左。-1: なし)。
void DrawTransformBox(ui::Context& c, std::span<const Vec2> corners, int hot);
// グラデーションの見本の帯 (色の点 pos 0..1 と色)。左が始め。
struct GradientBarStop {
    float pos;
    Color color;
};
void GradientBar(ui::Context& c, const ui::Rect& r, std::span<const GradientBarStop> stops);

// 試し書きの箱 (筆圧のカーブを合わせる): 押している間の点を丸でつないで描く。丸の半径 (DIP) は `radius(押し方)` で、
// 毎フレームそれで描き直す (カーブを変えると、前に書いた線の太さも変わって見える)。ペンが触れている間はその押し方
// (0..1)、ほかは -1 を返す。
struct PressurePadState {
    struct Sample {
        float x = 0, y = 0;  // 箱の左上から (DIP)
        float pressure = 1;  // 押し方 (マウス: 1)
    };
    std::vector<std::vector<Sample>> strokes;  // (消すときは呼ぶ側が clear)
    bool drawing = false;
};
float PressurePad(ui::Context& c, const ui::Rect& r, PressurePadState& st, const std::function<float(float)>& radius);

// --- 地図 (真上から見た絵の上に描くもの: 気候のタブ) ----------------------------------------
// 塗った所 (同じ色のマスの並び 1 つ): `color` (ユーザーのデータの色) を、下の絵が透けるように。
void DrawMapPaint(ui::Context& c, const ui::Rect& r, ui::Color color);
// マス目の線: `area` の中に、(x0, y0) を通って `step` DIP ごと。薄く。
void DrawMapGrid(ui::Context& c, const ui::Rect& area, float x0, float y0, float step);
// 地図の上の線 (気候エリアの縁など)。
void DrawMapLine(ui::Context& c, float x1, float y1, float x2, float y2, ui::Color color);
// 塗る筆の輪 (真ん中と半径 DIP)。`erase`: 消しゴム (危険の色)。
void DrawMapBrush(ui::Context& c, float cx, float cy, float radius, bool erase);
// 値の色のマス (気候のタブの「見る」: 気温・湿り気・雲)。`color` は theme::MapTemperature などのもの。
// `strength`: 濃さに掛ける (0 .. 1。雲を塗った割合)。
void DrawMapHeat(ui::Context& c, const ui::Rect& r, ui::Color color, float strength = 1.f);
// 色の目盛り: 左から右へ `ramp` (0 .. 1) の色の帯、その下に左端・右端の値、上に見出し。
void DrawMapLegend(ui::Context& c, const ui::Rect& r, std::wstring_view title, ui::Color (*ramp)(float), std::wstring_view low, std::wstring_view high);
// ペンで囲んだ形 (画面の点。閉じていない = 描いている途中: `tail` があればそこまで線を伸ばす)。
// `fill`: 中を薄く塗る色 (透明 = 塗らない)。`selected`: 縁をアクセントの色にし、点の印を出す。
// `hot`: 印を大きくする点 (マウスが上にある。-1: 無し)。
void DrawMapShape(ui::Context& c, std::span<const Vec2> points, bool closed, ui::Color fill, bool selected, int hot = -1,
                  const Vec2* tail = nullptr);
// ナビメッシュの多角形 1 つを、真上から見た地図に薄く塗る (縁は描かない: DrawMapLine で)。`color`: エリアの色。
void DrawMapFill(ui::Context& c, std::span<const Vec2> points, ui::Color color);
// 地図の上の道 (経路を試す): 角の点を結ぶ太い線と、始め・終わりの丸。点が 1 つなら始めの丸だけ。
void DrawMapRoute(ui::Context& c, std::span<const Vec2> points);
// 地図の上のナビの動く者: 体の丸 (`radius` DIP) と、進む向き (`dx`, `dy`: 画面の向き。0 なら向きなし)。
void DrawMapAgent(ui::Context& c, float x, float y, float radius, float dx, float dy);
// カーソルの所の値 (地図の上の小さな札)。
void DrawMapReadout(ui::Context& c, float x, float y, std::wstring_view text);
// 縦の区切り線 (並んだ 2 つの部分の間: アセット パネルの木と並び)。
void VSeparator(ui::Context& c, float x, float y, float height);
// マウスの横のヒント。フレームの最後に (何よりも上に) 描く。
void Tooltip(ui::Context& c, std::wstring_view text);
// "…" で切れた文字 (ui::Painter::Text が切る) の上にマウスがあれば、その全文を札で出す (2026-12-07 ROADMAP 16)。
// このフレームにほかの札が出ていれば出さない。窓がフレームの最後に 1 回呼ぶ (ポップアップを描いた後: その中の文字も)。
void CutTextTooltip(ui::Context& c);

// 1 行のテキストフィールド (IME、選択、クリップボード)。値が変わったら true を返す。
// マウスのドラッグで選び、ダブルクリックで全部選ぶ。selectAllOnFocus: フィールドに入るクリックが
// 全部を選ぶ (上から打ち込む値 - インスペクターのフィールド); フィールドに入るドラッグは、
// 代わりに通った範囲を選ぶ。
bool TextField(ui::Context& c, std::string_view id, const ui::Rect& r, std::string& valueUtf8,
               std::wstring_view placeholder = {}, bool enabled = true, bool selectAllOnFocus = false);

// ラベル付きのチェックボックス。値が変わったら true を返す。
// mixed: まとめて編集しているオブジェクトが一致しない - チェックの代わりに横棒を出す。クリックするとオンになる。
bool Checkbox(ui::Context& c, std::string_view id, const ui::Rect& r, bool& value, std::wstring_view label, bool mixed = false);
// 数の付いたチェックボックス (コンソールの Info / Warn / Error): [箱] 印 ラベル 数 の並び。`count` は太字の
// `countColor` で。`label` は空でもよい (狭いとき: チェックと印と数だけ)。値が変わったら true。
// 要る幅: CheckboxCountWidth (`count` が空なら、ふつうの Checkbox の幅)。
// `mark` (省略可): ラベルのすぐ前に出す印 (警告 / エラーの絵)。`markAlpha` の濃さで (数が 0 のとき薄く)。
bool CheckboxCount(ui::Context& c, std::string_view id, const ui::Rect& r, bool& value, std::wstring_view label,
                   std::wstring_view count, ui::Color countColor, std::optional<Icon> mark = std::nullopt,
                   float markAlpha = 1.f);
float CheckboxCountWidth(ui::Context& c, std::wstring_view label, std::wstring_view count = {},
                         std::optional<Icon> mark = std::nullopt);
// テキストフィールドの数 (ビューの設定 - シーンビューの刻み): フォーカスがある間は打ったままの
// 文字、それ以外は値 (`text` がフレームの間それを持つ)。`value` が変わったら true: 数が
// 打たれた (min .. max に収める); 数でない文字は何も変えない。
bool NumberField(ui::Context& c, std::string_view id, const ui::Rect& r, float& value, float min, float max, std::string& text);
// 混ぜる図 (アニメーションの 1D / 2D のブレンド): 数直線 (twoD = false) か平面の上の点と、試す印 (1D: ▼ / 2D: ＋)。
// 点も印もドラッグで動かせる。点の丸は重み (0..1) が大きいほどアクセントの色で大きい。範囲は点と印が入るように
// 自分で決める (少し余白)。点を動かしている間は `result.dragged` にその番号と新しい場所、印を動かしたら `markerMoved`。
struct PlotPoint {
    Vec2 at;                 // (1D: x だけ)
    std::wstring_view label;
    float weight = 0;        // 今の重み (0..1)
};
struct PlotResult {
    int dragged = -1;        // 動かしている点 (-1: 無し)
    Vec2 to{};               // その新しい場所
    bool released = false;   // 点を離した (編集の終わり)
    bool markerMoved = false;
};
PlotResult BlendPlot(ui::Context& c, std::string_view id, const ui::Rect& r, std::span<const PlotPoint> points, bool twoD, Vec2& marker,
                     bool markerEditable = true);
// 中のものを選ぶためにドラッグして作る四角 (シーンビュー): 薄いアクセントと、その縁。
void DrawSelectionBand(ui::Context& c, const ui::Rect& r);
// 携帯電話のようなスイッチ: 長い丸い溝と、オンのときに右へ滑る丸いつまみ (溝はアクセントの色に
// 変わる)。`offLabel` / `onLabel` (省略可) はその左 / 右に立つ。選んでいるほうが明るい。
// どこをクリックしても反転する。クリックされたら true を返す (`on` が変わった)。
// 必要な幅: SwitchWidth。
bool Switch(ui::Context& c, std::string_view id, float x, float y, bool& on, std::wstring_view offLabel = {},
            std::wstring_view onLabel = {});
float SwitchWidth(ui::Context& c, std::wstring_view offLabel = {}, std::wstring_view onLabel = {});
inline constexpr float kSwitchH = 22.f;

// タイルの格子 (パネル「タイル」のパレットとタイルセット): 画像 `bitmap` を `r` いっぱいに描き (`crisp`:
// 最近傍で拡大。ドット絵)、切ったセルの線と、選んだ四角を重ねる。セルの場所はピクセルで (`r` は画像全体を
// `zoom` 倍したもの)。クリックで 1 つ、ドラッグで四角を選ぶ: 離したフレームに true を返し `selection` を
// 新しい値にする。`selection` の幅が 0: 選んでいない (枠を出さない)。`pick` が false なら見せるだけ。
struct TileGridCut {
    int columns = 0, rows = 0;            // セルの数
    float cellW = 16, cellH = 16;         // セルの大きさ (ピクセル)
    float margin = 0, spacing = 0;        // 画像の縁の余白・セルの間 (ピクセル)
    float zoom = 1;                       // 1 ピクセル = zoom DIP
};
struct TileSelection {
    int column = 0, row = 0, width = 0, height = 0;
    bool operator==(const TileSelection&) const = default;
};
// セルの上に重ねる形 (タイルの当たり・オートタイルの印): セルの中の点 (0〜1、Y が上) の凸の多角形。
struct TileMark {
    int column = 0, row = 0;
    std::vector<Vec2> points;
    ui::Color color{0, 0, 0, 0};  // 透明: 当たりの色 (縁も引く)。色を持つ: その色で塗るだけ (印)
};
bool TilePalette(ui::Context& c, std::string_view id, const ui::Rect& r, ID2D1Bitmap* bitmap, bool crisp, const TileGridCut& cut,
                 TileSelection& selection, bool pick = true, std::span<const TileMark> marks = {});
// タイルを `parts` x `parts` の小さなますに分けて塗る (オートタイルの印)。`sx` は左から、`sy` は上から。
struct TileBitHit {
    int column = 0, row = 0, sx = 0, sy = 0;
    bool operator==(const TileBitHit&) const = default;
};
// TilePalette と同じ絵と格子と `marks` を描き、押してドラッグした小さなますを集める。離したフレームに true で、
// `hits` に通った順 (重なりなし)。
bool TileBits(ui::Context& c, std::string_view id, const ui::Rect& r, ID2D1Bitmap* bitmap, bool crisp, const TileGridCut& cut,
              std::span<const TileMark> marks, int parts, std::vector<TileBitHit>& hits);
// 形の点を置く (タイルの当たりの「自分で描く」): `r` (正方形) に画像 `bitmap` の一部 `source` (ピクセル) を拡大して描き、
// 包む形 `outline` (点 0〜1、Y が上。呼ぶ側が凸にしたもの) と点 `points` を重ねる。左クリック: 点を足す (点の上なら
// つかんで動かす)・右クリック: 近い点を消す。変わり終えた (離した・消した) フレームに true。ドラッグの間も
// `points` は動く (呼ぶ側の写しを渡す)。`other`: 編集していないもう 1 つの形 (薄く描くだけ。空: 無し)。
bool ShapePoints(ui::Context& c, std::string_view id, const ui::Rect& r, ID2D1Bitmap* bitmap, const ui::Rect& source, bool crisp,
                 std::span<const Vec2> outline, std::vector<Vec2>& points, std::span<const Vec2> other = {});

// コマの帯 (コマのクリップ集の並び): 画像の一部 (`cells`: ビットマップのピクセル) を左から右へ (幅で折り返す) 小さく並べ、
// 下にコマの番号 `labels`。`current`: 強調する番号 (-1: 無し。再生の今のコマ)。× (マウスを載せると出る) か右クリックで
// 外す・ドラッグして別の位置に離すと動かす・クリックで選ぶ。返り値は、このフレームに起きたこと (-1: 無し)。
// 高さは FrameStripHeight。
struct FrameStripResult {
    int clicked = -1, removed = -1, moveFrom = -1, moveTo = -1;
};
inline constexpr float kFrameStripCell = 40.f;
float FrameStripHeight(float width, size_t count);
FrameStripResult FrameStrip(ui::Context& c, std::string_view id, const ui::Rect& r, ID2D1Bitmap* bitmap, bool crisp, std::span<const ui::Rect> cells,
                            std::span<const int> labels, int current = -1);

// 部品の大きな絵のボタン (タイルの部品の一覧): 画像の一部 `source` (ビットマップのピクセル) を形を保って四角に入れ、
// 下に名前。`selected` は強い枠。押されたら true。`hovered`: マウスが上にある。
inline constexpr float kPartButtonW = 68.f, kPartButtonH = 84.f;
bool PartButton(ui::Context& c, std::string_view id, const ui::Rect& r, ID2D1Bitmap* bitmap, bool crisp, const ui::Rect& source,
                std::wstring_view name, bool selected, bool* hovered = nullptr);

// ファイルの小さな絵 (アセットパネルのサムネイル): 薄い四角の上に、形を保って `r` の中に収める。
// `dimmed` のときは薄く。
void DrawThumbnail(ui::Context& c, const ui::Rect& r, ID2D1Bitmap* bitmap, bool dimmed = false);
// フォントの見本: `collection` の書体 `family` で、幅 r.w に折り返して描く (高さを返す)。UI の書体とは別 (フォントのプレビュー)。
float FontSample(ui::Context& c, const ui::Rect& r, IDWriteFactory* dwrite, IDWriteFontCollection* collection, const std::wstring& family,
                 std::wstring_view text, float size);

// スライダー: 細い溝 (つまみまでがアクセント) と丸いつまみ。どこでも押してドラッグすると
// `value` が min と max の間で決まる (外に出ても、離すまでマウスに付いていく)。
// 値を変えている間 true を返す。
bool Slider(ui::Context& c, std::string_view id, const ui::Rect& r, float& value, float min, float max);

// --- ミキサー (音のミキサーのパネル: docs/AUDIO_MIXER.md 5 章) -----------------------------------------
// 縦のフェーダー: 細い溝 (つまみから下がアクセント)・目盛り (`ticks`: 0..1 の位置に短い線。`detent` の所は長く)・
// 横長のつまみ。上が 1。押してドラッグすると `position` (0..1) が動く (押した所へは飛ばず、動かした分だけ。Shift を
// 押している間は 1/10 の細かさ)。`detent` (0..1。< 0: なし) の近くでは止まる (Shift の間は止まらない)。
struct FaderResult {
    bool changed = false;  // このフレームで position が変わった
    bool held = false;     // 押している (ドラッグ中)
    bool pressed = false;  // このフレームで押し始めた
    bool reset = false;    // ダブルクリック (呼ぶ側が既定の値に戻す)
    bool rightClicked = false;
};
FaderResult VFader(ui::Context& c, std::string_view id, const ui::Rect& r, float& position, std::span<const float> ticks,
                   float detent = -1.f, bool enabled = true);
// 音の大きさのメーター (縦の棒): 下から `level` (0..1) まで塗り、`hold` (0..1。< 0: なし) に短い線 (少しの間残す最大)。
// `warn` より上は「大きい」、`clip` より上は「割れる手前」の色 (どれも 0..1 の位置)。`active` が false: 空の溝だけ
// (Play 中でない)。
void LevelMeter(ui::Context& c, const ui::Rect& r, float level, float hold, float warn, float clip, bool active);
// 「この値は別の所 (スナップショット) に覚えてある」の小さな丸い印 (theme::OverrideMark)。(cx, cy) が真ん中。
void OverrideMark(ui::Context& c, float cx, float cy);
// 曲線の欄 (音源の距離の曲線): 0..1 x 0..1 の図 (右へ x、上へ y) に、薄い参考の折れ線 `reference`、曲線 `line`
// (アクセント)、動かせる点 `points`、縦の目安の線 `guidesX` (x の所)。点をドラッグ (図の中に収める)・何も無い所を
// ダブルクリックで足す・点を右クリックで消す (どれも呼ぶ側が値を変える)。
struct CurveEditResult {
    int dragged = -1;       // 動かしている点 (-1: 無し)
    Vec2 to{};              // その新しい場所 (0..1)
    bool pressed = false;   // このフレームで点を押し始めた (1 回のドラッグの始め)
    bool released = false;  // 点を離した (編集の終わり)
    bool added = false;     // 何も無い所をダブルクリックした
    Vec2 at{};              // その場所 (0..1)
    int removed = -1;       // 右クリックした点 (-1: 無し)
};
CurveEditResult CurveEditor(ui::Context& c, std::string_view id, const ui::Rect& r, std::span<const Vec2> points, std::span<const Vec2> line,
                            std::span<const Vec2> reference = {}, std::span<const float> guidesX = {});
// 向きの円 (立体音響の試し聞き: docs/AUDIO_MIXER.md 9 章): 上から見た頭のまわり。`r` の真ん中に入るだけ大きい円・
// 前後左右の薄い線・距離の輪 (`rings`: 半径に対する 0..1)・真ん中に頭の印 (鼻が上 = 前、両側に耳) と、動かせる点
// `point` (半径 1 の円の中。x: 右、y: 前 = 画面の上)。円のどこを押してもそこへ点が来て、そのままドラッグで動く (円の外は
// 縁に収める)。ダブルクリック: reset (呼ぶ側が前へ戻す)。
struct DirectionPadResult {
    bool changed = false;  // このフレームで point が変わった
    bool held = false;     // 押している (ドラッグ中)
    bool pressed = false;  // このフレームで押し始めた
    bool reset = false;    // ダブルクリック
};
DirectionPadResult DirectionPad(ui::Context& c, std::string_view id, const ui::Rect& r, Vec2& point, std::span<const float> rings = {},
                                bool enabled = true);

// --- 時間の帯 (モデルのクリップの帯: 0 から `duration` 秒の目盛りの上に、時刻に置いた印) -----------
// 帯は 3 段: 上が印の名前、真ん中が溝 (印の ▲ と縦の線)、下が目盛りの秒。高さは kTimeStripHeight。
inline constexpr float kTimeStripHeight = 58.f;
// 時刻 `t` の帯の上の x と、その逆 (帯の外は 0 と `duration` に収める)。
float TimeStripX(const ui::Rect& r, float duration, float t);
float TimeStripTime(const ui::Rect& r, float duration, float x);
// 溝と目盛り (詰まらない間: 0.1 / 0.2 / 0.5 / 1 / 2 / 5 … 秒) とその秒の数。`cursor` >= 0: その時刻に縦の線。
void DrawTimeStrip(ui::Context& c, const ui::Rect& r, float duration, float cursor = -1.f);
// 時刻の印 1 つ: 溝の中の ▲ と縦の線、上に名前 (`x` は TimeStripX)。押せる所は TimeMarkerRect。
ui::Rect TimeMarkerRect(const ui::Rect& strip, float x);
void DrawTimeMarker(ui::Context& c, const ui::Rect& strip, float x, std::wstring_view label, bool selected, bool hovered);
// タイムラインのタブ (plugins/rm_engine/timeline) の段 1 つの中身。x は TimeStripX (同じ x と幅の四角で)。
// キー: 段の真ん中の ◆ (`hold`: 次のキーまで止まる = 四角)。帯: 段の中の角の丸い棒と名前。イベント: 縦の線と旗と名前。
// 押せる所は TimelineKeyRect / 帯の四角 / TimelineEventRect。今の時刻の縦の線は DrawTimelineCursor。
inline constexpr float kTimelineLaneH = 26.f;
ui::Rect TimelineKeyRect(const ui::Rect& lane, float x);
void DrawTimelineKey(ui::Context& c, const ui::Rect& lane, float x, bool hold, bool selected, bool hovered);
void DrawTimelineSpan(ui::Context& c, const ui::Rect& bar, std::wstring_view label, bool selected, bool hovered);
ui::Rect TimelineEventRect(const ui::Rect& lane, float x);
void DrawTimelineEvent(ui::Context& c, const ui::Rect& lane, float x, std::wstring_view label, bool selected, bool hovered);
void DrawTimelineCursor(ui::Context& c, float x, float top, float bottom);

// タイトルバー付きの角の丸いパネル。内容の領域を返す。
ui::Rect Panel(ui::Context& c, const ui::Rect& r, std::wstring_view title);

// 縦のスクロール。内容を Begin と End の間に描き、返された値だけずらす。
float BeginScroll(ui::Context& c, std::string_view id, const ui::Rect& view, float contentHeight);
void EndScroll(ui::Context& c, std::string_view id, const ui::Rect& view, float contentHeight);
// 次の BeginScroll で末尾へ飛ぶ (新しい出力を追うコンソール用)。
void ScrollToEnd(ui::Context& c, std::string_view id);
// 今 (このフレームの EndScroll の後で) 末尾にいるか。中身が見える高さに収まるときも true
// (コンソール: 一番下にいる間だけ新しい出力を追う)。
bool ScrollAtEnd(ui::Context& c, std::string_view id, const ui::Rect& view, float contentHeight);

// --- ポップアップメニュー ---------------------------------------------------
struct MenuItem {
    std::wstring label;
    std::wstring shortcut;
    bool enabled = true;
    bool separator = false;
    bool checked = false;  // ラベルの前のチェックマーク
    bool submenu = false;  // 別のメニューを開く (右に ▸。ActionMenu のフォルダー)
};

struct Popup {
    bool open = false;
    bool fresh = false;  // このフレームの間に開いた: 開いたクリックは「外」のクリックではない
    float x = 0, y = 0;
    std::wstring sub;  // ActionMenu: 今メニューが開いているフォルダー ("追加/3D オブジェクト"; "" = なし)
    void OpenAt(float px, float py) {
        open = true;
        fresh = true;
        x = px;
        y = py;
        sub.clear();
    }
};

// 開いているポップアップを描く。クリックされた項目の番号か -1 を返す。
// 選ぶ・Escape・外のクリックで閉じる (そのクリックは受け止める)。
int MenuPopup(ui::Context& c, Popup& popup, const std::vector<MenuItem>& items, float width = 240.f);
// MenuPopup が使う四角 (ビューポートの中に収めた後)。
ui::Rect MenuRect(const ui::Context& c, const Popup& popup, const std::vector<MenuItem>& items, float width = 240.f);

// 何かをするメニューの行。ショートカットを付けてもよい。ソフトが埋めるメニュー
// (階層の右クリックメニュー、インスペクターのブロックのメニュー ...) が使う。
struct Action {
    std::wstring label;
    std::function<void()> run;  // 区切りなら空
    bool enabled = true;
    bool separator = false;
    ui::Key key = ui::Key::None;
    bool ctrl = false, shift = false;
    // 入っているフォルダー ("3D"、"UI"、"物理/2D"; 空 = 一番上)。ActionPicker: リストの中で開閉する
    // フォルダー。ActionMenu: フォルダーの名前の行が、中にあるもののメニューを開く (マウスが行の上に
    // あるとき、横に): 追加 ▸ 3D オブジェクト ▸ 箱。
    std::wstring folder;
};
std::wstring ShortcutText(const Action& a);  // "Ctrl+D"、"Delete"、"" (ショートカットなし)
// `popup` を (開いていれば) `actions` と一緒にフレームの最後に描き (パネルに切られない)、
// 選ばれた行を実行する。リストはメニューが閉じるまで呼び出し側が持っておく。フォルダーの
// アクション (Action::folder) はそれぞれ別のメニューに入る (Esc で最後に開いたものを閉じる。
// 全部の外をクリックすると全部閉じる)。
void ActionMenu(ui::Context& c, Popup& popup, const std::vector<Action>& actions);

// アクションを 1 つ選ぶパネル (インスペクターの 部品を足す): 上に `title` と ×、検索ボックス、
// その下にフォルダー (Action::folder) ごとのアクション。各フォルダーはその行で開閉する。
// ActionMenu のようにフレームの最後に描き、選ばれたアクションを実行して閉じる; × / Esc /
// 外のクリックでも閉じる。Enter は入力した文字で見つかった最初のものを実行する。上の部分
// (タイトルのある所) をドラッグすると別の所へ動かせる。どのフォルダーが開いているか、どこへ
// 動かしたかは呼び出し側が持つ (開くたびに引き継ぐ); 検索は開くたびに空から始まる。メニューより
// 広くて他のパネルを覆う: 開いている間は、その下の画面が入力を受けないようにする (EditorScreen がやる)。
struct PickerState {
    std::string search;
    std::set<std::wstring> open;  // 開いているフォルダーのパス (最初は全部閉じている)
    bool placed = false;          // 上の部分で動かした: x, y に開く (そうでなければ呼び出し側が開く所)
    float x = 0, y = 0;
    bool dragging = false;        // 上の部分をつかんでいる: その中のマウスの位置
    float grabX = 0, grabY = 0;
};
void ActionPicker(ui::Context& c, Popup& popup, PickerState& state, const std::vector<Action>& actions, std::wstring title,
                  float width = 320.f);

// 1 つのものを選ぶリスト。上に検索ボックスがある (参照フィールドの選択肢)。MenuPopup のように
// フレームの最後に呼ぶ。`search` は入力された文字 (呼び出し側が持ち、それに合う行だけを並べる)。
// クリックされた行 - または Enter なら最初の行 - を返して閉じる; なければ -1。
struct PickRow {
    std::wstring name;
    std::wstring detail;  // 薄く、右に (どこにあるか)
    bool hasIcon = false;
    Icon icon = Icon::File;
};
// `picture` (省略可): 行 i の小さな絵。見えている行についてだけ呼ばれる (null: その行のアイコン);
// `rowHeight` でそのための場所を作る。
int PickerPopup(ui::Context& c, Popup& popup, std::string_view id, std::string& search, std::span<const PickRow> rows,
                float width = 320.f, float rowHeight = 26.f, const std::function<ID2D1Bitmap*(size_t row, float size)>& picture = {});

// --- あるパネルから別のパネルへものをドラッグする (アセットや階層の項目を インスペクターの参照
// フィールドへ)。マウスは 1 つなので、プログラム全体で一度に 1 つのものだけ。元のパネルが、ドラッグが
// 続く間これを設定し、ボタンを離したときに終わらせる; 受け取る所は DropTarget に聞く。マウスを
// 捕まえているウィンドウがドラッグを見る; マウスがプログラムの別のウィンドウの上にあるときは、
// エディターがそのウィンドウに場所を伝え (SetDragElsewhere)、そこの受け取る所も光って
// ものを受け取る (独立したウィンドウに出したパネル)。
struct DragThing {
    std::string kind;                 // それが何か: "asset" (values: id) / "item" (values: 階層の項目の id) / kDragName
    std::vector<std::string> values;  // 1 つ以上
};
// 名前を渡すドラッグの kind (values[0]: 名前。アセットのパネルの子のタイル: モデルのクリップなど)。インスペクターの選ぶ欄は、
// 落とした名前が選べるものの中にあれば受け取る。
inline constexpr char kDragName[] = "name";
void SetDragThing(DragThing thing);
// このフレームの最後にドラッグを終わらせる: 同じフレームで後から描く場所には、離されたことが見える。
void EndDragThing(ui::Context& c);
const DragThing* DraggedThing();
// ドロップできる場所。`accepts` が受け付けるものが `r` の上にある間、縁取る; そこでマウスが
// 離されたらそのものを返す (そうでなければ null)。
const DragThing* DropTarget(ui::Context& c, const ui::Rect& r, const std::function<bool(const DragThing&)>& accepts);
// DropTarget の枠を描かない形 (受ける側が行き先を自分で描く: 木の行の間の線)。`accepts` が受け付けるものが `r` の上に
// ある間、そのものとマウスの位置 (このウィンドウの DIP) を返す。released: このフレームでそこで離した。
struct DropHover {
    const DragThing* thing = nullptr;  // null: 受け付けるものが上に無い
    bool released = false;
    float x = 0, y = 0;
};
DropHover HoverDrop(ui::Context& c, const ui::Rect& r, const std::function<bool(const DragThing&)>& accepts);
// マウスの下の DropTarget がこのフレームでものを受け取ったか (マウスの横のタグがそれを示す)。
// 読むと忘れる - 1 フレームに 1 回、最後に呼ぶ。
bool TakeDragAccepted();
// ドラッグしているものが別のウィンドウの上にある (`target`: その context; x, y: そこでのマウスの
// 位置、DIP); `released`: そこで離した。target が null なら: 私たちのどのウィンドウの上でもない。
void SetDragElsewhere(const ui::Context* target, float x, float y, bool released);
// 今のドラッグの場所。伝えられたウィンドウ用 (SetDragElsewhere): なければ null。
const ui::Context* DragElsewhereTarget();
// ウィンドウのフレームの最後: そこへ渡されたドロップは使い切る (受け取られたかどうかに関わらず)。
void EndDragFrame(ui::Context& c);

// --- モーダルダイアログ -------------------------------------------------------
// 画面を暗くして、ダイアログの箱とタイトルを描き、内容の領域を返す。
ui::Rect BeginModal(ui::Context& c, float width, float height, std::wstring_view title);

}  // namespace rm::editor::w
