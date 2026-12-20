#pragma once
// 筆 (ペン・消しゴムの筆先の種類。docs/PAINT.md 7 章・NEXT_DESIGN 17-b)。ペンの中の一覧で選び、筆ごとに太さなどを覚える。
// この PC に保存 (イラストの設定 IllustSettings の penBrushes / eraserBrushes。どのプロジェクトでも同じ)。人に渡すのは
// .rmbrush (この型の JSON)。純粋な所 (用意した筆・新しい版の筆を足す) のテストは tests/TestIllustPicture.cpp。

#include "core/reflect/Reflect.h"
#include "rm_engine/illustration/editor/PaintSettings.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::illustration {

// 筆圧の効き (筆ごと。2026-12-17 **変更**: 前はイラストの設定の「道具の筆圧」で道具ごと)。筆圧のカーブはイラストの設定。
RM_STRUCT(Label="筆圧")
struct ToolPressure {
    RM_PROPERTY(Edit, Label="筆圧で太さ", Tooltip="ペンタブ・液タブの筆圧で太さが変わります (マウスはいつも一番太い)") bool size = true;
    RM_PROPERTY(Edit, Label="一番細いとき", Tooltip="筆圧 0 のときの太さ (太さに対する %)", Min=0, Max=100, Step=1, ShowIf="size") int minSize = 10;
    RM_PROPERTY(Edit, Label="筆圧で濃さ", Tooltip="筆圧で線の濃さが変わります") bool opacity = false;
};

RM_ENUM(Label="筆の使い方")
enum class BrushKind {
    RM_ITEM(Label="線を描く") Paint,
    RM_ITEM(Label="囲んで塗る") LassoFill,
    // 混ぜる筆 (描く色を使わず、絵の色を直に混ぜる。2026-12-20。消しゴムの一覧では「線を描く」と同じ)。
    RM_ITEM(Label="指先 (引きずる)") Smudge,
    RM_ITEM(Label="ぼかす") Blur,
    RM_ITEM(Label="色を混ぜる") Blend,
};

RM_ENUM(Label="筆先の形")
enum class TipShape {
    RM_ITEM(Label="丸い") Round,
    RM_ITEM(Label="平たい") Flat,
};

RM_ENUM(Label="紙の目")
enum class PaperGrain {
    RM_ITEM(Label="なし") None,
    RM_ITEM(Label="画用紙") Drawing,
    RM_ITEM(Label="キャンバス") Canvas,
    RM_ITEM(Label="水彩紙") Watercolor,
    RM_ITEM(Label="ざらざら") Rough,
};

// 質感 (紙の目・散らす。2026-12-20、P3)。
RM_STRUCT(Label="質感")
struct BrushTexture {
    RM_PROPERTY(Edit, Label="紙の目", Tooltip="鉛筆やクレヨンのざらざら。弱く描くと紙の山にだけ色が付き、強く描くとくぼみまで入ります") PaperGrain grain = PaperGrain::None;
    RM_PROPERTY(Edit, Label="紙の目の強さ", Tooltip="0〜100 (%)", Min=0, Max=100, Step=1, ShowIf="grain=Drawing|Canvas|Watercolor|Rough") int grainStrength = 60;
    RM_PROPERTY(Edit, Label="紙の目の大きさ", Tooltip="25〜400 (%。100: 標準)", Min=25, Max=400, Step=1, ShowIf="grain=Drawing|Canvas|Watercolor|Rough") int grainScale = 100;
    RM_PROPERTY(Edit, Label="散らす", Tooltip="1 押しを、筆の丸の中に散らばる小さな粒にします (スプレー)") bool spray = false;
    RM_PROPERTY(Edit, Label="粒の数", Tooltip="1 押しの粒の数", Min=1, Max=200, Step=1, ShowIf="spray") int sprayCount = 20;
    RM_PROPERTY(Edit, Label="粒の大きさ", Tooltip="筆の太さに対する %", Min=1, Max=100, Step=1, ShowIf="spray") int spraySize = 10;
};

// 色の混ざり (2026-12-20、P3)。
RM_STRUCT(Label="色の混ざり")
struct BrushMix {
    RM_PROPERTY(Edit, Label="下の色を混ぜる", Tooltip="描く色を、描く所の下の色へ寄せます (水彩。%)", Min=0, Max=100, Step=1) int underMix = 0;
    RM_PROPERTY(Edit, Label="縁を濃く", Tooltip="線の中を薄く、縁を濃くします (水彩の縁。%)", Min=0, Max=100, Step=1) int wetEdge = 0;
    RM_PROPERTY(Edit, Label="色を拾う", Tooltip="描きながら下の色を拾い、筆の色が混ざっていきます (厚塗り。%)。0 より大きいと「下の色を混ぜる」「縁を濃く」は効きません", Min=0, Max=100, Step=1) int pickup = 0;
};

