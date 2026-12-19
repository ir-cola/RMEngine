#pragma once
// イラストの設定 (ファイル ▸ イラストの設定…。docs/PAINT.md 6 章)。この PC のもの (どのプロジェクトでも同じ):
// %APPDATA%\RM_Engine\PluginSettings\rm_engine.illustration.json。筆圧はペンと手のくせなので、プロジェクトごとにしない。
// Undo に積まない (プロジェクトのデータではない)。純粋な所 (引き継ぎ・カーブ) のテストは tests/TestIllustPicture.cpp。

#include "base/Json.h"
#include "core/paint/Gradient.h"
#include "core/paint/PressureCurve.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/illustration/editor/Brushes.h"
#include "rm_engine/illustration/editor/PaintSettings.h"

#include <optional>
#include <vector>

namespace rm::illustration {

// ペンタブ・液タブの筆圧をどこから読むか (platform/PenInput.h の PenApi。前は Hub のオプション)。
RM_ENUM(Label="ペンの読み方")
enum class PenReading {
    RM_ITEM(Label="自動") Auto,
    RM_ITEM(Label="Windows Ink") WindowsInk,
    RM_ITEM(Label="WinTab") WinTab,
};

RM_STRUCT(Label="点")
struct PressurePoint {
    RM_PROPERTY() float x = 0;
    RM_PROPERTY() float y = 0;
};

// グラデーションのセット (この PC に保存して、どの絵でも使う)。
RM_STRUCT(Label="色の点")
struct GradientPoint {
    RM_PROPERTY(Edit, Label="位置", Tooltip="始めから終わりまでの位置 (%。0.1 刻み)", Min=0, Max=100, Step=0.1, Decimals=1) float pos = 0;
    RM_PROPERTY(Edit, Label="色") Color color{0.f, 0.f, 0.f, 1.f};
};

RM_STRUCT(Label="グラデーションのセット")
struct GradientSet {
    RM_PROPERTY(Edit, Label="名前") std::string name = "セット";
    RM_PROPERTY(Edit, Label="色の点") std::vector<GradientPoint> points;
};

// 前に「作成」した新しい絵の大きさ (次の新しい絵の欄に入れる。NewPictureForm.h の FormForSize)。
RM_STRUCT(Label="新しい絵の大きさ")
struct NewPictureSize {
    RM_PROPERTY() int width = 1920;
    RM_PROPERTY() int height = 1080;
};

inline constexpr int kUndoMinMB = 32, kUndoMaxMB = 2048, kUndoDefaultMB = 256;

RM_STRUCT(Label="イラストの設定")
struct IllustSettings {
    // 筆圧のカーブ (押し方 → 強さ)。空: まっすぐ。曲線の欄で直す (インスペクターには出さない)。
    RM_PROPERTY() std::vector<PressurePoint> curve;
    RM_PROPERTY(Edit, Label="ペンの読み方", Tooltip="ペンタブ・液タブの筆圧をどこから読むか。自動: Windows Ink が来ればそれ、来なければ WinTab。筆圧が効かないときは、もう一方に決めて試してください") PenReading penReading = PenReading::Auto;
    RM_PROPERTY(Edit, Label="Undo の上限", Tooltip="絵の Undo の履歴が使うメモリーの上限 (MB)。超えると古いものから消えます。32〜2048、既定 256", Min=32, Max=2048, Step=32) int undoMB = kUndoDefaultMB;
    RM_PROPERTY(Edit, Label="グラデーションのセット") std::vector<GradientSet> gradients;
    RM_PROPERTY() NewPictureSize lastNewSize;  // (インスペクターには出さない)
    // 筆 (Brushes.h。2026-12-17)。道具の設定のペン・消しゴムの一覧で選び・直す (インスペクターには出さない)。
    // 前の版の「道具の筆圧」(pen / eraser) は、初めて筆を作るときに「ペン」「消しゴム」の筆へ引き継ぐ (MigrateBrushes)。
    RM_PROPERTY() std::vector<Brush> penBrushes;
    RM_PROPERTY() std::vector<Brush> eraserBrushes;
    RM_PROPERTY() int penBrush = 0;     // 選んでいる筆 (何番目)
    RM_PROPERTY() int eraserBrush = 0;
    RM_PROPERTY() std::vector<std::string> givenBrushes;  // もう渡した用意した筆の印 (GiveNewBrushes)
};

// グラデーションの色の点: 描く色 → もう 1 つの色 / 描く色 → 透明 (色はそのまま透明度だけ 0) / セット (null・点が
// 無い: 描く色 → もう 1 つの色)。
std::vector<paint::GradientStop> GradientStops(GradientColors mode, const Color& draw, const Color& sub, const GradientSet* set);
// 今の 2 色からセットを作る (名前は呼ぶ側)。
GradientSet GradientSetFromColors(const Color& draw, const Color& sub);

// カーブの点 (使える形にしたもの: paint::NormalizeCurve)。
std::vector<paint::CurvePoint> CurveOf(const IllustSettings& s);
void SetCurve(IllustSettings& s, const std::vector<paint::CurvePoint>& points);
// Undo の上限 (バイト。範囲の外は範囲に収める)。
size_t UndoBytes(const IllustSettings& s);

// 前の版の値を引き継ぐ:
// hub.json (Hub の設定) の options.penInput ("Auto" / "WindowsInk" / "WinTab")。無い・読めない: nullopt。
std::optional<PenReading> LegacyPenReading(const json::Value& hubDoc);
// 前の道具の設定 (Layout.json の「見え方」の tools.pen / tools.eraser) の筆圧の欄 (pressureSize・minSize・
// pressureOpacity)。1 つも無ければ nullopt。ある欄だけ `base` を書き替える。
std::optional<ToolPressure> LegacyToolPressure(const json::Value& toolJson, ToolPressure base);

// 筆の一覧をそろえる: 用意した筆のうち新しい物を足す (GiveNewBrushes)・選んでいる番号を一覧の中に。
// 初めて筆を作ったとき (一覧が空だった) は true。
bool PrepareBrushes(IllustSettings& s);
// 初めて筆を作ったときに、前の版の値を「ペン」「消しゴム」の筆へ (印 pen / eraser の筆。無ければ何もしない):
// `settingsDoc`: 前の版のイラストの設定 (pen / eraser の道具の筆圧) / `toolsView`: Layout.json の「見え方」の tools
// (pen / eraser の太さ・不透明度・濃度・硬さ・線の補正、もっと前の版の筆圧の欄)。どちらも無い欄は今の値のまま。
void MigrateBrushes(IllustSettings& s, const json::Value& settingsDoc, const json::Value& toolsView);
// 選んでいる筆 (一覧は PrepareBrushes でそろえてあること)。
Brush& CurrentBrush(IllustSettings& s, bool eraser);

}  // namespace rm::illustration
