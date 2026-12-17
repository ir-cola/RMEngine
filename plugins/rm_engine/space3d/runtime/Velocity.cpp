// 速度の絵の物のパス: Velocity.h を見ること。

#include "rm_engine/space3d/runtime/Velocity.h"

namespace rm::space3d {

const char kVelocityHlsl[] = R"(
// 速度の絵の物のパス (Velocity.h)。
cbuffer Velocity : register(b9) {
    float4x4 velocityNow;     // ワールド -> クリップ (今のカメラ。TAA の揺らしなし)
    float4x4 velocityBefore;  // ワールド -> クリップ (前のフレームのカメラ)
};
struct VelocityOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    float4 now : TEXCOORD1;
    float4 before : TEXCOORD2;
    nointerpolation uint2 look : DRAW;  // 物と材質 (LoadLook: マスクの材質は絵のパスと同じ所に穴を開ける)
};
// 前の置き場所の記録 (Velocity.h の kBeforeFloat4s)。
static float4x4 worldBefore;
static uint4 beforeInfo;  // x: 前の骨の行列の行、y: 今の骨の行列の行、z: 材質の場所
void LoadBefore(uint at) {
    worldBefore = transpose(float4x4(things.Load(at), things.Load(at + 1), things.Load(at + 2), things.Load(at + 3)));
    beforeInfo = asuint(things.Load(at + 4));
}
// 骨の行列 (行 `row` から) で点 p を動かす (Skin と同じ混ぜ方)。
float3 SkinPoint(uint row, float3 p, uint4 bone, float4 weight) {
    float4 r0, r1, r2;
    BlendBones(row, bone, weight, r0, r1, r2);
    const float4 h = float4(p, 1);
    return float3(dot(r0, h), dot(r1, h), dot(r2, h));
}
// `drawn`: 絵のパスと同じ頂点 (同じ式で映すので、深度が場面のものとそろう)。`offset`: 前のフレームの姿勢との差 (物の空間)。
VelocityOut VelocityAt(MeshIn drawn, float3 offset) {
    const MeshOut m = MeshAt(drawn, drawn.pos, drawn.nrm);
    LoadBefore(drawn.draw.y);
    VelocityOut o;
    o.pos = m.pos;
    o.uv = m.uv;
    o.now = mul(velocityNow, float4(m.wpos, 1));
    o.before = mul(velocityBefore, mul(worldBefore, float4(drawn.pos + offset, 1)));
    o.look = uint2(drawn.draw.x, beforeInfo.z);
    return o;
}
VelocityOut VelocityVS(MeshIn i, uint vid : SV_VertexID) { return VelocityAt(Deformed(i, vid), float3(0, 0, 0)); }
VelocityOut SkinnedVelocityVS(SkinnedMeshIn i, uint vid : SV_VertexID) {
    const MeshIn drawn = Skin(i, vid);  // (頂点シェーダーで骨を掛けた物も、Compute Shader で動かした物も、絵のパスと同じ)
    LoadBefore(i.draw.y);
    float3 offset = float3(0, 0, 0);
    if (beforeInfo.x != kNoBones && beforeInfo.y != kNoBones) {
        offset = SkinPoint(beforeInfo.x, i.pos, i.bone, i.weight) - SkinPoint(beforeInfo.y, i.pos, i.bone, i.weight);
    }
    return VelocityAt(drawn, offset);
}
// 草の束: 今の時間 (bundleTime.x) と前のフレームの時間 (bundleTime.y) で揺らした場所の差 (束は動かない)。
VelocityOut BundleVelocityVS(MeshIn i, uint iid : SV_InstanceID) {
    const MeshOut m = BundleAt(i, iid, bundleTime.x);
    const MeshOut b = BundleAt(i, iid, bundleTime.y);
    VelocityOut o;
    o.pos = m.pos;
    o.uv = m.uv;
    o.now = mul(velocityNow, float4(m.wpos, 1));
    o.before = mul(velocityBefore, float4(b.wpos, 1));
    o.look = bundleDraw.xy;
    return o;
}
float2 VelocityPS(VelocityOut i) : SV_Target {
    LodDither(i.pos, i.look.x);  // (自動の LOD の段を混ぜている物: 絵と同じ網目)
    LoadLook(i.look);
    if (paint.y > 0.5 && paint.y < 1.5) {  // マスク: しきい値より下は穴 (Paint と同じ)
        MeshOut m = (MeshOut)0;
        m.uv = i.uv * uvMove.xy + uvMove.zw;
        Paint(m);
    }
    if (i.before.w <= 1e-5 || i.now.w <= 1e-5) return float2(1, 1);  // (前は目の後ろにあった: 大きく動いたものとする)
    return (i.now.xy / i.now.w - i.before.xy / i.before.w) * float2(0.5, -0.5);
}
)";

}  // namespace rm::space3d