RM_ENUM(Label="散布の形")
enum class ScatterShape {
    RM_ITEM(Label="なし") None,
    RM_ITEM(Label="葉") Leaf,
    RM_ITEM(Label="星") Star,
    RM_ITEM(Label="花びら") Petal,
    RM_ITEM(Label="草") Grass,
    RM_ITEM(Label="丸") Circle,
    RM_ITEM(Label="ハート") Heart,
    RM_ITEM(Label="画像") Image,
};

RM_ENUM(Label="散布の色")
enum class ScatterColor {
    RM_ITEM(Label="描く色で塗る") Brush,
    RM_ITEM(Label="画像の色のまま") Image,
};

// 散布 (葉・星・花びら・草などの形を散らす。2026-12-20、P3b)。形が「なし」でなければ、1 押しごとに形を置く
// (重なった形は濃くなる。紙の目・散らす・色の混ざりは効かない)。
RM_STRUCT(Label="散布")
struct BrushScatter {
    RM_PROPERTY(Edit, Label="形", Tooltip="なし: 普通の筆 / 葉・星・花びら・草・丸・ハート: 用意した形 / 画像: 読み込んだ PNG (下の「形の画像を読む…」)") ScatterShape shape = ScatterShape::None;
    RM_PROPERTY(Edit, Label="色", Tooltip="描く色で塗る: 形を描く色 1 色で / 画像の色のまま: 画像の色で (明るさのばらつきだけ効く)", ShowIf="shape=Image") ScatterColor color = ScatterColor::Brush;
    RM_PROPERTY(Edit, Label="1 押しの数", Tooltip="1 押しで置く形の数", Min=1, Max=20, Step=1, ShowIf="shape=Leaf|Star|Petal|Grass|Circle|Heart|Image") int count = 1;
    RM_PROPERTY(Edit, Label="散らばり", Tooltip="線からどれだけ離れて散るか (筆の半径に対する %。0: 線の上)", Min=0, Max=400, Step=1, ShowIf="shape=Leaf|Star|Petal|Grass|Circle|Heart|Image") int spread = 100;
    RM_PROPERTY(Edit, Label="大きさのばらつき", Tooltip="0〜100 (%)。大きいほど小さな形が混ざる", Min=0, Max=100, Step=1, ShowIf="shape=Leaf|Star|Petal|Grass|Circle|Heart|Image") int sizeJitter = 40;
    RM_PROPERTY(Edit, Label="向きのばらつき", Tooltip="± の角度 (度。180: どの向きにも)", Min=0, Max=180, Step=1, ShowIf="shape=Leaf|Star|Petal|Grass|Circle|Heart|Image") int angleJitter = 180;
    RM_PROPERTY(Edit, Label="線の向きに合わせる", Tooltip="形の上を、線の進む向きに向けます", ShowIf="shape=Leaf|Star|Petal|Grass|Circle|Heart|Image") bool followLine = false;
    RM_PROPERTY(Edit, Label="色相のばらつき", Tooltip="0〜100 (%)", Min=0, Max=100, Step=1, ShowIf="shape=Leaf|Star|Petal|Grass|Circle|Heart|Image") int hueJitter = 0;
    RM_PROPERTY(Edit, Label="明るさのばらつき", Tooltip="0〜100 (%)", Min=0, Max=100, Step=1, ShowIf="shape=Leaf|Star|Petal|Grass|Circle|Heart|Image") int lightJitter = 20;
    // 形の画像 (PNG を Base64 で。長い辺 256 ピクセルまで・透明な縁は切る)。.rmbrush にも入る。
    RM_PROPERTY() std::string image;
    RM_PROPERTY() std::string imageName;  // 読んだファイルの名前 (見せるだけ)
};

