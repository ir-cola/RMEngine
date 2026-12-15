#pragma once
// 3D 空間 - 映り込み (環境マップ・反射プローブ。docs/REFLECTIONS.md)。つやのある面に、まわりの景色を映す。
//
//   環境マップ  R16G16B16A16_FLOAT のキューブマップ (線形の光)。段 k は粗さ k / (段の数 - 1) で GGX でぼかしたもの
//               (段 0 は鏡)。一番小さい段の一辺は kCubeSmallest
//   空          空のシェーダー (SkyShader.h の SkyPS) で 6 面を描く。1 フレームに 1 面 (6 面そろったらぼかす)。空が無い:
//               環境光の 2 色の空 (上 / 下)。どちらも Renderer が 1 つずつ持つ Reflections が作る
//   読むとき    レンダラーのシェーダー (kReflectionHlsl の Reflection): 映った向きを粗さの段で読み、EnvBrdf を掛ける
//
// 純粋な部分 (面の向き・段・BRDF の近似・箱の補正・重み) は tests/TestReflections.cpp でテストする。シェーダーの
// 同じ式 (kReflectionHlsl) と同じ形に保つ。

#include "base/Math.h"
#include "rm_engine/space3d/runtime/SkyShader.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rm::space3d {

inline constexpr uint32_t kSkyCubeSize = 128;   // 空の環境マップの 1 面の一辺
inline constexpr uint32_t kCubeSmallest = 4;    // 一番ぼかした段の一辺
inline constexpr int kCubeFaces = 6;
inline constexpr size_t kMaxProbesDrawn = 8;    // 1 つの絵で同時に使うプローブ
inline constexpr unsigned kEnvironmentSlot = 56;  // t56: 空の環境マップ。t57.. : プローブ (kMaxProbesDrawn 個)
inline constexpr unsigned kProbeSlot = 57;
inline constexpr unsigned kReflectionCbSlot = 10;  // b10: cbuffer Reflections
inline constexpr unsigned kReflectionSamplerSlot = 5;  // s5: なめらか・端で止まる・ミップあり
inline constexpr float kProbeNear = 0.05f, kProbeFar = 2000.f;  // プローブを撮るときの近い所と遠い所 (m)

// 一辺 `size` のキューブマップの段の数 (一辺が kCubeSmallest になるまで。128 -> 6)。
uint32_t CubeLevels(uint32_t size);
// 粗さ (0 .. 1) を読む段 (0 .. levels - 1。間は線形に混ぜる)。
float RoughnessLevel(float rough, uint32_t levels);
// 段 `level` をぼかした粗さ (RoughnessLevel の逆)。
float LevelRoughness(uint32_t level, uint32_t levels);

// キューブマップの面 (Direct3D の順: +X, -X, +Y, -Y, +Z, -Z) を、点 `at` から撮る見る行列と、90 度の射影。
// この行列で描いた絵が、そのまま面の絵になる (絵の右 = u、下 = v)。
Mat4 CubeFaceView(int face, Vec3 at);
Mat4 CubeFaceProjection(float nearZ = kProbeNear, float farZ = kProbeFar);
// 面 `face` の絵の点 (u, v: 0 .. 1、左上が 0) が見ている向き (長さ 1)。Direct3D がキューブマップを読む決まりと同じ。
Vec3 CubeTexelDirection(int face, float u, float v);

// 環境の BRDF (split-sum の 2 つ目の積分) の近似 (Karis の「モバイル」の式): 映り込み = 環境 x (f0 x x + y)。
Vec2 EnvBrdf(float rough, float nv);

// 点 `p` でのプローブの重み (0 .. 1): 箱 (真ん中 `center`・半分の大きさ `half`) の中で、縁から `blend` の幅で 0 へ。外: 0。
float ProbeWeight(Vec3 p, Vec3 center, Vec3 half, float blend);
// 箱の補正: 点 `p` から向き `dir` へ伸ばした線が箱の内側の壁に当たる点を、撮った点 `capture` から見た向き (長さ 1 とは限らない)。
// `p` が箱の外: `dir` のまま。
Vec3 BoxProject(Vec3 p, Vec3 dir, Vec3 center, Vec3 half, Vec3 capture);

// 映り込みのシェーダーの部分 (レンダラーのシェーダーの Lights の後につなぐ: RendererShaders.cpp)。
//   float3 Reflection(float3 wpos, float3 n, float3 v, float rough, float3 f0)
extern const char kReflectionHlsl[];
// 環境マップを作るシェーダー (FaceVS・GradientPS・PrefilterPS)。テストがコンパイルを確かめる。
extern const char kEnvironmentHlsl[];

