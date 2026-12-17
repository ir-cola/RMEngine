#pragma once
// 画面の一番最後に掛ける物 (docs/ACCESSIBILITY.md 2-d・2-b): 色覚の補正 / 見え方の真似の色の行列と、画面のフラッシュ。
// 値の置き場はゲーム制作 (ここ)。色覚の補正の行列と点滅の倍率を書くのはプラグイン「アクセシビリティ」、見え方の真似を選ぶのは
// エディターのゲームビューの帯 (作る人が確かめる。保存しない)、フラッシュを始めるのはスクリプトの rm::Screen::Flash。
// 描くのは ScreenFinish (書き出したゲームとエディターのゲームビューの同じ 1 本)。ここは純粋な計算 (tests/TestAccessibility.cpp)。
//
//   見え方の真似: Machado, Oliveira, Fernandes (2009) の 2 色覚の行列 (重さ 1.0) を、重さで元の色 (単位行列) と混ぜる
//   補正 (daltonize): 真似で失われる差 (元 - 真似) を見分けやすい色の軸へ移す (Fidaner ほか)。M = I + E (I - S)
//   どちらも 3×3 の行列 1 つ。灰色 (r = g = b) は変わらない (行列の行の和が 1)。強さ 0 で単位行列

#include "base/Math.h"
#include "core/reflect/Reflect.h"

namespace rm::game_production {

RM_ENUM(Label="色覚")
enum class ColorVision {
    RM_ITEM(Label="なし") None,
    RM_ITEM(Label="P 型 (1 型・赤)") Protan,
    RM_ITEM(Label="D 型 (2 型・緑)") Deutan,
    RM_ITEM(Label="T 型 (3 型・青)") Tritan,
};

// 3×3 の色の行列 (行の順: 出る r = m[0] r + m[1] g + m[2] b ...)。
struct ColorMatrix3 {
    float m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    bool operator==(const ColorMatrix3&) const = default;
};

ColorMatrix3 Multiply(const ColorMatrix3& a, const ColorMatrix3& b);  // a × b (b を先に掛ける)
Color Apply(const ColorMatrix3& m, Color c);                          // (透明度はそのまま)
bool IsIdentity(const ColorMatrix3& m, float eps = 1e-6f);
// 見え方の真似。`severity` 0..1 (0: そのまま)。
ColorMatrix3 SimulateVision(ColorVision vision, float severity = 1);
// 補正。`strength` 0..1 (0: そのまま)。
ColorMatrix3 CorrectVision(ColorVision vision, float strength = 1);
// 画面の最後に掛ける行列: 遊ぶ人の補正 `correction` の後に、エディターの見え方の真似 `preview` (None: なし)。
ColorMatrix3 FinishMatrix(const ColorMatrix3& correction, ColorVision preview);

// --- 値の置き場 ---------------------------------------------------------------------------------
// 遊ぶ人の色覚の補正 (アクセシビリティが毎フレーム書く。単位行列: 掛けない)。
void SetScreenColor(const ColorMatrix3& m);
const ColorMatrix3& ScreenColor();
// エディターの「見え方を確かめる」(Play 中のゲームビューだけ。補正の後に真似を掛ける)。None: 掛けない。
void SetVisionPreview(ColorVision vision);
ColorVision VisionPreview();
// 点滅・フラッシュの強さの倍率 (0..1。アクセシビリティの「点滅・フラッシュを弱める」が書く。既定 1)。
void SetFlashScale(float scale);
float FlashScale();
// 色の行列・点滅の倍率を既定へ (■・ゲームの終わり)。見え方の真似は残す (エディターの帯の物)。
void ResetScreenFinish();

// --- 画面のフラッシュ (rm::Screen::Flash。ScriptWorld::flash) -------------------------------------
struct ScreenFlash {
    Color color{1, 1, 1, 1};
    float strength = 0;  // 0..1 (始めの濃さ)
    float seconds = 0;   // 消えるまで
    double start = 0;    // 始めた時 (ScriptWorld::unscaledTime: 時間の倍率を掛けない秒)
};
// 始める (前のフラッシュは置き換える)。強さは 0..1・秒は 0..60 に収める (秒 <= 0 や数でない: 止める)。
void StartFlash(ScreenFlash& f, Color color, float strength, float seconds, double now);
// 今 (`now`) 描く色 (透明度 = 強さ × 残りの割合 × `scale`。終わった・0: 透明)。
Color FlashColor(const ScreenFlash& f, double now, float scale);

}  // namespace rm::game_production