RM_STRUCT(Label="筆")
struct Brush {
    RM_PROPERTY(Edit, Label="名前") std::string name = "ペン";
    // 用意した筆の印 (gpen など。空: 自分で作った筆)。新しい版で足した筆を見つける・初期の値に戻す・名前を訳すのに使う。
    RM_PROPERTY() std::string builtin;
    RM_PROPERTY(Edit, Label="使い方", Tooltip="線を描く: なぞった所に線 / 囲んで塗る: なぞって囲んだ所を塗る (離すと閉じる)") BrushKind kind = BrushKind::Paint;
    RM_PROPERTY(Edit, Label="太さ", Tooltip="直径 (ピクセル。0.1 刻み)。[ と ] でも変えられます", Min=1, Max=500, Step=0.1, Decimals=1, ShowIf="kind=Paint|Smudge|Blur|Blend") float size = 6.f;
    RM_PROPERTY(Edit, Label="不透明度", Tooltip="1 本の線の濃さ (%)。1 本の中では重ねても濃くなりません。混ぜる筆 (指先・ぼかす・色を混ぜる・色を拾う) では混ぜる強さ", Min=1, Max=100, Step=1) int opacity = 100;
    RM_PROPERTY(Edit, Label="濃度", Tooltip="1 押しの濃さ (%)。100 より低いと、1 本の中でも同じ所をこするほど濃くなります (不透明度まで)", Min=1, Max=100, Step=1, ShowIf="kind=Paint") int density = 100;
    RM_PROPERTY(Edit, Label="硬さ", Tooltip="100: 縁がくっきり / 0: 縁がぼける (%)", Min=0, Max=100, Step=1, ShowIf="kind=Paint|Smudge|Blur|Blend") int hardness = 90;
    RM_PROPERTY(Edit, Label="筆先の形", Tooltip="丸い / 平たい (マーカーのように、向きで太さが変わる)", ShowIf="kind=Paint|Smudge|Blur|Blend") TipShape tip = TipShape::Round;
    RM_PROPERTY(Edit, Label="筆先の向き", Tooltip="平たい筆先の長い方の向き (度。0: 横・90: 縦)", Min=0, Max=180, Step=1, ShowIf="kind=Paint|Smudge|Blur|Blend&tip=Flat") int angle = 45;
    RM_PROPERTY(Edit, Label="筆先の厚さ", Tooltip="平たい筆先の短い方 / 長い方 (%。小さいほど薄い)", Min=5, Max=100, Step=1, ShowIf="kind=Paint|Smudge|Blur|Blend&tip=Flat") int roundness = 30;
    RM_PROPERTY(Edit, Label="かすれ", Tooltip="0〜100。速く引くと、線の中が筆の毛の筋のように抜けます", Min=0, Max=100, Step=1, ShowIf="kind=Paint|Smudge|Blur|Blend") int dry = 0;
    RM_PROPERTY(Edit, Label="間隔", Tooltip="1 押しの間隔 (太さに対する %)。散らす筆は広めに", Min=1, Max=200, Step=1, ShowIf="kind=Paint|Smudge|Blur|Blend") int spacing = 10;
    RM_PROPERTY(Edit, Label="止めていても濃くなる", Tooltip="押している間、動かさなくても少しずつ濃くなります (エアブラシ。濃度が低いほどゆっくり)", ShowIf="kind=Paint") bool buildUp = false;
    RM_PROPERTY(Edit, Label="筆圧", ShowIf="kind=Paint|Smudge|Blur|Blend") ToolPressure pressure;
    RM_PROPERTY(Edit, Label="質感", ShowIf="kind=Paint") BrushTexture texture;
    RM_PROPERTY(Edit, Label="色の混ざり", ShowIf="kind=Paint") BrushMix mix;
    RM_PROPERTY(Edit, Label="散布", ShowIf="kind=Paint") BrushScatter scatter;
    RM_PROPERTY(Edit, Label="線の補正") LineCorrection correction;
};

// 用意した筆 (ペン / 消しゴム。並びは一覧の順)。名前は日本語 (一覧では Tr を通す: BrushTitle)。
std::vector<Brush> DefaultBrushes(bool eraser);
// 用意した筆の初期の値 (null: その印の筆は無い)。
const Brush* DefaultBrush(std::string_view builtin, bool eraser);
// 用意した筆のうち、まだ渡していない物 (`given` に印が無い) を `list` の後ろに足し、印を `given` に足す。
// 自分で消した用意した筆は、印が `given` に残るので戻ってこない。足したら true。
bool GiveNewBrushes(std::vector<Brush>& list, std::vector<std::string>& given, bool eraser);
// 一覧に出す名前 (用意した筆で名前を変えていなければ訳す)。
std::wstring BrushTitle(const Brush& b, bool eraser);
// 一覧の中で重ならない名前 (`base` が空いていればそのまま、無ければ「base 2」「base 3」…)。
std::string UniqueBrushName(const std::vector<Brush>& list, const std::string& base);

// .rmbrush (筆を人に渡すファイル。JSON): {"kind": "rm_engine.brush", "format": 1, "tool": "pen" | "eraser", "brush": {...}}。
// 用意した筆の印は書かない (読んだ筆は自分で作った筆)。
inline constexpr const char* kBrushFileKind = "rm_engine.brush";
std::string BrushFileText(const Brush& b, bool eraser);
struct BrushFile {
    Brush brush;
    bool eraser = false;  // 消しゴムの筆
};
// 読めないときは nullopt と `error` (ログ用の日本語)。知らない欄は捨てる (筆の欄は決まっているので)。
std::optional<BrushFile> ReadBrushFile(std::string_view text, std::string* error);
// ファイル名に使えない文字 (\ / : * ? " < > |) を _ に。空なら "brush"。
std::string BrushFileName(const std::string& name);
// 散布の形の画像の、長い辺の上限 (読むときに縮める)。
inline constexpr int kScatterImageSide = 256;

}  // namespace rm::illustration