// cbuffer Reflections (b10)。
struct ReflectionConstants {
    float info[4];  // x: プローブの数、y: 空の段の数 - 1、z: 1 = 空の環境マップがある
    float center[kMaxProbesDrawn][4];   // xyz: 箱の真ん中、w: ぼかしの幅
    float half[kMaxProbesDrawn][4];     // xyz: 箱の半分の大きさ、w: 1 = 箱の補正
    float capture[kMaxProbesDrawn][4];  // xyz: 撮った点、w: 強さ
    float levels[kMaxProbesDrawn][4];   // x: 段の数 - 1
};
static_assert(sizeof(ReflectionConstants) % 16 == 0);

// 空を環境マップの面に描くもの (Renderer が SkyDraw から作る)。
struct SkyFaceSource {
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11Buffer* constantBuffer = nullptr;  // b3 (SkyConstants)
    SkyConstants constants{};                // invViewProj は面ごとに入れる
    std::array<ID3D11ShaderResourceView*, kSkyTextures + 1> views{};  // t0 .. t6 (雲の地図)
    std::array<ID3D11SamplerState*, 2> samplers{};                    // s1 .. s2
    uint64_t fingerprint = 0;  // 空の中身の指紋 (同じなら描き直さない)
};

// キューブマップ 1 つ (描く絵とぼかした絵)。
struct EnvironmentCube {
    template <class T>
    using Ptr = Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Texture2D> raw, filtered;      // 描く絵 (全部のミップ) / ぼかした絵 (levels 段)
    Ptr<ID3D11ShaderResourceView> rawView, view;
    std::array<Ptr<ID3D11RenderTargetView>, kCubeFaces> faces;  // 描く絵の面 (段 0)
    std::vector<Ptr<ID3D11RenderTargetView>> levels;            // ぼかした絵の (面, 段): 面 x levels + 段
    uint32_t size = 0, rawLevels = 0, levelCount = 0;
    bool ready = false;  // ぼかした絵ができている
    int nextFace = 0;    // 少しずつ描くときの次の面
    bool Make(ID3D11Device* device, uint32_t size, std::string* error);
};

struct ReflectionKit;  // シェーダーと状態 (デバイスごとに 1 つ。Reflections.cpp)

class Reflections {
public:
    // 空の環境マップを進める (Render の始めに)。`sky` が null: 環境光の 2 色の空 (`up` / `down`: 線形。強さを掛けたもの)。
    // `all`: 6 面とぼかしをこのフレームで全部作る (初めて・サムネイル)。描き先・ビューポート・シェーダー・定数バッファー・
    // 絵とサンプラーの結び・深度とラスタライザーとブレンドの状態は変わる (呼ぶ側がその後で全部結び直す)。
    void UpdateSky(ID3D11Device* device, ID3D11DeviceContext* ctx, const SkyFaceSource* sky, Color up, Color down, bool all);
    // 描くパスの前に: b10・t56 (と t57..)・s5 を結ぶ。
    void Bind(ID3D11DeviceContext* ctx);
    static void Unbind(ID3D11DeviceContext* ctx);
    // このフレームに描いた環境マップの面と、ぼかしを作った数 (Renderer::Stats)。
    int FacesDrawn() const { return facesDrawn_; }
    int Filtered() const { return filtered_; }
    // 空の環境マップ (できていなければ null)。
    ID3D11ShaderResourceView* SkyView() const { return sky_.ready ? sky_.view.Get() : nullptr; }
    void Reset() { *this = Reflections{}; }

private:
    bool Ready(ID3D11Device* device);
    void DrawSkyFace(ID3D11DeviceContext* ctx, const SkyFaceSource* sky, int face);
    void Filter(ID3D11DeviceContext* ctx, EnvironmentCube& cube);

    std::shared_ptr<ReflectionKit> kit_;
    bool failed_ = false;  // シェーダーか絵が作れない (1 回だけ知らせた。映り込みは 2 色の空の式で)
    EnvironmentCube sky_;
    uint64_t skyPrint_ = 0;  // 今の空の指紋 (0: まだ)
    bool fromSky_ = false;   // ... 空のシェーダーのもの (false: 2 色の空)
    bool skyDirty_ = true;   // 描き直す面がある
    std::array<uint64_t, kCubeFaces> facePrints_{};  // 面ごとに、描いたときの指紋
    Color gradientUp_, gradientDown_;  // 2 色の空
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;  // b10
    ReflectionConstants frame_{};
    int facesDrawn_ = 0, filtered_ = 0;
};

}  // namespace rm::space3d
