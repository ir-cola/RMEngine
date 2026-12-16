#pragma once
// 3D 空間: 一番奥の空 (スカイボックス) をピクセルシェーダーで描く。どの空も - エンジン付属の
// もの (地球の空、宇宙、パノラマ画像、6 枚の絵) も、ユーザーが書くもの (.rmsky ファイル) も - 同じ
// もので、次の関数を持つ HLSL のコードになる。
//
//   float3 Sky(SkyInput i)   // `i.dir` の向きを見たときの光 (線形。光の色として)
//
// これをエンジンの部分 (AssembleSky) とつなぎ、Renderer が一番奥に描く (RenderFrame::sky)。
// コードが使えるもの (SkyInput、補助関数) は kSkyPrelude (SkyShader.cpp) と、新しい空の元になる
// ファイル (NewSkyCode) に書いてある。
//
// 渡される数値 (SkyConstants、定数バッファ b3) は、空を描く側が入れる (ゲームの 空:
// game_x_3d/runtime/Sky.h)。純粋 (テキストだけ)。tests/TestSky.cpp が全部の空をコンパイルする。

#include "base/Math.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace rm::space3d {

// 定数バッファ `SkyFrame` (b3) を GPU が読む形にしたもの。Renderer が invViewProj
// (カメラの回転だけ: クリップ空間 -> ワールドでの向き) を入れ、残りは空のもの。
struct SkyConstants {
    float invViewProj[16];
    float sun[4];       // xyz: 太陽の向き (長さ 1)、w: 秒 (SkyInput::time)
    float moon[4];      // xyz: 月の向き、w: 時刻 0..24 (SkyInput::hour)
    float info[4];      // x: 明るさ (Sky の結果に掛ける)、yzw: カメラの場所 (ワールド。Renderer が入れる: SkyInput::eye)
    float param[8][4];  // 空自身の数値 (組み込みの空の色、ユーザーの 値 と 色)
};
static_assert(sizeof(SkyConstants) % 16 == 0);
inline constexpr size_t kSkyParams = 8;
inline constexpr size_t kSkyTextures = 6;  // sky0 .. sky5 (t0 .. t5)
// 雲の地図 (skyClouds: t6。SkyDraw::clouds。1 枚の R32G32B32A32_FLOAT、なめらか、端で止まる)。t6 はモデルの
// things と同じ番号: レンダラーは空を描いたあとに things を結び直す (tests/TestSkyClouds.cpp の Sky_MeshInFrontOfSky)。
inline constexpr unsigned kSkyCloudSlot = 6;

// 地球の空の、場所ごとの雲 (docs/CLIMATE.md の「雲の地図」→「空の絵」): 見ている向きが、
// カメラの kCloudLayerHeight m 上の水平な雲の層と交わる所の、雲の地図 (マス目) での場所。
// 地図の真ん中から縁へ向かって、縁までの kCloudFadeFrom の所から縁で 0 になるように薄れる
// (地平線の近くは遠くまで届くので、地図の外 = どこも同じ雲の量へ、なめらかにつなぐ)。
// シェーダー (kEarth の CloudsHere) と同じ式。tests/TestSky.cpp の Sky_CloudMapOnGpu が両方を比べる。
inline constexpr float kCloudLayerHeight = 600.f;
inline constexpr float kCloudFadeFrom = 0.7f;
// 雨雲の層: 雨 (雪) の降る所の上の、低い層 (カメラの kRainCloudHeight m 上)。地図の降る量をここで読む:
// 低いので、小さく描いた雨雲でも、その上の空に大きく見える。描き方は上の雲の層と同じ (今までの天候の雲)。
inline constexpr float kRainCloudHeight = 180.f;
struct CloudMapPlace {
    float firstX = 0, firstZ = 0;  // 最初のマスの真ん中 (ワールドの x, z)
    float cell = 0;                // 1 マスの一辺 (m)
    int cells = 0;                 // 一辺のマスの数 (0: 地図が無い)
};
struct CloudMapPoint {
    float u = 0, v = 0;  // 地図の絵の座標 (0 .. 1 が地図。u が x、v が z。外は端のマスを読む)
    float weight = 0;    // 地図の値をどれだけ使うか (0 .. 1。0: 地図の外、地平線と下、地図が無い)
};
// `height`: 層の高さ (カメラから上へ m。雲の層 kCloudLayerHeight / 雨雲の層 kRainCloudHeight)。
CloudMapPoint CloudMapAt(Vec3 dir, Vec3 eye, const CloudMapPlace& map, float height = kCloudLayerHeight);

