#pragma once
// 3D 空間 - 絵の仕上げ (ポストエフェクト。docs/POST_EFFECTS.md) の数と、その純粋な式。
// レンダラーの仕上げのシェーダー (PostEffects.cpp の HLSL) は同じ式を GPU で計算する。ここは CPU の同じもの
// (tests/TestPostEffects.cpp が性質を確かめる: 恒等の範囲・単調・1 を超えない・慣れる速さ)。
//
// 色は線形の光 (1 = 白い紙)。トーンマップは露出を掛けた後の色を 0..1 (画面の線形の光) に丸める。

#include "base/Math.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

// 色の表 (LUT。.cube ファイル: Adobe / Resolve の形式。docs/POST_EFFECTS.md 段階 3)。画面の色 (sRGB) の
// 立方体の格子に、置き換える色を持つ。並びは赤が一番速く回る (data[r + g * size + b * size * size])。
struct CubeLut {
    uint32_t size = 0;            // 1 辺の点の数 (2 .. kLutLargest)
    Vec3 domainMin{0, 0, 0};      // 格子の端が表す色 (ふつう 0 と 1)
    Vec3 domainMax{1, 1, 1};
    std::vector<Vec3> data;       // size^3 個
};
inline constexpr uint32_t kLutLargest = 128;
// .cube のテキストを読む。読めない (1D の表・数の足りない行・点の数が合わない など): nullopt と *error (日本語)。
std::optional<CubeLut> ParseCube(std::string_view text, std::string* error);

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
    // 色の調整 (露出とブルームの後、トーンマップの前。線形の光。Grade)。
    Vec3 colorScale{1, 1, 1};  // 白の釣り合い x 色を掛ける (線形。WhiteBalance)
    float contrast = 1;        // 中間の灰色 (kMiddleGray) を中心に log で広げる (1: そのまま)
    float saturation = 1;      // 0: 白黒、1: そのまま
    // ビネット (トーンマップの後: 画面の端をこの色へ寄せる。VignetteAmount)。
    float vignette = 0;              // 強さ (0: なし .. 1)
    float vignetteSoftness = 0.5f;   // 0: 端だけ .. 1: 真ん中からなだらかに
    Vec3 vignetteColor{0, 0, 0};     // (線形)
    // 色の表: トーンマップとビネットの後の画面の色 (sRGB) を置き換える。null: なし。
    std::shared_ptr<const CubeLut> lut;
    float lutAmount = 1;  // 0: 元の色 .. 1: 表の色
    // AO (すき間の影。AmbientOcclusion.h): 不透明な物の深度を先に描き、環境光にだけ掛ける。
    bool ao = false;
    float aoIntensity = 1;   // 強さ (遮られていない割合をこの数で累乗。0: なし)
    float aoRadius = 0.5f;   // 調べる半径 (ワールドの長さ。メートル)
    // ギザギザ取り: MSAA (4x。描き先を作り直す) と FXAA (仕上げの後に、絵の明るさのふちをなめらかに)。
    bool msaa = true;
    bool fxaa = false;
    // 被写界深度 (ピントの外をぼかす。DofAmount)。距離は目からの長さ (メートル)。
    bool dof = false;
    float dofFocus = 10;     // ピントの距離
    float dofRange = 3;      // ピントの合う幅 (ピントの距離を真ん中に)
    float dofStrength = 1;   // ぼけの強さ (一番大きいぼけ: DofRadius)
    bool dofNear = true;     // ピントより手前もぼかす
    // 動きのブレ (速度の絵から: カメラと物の動き。MotionScale・MotionLimit)。
    bool motionBlur = false;
    float motionStrength = 0.5f;  // 1: 1/60 秒のあいだの動きだけブレる (フレームの速さによらない)
    float motionMax = 4;          // 一番長いブレ (絵の高さの %)
    bool motionCamera = true;     // カメラの動きでもブレる (false: 物の動きだけ。速度の絵からカメラの分を引く)
    // TAA (時間方向のギザギザ取り。Motion.h): 射影を毎フレーム少しずらして描き、前のフレームの絵と混ぜる。msaa は使わない
    // (PostSettingsOf が切る)。
    bool taa = false;
    float taaSharpness = 0.25f;  // 混ぜて少しぼやける分を戻す (0: 戻さない .. 1)
    // 確かめ用: 仕上げの代わりに速度の絵を色で見せる (止まっている所は灰色。右へ動く所は赤く、下へ動く所は緑に)。
    bool showVelocity = false;
};
// 速度の絵が要るか (TAA・動きのブレ・速度の絵を見る)。null: 要らない。
bool WantsVelocity(const PostSettings* s);

