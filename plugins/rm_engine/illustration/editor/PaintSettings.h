#pragma once
// 絵のソフトのデータの型 (憲法 9: 保存・インスペクター・Undo はここから作る)。設計: docs/PAINT.md 4・10 章。
//
//   LayerInfo      レイヤー 1 枚の性質。ファイル (.rmillust) に入り、核のインスペクターで編集する (Undo に積む)
//   *ToolSettings  道具ごとの設定。見た目の好みなので Undo に積まず、プロジェクトのデータにしない
//                  (UserSettings/Layout.json の「見え方」に残す: Software::SaveView)

#include "base/Math.h"
#include "core/reflect/Reflect.h"

#include <string>

namespace rm::illustration {

// トーン (漫画の網点。docs/PAINT.md 7 章・NEXT_DESIGN 17-d。計算は core/paint/Halftone.h)。トーンのレイヤーは普通に
// 描け、描いた所が網点で見える。網点の濃さ = 描いた濃さ (黒 = 1) x 「濃さ」(2026-12-20 ユーザー)。網点の細かさは
// 線数 (lpi。絵の解像度 dpi で割る) かピクセルで決める (2026-12-20 ユーザー: 両方を切り替え)。
RM_ENUM(Label="トーンの模様")
enum class ToneKind {
    RM_ITEM(Label="なし (普通のレイヤー)") None,
    RM_ITEM(Label="網点 (丸)") Dot,
    RM_ITEM(Label="網点 (四角)") Square,
    RM_ITEM(Label="線") Line,
    RM_ITEM(Label="十字") Cross,
    RM_ITEM(Label="砂目") Sand,
};

RM_ENUM(Label="網点の細かさの決め方")
enum class ToneUnit {
    RM_ITEM(Label="線数 (lpi)") Lpi,
    RM_ITEM(Label="ピクセル") Pixels,
};

RM_STRUCT(Label="トーン")
struct LayerTone {
    RM_PROPERTY(Edit, Label="模様", Tooltip="なし以外にすると、このレイヤーに描いた所が網点で見えます (黒で描いた所 = 下の「濃さ」。薄い色やグラデーションで描くと薄い網点)") ToneKind kind = ToneKind::None;
    RM_PROPERTY(Edit, Label="細かさの決め方", Tooltip="線数: 1 インチに並ぶ網点の数 (漫画では 60 前後)。絵の解像度 (編集のメニュー) で割ってピクセルにします / ピクセル: 網点の間隔を直に", ShowIf="kind=Dot|Square|Line|Cross|Sand") ToneUnit unit = ToneUnit::Lpi;
    RM_PROPERTY(Edit, Label="線数", Tooltip="1 インチに並ぶ網点の数 (lpi)。大きいほど細かい", Min=5, Max=200, Step=0.1, Decimals=1, ShowIf="kind=Dot|Square|Line|Cross|Sand&unit=Lpi") float lpi = 60.f;
    RM_PROPERTY(Edit, Label="間隔", Tooltip="網点の間隔 (絵のピクセル。2 以上)", Min=2, Max=200, Step=0.1, Decimals=1, ShowIf="kind=Dot|Square|Line|Cross|Sand&unit=Pixels") float pixels = 6.f;
    RM_PROPERTY(Edit, Label="濃さ", Tooltip="黒で描いた所の網点の濃さ (%)。描いた濃さに掛けます", Min=0, Max=100, Step=1, ShowIf="kind=Dot|Square|Line|Cross|Sand") float density = 30.f;
    RM_PROPERTY(Edit, Label="角度", Tooltip="網点の並びの向き (度。漫画の網点は 45 度が多い)", Min=-90, Max=90, Step=1, ShowIf="kind=Dot|Square|Line|Cross") float angle = 45.f;
    RM_PROPERTY(Edit, Label="網点の色", Rgb, ShowIf="kind=Dot|Square|Line|Cross|Sand") Color color{0, 0, 0, 1};
};

RM_STRUCT(Label="レイヤー")
struct LayerInfo {
    RM_PROPERTY(Edit, Label="名前") std::string name = "レイヤー";
    RM_PROPERTY(Edit, Label="表示", Tooltip="切ると見えなくなり、描けなくなります (PNG の書き出しにも入りません)") bool visible = true;
    RM_PROPERTY(Edit, Label="不透明度", Tooltip="レイヤー全体の濃さ (%。0.1 刻み)", Min=0, Max=100, Step=0.1, Decimals=1) float opacity = 100.f;
    RM_PROPERTY(Edit, Label="透明の所を守る", Tooltip="オンのあいだ、描いても透明な所は透明のまま (描いてある所の色だけ変わる)") bool lockAlpha = false;
    RM_PROPERTY(Edit, Label="トーン") LayerTone tone;
};

RM_ENUM(Label="道具")
enum class Tool {
    RM_ITEM(Label="ペン") Pen,
    RM_ITEM(Label="消しゴム") Eraser,
    RM_ITEM(Label="塗りつぶし") Fill,
    RM_ITEM(Label="図形") Shape,
    RM_ITEM(Label="直線を引く") Line,
    RM_ITEM(Label="グラデーション") Gradient,
    RM_ITEM(Label="範囲選択") Select,
    RM_ITEM(Label="変形") Transform,
    RM_ITEM(Label="手のひら") Hand,
};

// 線の補正 (ペン・消しゴム。docs/PAINT.md 7 章。計算は core/paint/StrokeFilters.h)。既定は控えめ: 手ぶれ補正は弱く、
// ほかは切る。
RM_STRUCT(Label="線の補正")
struct LineCorrection {
    RM_PROPERTY(Edit, Label="手ぶれ補正", Tooltip="0〜100。大きいほど線がなめらかになり、ペンより少し遅れて付いてきます (離すと追いつく)", Min=0, Max=100, Step=1) int stabilizer = 5;
    RM_PROPERTY(Edit, Label="後補正", Tooltip="0〜100。ペンを離したあと、線全体をなめらかにして描き直します (0: しない)", Min=0, Max=100, Step=1) int afterSmooth = 0;
    RM_PROPERTY(Edit, Label="紐で引く", Tooltip="筆はペンから紐の長さだけ離れていて、紐が張ったときだけ引っぱられて動きます (震えない線)。描いている間は紐と筆の位置が出ます") bool useString = false;
    RM_PROPERTY(Edit, Label="紐の長さ", Tooltip="(画面のピクセル。0.1 刻み)", Min=1, Max=300, Step=0.1, Decimals=1, ShowIf="useString") float stringLength = 30.f;
    RM_PROPERTY(Edit, Label="入り抜き", Tooltip="線の始めと終わりを細くします (マウスでも効きます。筆圧の太さと掛け合わせ)") bool taper = false;
    RM_PROPERTY(Edit, Label="入り抜きの長さ", Tooltip="細くなる所の長さ (絵のピクセル。0.1 刻み)。描いている間、線の先はこの長さだけ遅れて出ます", Min=1, Max=500, Step=0.1, Decimals=1, ShowIf="taper") float taperLength = 40.f;
};

// (ペン・消しゴムの太さなどは筆ごと: Brushes.h の Brush。この PC のイラストの設定に保存。2026-12-17 **変更**: 前は
// ここの PenSettings / EraserSettings で、プロジェクトの見え方に保存。前の値は MigrateBrushes が 1 度だけ引き継ぐ)

RM_ENUM(Label="塗りつぶしの見る所")
enum class FillReference {
    RM_ITEM(Label="今のレイヤー") Layer,
    RM_ITEM(Label="見えている全部") Visible,
};

RM_STRUCT(Label="塗りつぶし")
struct FillSettings {
    RM_PROPERTY(Edit, Label="見る所", Tooltip="どの絵で、つながっている同じ色の所を探すか。見えている全部: 線画のレイヤーの下の色のレイヤーに塗るとき") FillReference reference = FillReference::Layer;
    RM_PROPERTY(Edit, Label="色の許容量", Tooltip="この差までの色を同じ色とみなします (0〜255)", Min=0, Max=255, Step=1) int tolerance = 16;
    RM_PROPERTY(Edit, Label="広げる", Tooltip="塗る所をこのピクセルだけ外へ広げます (線の縁のにじみとのすき間を埋める)", Min=0, Max=8, Step=1) int expand = 1;
    RM_PROPERTY(Edit, Label="不透明度", Tooltip="(%)", Min=1, Max=100, Step=1) int opacity = 100;
    RM_PROPERTY(Edit, Label="トーンで塗る", Tooltip="囲まれた所をトーン (網点) で塗ります。今のレイヤーがトーンのレイヤーならそこへ足し、ほかは上に新しいトーンのレイヤーを作ります。囲みは見えている線で探します (トーンのレイヤーは見ない)") bool tone = false;
    RM_PROPERTY(Edit, Label="トーンの模様", Tooltip="新しく作るトーンのレイヤーの模様 (後からレイヤーのインスペクターで変えられます)", ShowIf="tone") ToneKind toneKind = ToneKind::Dot;
    RM_PROPERTY(Edit, Label="トーンの濃さ", Tooltip="新しく作るトーンのレイヤーの濃さ (%)", Min=1, Max=100, Step=1, ShowIf="tone") int toneDensity = 30;
};

// 図形の形 (2026-12-17 に 7 つに。保存は名前なので、前の Rect / Ellipse はそのまま読める)。道具の設定の上の
// 絵のボタンで選ぶ。「正」の形は縦横比を保つ。長方形・楕円・三角形は Shift で正方形・正円・正三角形。
RM_ENUM(Label="図形の形")
enum class ShapeKind {
    RM_ITEM(Label="正方形") Square,
    RM_ITEM(Label="長方形") Rect,
    RM_ITEM(Label="正円") Circle,
    RM_ITEM(Label="楕円") Ellipse,
    RM_ITEM(Label="正三角形") RegularTriangle,
    RM_ITEM(Label="三角形 (二等辺)") Triangle,
    RM_ITEM(Label="正五角形") Pentagon,
};

RM_STRUCT(Label="図形")
struct ShapeSettings {
    RM_PROPERTY(Label="形") ShapeKind kind = ShapeKind::Rect;  // (インスペクターには出さない: 上の絵のボタンで選ぶ)
    RM_PROPERTY(Edit, Label="中を塗る", Tooltip="オン: 中を塗る / オフ: 線だけ") bool fill = false;
    RM_PROPERTY(Edit, Label="線の太さ", Tooltip="(ピクセル。0.1 刻み)", Min=1, Max=200, Step=0.1, Decimals=1, ShowIf="!fill") float width = 4.f;
    RM_PROPERTY(Edit, Label="不透明度", Tooltip="(%)", Min=1, Max=100, Step=1) int opacity = 100;
};

RM_STRUCT(Label="直線を引く")
struct LineSettings {
    RM_PROPERTY(Edit, Label="太さ", Tooltip="(ピクセル。0.1 刻み)。Shift を押しながらドラッグすると 45 度ごとの向き", Min=1, Max=200, Step=0.1, Decimals=1) float width = 4.f;
    RM_PROPERTY(Edit, Label="不透明度", Tooltip="(%)", Min=1, Max=100, Step=1) int opacity = 100;
};

RM_ENUM(Label="グラデーションの形")
enum class GradientKind {
    RM_ITEM(Label="直線状") Linear,
    RM_ITEM(Label="円状") Radial,
};

RM_ENUM(Label="グラデーションの色")
enum class GradientColors {
    RM_ITEM(Label="描く色 → もう 1 つの色") ToSub,
    RM_ITEM(Label="描く色 → 透明") ToTransparent,
    RM_ITEM(Label="保存したセット") Set,
};

// グラデーション (2026-12-17。docs/PAINT.md 4 章)。セット (色の点の並び) はイラストの設定 (この PC) に保存する。
RM_STRUCT(Label="グラデーション")
struct GradientSettings {
    RM_PROPERTY(Edit, Label="形", Tooltip="直線状: 始めの点から終わりの点の向きへ色が変わる / 円状: 始めの点が中心") GradientKind shape = GradientKind::Linear;
    RM_PROPERTY(Edit, Label="色", Tooltip="保存したセット: いくつもの色の点 (イラストの設定のグラデーションのタブで作る)") GradientColors colors = GradientColors::ToSub;
    RM_PROPERTY(Label="セット") int set = 0;  // (保存したセットの何番目。下の一覧で選ぶ: インスペクターには出さない)
    RM_PROPERTY(Edit, Label="不透明度", Tooltip="(%)", Min=1, Max=100, Step=1) int opacity = 100;
};

RM_ENUM(Label="選ぶ形")
enum class SelectShape {
    RM_ITEM(Label="長方形") Rect,
    RM_ITEM(Label="投げ縄") Lasso,
};

RM_ENUM(Label="選び方")
enum class SelectMode {
    RM_ITEM(Label="新しく選ぶ") Replace,
    RM_ITEM(Label="足す") Add,
    RM_ITEM(Label="減らす") Subtract,
};

// 範囲選択 (2026-12-17。docs/PAINT.md 4 章)。選んだ範囲は絵に保存しない (開き直すと消える)。
RM_STRUCT(Label="範囲選択")
struct SelectSettings {
    RM_PROPERTY(Edit, Label="形", Tooltip="長方形: ドラッグした四角 (Shift で正方形) / 投げ縄: なぞった形 (離すと閉じる)") SelectShape shape = SelectShape::Rect;
    RM_PROPERTY(Edit, Label="選び方", Tooltip="新しく選ぶのとき、Shift を押しながらドラッグを始めると足す") SelectMode mode = SelectMode::Replace;
};

// 数の欄の刻み (2026-12-17): 太さ (ピクセル) とレイヤーの不透明度は 0.1 刻み (Decimals=1: 打った値も 0.1 の桁まで。
// 保存してある値は読むときに RoundTenth でそろえる)。道具の % (不透明度・硬さ)・色の許容量 (0〜255)・広げる
// (ピクセルの数) は整数のまま。[ ] の刻みは BrushSize.h。

// 道具の設定と色 (見え方として残す)。
RM_STRUCT(Label="道具の設定")
struct ToolSettings {
    RM_PROPERTY(Edit, Label="道具") Tool tool = Tool::Pen;
    RM_PROPERTY(Edit, Label="塗りつぶし") FillSettings fill;
    RM_PROPERTY(Edit, Label="図形") ShapeSettings shape;
    RM_PROPERTY(Edit, Label="直線を引く") LineSettings line;
    RM_PROPERTY(Edit, Label="グラデーション") GradientSettings gradient;
    RM_PROPERTY(Edit, Label="範囲選択") SelectSettings select;
    // 描く色ともう 1 つの色 (X で入れ替え)。0..1 の RGBA (ストレートアルファ)。
    RM_PROPERTY(Edit, Label="描く色") Color color{0.f, 0.f, 0.f, 1.f};
    RM_PROPERTY(Edit, Label="もう 1 つの色") Color subColor{1.f, 1.f, 1.f, 1.f};
    // 色の代わりに「透明」で描く (C): 描いた所・塗った所が透明になる (筆の形や太さはそのまま)。色を選ぶと切れる。
    RM_PROPERTY(Edit, Label="透明で描く") bool transparent = false;
};

}  // namespace rm::illustration
