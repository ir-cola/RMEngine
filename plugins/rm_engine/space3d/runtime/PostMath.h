#pragma once
// 3D 空間 - 絵の仕上げ (ポストエフェクト。docs/POST_EFFECTS.md) の数と、その純粋な式。
// レンダラーの仕上げのシェーダー (PostEffects.cpp の HLSL) は同じ式を GPU で計算する。ここは CPU の同じもの
// (tests/TestPostEffects.cpp が性質を確かめる: 恒等の範囲・単調・1 を超えない・慣れる速さ)。
//
// 色は線形の光 (1 = 白い紙)。トーンマップは露出を掛けた後の色を 0..1 (画面の線形の光) に丸める。

#include "base/Math.h"

#include <cstdint>

namespace rm::space3d {

// 明るすぎる所の丸め方。
enum class ToneCurve : uint8_t {
    None,     // 0..1 で切る (仕上げの無かったころと同じ)
    Neutral,  // 一番大きい成分が kNeutralStart までは恒等。その上はなめらかに 1 へ近づき、少し白へ寄る
    Aces,     // Narkowicz の近似 (0.6 倍してから)。映画風
};

// ニュートラルが丸め始める明るさ (Khronos の PBR Neutral と同じ 0.8 - 0.04)。
inline constexpr float kNeutralStart = 0.76f;
// 自動露出が合わせる中間の灰色。
inline constexpr float kMiddleGray = 0.18f;
// 自動露出が見る明るさの下限 (真っ暗な所で露出が上がりすぎない)。
inline constexpr float kDarkestLuminance = 1e-4f;

// レンダラーに渡す仕上げの数 (RenderFrame::post)。ゲーム制作 × 3D の設定「仕上げ」(game_x_3d/runtime/Finish.h) から作る。
struct PostSettings {
    ToneCurve tone = ToneCurve::Neutral;
    float exposure = 0;  // EV (明るさ × 2^EV)。自動露出のときは、その結果に足す
    bool autoExposure = false;
    float autoMin = -4, autoMax = 4;  // 自動露出が選べる EV の範囲
    float darkSpeed = 1;    // 暗い所へ入ったとき (EV が上がる) の慣れる速さ (1 秒あたり)
    float brightSpeed = 3;  // 明るい所へ出たとき (EV が下がる) の慣れる速さ
    // ブルーム (明るい所の光がにじむ。docs/POST_EFFECTS.md 8 章)。しきい値は露出を掛けた後の明るさ (1 = 白い紙)。
    bool bloom = true;
    float bloomIntensity = 0.3f;  // にじんだ光を足す強さ
    float bloomThreshold = 1.f;   // これより明るい所がにじむ
    float bloomKnee = 0.5f;       // しきい値のやわらかさ (しきい値に対する割合: 0 くっきり .. 1)
    float bloomScatter = 0.7f;    // 広がり (0: 近くだけ .. 1: 遠くまで)
    Vec3 bloomTint{1, 1, 1};      // にじむ光に掛ける色 (線形)
};

// ブルームが縮める段の数 (1/2, 1/4, ...): 短い辺が kBloomSmallest ピクセルを切る前まで、最大 kBloomLevels 段。
inline constexpr uint32_t kBloomLevels = 6;
inline constexpr uint32_t kBloomSmallest = 8;
uint32_t BloomLevels(uint32_t width, uint32_t height);
// ブルームの段 `level` (0: 1/2) の大きさ (1 以上)。
uint32_t BloomSize(uint32_t size, uint32_t level);
// ブルームが取り出す光の割合 (0..1): 一番明るい成分 `brightness` に対する、やわらかいしきい値 (knee: しきい値に対する割合)。
// 光 x この値 がにじむ。
float BloomPart(float brightness, float threshold, float knee);
// 画面の色 (sRGB。色を選ぶ部品の値) を線形の光へ (シェーダーの ToLinear と同じ式)。
float SrgbToLinear(float c);

// 色 1 つのトーンマップ (露出を掛けた後の線形の光 -> 0..1)。負の成分は 0 として扱う。
Vec3 ToneMap(ToneCurve curve, Vec3 c);
// ACES (Narkowicz) の成分 1 つ。
float AcesTone(float v);
// 明るさ (線形の光、Rec.709 の重み)。
float Luminance(Vec3 c);
// 自動露出が目指す EV: 平均の log2 の明るさ `averageLog2` を中間の灰色に合わせ、[minEv, maxEv] で切る。
float TargetEv(float averageLog2, float minEv, float maxEv);
// 前の EV `current` から、`dt` 秒の間に目指す EV へ近づく (1 - exp(-dt x 速さ) だけ)。
// 目指す方が大きい (暗い所へ入った) ときは darkSpeed、小さいときは brightSpeed。dt <= 0: すぐ目指す EV。
float AdaptEv(float current, float target, float dt, float darkSpeed, float brightSpeed);

}  // namespace rm::space3d