// 動きのブレ: 1 フレームの画面の動きに掛ける数 (1/60 秒あたりにそろえる。dt 0 以下: 0 = ブレない)。0 .. 8。
float MotionScale(float strength, float dt);
// 一番長いブレ (ピクセル): 絵の高さ x percent / 100 (0 .. 25%)。
float MotionLimit(uint32_t height, float percent);

// 被写界深度: ピントからどれだけ外れているか (0: 合っている .. 1: 一番ぼける)。奥は (幅の端から) ピントの距離だけ離れると 1、
// 手前は (幅の端から) 目に近づくほど 1 へ。near が false なら手前はぼかさない。
float DofAmount(float distance, float focus, float range, bool near);
// 一番大きいぼけの半径 (絵のピクセル): 絵の高さの 1% x 強さ (絵の高さの 6% まで)。
float DofRadius(uint32_t height, float strength);

// AO の絵の大きさ (場面の半分。1 以上)。
uint32_t AoSize(uint32_t size);

// ブルームが縮める段の数 (1/2, 1/4, ...): 短い辺が kBloomSmallest ピクセルを切る前まで、最大 kBloomLevels 段。
inline constexpr uint32_t kBloomLevels = 6;
inline constexpr uint32_t kBloomSmallest = 8;
uint32_t BloomLevels(uint32_t width, uint32_t height);
// ブルームの段 `level` (0: 1/2) の大きさ (1 以上)。
uint32_t BloomSize(uint32_t size, uint32_t level);
// ブルームが取り出す光の割合 (0..1): 一番明るい成分 `brightness` に対する、やわらかいしきい値 (knee: しきい値に対する割合)。
// 光 x この値 がにじむ。
float BloomPart(float brightness, float threshold, float knee);
// ブルームの戻る段で、広げた絵に掛ける割合 (その段の絵には 1 - これ): 「広がり」(0..1) を kBloomMixMin..kBloomMixMax へ。
// 1 にしない: 1 だと細かい段の光が全部捨てられ、一番小さい段だけが画面いっぱいに薄く広がって、にじみが見えなくなる。
inline constexpr float kBloomMixMin = 0.05f;
inline constexpr float kBloomMixMax = 0.95f;
float BloomMix(float scatter);
// 画面の色 (sRGB。色を選ぶ部品の値) を線形の光へ (シェーダーの ToLinear と同じ式)。
float SrgbToLinear(float c);

// 白の釣り合いの倍率 (線形): 色温度 (-100 冷たい .. 100 暖かい)・色かぶり (-100 緑 .. 100 赤紫)。明るさ (Luminance) は 1 のまま。
Vec3 WhiteBalance(float temperature, float tint);
// 色の調整 1 つ (線形の光 -> 線形の光。負にならない): colorScale を掛け、コントラスト、彩度。
Vec3 Grade(Vec3 c, const PostSettings& s);
// ビネットの強さ (0..vignette): 絵の中の場所 (u, v: 0..1)、絵の横 / 縦 (aspect)。真ん中 0、四隅で強さ。
float VignetteAmount(float u, float v, float aspect, float intensity, float softness);
// ビネットの広がりの指数 (softness 0: 8 .. 1: 1)。シェーダーにはこの数を渡す。
float VignettePower(float softness);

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