// 光 <-> 画面の数値 (sRGB)。レンダラーのシェーダーと空のもので同じ。
extern const char kColorHlsl[];

// 空の HLSL 全体: エンジンの部分、次に `code` (`#line 1 "<fileName>"` 付き: コンパイラの
// メッセージがそのファイルと自分の行を示す)、そして頂点シェーダー SkyVS とピクセルシェーダー
// SkyPS (ps_4_0 / vs_4_0)。
std::string AssembleSky(std::string_view code, std::string_view fileName);
// `#line 1 "<fileName>"` の行 (改行まで)。引用符の中に入れられない文字は _ に (空とマテリアルのシェーダーで同じ)。
std::string HlslLineOne(std::string_view fileName);

// エンジン付属の空 (.rmsky と同じ形のコード)。
//   Earth     param[0] rgb: 太陽の光、a: 昼 (0 夜 .. 1)
//             param[1] x: 雲の量 0..1、y: その暗さ、z: もや、w: 今の雷の光 (0 .. 1)
//             param[2] rgb: 真上の空、a: 星 (0 .. 1)
//             param[3] rgb: 地平線の空、a: 月の光
//             param[4] rgb: 地平線より下の地面、a: 夕焼けのにじみ (0 .. 1)
//             param[5] xy: 風が雲をどれだけ運んだか (ワールド x, z)、zw: 今の風 (m/s)
//             param[6] 雲の地図 (CloudMapPlace): xy: 最初のマスの真ん中、z: 1 マスの一辺、w: マスの数 (0: 無し)
//             param[7] x: 降る量 (0 .. 1: 雨雲)、y: そのうち雪の割合
//             skyClouds (t6): 雲の地図。マスごとの r: 雲の量 (0 .. 1)、g: 降る量 (0 .. 1)、b: 雨雲の近さ (0 .. 1: 雲の層の
//             雲を少し暗く)、a: 雨雲の濃さ (0 .. 1: 1 は降る量のとおり。描いた雨雲を外へ広げた所は外ほど 0 へ:
//             雲の量を減らして透けさせる。地図の外は 1)。
//             その向きの雲の量 = lerp(param[1].x, r, CloudMapAt の weight) (雲の層で読む)、降る量 = lerp(param[7].x, g,
//             weight) (雨雲の層 kRainCloudHeight で読む)。雨雲は今までの天候の雲と同じ描き方の厚い暗い層 (小雨でも
//             暗い灰色、降る量が多いほどさらに黒ずむ)
//   Space     param[0] x: 星、y: 星雲、z: 天の川、w: 1 = 太陽を描く
//             param[1] rgb: 星雲の 1 つ目の色、param[2] rgb: その 2 つ目の色
//   Panorama  sky0: 周り 1 周の絵 (正距円筒: 360 x 180 度)、param[0] x: 回した量 (ラジアン)
//   SixFaces  sky0 .. sky5: +X (右)、-X (左)、+Y (上)、-Y (下)、+Z (後ろ)、-Z (前)、
//             param[0] x: 回した量 (ラジアン)
enum class BuiltinSky { Earth, Space, Panorama, SixFaces };
std::string_view BuiltinSkyCode(BuiltinSky sky);
const char* BuiltinSkyName(BuiltinSky sky);  // メッセージに出す「ファイル名」 ("地球の空")

// 新しい .rmsky ファイルの中身: 出発点になる短い空。コメントに、使えるものを書いてある。
std::string_view NewSkyCode();
inline constexpr char kSkyExtension[] = ".rmsky";

}  // namespace rm::space3d
