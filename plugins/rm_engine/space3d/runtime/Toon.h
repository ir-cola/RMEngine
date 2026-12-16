#pragma once
// 3D 空間: アニメ塗り (トゥーン。docs/TOON.md)。材質の「塗り方」がアニメ塗りのとき、MeshPS はリアル (Shade: PBR) の代わりに
// ShadeToon で塗る (描く道は 1 本のまま。RendererShaders.cpp)。
//
//   光の当たり  h = dot(N, L) x 0.5 + 0.5 (ハーフランバート)。影の地図の影は h に掛ける
//   段          t = 境目 ± ぼかし の smoothstep (ToonBand)
//   色          lerp(影の色, 明るい色, t) x 光 x kDirectLightScale。影の色が暗さの下限 (光が当たらなくても 0 にしない)
//   影の色      自分で選ぶ (x 色の絵) / 自動 (ToonAutoShade: 明るい色を暗く・彩度を上げ・色みへ寄せる)
//   光          1 つ目の平行光で段を決める。ほかの光は明るい色を段で足すだけ。「光で明るくしすぎない」: 光の強さは 1 で止め
//               (ToonLightCap)、足した結果も明るい色を超えない
//   環境光      向きで変わらない平らなもの (空と地面の真ん中)。AO はほとんど掛けない (欄「すき間の影」。既定 0)
//   リム        縁 (ToonRim) x 逆光の割合で ふだん..逆光 の強さ (ToonBacklight) x リムの色 x 光 (1 を超えてよい: ブルームでにじむ)
//   輪郭線      裏返しの殻 (OutlineVS / OutlinePS)。物を法線の向きに太らせて、目に背を向けた面だけを線の色で描く。法線は
//               同じ場所の頂点で平均したもの (OutlineNormals: 角のあるモデルでも線が切れない)
//
// 欄の名前と意味は VRM の MToon に寄せてある (VRM を読むとき、そのまま移す: Mesh.cpp)。
// 式は HLSL の 1 か所 (kToonHlsl)。テスト (tests/TestToon.cpp) はその HLSL を GPU (無ければ WARP) で動かして確かめる。

#include "base/Math.h"

#include <array>
#include <cstdint>
#include <vector>

namespace rm::space3d {

struct MeshData;

// 強さ 1 の白い光が白い面に正面から当たったときの明るさ (光が入る前のシーンの見た目)。リアル (Shade) とアニメ塗り
// (ShadeToon) が同じ数を使う: 同じシーンに混ぜても、正面から光の当たった明るさがそろう。
inline constexpr float kDirectLightScale = 0.85f;

enum class ToonOutline : uint8_t { None, Screen, World };

// アニメ塗りの数 (描く形。色は線形の光)。
struct ToonLook {
    bool on = false;
    // 影の色: 自分で選ぶ (shade x 色の絵) / 自動 (明るい色から: shadeDarkness と shadeTint)。
    bool autoShade = false;
    Color shade{0.52f, 0.52f, 0.69f, 1};
    float shadeDarkness = 0.35f;            // 自動: 0 = 明るい色のまま .. 1 = 黒
    Color shadeTint{0.6f, 0.52f, 1.f, 1};   // 自動: 影の色み (灰色: 色みを変えない)
    float edge = 0.5f;     // 影の境目 (h の 0..1。大きいほど影が広い)
    float feather = 0.05f; // 影のぼかし (0: くっきり)
    bool capLight = true;  // 光で明るくしすぎない
    float ao = 0.f;        // すき間の影 (AO) を掛ける割合 (0: 掛けない)
    Color rim{1, 1, 1, 1};
    float rimPower = 3.f;   // リムの鋭さ (大きいほど縁に寄る)
    float rimLift = 0.f;    // リムの広さ (足すと内側まで)
    float rimSoft = 0.3f;   // リムのぼかし (1: なめらか、0: くっきり)
    float rimUsual = 0.2f;  // リムの強さ (ふだん)
    float rimBack = 1.5f;   // リムの強さ (逆光)
    bool rimInShadow = true;
    ToonOutline outline = ToonOutline::None;
    float outlineWidth = 0.003f;  // Screen: 画面の高さに対する割合 / World: メートル
    Color outlineColor{0.02f, 0.01f, 0.02f, 1};
    float outlineLight = 1.f;  // 線を光で暗くする割合 (0: 線の色のまま)

    bool HasOutline() const { return on && outline != ToonOutline::None && outlineWidth > 0.f; }
};

// 材質の数 (Renderer の things_) の中のアニメ塗りの float4 の数と並び (PackToon。シェーダーの LoadToon が読む)。
inline constexpr uint32_t kToonFloat4s = 7;
std::array<std::array<float, 4>, kToonFloat4s> PackToon(const ToonLook& t);

// 輪郭線の法線: 同じ場所 (位置がビットまで同じ) の頂点の法線を平均したもの (頂点ごと。長さ 1)。角で頂点が分かれていなければ
// 空 (頂点の法線のままでよい)。
std::vector<Vec3> OutlineNormals(const MeshData& mesh);

// 式の HLSL (純粋な関数だけ: cbuffer を読まない)。RendererShaderText とテストが使う。
extern const char kToonHlsl[];

}  // namespace rm::space3d
