#pragma once
// イラストの設定 (ファイル ▸ イラストの設定…。docs/PAINT.md 6 章)。この PC のもの (どのプロジェクトでも同じ):
// %APPDATA%\RM_Engine\PluginSettings\rm_engine.illustration.json。筆圧はペンと手のくせなので、プロジェクトごとにしない。
// Undo に積まない (プロジェクトのデータではない)。純粋な所 (引き継ぎ・カーブ) のテストは tests/TestIllustPicture.cpp。

#include "base/Json.h"
#include "core/paint/PressureCurve.h"
#include "core/reflect/Reflect.h"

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

// 道具ごとの筆圧の効き (前は道具の設定の欄)。
RM_STRUCT(Label="道具の筆圧")
struct ToolPressure {
    RM_PROPERTY(Edit, Label="筆圧で太さ", Tooltip="ペンタブ・液タブの筆圧で太さが変わります (マウスはいつも一番太い)") bool size = true;
    RM_PROPERTY(Edit, Label="一番細いとき", Tooltip="筆圧 0 のときの太さ (太さに対する %)", Min=0, Max=100, Step=1, ShowIf="size") int minSize = 10;
    RM_PROPERTY(Edit, Label="筆圧で濃さ", Tooltip="筆圧で線の濃さが変わります") bool opacity = false;
};

inline constexpr int kUndoMinMB = 32, kUndoMaxMB = 2048, kUndoDefaultMB = 256;

RM_STRUCT(Label="イラストの設定")
struct IllustSettings {
    // 筆圧のカーブ (押し方 → 強さ)。空: まっすぐ。曲線の欄で直す (インスペクターには出さない)。
    RM_PROPERTY() std::vector<PressurePoint> curve;
    RM_PROPERTY(Edit, Label="ペンの読み方", Tooltip="ペンタブ・液タブの筆圧をどこから読むか。自動: Windows Ink が来ればそれ、来なければ WinTab。筆圧が効かないときは、もう一方に決めて試してください") PenReading penReading = PenReading::Auto;
    RM_PROPERTY(Edit, Label="ペン") ToolPressure pen = {true, 10, false};
    RM_PROPERTY(Edit, Label="消しゴム") ToolPressure eraser = {false, 10, false};
    RM_PROPERTY(Edit, Label="Undo の上限", Tooltip="絵の Undo の履歴が使うメモリーの上限 (MB)。超えると古いものから消えます。32〜2048、既定 256", Min=32, Max=2048, Step=32) int undoMB = kUndoDefaultMB;
};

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

}  // namespace rm::illustration
