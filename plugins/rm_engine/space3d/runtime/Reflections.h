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
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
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

// 反射プローブ (docs/REFLECTIONS.md 6 章): 箱の中のつやのある面に、撮った点から見たまわりを映す。
class GpuTexture;
enum class ProbeUpdate : uint8_t {
    Once,        // 動かない物 (moving でない物・地形・草) を撮る。中身か光か空が変わったら撮り直す (1 秒に 1 回まで、1 フレームに 1 面)
    EveryFrame,  // 全部を、1 フレームに 1 面ずつ撮り続ける
    File,        // 焼いたファイルの絵 (baked) を読む (撮らない)
};
struct ProbeDraw {
    uint64_t id = 0;               // 撮った絵を覚える番号 (エンティティの番号)
    Vec3 position{0, 0, 0};        // 撮る点 = 箱の真ん中
    Vec3 size{10, 10, 10};         // 箱の大きさ (世界の軸にそろう)
    float blend = 1.f;             // 箱の内側のぼかしの幅 (m)
    bool boxProjection = true;     // 箱の補正
    float intensity = 1.f;
    int importance = 0;            // 重なったとき大きい方が前
    uint32_t resolution = 128;     // 1 面の一辺
    ProbeUpdate update = ProbeUpdate::Once;
    std::shared_ptr<const GpuTexture> baked;  // File: ぼかし済みのキューブマップ (Renderer::UploadProbe)
};
inline constexpr int kProbeFacesPerFrame = 6;     // 1 フレームに撮るプローブの面 (合わせて。初めて・サムネイルは別)
inline constexpr double kProbeRebakeSeconds = 1.0;  // 「その場で一度」の撮り直しの間 (中身が変わり続けるとき)

// 点 `p` から箱までの距離 (中: 0)。
float BoxDistance(Vec3 p, Vec3 center, Vec3 half);
// 描くときに使うプローブを選ぶ: 箱が目に近い順に `max` 個、それを大切さの大きい順 → 箱の小さい順に並べた番号。
std::vector<size_t> ChooseProbes(std::span<const ProbeDraw> probes, Vec3 eye, size_t max = kMaxProbesDrawn);

// 焼いたプローブのファイル (.rmprobe。中身は DDS のキューブマップ: R16G16B16A16_FLOAT・ぼかした段つき。
// ほかのソフトでも開ける)。`pixels`: 面 (+X, -X, +Y, -Y, +Z, -Z) ごとに段 0 .. levels - 1 を、1 行ずつ詰めて並べる
// (1 ピクセル 8 バイト: 半精度の RGBA)。
inline constexpr const char* kProbeExtension = ".rmprobe";
inline constexpr uint32_t kProbeLargest = 1024;  // 読める一辺の上限
struct ProbeFile {
    uint32_t size = 0, levels = 0;
    std::vector<uint8_t> pixels;
};
size_t ProbePixelBytes(uint32_t size, uint32_t levels);  // pixels の長さ
std::vector<uint8_t> WriteProbeFile(const ProbeFile& probe);
// nullopt: 読めない (*error に理由。日本語)。
std::optional<ProbeFile> ReadProbeFile(std::span<const uint8_t> bytes, std::string* error);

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

// プローブ 1 つの撮った絵と、いつ何を撮ったか (Renderer が撮る: Renderer3D.cpp の UpdateProbes)。
struct ProbeState {
    EnvironmentCube cube;
    uint64_t settings = 0;  // 撮ったときの撮る点・解像度・焼き方
    uint64_t content = 0;   // ... と中身の指紋 (その場で一度)
    uint64_t pending = 0;   // 少しずつ撮っている間の、撮り始めの中身の指紋
    bool slicing = false;   // 1 フレームに 1 面ずつ撮っている
    std::chrono::steady_clock::time_point last{};  // 最後に撮り終えた時
    bool seen = false;      // このフレームの RenderFrame::probes にある
};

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
    // 空の環境マップ (できていなければ null) とその段の数。
    ID3D11ShaderResourceView* SkyView() const { return sky_.ready ? sky_.view.Get() : nullptr; }
    uint32_t SkyLevels() const { return sky_.levelCount; }
    // プローブを撮る中のレンダラー: 自分の空の環境マップを作らず、外のもの (`view`。null: 2 色の空の式) を借りる。
    void BorrowSky(ID3D11ShaderResourceView* view, uint32_t levels) {
        borrowing_ = true;
        borrowed_ = view;
        borrowedLevels_ = levels;
    }
    // プローブの絵 (`size` が変わったら作り直す: 撮っていないことになる)。作れない: null。
    ProbeState* Probe(ID3D11Device* device, uint64_t id, uint32_t size);
    ProbeState* FindProbe(uint64_t id) {
        const auto it = probes_.find(id);
        return it != probes_.end() ? &it->second : nullptr;
    }
    // フレームの始めと終わり: このフレームに無かったプローブの絵は捨てる。
    void BeginProbes();
    void EndProbes();
    // 撮った面 (`from`: R16G16B16A16_FLOAT・1 サンプル・一辺が cube.size) を写す / 6 面がそろったらぼかす。
    void CopyFace(ID3D11DeviceContext* ctx, ProbeState& probe, int face, ID3D11Texture2D* from);
    void FilterProbe(ID3D11DeviceContext* ctx, ProbeState& probe) { Filter(ctx, probe.cube); }
    // 撮り終えたプローブのぼかした絵を CPU に読む (焼いてファイルに保存)。まだ撮っていない・読めない: nullopt。
    std::optional<ProbeFile> ReadProbe(ID3D11DeviceContext* ctx, uint64_t id, std::string* error);
    // このフレームに描くプローブ (ChooseProbes の順。kMaxProbesDrawn まで): ProbeDraw と、その絵と段の数 - 1。
    void SetDrawn(std::span<const ProbeDraw* const> probes, std::span<ID3D11ShaderResourceView* const> views, std::span<const uint32_t> levels);
    int ProbesDrawn() const { return drawn_; }
    void Reset() { *this = Reflections{}; }

private:
    bool Ready(ID3D11Device* device);
    void Prepare(ID3D11DeviceContext* ctx);  // 面を描く・ぼかす状態 (入力なし・混ぜない・深度なし・裏も描く)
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
    bool borrowing_ = false;
    ID3D11ShaderResourceView* borrowed_ = nullptr;
    uint32_t borrowedLevels_ = 0;
    std::unordered_map<uint64_t, ProbeState> probes_;
    std::array<ID3D11ShaderResourceView*, kMaxProbesDrawn> drawnViews_{};
    int drawn_ = 0;
};

}  // namespace rm::space3d
