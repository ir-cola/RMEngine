#pragma once
// 3D 空間 - 速度の絵の「物のパス」(docs/POST_EFFECTS.md 14 章。Renderer3D.cpp の「速度」): 速度の絵は、各ピクセルが前のフレームから
// 絵の上でどれだけ動いたか (絵の uv。右・下が +。R16G16_FLOAT) を持つ。
//
//   1. カメラの分   仕上げ (PostEffects::BeginVelocity) が、場面の深度から世界の場所を戻し、今のカメラと前のフレームのカメラで
//                   映した場所の差を絵全体に書く (止まっている物・地形・空はこれだけで正しい)
//   2. 物の分       前のフレームから動いた物 (MeshDraw::motionId で前の置き場所を覚えている物: Motion.h の MotionMemory) だけを
//                   もう 1 度描き、上書きする。深度は場面のもの (同じ所だけ: LESS_EQUAL・書かない)。骨のある物は、前の骨の行列で
//                   動かした頂点との差 (形のブレンドシェイプの重みの変化は入らない)。揺れる草の束は、前のフレームの時間で揺らした
//                   場所との差
//
// 速度は TAA の揺らしを入れない行列で出す (揺らしは動きではない)。透ける物・パーティクルは書かない (その後ろの物の速度になる)。

#include <cstdint>

namespace rm::space3d {

// 物のパスの HLSL (RendererShaderText の最後に付く: MeshAt・Skin・BundleAt・LoadLook・Paint を使う)。
// 入口: VelocityVS (骨なし。meshLayout)・SkinnedVelocityVS (骨あり。skinnedLayout)・BundleVelocityVS (草の束)・VelocityPS。
extern const char kVelocityHlsl[];

// 物のパスの DRAW.y が指す「前の置き場所」の記録 (フレームの数値 things の float4 の数): 前の world の 4 列と
// (前の骨の行列の行・今の骨の行列の行・材質の場所・0) (asuint。骨が無い: kNoBones)。
inline constexpr uint32_t kBeforeFloat4s = 5;

// cbuffer Velocity (b9)。
struct VelocityConstants {
    float now[16];     // ワールド -> クリップ (今のカメラ。TAA の揺らしなし)
    float before[16];  // ワールド -> クリップ (前のフレームのカメラ)
};
static_assert(sizeof(VelocityConstants) % 16 == 0);

}  // namespace rm::space3d
