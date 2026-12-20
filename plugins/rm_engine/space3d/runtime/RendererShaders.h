#pragma once
// レンダラーのシェーダー (HLSL のテキスト。Renderer3D.cpp がコンパイルする。
// tests/TestRendererShaders.cpp でテストする):
// 線、モデル (MeshVS / MeshPS。骨のあるモデルは SkinnedMeshVS / SkinnedShadowVS: 式は Skinning.h)、
// 地形の塗り分け (TerrainPS: Renderer3D.h の TerrainLook)、床の影、シャドウマップ - と、プラグインが加われるもの:
//
//   向きの地図   RenderFrame::mapDirections / mapShapes: 描かれない形 (天候: コライダー) の深度を
//                ある向きから見たもの。MapPast で読む (kDirectionMapHlsl: プラグイン自身の
//                シェーダーが自分のものの前に置く - ExtraDraw はその cbuffer とテクスチャを受け取る)
//   面の塗り     RenderFrame::surface: 光を当てる前に全部の面に触るプラグインの HLSL
//                (天候: 濡れ) - その `Surface` 関数と数値 (cbuffer SurfaceData, b5)
//   材質の塗り   DrawMaterial::shader: その材質の面だけに触るユーザーの HLSL (.rmshader: MaterialShader.h) -
//                MaterialHook。面の塗りより先に働く

#include <cstdint>
#include <string>
#include <string_view>

namespace rm::space3d {

// 向きの地図: 1 フレームにこの数まで。
inline constexpr uint32_t kDirectionMaps = 8;
// cbuffer DirectionMaps (b6) を GPU が読む形にしたもの。
struct DirectionMapConstants {
    float viewProj[kDirectionMaps][16];
    float info[kDirectionMaps][4];  // x: 1 = ある、y, z: そのタイルの左、上 (ピクセル)、w: 深度の範囲 (ワールド)
    float size[4];                  // x: 地図 1 枚の大きさ (ピクセル)、y: 数
    // まわりが開いている割合 (RenderFrame::mapReach): x: 円の半径 (ワールド)、y: 柔らかさ (ワールド)、z: 1 = 焼いた絵 (t53) がある、
    // w: 同じ高さと見る深さの幅 (kMapReachBand)
    float reach[4];
};
static_assert(sizeof(DirectionMapConstants) % 16 == 0);
// 焼いた割合の点と形が「同じ高さ」と見る深さの幅 (ワールド。向きに沿って)。地図のテクセルの中の斜面の深さの違いより広く、
// 屋根と地面の差より狭く。
inline constexpr float kMapReachBand = 0.5f;
// 面の塗り (RenderFrame::surface) の前に置く行: この機械では割合を焼ける (Compute Shader 5.0) - MapReach はいつも答える
// (RenderFrame::mapReach を求めたとき)。プラグインは #ifdef RM_MAP_REACH で、地図を何か所も読むコードを外せる (使わなくても、
// あるだけでシェーダー全体のレジスタが増えて遅くなる)。
inline constexpr const char* kMapReachDefine = "#define RM_MAP_REACH\n";
// 焼いた「まわりが開いている割合」の絵の口 (kDirectionMapHlsl の directionReach)。
inline constexpr uint32_t kDirectionReachSlot = 53;
// 割合を焼く Compute Shader (入口 ReachCS。cs_5_0。kReachCsHlsl) の数 (b0)。
struct ReachBakeConstants {
    float bake[4];    // x: 円の半径 (テクセル)、y: 柔らかさ (ワールド)、z: 深度の範囲 (ワールド)、w: タイルの 1 辺 (テクセル)
    int32_t tile[4];  // xy: タイルの左上 (ピクセル)、zw: タイルの左上のテクセルのワールドでの番号 (渦巻きの回し方を地図が動いても同じに)
    float slope[4];   // x: 地図を描いたときの斜面のずらし (D3D11_RASTERIZER_DESC::SlopeScaledDepthBias: 焼く前に戻す)、y: 戻す上限 (深度)、
                      // z: kMapReachBand (深度)
    float flat[4];    // xy: 水平な面の上で 1 テクセル右・下へ動くと深度がどれだけ変わるか (一番奥の形の高さを比べる面)
};
static_assert(sizeof(ReachBakeConstants) % 16 == 0);
// cbuffer SurfaceData (b5): この数の float4。
inline constexpr uint32_t kSurfaceData = 16;

// cbuffer、テクスチャ (t8 と焼いた割合 t53)、MapPast / MapPastAt / MapReach。
extern const char kDirectionMapHlsl[];
// 向きの地図の各テクセルの「まわりが開いている割合」を焼く Compute Shader (入口 ReachCS。cs_5_0。ReachBakeConstants)。
extern const char kReachCsHlsl[];
// ブレンドシェイプの Compute Shader (入口 MorphCS。cs_5_0)。Renderer が使う。
extern const char kMorphCsHlsl[];
// レンダラーのテキスト全体: ToScreen / ToLinear、そのシェーダー、地図の部分、そして `surface` -
// Surface(...) を定義するプラグインのコード (空: 無し。面はそのまま) と、`material` - 材質のシェーダーの部分
// (MaterialShader.h の AssembleMaterial。空: 無し。MeshPS はエンジンの塗りのまま)。
std::string RendererShaderText(std::string_view surface = {}, std::string_view material = {});

}  // namespace rm::space3d
