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
};

RM_ENUM(Label="筆先の形")
enum class TipShape {
    RM_ITEM(Label="丸い") Round,
    RM_ITEM(Label="平たい") Flat,
};

RM_STRUCT(Label="筆")
struct Brush {
    RM_PROPERTY(Edit, Label="名前") std::string name = "ペン";
    // 用意した筆の印 (gpen など。空: 自分で作った筆)。新しい版で足した筆を見つける・初期の値に戻す・名前を訳すのに使う。
    RM_PROPERTY() std::string builtin;
    RM_PROPERTY(Edit, Label="使い方", Tooltip="線を描く: なぞった所に線 / 囲んで塗る: なぞって囲んだ所を塗る (離すと閉じる)") BrushKind kind = BrushKind::Paint;
    RM_PROPERTY(Edit, Label="太さ", Tooltip="直径 (ピクセル。0.1 刻み)。[ と ] でも変えられます", Min=1, Max=500, Step=0.1, Decimals=1, ShowIf="kind=Paint") float size = 6.f;
    RM_PROPERTY(Edit, Label="不透明度", Tooltip="1 本の線の濃さ (%)。1 本の中では重ねても濃くなりません", Min=1, Max=100, Step=1) int opacity = 100;
    RM_PROPERTY(Edit, Label="濃度", Tooltip="1 押しの濃さ (%)。100 より低いと、1 本の中でも同じ所をこするほど濃くなります (不透明度まで)", Min=1, Max=100, Step=1, ShowIf="kind=Paint") int density = 100;
    RM_PROPERTY(Edit, Label="硬さ", Tooltip="100: 縁がくっきり / 0: 縁がぼける (%)", Min=0, Max=100, Step=1, ShowIf="kind=Paint") int hardness = 90;
    RM_PROPERTY(Edit, Label="筆先の形", Tooltip="丸い / 平たい (マーカーのように、向きで太さが変わる)", ShowIf="kind=Paint") TipShape tip = TipShape::Round;
    RM_PROPERTY(Edit, Label="筆先の向き", Tooltip="平たい筆先の長い方の向き (度。0: 横・90: 縦)", Min=0, Max=180, Step=1, ShowIf="kind=Paint&tip=Flat") int angle = 45;
    RM_PROPERTY(Edit, Label="筆先の厚さ", Tooltip="平たい筆先の短い方 / 長い方 (%。小さいほど薄い)", Min=5, Max=100, Step=1, ShowIf="kind=Paint&tip=Flat") int roundness = 30;
    RM_PROPERTY(Edit, Label="かすれ", Tooltip="0〜100。速く引くと、線の中が筆の毛の筋のように抜けます", Min=0, Max=100, Step=1, ShowIf="kind=Paint") int dry = 0;
    RM_PROPERTY(Edit, Label="筆圧", ShowIf="kind=Paint") ToolPressure pressure;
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

}  // namespace rm::illustration
