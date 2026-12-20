#pragma once
// エフェクト - 板と輪の形 (docs/EFFECTS.md 2-5): 時刻 t の材料の値 (ShapeState) と、それを描く三角形の頂点。純粋:
// tests/TestEffects.cpp でテストする。描くのは ShapeDraw (Direct3D 11)。
//
//   SampleShape   材料 (板・輪) の時刻 t の値と置き場所 (エフェクトの所 × 材料のずれ)。帯の外・形でない: nullopt
//   AppendShape   その形を三角形にして足す (カメラを向く形があるので、描く時にカメラの右と上を渡す)
//
// 板: 幅と高さ = 大きさ × 置き場所の大きさ。カメラを向く / 寝かせる (置き場所の X と Z の面) / 物の向き (X と Y の面、+Z を向く)。
// 輪: 平らな輪 (内側の半径 = 半径 - 太さ / 2、外側 = 半径 + 太さ / 2) か、筒の高さがあれば筒 (半径の所に高さの壁)。
//     寝かせる: 置き場所の X と Z の面 (筒は +Y へ)・物の向き: X と Y の面 (筒は +Z へ)・カメラを向く: カメラの面 (筒にしない)。
// 頂点の uv: 板は絵の 0..1。輪は u = 周の割合 (1 周で 0..1)、v = 帯の内から外 (筒は下から上) の 0..1。

#include "base/Math.h"
#include "base/Ref.h"
#include "rm_engine/effects/runtime/Effect.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <optional>
#include <vector>

namespace rm::effects {

struct ShapeVertex {
    float position[3];
    float uv[2];
    float color[4];  // 画面の色 (sRGB) とアルファ。シェーダーが線形の光に直す
};

// 板・輪の、ある時刻の値。
struct ShapeState {
    ItemKind kind = ItemKind::Board;
    Facing facing = Facing::Camera;
    BoardShape shape = BoardShape::SoftCircle;
    ShapeBlend blend = ShapeBlend::Add;
    AssetRef image;
    space3d::Mat4 place;  // エフェクトの所 × 材料のずれ (ワールド)
    Color color{1, 1, 1, 1};
    float size = 1, spin = 0;                  // 板
    float radius = 1, width = 0.2f, height = 0;  // 輪
    float softness = 0.6f;
    int segments = 64;
};

// 材料のずれの行列 (位置のずれ・回転のずれ)。
space3d::Mat4 ItemOffset(const EffectItem& item);
// 時刻 t (エフェクトの始めからの秒) の板・輪 (`base`: エフェクトの所のワールドの行列)。帯の外・パーティクル・使わない: nullopt。
std::optional<ShapeState> SampleShape(const EffectItem& item, float t, const space3d::Mat4& base);
// 三角形 (頂点 3 つずつ) を `out` に足す。`right` / `up`: ワールドでのカメラの右と上 (長さ 1)。見えない (大きさ 0・透明): 足さない。
void AppendShape(const ShapeState& s, Vec3 right, Vec3 up, std::vector<ShapeVertex>& out);

}  // namespace rm::effects
