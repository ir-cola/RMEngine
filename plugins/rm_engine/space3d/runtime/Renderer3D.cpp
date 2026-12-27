#include "rm_engine/space3d/runtime/Renderer3D.h"

#include "base/Profiler.h"
#include "platform/GpuProfiler.h"

#include "rm_engine/space3d/runtime/Lighting.h"
#include "base/Log.h"
#include "rm_engine/space3d/runtime/MeshLod.h"
#include "rm_engine/space3d/runtime/Primitives.h"
#include "rm_engine/space3d/runtime/Reflections.h"
#include "rm_engine/space3d/runtime/RendererShaders.h"
#include "rm_engine/space3d/runtime/TextureFile.h"
#include "rm_engine/space3d/runtime/Velocity.h"
#include "rm_engine/space3d/runtime/View.h"

#include <limits>
#include <optional>
#include <d3dcompiler.h>

#include <algorithm>
#include <cstddef>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace rm::space3d {

namespace {

// 定数バッファー `Frame`。
struct FrameConstants {
    float viewProj[16];
    float lightViewProj[16];
    float eye[4];
    float fog[4];  // rgb: 色 (リニア)、a: 濃さ (1 メートルあたり)
    float ao[4];   // x: 1 = AO の絵 (t9) を環境光に掛ける、yz: AO の絵の大きさ (ピクセル)
    float screen[4];  // xy: 描く絵の大きさ (ピクセル。輪郭線の太さ)
};
static_assert(sizeof(FrameConstants) % 16 == 0);

// 定数バッファー `Shadows`。
struct ShadowConstants {
    float sunViewProj[kCascades][16];
    float localViewProj[kLocalShadowSlices][16];
    float sunInfo[kCascades][4];
    float shadowInfo[4];
    float viewForward[4];
    float atlas[4];
};
static_assert(sizeof(ShadowConstants) % 16 == 0);
static_assert(sizeof(MeshVertex) == 32, "MeshVertex goes to the GPU as it is (POSITION, NORMAL, TEXCOORD)");
static_assert(sizeof(SkinVertex) == 16, "SkinVertex goes to the GPU as it is (BONES, WEIGHTS)");
static_assert(sizeof(BoneMatrix) == 48, "BoneMatrix goes to the GPU as 3 float4");

void CopyMatrix(float out[16], const Mat4& m) { std::memcpy(out, &m.m[0][0], sizeof(float) * 16); }

// 逆転置行列 (スケール 0 は逆行列を作れない: そのときは行列そのもの。どのみち箱は平ら)。
Mat4 NormalMatrix(const Mat4& world) {
    const auto inv = Inverse(world);
    if (!inv) return world;
    Mat4 t;
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) t.m[c][r] = inv->m[r][c];
    }
    return t;
}

// レンダラーのシェーダーの前に ToScreen / ToLinear (SkyShader.h: 空のものと同じ) を付けたもの。
const std::string& ShaderText() {
    static const std::string text = RendererShaderText();
    return text;
}

bool Compile(const std::string& text, const char* name, const char* entry, const char* target, Microsoft::WRL::ComPtr<ID3DBlob>& out,
             std::string* error) {
    // 同じシェーダーは 1 回だけコンパイルする: レンダラーはシーンビュー・ゲームビュー・サムネイル・プレビューごとにあり、
    // 前は作るたびに全部をコンパイルし直して、そのたびに画面が 4 秒ほど止まった (2026-12-28)。鍵は文字そのもの。
    static std::mutex mutex;
    static std::map<std::string, std::map<std::string, Microsoft::WRL::ComPtr<ID3DBlob>>> made;  // 文字 → 入口ごと
    constexpr size_t kMost = 64;  // 文字の種類。(作りかけの自作のシェーダーを直し続けても、増え続けない)
    const std::string key = std::format("{}|{}|{}", name, entry, target);
    {
        std::lock_guard lock(mutex);
        if (const auto it = made.find(text); it != made.end()) {
            if (const auto same = it->second.find(key); same != it->second.end()) {
                out = same->second;
                return true;
            }
        }
    }
    Microsoft::WRL::ComPtr<ID3DBlob> messages;
    const HRESULT hr = D3DCompile(text.data(), text.size(), name, nullptr, nullptr, entry, target,
                                  D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &messages);
    if (FAILED(hr)) {
        if (error) {
            *error = std::format("シェーダー {} をコンパイルできませんでした (0x{:08X})", entry, static_cast<uint32_t>(hr));
            if (messages) *error += std::string(": ") + static_cast<const char*>(messages->GetBufferPointer());
        }
        return false;
    }
    std::lock_guard lock(mutex);
    if (made.size() >= kMost && !made.contains(text)) made.clear();
    made[text][key] = out;
    return true;
}
bool Compile(const char* entry, const char* target, Microsoft::WRL::ComPtr<ID3DBlob>& out, std::string* error) {
    return Compile(ShaderText(), "space3d", entry, target, out, error);
}

// 床の平面 (y = 0)。どのシーンよりもずっと広い (影が落ちる所にだけ見える)。
MeshData FloorPlane() {
    constexpr float s = 5000.f;
    MeshData m;
    for (const auto& [x, z] : {std::pair{-s, -s}, {s, -s}, {s, s}, {-s, s}}) m.vertices.push_back({{x, 0, z}, {0, 1, 0}, {}});
    m.indices = {0, 1, 2, 0, 2, 3};
    FaceOut(m);
    ComputeBounds(m);
    return m;
}

// シャドウマップと向きの地図を描くときの斜面のずらし (SlopeScaledDepthBias。向きの地図の割合を焼くときに戻す: ReachBakeConstants)。
constexpr float kMapSlopeBias = 1.5f;

// 1 種類のシャドウマップ: 大きさ `size` ピクセルのタイルを 1 枚のテクスチャーに並べたもの (1 行に最大 4 つ)。
// と、各タイルが今持っているもの (光の行列と、そこに描いたものの指紋)。指紋が変わっていない
// タイルは描き直さない - そのデバイスのどのレンダラーでも。
struct ShadowMaps {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> dsv;
    uint32_t tiles = 0, cols = 0, rows = 0, size = 0;
    std::vector<uint64_t> holds;  // タイルごと (0: 何も分かっていない)
    // 保持した層: 動かないもの (Box / MeshDraw::moving が false) だけを持つ同じタイル。マップに
    // 動くものが初めて入ったときに作る。
    Microsoft::WRL::ComPtr<ID3D11Texture2D> layerTexture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> layerSrv;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> layerDsv;
    std::vector<uint64_t> layerHolds;
    std::vector<uint8_t> layered;  // タイルごと: 1 = 今の中身は、層の上に動くものを描いたもの
};

}  // namespace

// 絵ごとの向きの地図 (2026-12-17: 前はデバイスに 1 つで、シーンビュー・ゲームビュー・カメラのプレビューが別の所から見ると
// 取り合って交互に全部描き直していた - docs/FIX_LIST.md 1)。要る数のタイルだけ作る。
struct Renderer::OwnMaps {
    ShadowMaps direction;
    // 向きの地図と同じ並びの「まわりが開いている割合」(RenderFrame::mapReach。R32G32_UINT: kDirectionMapHlsl の directionReach) と、
    // 各タイルが焼いた時の地図の指紋 (direction.holds と同じなら焼き直さない。0: 焼いていない) と、焼いた時の半径と柔らかさ。
    Microsoft::WRL::ComPtr<ID3D11Texture2D> reach;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> reachSrv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> reachUav;
    uint32_t reachWidth = 0, reachHeight = 0;
    std::vector<uint64_t> reachHolds;
    float reachRadius = 0, reachSoft = 0;
    // 向きの地図の覚え (RenderFrame::mapMemory。R32G32_UINT: directionMemory) と、進めるときに前の覚えを写す絵。タイルごとに、
    // 覚えた時の向き・場所 (左上のテクセルのワールドでの番号)・始まり (viewProj の深度のずれ)・地図の指紋・溜めた秒。
    struct MemoryTexture {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        uint32_t width = 0, height = 0, cols = 1;
    } memory, memoryBefore;
    struct MemoryTile {
        bool valid = false;
        Vec3 way;
        int32_t key[2] = {};
        float start = 0;
        uint64_t holds = 0;
        float waiting = 0;
    };
    std::vector<MemoryTile> memoryTiles;
    uint32_t memoryEpoch = 0;
};

struct SkyProgram {
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps;
};

// 材質のシェーダー (MaterialShader.h): MeshPS に差し込む部分のテキストと、プラグインの面の塗り (RenderFrame::surface の
// コード) ごとに作った MeshPS (null: 作れない - もう試さない。UI のスレッドだけで使う)。
struct MaterialProgram {
    std::string text;
    mutable std::unordered_map<std::string, Microsoft::WRL::ComPtr<ID3D11PixelShader>> ps;
};

std::shared_ptr<const GpuPlaces> Renderer::UploadPlaces(std::span<const BundlePlace> places, std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return nullptr;
    };
    if (!device_) return fail("3D の描画の準備ができていません");
    if (places.empty() || places.size() > (1u << 24)) return fail("草の置き場所の数が範囲の外です");
    static_assert(sizeof(BundlePlace) == 32);
    auto out = std::make_shared<GpuPlaces>();
    out->count = static_cast<uint32_t>(places.size());
    out->madeBy = id_;
    out->madeOn = gpu_;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(places.size() * sizeof(BundlePlace));
    bd.Usage = D3D11_USAGE_IMMUTABLE;  // (1 回だけ置く: 変わった区画は新しい列を作る)
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = places.data();
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;  // (置き場所 1 つ = float4 2 つ)
    vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    vd.Buffer.FirstElement = 0;
    vd.Buffer.NumElements = static_cast<UINT>(places.size() * 2);
    if (FAILED(device_->CreateBuffer(&bd, &init, &out->buffer_)) || FAILED(device_->CreateShaderResourceView(out->buffer_.Get(), &vd, &out->view_))) {
        return fail("草の置き場所を GPU に作れません");
    }
    return out;
}

std::shared_ptr<const GpuTexture> Renderer::BakeImpostor(const GpuMesh& mesh, std::span<const DrawMaterial> materials, int directions, uint32_t cell,
                                                         std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return nullptr;
    };
    if (!device_) return fail("3D の描画の準備ができていません");
    if (directions < 1 || directions > 16 || cell < 16 || cell * static_cast<uint32_t>(directions) > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
        return fail("遠い木の絵の大きさが範囲の外です");
    }
    Ptr<ID3D11DeviceContext> ctx;
    device_->GetImmediateContext(&ctx);
    // 並べる 1 枚: 撮った絵 (B8G8R8A8_UNORM: 色は sRGB のまま) を写し、sRGB として読む。ミップマップは GPU に作らせる。
    D3D11_TEXTURE2D_DESC td{};
    td.Width = cell * static_cast<uint32_t>(directions);
    td.Height = cell;
    td.MipLevels = 0;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    Ptr<ID3D11Texture2D> atlas;
    auto out = std::make_shared<GpuTexture>();
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    vd.Texture2D.MipLevels = static_cast<UINT>(-1);
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &atlas)) || FAILED(device_->CreateShaderResourceView(atlas.Get(), &vd, &out->view))) {
        return fail("遠い木の絵を GPU に作れません");
    }
    // 撮る (別のレンダラー: このレンダラーの絵と影の地図はそのまま)。光は環境光だけ (白)。
    Renderer camera;
    if (!camera.Init(device_.Get(), error)) return nullptr;
    const BoardShape b = BoardShapeOf(mesh.min, mesh.max);
    const float reach = std::max(b.radius, b.top - b.bottom) * 2.f + 1.f;
    MeshDraw md;
    md.mesh = &mesh;
    md.materials = materials;
    md.castShadow = false;
    Light dark;
    dark.intensity = 0;
    dark.castShadow = false;
    for (int k = 0; k < directions; ++k) {
        RenderFrame f;
        f.width = f.height = cell;
        f.clear = {0, 0, 0, 0};
        const Vec3 d = BoardDirection(k, directions);
        f.view = LookAt({d.x * reach, 0, d.z * reach}, {0, 0, 0}, {0, 1, 0});
        f.projection = Orthographic(-b.radius, b.radius, b.bottom, b.top, 0.01f, reach * 2.f);
        f.meshes = std::span(&md, 1);
        f.lights = std::span(&dark, 1);
        f.ambient.sky = f.ambient.ground = {1, 1, 1, 1};
        f.ambient.intensity = 1.f;
        ID3D11Texture2D* picture = camera.Render(ctx.Get(), f);
        if (!picture) return fail("遠い木の絵を撮れません");
        ctx->CopySubresourceRegion(atlas.Get(), 0, static_cast<UINT>(k) * cell, 0, 0, picture, 0, nullptr);
    }
    ctx->GenerateMips(out->view.Get());
    out->width = td.Width;
    out->height = td.Height;
    out->srgb = true;
    out->sampling.wrap = asset::TextureWrap::Clamp;
    uint32_t levels = 1;
    for (uint32_t s = std::max(td.Width, td.Height); s > 1; s /= 2) ++levels;
    out->levels = levels;
    out->bytes = static_cast<size_t>(td.Width) * td.Height * 4 * 4 / 3;
    out->madeBy = id_;
    return out;
}

std::shared_ptr<const GpuTexture> Renderer::MakeLivePicture(uint32_t width, uint32_t height, std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return nullptr;
    };
    if (!device_) return fail("3D の描画の準備ができていません");
    if (width < 1 || height < 1 || width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
        return fail("映す絵の大きさが範囲の外です");
    }
    // 描いた絵 (B8G8R8A8_UNORM: 色は sRGB のまま) を写し、sRGB として読む (BakeImpostor と同じ)。
    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    Ptr<ID3D11Texture2D> texture;
    auto out = std::make_shared<GpuTexture>();
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    vd.Texture2D.MipLevels = 1;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &texture)) || FAILED(device_->CreateShaderResourceView(texture.Get(), &vd, &out->view))) {
        return fail("映す絵を GPU に作れません");
    }
    out->width = width;
    out->height = height;
    out->srgb = true;
    out->sampling.wrap = asset::TextureWrap::Clamp;
    out->levels = 1;
    out->bytes = static_cast<size_t>(width) * height * 4;
    out->madeBy = id_;
    return out;
}

void Renderer::CopyLive(ID3D11DeviceContext* ctx, const GpuTexture& live, ID3D11Texture2D* from) {
    if (!ctx || !from || !live.view) return;
    Ptr<ID3D11Resource> to;
    live.view->GetResource(&to);
    D3D11_TEXTURE2D_DESC fd{};
    from->GetDesc(&fd);
    if (!to || fd.Width != live.width || fd.Height != live.height || fd.SampleDesc.Count != 1) return;
    ctx->CopyResource(to.Get(), from);
}

struct Renderer::Shared {
    template <class T>
    using Ptr = Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Device> device;
    uint64_t gpu = 0;  // Renderer::GpuId (作るたびに違う)
    Ptr<ID3D11VertexShader> lineVs, meshVs, shadowVs, clearVs;
    Ptr<ID3D11VertexShader> skinnedMeshVs, skinnedShadowVs;  // 骨のあるメッシュ (MeshVS / ShadowVS + スキニング)
    Ptr<ID3D11VertexShader> deformedMeshVs, deformedShadowVs;  // ... Compute Shader で動かした頂点を読む (段階 7)
    Ptr<ID3D11VertexShader> bundleVs;  // 草の束 (置き場所の列から: RenderFrame::bundles)
    // アニメ塗りの輪郭線 (Toon.h: 裏返しの殻)。入力は MeshVS / SkinnedMeshVS と同じ + スロット 3 の法線。
    Ptr<ID3D11VertexShader> outlineVs, skinnedOutlineVs, deformedOutlineVs;
    Ptr<ID3D11PixelShader> outlinePs;
    Ptr<ID3D11InputLayout> outlineLayout, skinnedOutlineLayout;
    Ptr<ID3D11VertexShader> patchVs;   // CDLOD の地形 (高さの絵と節の列から: RenderFrame::patches)
    Ptr<ID3D11PixelShader> linePs, meshPs, floorPs, copyPs;
    // プラグインの手が入った MeshPS (RenderFrame::surface) と、地形の塗り分けの TerrainPS (初めて描くときに作る)。入口の名前と
    // そのコードで引く (null: コンパイルできない - 1 回だけ知らせる)。
    std::unordered_map<std::string, Ptr<ID3D11PixelShader>> surfaces;
    Ptr<ID3D11InputLayout> lineLayout, meshLayout, skinnedLayout;
    Ptr<ID3D11Buffer> frame, lights, shadows;  // 定数バッファー (b0, b1, b2)
    std::shared_ptr<const GpuMesh> cube, floor;
    std::array<std::shared_ptr<const GpuMesh>, kShapeCount> shapes;  // Shape ごと (箱は `cube`)
    std::map<std::pair<int, int>, std::shared_ptr<const GpuMesh>> arches;  // 既定でない欄のアーチ (太さ x 100、分ける数)
    Ptr<ID3D11RasterizerState> raster, shadowRaster;
    // 床の影: 少し奥に押す (床と同じ高さ y = 0 に置いた平面の後ろに必ず隠れる。押さないと、平面と
    // 床が同じ深さで z ファイティングし、カメラの向きで平面の影の上に床の影が重なったり重ならなかったりして、
    // 影の濃さが変わって見えた - 2026-11-25)。
    Ptr<ID3D11RasterizerState> floorRaster;
    Ptr<ID3D11DepthStencilState> depth, depthNoWrite, depthClear, depthBehind;
    Ptr<ID3D11BlendState> blend;
    // 絵: フィルタと端の扱いごとに 1 つ (画像の取り込みの設定 - TextureSampling.h の SamplerIndex):
    // 滑らか = スムーズ、ミップマップあり、異方性; くっきり = 最近傍のピクセル (遠くはミップマップ)。
    std::array<Ptr<ID3D11SamplerState>, kSamplerCount> samplers;
    Ptr<ID3D11SamplerState> shadowSampler;
    // 空: その定数バッファー (b3)、端で止まるサンプラー (6 枚の絵の 1 つ)、深度テストをオフ
    // (最初に描き、何も書かない)、と、これまでにテキストから作ったプログラム。
    Ptr<ID3D11Buffer> skyFrame;
    Ptr<ID3D11Buffer> directionCb, surfaceCb;  // 向きの地図 (b6) と、プラグインの面の数 (b5)
    Ptr<ID3D11SamplerState> edgeSampler;
    Ptr<ID3D11DepthStencilState> depthOff;
    // ミップマップ・ストリーミング: このデバイスで作ったストリーミングの絵 (Renderer::Stream)。
    std::mutex streamMutex;
    std::vector<std::weak_ptr<const GpuTexture>> streamed;
    std::mutex skyMutex;
    std::unordered_map<std::string, std::weak_ptr<const SkyProgram>> skies;
    // 材質のシェーダー: その秒の定数バッファー (b4)、これまでにテキストから作ったプログラム。
    Ptr<ID3D11Buffer> materialFrame;
    std::mutex materialMutex;
    std::unordered_map<std::string, std::weak_ptr<const MaterialProgram>> materials;
    // シャドウマップ (光から見た深度): 太陽のもの (1 枚、または kCascades 枚) と、点光源・スポットの
    // もの (kLocalShadowSlices)。最初に要るときに作る。(上からの地図 (雨・雪・濡れ: Lighting.h の PlanCover) は
    // レンダラーごと: Renderer::OwnMaps。)
    ShadowMaps sun, local;
    UINT samples = 1;

    bool Init(Renderer& owner, std::string* error);
    bool EnsureMaps(ShadowMaps& maps, uint32_t tiles, uint32_t size);
    bool EnsureLayer(ShadowMaps& maps);
    // 入口 `entry` (MeshPS / TerrainPS) のピクセルシェーダー (プラグインの手 `surface` 入り)。作れない: MeshPS は手の無い物、
    // ほかは null。
    ID3D11PixelShader* PsFor(std::string_view entry, std::string_view surface);
    std::string SurfaceText(std::string_view surface) const;
    // 材質のシェーダーの MeshPS (プラグインの手 `surface` 入り)。作れない: null と *error (1 回だけ作ろうとする)。
    ID3D11PixelShader* MaterialPs(const MaterialProgram& program, std::string_view surface, std::string* error = nullptr);
    // 速度の絵の物のパス (Velocity.h): シェーダー・cbuffer Velocity (b9)・少し手前へ寄せるラスタライザー (場面の深度と同じ所が
    // 必ず通る)。初めて要るときに作る (EnsureVelocity。作れない: false - もう試さない)。
    Ptr<ID3D11VertexShader> velocityVs, skinnedVelocityVs, bundleVelocityVs;
    Ptr<ID3D11PixelShader> velocityPs;
    Ptr<ID3D11Buffer> velocityCb;
    Ptr<ID3D11RasterizerState> velocityRaster;
    bool velocityTried = false;
    bool EnsureVelocity(std::string* error);
};

namespace {

// デバイスごとに Shared は 1 つ: そのデバイスの最初のレンダラーが作り、最後のレンダラーと一緒に
// 消える。作り直されたデバイス (GPU が失われた: platform::Gfx::Generation) は別のデバイスなので、
// 自分の Shared を持つ。
std::mutex g_sharedMutex;
std::unordered_map<ID3D11Device*, std::weak_ptr<Renderer::Shared>>& SharedByDevice() {
    static std::unordered_map<ID3D11Device*, std::weak_ptr<Renderer::Shared>> map;
    return map;
}

// 4 バイトの語 (行列、通し番号) の指紋 (64 ビット) を `h` に足す。バイトではなく 1 語ずつ (掛けて
// 折りたたむ)。すべてのシャドウマップのすべてのものについて走るため。
uint64_t HashWords(uint64_t h, const void* data, size_t size) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i + 4 <= size; i += 4) {
        uint32_t w;
        std::memcpy(&w, p + i, 4);
        h = (h ^ w) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
    }
    return h;
}
constexpr uint64_t kFingerprintStart = 14695981039346656037ull;

// 2 つのマテリアルが同じ絵で描かれるか (null: なし)。そうなら 1 回の描画にまとめられる。
bool SamePictures(const DrawMaterial* a, const DrawMaterial* b) {
    if (a == b) return true;
    auto texture = [](const DrawMaterial* m, int k) -> const void* {
        if (!m) return nullptr;
        switch (k) {
            case 0: return m->texture.get();
            case 1: return m->metalRough.get();
            case 2: return m->normal.get();
            default: return m->emission.get();
        }
    };
    for (int k = 0; k < 4; ++k) {
        if (texture(a, k) != texture(b, k)) return false;
    }
    // 材質のシェーダー (と、その絵の欄): 同じシェーダーでなければまとめない (数の欄は物ごとの数なので、違ってよい)。
    const MaterialShaderDraw* sa = a ? &a->shader : nullptr;
    const MaterialShaderDraw* sb = b ? &b->shader : nullptr;
    const MaterialProgram* pa = sa ? sa->program.get() : nullptr;
    const MaterialProgram* pb = sb ? sb->program.get() : nullptr;
    if (pa != pb) return false;
    if (pa) {
        for (size_t k = 0; k < kMaterialShaderTextures; ++k) {
            if (sa->textures[k] != sb->textures[k]) return false;
        }
    }
    return true;  // (サンプラーは色の絵、つまり同じものに従う)
}

const char kSamplerMark[kSamplerCount] = {};  // PictureSet の、色の絵のサンプラーの印
const char kTerrainMark = 0;                   // PictureSet の、塗り分けの見た目の印

std::atomic<uint64_t> g_meshSerial{0};  // GpuMesh::serial: 同じ値は 2 度出ない

}  // namespace

bool Renderer::Shared::Init(Renderer& owner, std::string* error) {
    Ptr<ID3DBlob> lvs, lps, mvs, mps, fps, svs, cvs, cps, kvs, ksvs, dvs, dsvs, bvs, pvs, ovs, kovs, dovs, ops;
    if (!Compile("LineVS", "vs_4_0", lvs, error) || !Compile("LinePS", "ps_4_0", lps, error) || !Compile("MeshVS", "vs_4_0", mvs, error) ||
        !Compile("MeshPS", "ps_4_0", mps, error) || !Compile("FloorPS", "ps_4_0", fps, error) || !Compile("ShadowVS", "vs_4_0", svs, error) ||
        !Compile("ClearVS", "vs_4_0", cvs, error) || !Compile("CopyDepthPS", "ps_4_0", cps, error) ||
        !Compile("SkinnedMeshVS", "vs_4_0", kvs, error) || !Compile("SkinnedShadowVS", "vs_4_0", ksvs, error) ||
        !Compile("DeformedMeshVS", "vs_4_0", dvs, error) || !Compile("DeformedShadowVS", "vs_4_0", dsvs, error) ||
        !Compile("BundleVS", "vs_4_0", bvs, error) || !Compile("PatchVS", "vs_4_0", pvs, error) || !Compile("OutlineVS", "vs_4_0", ovs, error) ||
        !Compile("SkinnedOutlineVS", "vs_4_0", kovs, error) || !Compile("DeformedOutlineVS", "vs_4_0", dovs, error) ||
        !Compile("OutlinePS", "ps_4_0", ops, error)) {
        return false;
    }
    auto fail = [&](const char* what) {
        if (error) *error = std::format("3D の描画の準備に失敗しました: {}", what);
        return false;
    };
    if (FAILED(device->CreateVertexShader(lvs->GetBufferPointer(), lvs->GetBufferSize(), nullptr, &lineVs)) ||
        FAILED(device->CreatePixelShader(lps->GetBufferPointer(), lps->GetBufferSize(), nullptr, &linePs)) ||
        FAILED(device->CreatePixelShader(mps->GetBufferPointer(), mps->GetBufferSize(), nullptr, &meshPs)) ||
        FAILED(device->CreatePixelShader(fps->GetBufferPointer(), fps->GetBufferSize(), nullptr, &floorPs)) ||
        FAILED(device->CreateVertexShader(svs->GetBufferPointer(), svs->GetBufferSize(), nullptr, &shadowVs)) ||
        FAILED(device->CreateVertexShader(cvs->GetBufferPointer(), cvs->GetBufferSize(), nullptr, &clearVs)) ||
        FAILED(device->CreatePixelShader(cps->GetBufferPointer(), cps->GetBufferSize(), nullptr, &copyPs)) ||
        FAILED(device->CreateVertexShader(mvs->GetBufferPointer(), mvs->GetBufferSize(), nullptr, &meshVs)) ||
        FAILED(device->CreateVertexShader(kvs->GetBufferPointer(), kvs->GetBufferSize(), nullptr, &skinnedMeshVs)) ||
        FAILED(device->CreateVertexShader(ksvs->GetBufferPointer(), ksvs->GetBufferSize(), nullptr, &skinnedShadowVs)) ||
        FAILED(device->CreateVertexShader(dvs->GetBufferPointer(), dvs->GetBufferSize(), nullptr, &deformedMeshVs)) ||
        FAILED(device->CreateVertexShader(dsvs->GetBufferPointer(), dsvs->GetBufferSize(), nullptr, &deformedShadowVs)) ||
        FAILED(device->CreateVertexShader(bvs->GetBufferPointer(), bvs->GetBufferSize(), nullptr, &bundleVs)) ||
        FAILED(device->CreateVertexShader(pvs->GetBufferPointer(), pvs->GetBufferSize(), nullptr, &patchVs)) ||
        FAILED(device->CreateVertexShader(ovs->GetBufferPointer(), ovs->GetBufferSize(), nullptr, &outlineVs)) ||
        FAILED(device->CreateVertexShader(kovs->GetBufferPointer(), kovs->GetBufferSize(), nullptr, &skinnedOutlineVs)) ||
        FAILED(device->CreateVertexShader(dovs->GetBufferPointer(), dovs->GetBufferSize(), nullptr, &deformedOutlineVs)) ||
        FAILED(device->CreatePixelShader(ops->GetBufferPointer(), ops->GetBufferSize(), nullptr, &outlinePs))) {
        return fail("シェーダー");
    }
    const D3D11_INPUT_ELEMENT_DESC lineIn[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    // 頂点 (スロット 0) と、描画ごとの、そのものとマテリアルと骨の行列の場所 (スロット 1: データが
    // 描画の開始インスタンスで選ばれる「インスタンス」1 つ)。骨のあるメッシュは、頂点ごとの骨と
    // ウェイト (スロット 2) も。
    const D3D11_INPUT_ELEMENT_DESC meshIn[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"DRAW", 0, DXGI_FORMAT_R32G32B32A32_UINT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"BONES", 0, DXGI_FORMAT_R16G16B16A16_UINT, 2, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"WEIGHTS", 0, DXGI_FORMAT_R16G16B16A16_UNORM, 2, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    if (FAILED(device->CreateInputLayout(lineIn, 2, lvs->GetBufferPointer(), lvs->GetBufferSize(), &lineLayout)) ||
        FAILED(device->CreateInputLayout(meshIn, 4, mvs->GetBufferPointer(), mvs->GetBufferSize(), &meshLayout)) ||
        FAILED(device->CreateInputLayout(meshIn, 6, kvs->GetBufferPointer(), kvs->GetBufferSize(), &skinnedLayout))) {
        return fail("入力レイアウト");
    }
    // 輪郭線: + スロット 3 の法線 (アニメ塗りの平均の法線。無いメッシュは頂点バッファの法線をそのまま結ぶ: BindOutline)。
    const D3D11_INPUT_ELEMENT_DESC outlineIn[] = {
        meshIn[0], meshIn[1], meshIn[2], meshIn[3], {"OUTLINE", 0, DXGI_FORMAT_R32G32B32_FLOAT, 3, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    const D3D11_INPUT_ELEMENT_DESC skinnedOutlineIn[] = {
        meshIn[0], meshIn[1], meshIn[2], meshIn[3], meshIn[4], meshIn[5], {"OUTLINE", 0, DXGI_FORMAT_R32G32B32_FLOAT, 3, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    if (FAILED(device->CreateInputLayout(outlineIn, 5, ovs->GetBufferPointer(), ovs->GetBufferSize(), &outlineLayout)) ||
        FAILED(device->CreateInputLayout(skinnedOutlineIn, 7, kovs->GetBufferPointer(), kovs->GetBufferSize(), &skinnedOutlineLayout))) {
        return fail("入力レイアウト");
    }

    std::string why;
    for (size_t k = 0; k < shapes.size(); ++k) {
        shapes[k] = owner.Upload(ShapeMesh(static_cast<Shape>(k)), &why);
        if (!shapes[k]) return fail("形");
    }
    cube = shapes[static_cast<size_t>(Shape::Box)];
    floor = owner.Upload(FloorPlane(), &why);
    if (!floor) return fail("床");
    D3D11_BUFFER_DESC cd{};
    cd.Usage = D3D11_USAGE_DEFAULT;
    cd.ByteWidth = sizeof(FrameConstants);
    cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device->CreateBuffer(&cd, nullptr, &frame))) return fail("定数");
    cd.ByteWidth = sizeof(LightBlock);
    if (FAILED(device->CreateBuffer(&cd, nullptr, &lights))) return fail("光");
    cd.ByteWidth = sizeof(ShadowConstants);
    if (FAILED(device->CreateBuffer(&cd, nullptr, &shadows))) return fail("影");
    cd.ByteWidth = sizeof(DirectionMapConstants);
    if (FAILED(device->CreateBuffer(&cd, nullptr, &directionCb))) return fail("向きの地図");
    cd.ByteWidth = sizeof(float) * 4 * kSurfaceData;
    if (FAILED(device->CreateBuffer(&cd, nullptr, &surfaceCb))) return fail("面の塗り");
    cd.ByteWidth = sizeof(float) * 4;
    if (FAILED(device->CreateBuffer(&cd, nullptr, &materialFrame))) return fail("材質のシェーダーの秒");

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;  // 開いたモデルは内側も見せる (自分の側として光を当てる: MeshPS が目に聞く)
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    D3D11_RASTERIZER_DESC sd = rd;
    sd.MultisampleEnable = FALSE;
    sd.SlopeScaledDepthBias = kMapSlopeBias;  // 光から斜めに見える面は、より奥に押す
    D3D11_RASTERIZER_DESC fd = rd;  // 床の影 (floorRaster): 深度 (24 ビット) で 1000 刻みと、斜めに見るほど少し多く奥へ
    fd.DepthBias = 1000;
    fd.SlopeScaledDepthBias = 1.f;
    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    D3D11_DEPTH_STENCIL_DESC dn = dd;
    dn.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    D3D11_DEPTH_STENCIL_DESC db = dn;  // 手前に何かがある所だけ (デバッグ線の隠れた部分)
    db.DepthFunc = D3D11_COMPARISON_GREATER;
    D3D11_DEPTH_STENCIL_DESC dc = dd;  // シャドウマップのタイルを消したもの (ClearVS: どこも深度 1)
    dc.DepthFunc = D3D11_COMPARISON_ALWAYS;
    D3D11_BLEND_DESC bl{};
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_SAMPLER_DESC ts{};
    ts.Filter = D3D11_FILTER_ANISOTROPIC;
    ts.MaxAnisotropy = 8;
    ts.AddressU = ts.AddressV = ts.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;  // UV が 0..1 を超えたら絵を繰り返す
    ts.ComparisonFunc = D3D11_COMPARISON_NEVER;
    ts.MaxLOD = D3D11_FLOAT32_MAX;
    // ピクセルの深度をマップの深度と比べ、まわりの 2 x 2 テクセルの答えを混ぜる。
    // マップの外では深度が 1 (一番遠い): そこには影を落とすものが無い。
    D3D11_SAMPLER_DESC ss{};
    ss.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    ss.AddressU = ss.AddressV = ss.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    ss.BorderColor[0] = ss.BorderColor[1] = ss.BorderColor[2] = ss.BorderColor[3] = 1.f;
    ss.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    ss.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateRasterizerState(&rd, &raster)) || FAILED(device->CreateRasterizerState(&sd, &shadowRaster)) ||
        FAILED(device->CreateRasterizerState(&fd, &floorRaster)) ||
        FAILED(device->CreateDepthStencilState(&dd, &depth)) || FAILED(device->CreateDepthStencilState(&dn, &depthNoWrite)) ||
        FAILED(device->CreateDepthStencilState(&db, &depthBehind)) ||
        FAILED(device->CreateDepthStencilState(&dc, &depthClear)) || FAILED(device->CreateBlendState(&bl, &blend))) {
        return fail("描画の設定");
    }
    for (size_t k = 0; k < kSamplerCount; ++k) {
        D3D11_SAMPLER_DESC d = ts;
        if (k >= 3) {  // くっきり: 最近傍のピクセル (遠くでは小さいコピー)
            d.Filter = D3D11_FILTER_MIN_MAG_POINT_MIP_LINEAR;
            d.MaxAnisotropy = 1;
        }
        static constexpr D3D11_TEXTURE_ADDRESS_MODE kWrap[3] = {D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_MIRROR};
        d.AddressU = d.AddressV = d.AddressW = kWrap[k % 3];
        if (FAILED(device->CreateSamplerState(&d, &samplers[k]))) return fail("描画の設定");
    }
    if (FAILED(device->CreateSamplerState(&ss, &shadowSampler))) return fail("影");
    cd.ByteWidth = sizeof(SkyConstants);
    D3D11_SAMPLER_DESC es = ts;
    es.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    es.MaxAnisotropy = 1;
    es.AddressU = es.AddressV = es.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    D3D11_DEPTH_STENCIL_DESC off{};
    off.DepthEnable = FALSE;
    off.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    off.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(device->CreateBuffer(&cd, nullptr, &skyFrame)) ||
        FAILED(device->CreateSamplerState(&es, &edgeSampler)) ||
        FAILED(device->CreateDepthStencilState(&off, &depthOff))) {
        return fail("空");
    }

    UINT quality = 0;
    samples = 1;
    if (SUCCEEDED(device->CheckMultisampleQualityLevels(DXGI_FORMAT_B8G8R8A8_UNORM, 4, &quality)) && quality > 0) {
        UINT dq = 0, hq = 0;  // (深度と、場面を描く HDR の絵も)
        if (SUCCEEDED(device->CheckMultisampleQualityLevels(DXGI_FORMAT_D24_UNORM_S8_UINT, 4, &dq)) && dq > 0 &&
            SUCCEEDED(device->CheckMultisampleQualityLevels(DXGI_FORMAT_R16G16B16A16_FLOAT, 4, &hq)) && hq > 0) {
            samples = 4;
        }
    }
    return true;
}

bool Renderer::Shared::EnsureMaps(ShadowMaps& maps, uint32_t tiles, uint32_t size) {
    if (maps.tiles >= tiles && maps.size == size && maps.srv) return true;
    maps = {};
    // 1 行に最大 4 タイル。1 枚のテクスチャーを 2 通りに見る: 深度として書き (D32)、比較する
    // サンプラーが数として読む (R32)。
    const uint32_t cols = std::min(tiles, 4u), rows = (tiles + cols - 1) / cols;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = size * cols;
    td.Height = size * rows;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R32_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    D3D11_DEPTH_STENCIL_VIEW_DESC dv{};
    dv.Format = DXGI_FORMAT_D32_FLOAT;
    dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = DXGI_FORMAT_R32_FLOAT;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sv.Texture2D.MipLevels = 1;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &maps.texture)) ||
        FAILED(device->CreateDepthStencilView(maps.texture.Get(), &dv, &maps.dsv)) ||
        FAILED(device->CreateShaderResourceView(maps.texture.Get(), &sv, &maps.srv))) {
        maps = {};
        return false;
    }
    maps.tiles = tiles;
    maps.cols = cols;
    maps.rows = rows;
    maps.size = size;
    maps.holds.assign(tiles, 0);
    maps.layered.assign(tiles, 0);
    return true;
}

// 面の塗りのテキスト: この機械で向きの地図の割合を焼けるなら kMapReachDefine を前に (Renderer::Init の reachCs_ と同じ条件)。
std::string Renderer::Shared::SurfaceText(std::string_view surface) const {
    const bool bakes = device && device->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0;
    return (bakes ? std::string(kMapReachDefine) : std::string()) + std::string(surface);
}

ID3D11PixelShader* Renderer::Shared::PsFor(std::string_view entry, std::string_view surface) {
    const bool mesh = entry == "MeshPS";
    if (mesh && surface.empty()) return meshPs.Get();
    ID3D11PixelShader* fallback = mesh ? meshPs.Get() : nullptr;
    const std::string key = std::string(entry) + "\n" + std::string(surface);
    if (const auto it = surfaces.find(key); it != surfaces.end()) return it->second ? it->second.Get() : fallback;
    Ptr<ID3D11PixelShader>& ps = surfaces[key];  // (失敗したら null: もう試さない)
    Ptr<ID3DBlob> code;
    std::string error;
    const std::string name(entry);
    if (!Compile(surface.empty() ? ShaderText() : RendererShaderText(SurfaceText(surface)), surface.empty() ? "space3d" : "surface", name.c_str(), "ps_4_0", code,
                 &error) ||
        FAILED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &ps))) {
        if (mesh) {
            log::Error("面の塗りに足すシェーダーを作れません (塗りはそのまま): {}", error);
        } else {
            log::Error("シェーダー {} を作れません (それで描く物は描きません): {}", name, error);
        }
        ps.Reset();
        return fallback;
    }
    return ps.Get();
}

ID3D11PixelShader* Renderer::Shared::MaterialPs(const MaterialProgram& program, std::string_view surface, std::string* error) {
    const std::string key(surface);
    if (const auto it = program.ps.find(key); it != program.ps.end()) return it->second.Get();
    Ptr<ID3D11PixelShader>& ps = program.ps[key];  // (失敗したら null: もう試さない)
    Ptr<ID3DBlob> code;
    std::string why;
    if (!Compile(RendererShaderText(surface.empty() ? std::string() : SurfaceText(surface), program.text), "material", "MeshPS", "ps_4_0", code, &why) ||
        FAILED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &ps))) {
        if (why.empty()) why = "材質のシェーダーを GPU に載せられませんでした";
        if (error) *error = why;
        ps.Reset();
    }
    return ps.Get();
}

bool Renderer::Shared::EnsureVelocity(std::string* error) {
    if (velocityPs) return true;
    if (velocityTried) {
        if (error) *error = "速度の絵のシェーダーを作れませんでした (前に知らせたとおり)";
        return false;
    }
    velocityTried = true;
    Ptr<ID3DBlob> vs, kvs, bvs, ps;
    if (!Compile("VelocityVS", "vs_4_0", vs, error) || !Compile("SkinnedVelocityVS", "vs_4_0", kvs, error) || !Compile("BundleVelocityVS", "vs_4_0", bvs, error) ||
        !Compile("VelocityPS", "ps_4_0", ps, error)) {
        return false;
    }
    D3D11_BUFFER_DESC cd{};
    cd.Usage = D3D11_USAGE_DEFAULT;
    cd.ByteWidth = sizeof(VelocityConstants);
    cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    rd.DepthBias = -16;  // (24 ビットの深度で 16 刻み手前: 絵のパスと同じ所は必ず通る。前にある物は通らない)
    if (FAILED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &velocityVs)) ||
        FAILED(device->CreateVertexShader(kvs->GetBufferPointer(), kvs->GetBufferSize(), nullptr, &skinnedVelocityVs)) ||
        FAILED(device->CreateVertexShader(bvs->GetBufferPointer(), bvs->GetBufferSize(), nullptr, &bundleVelocityVs)) ||
        FAILED(device->CreateBuffer(&cd, nullptr, &velocityCb)) || FAILED(device->CreateRasterizerState(&rd, &velocityRaster)) ||
        FAILED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &velocityPs))) {
        velocityPs.Reset();
        if (error) *error = "速度の絵のシェーダーを作れませんでした";
        return false;
    }
    return true;
}

bool Renderer::Shared::EnsureLayer(ShadowMaps& maps) {
    if (maps.layerSrv) return true;
    if (!maps.texture) return false;
    D3D11_TEXTURE2D_DESC td{};
    maps.texture->GetDesc(&td);  // 同じタイルを同じやり方で (D32 で書き、R32 で読む)
    D3D11_DEPTH_STENCIL_VIEW_DESC dv{};
    dv.Format = DXGI_FORMAT_D32_FLOAT;
    dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = DXGI_FORMAT_R32_FLOAT;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sv.Texture2D.MipLevels = 1;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &maps.layerTexture)) ||
        FAILED(device->CreateDepthStencilView(maps.layerTexture.Get(), &dv, &maps.layerDsv)) ||
        FAILED(device->CreateShaderResourceView(maps.layerTexture.Get(), &sv, &maps.layerSrv))) {
        maps.layerTexture.Reset();
        maps.layerDsv.Reset();
        maps.layerSrv.Reset();
        return false;
    }
    maps.layerHolds.assign(maps.tiles, 0);
    return true;
}

bool Renderer::Init(ID3D11Device* device, std::string* error) {
    // もう一度呼ばれた (GPU のデバイスが作り直された): 前のデバイスのものは何も残らない。
    lineVb_.Reset();
    lineCapacity_ = 0;
    thingsBuffer_.Reset();
    drawsBuffer_.Reset();
    bonesBuffer_.Reset();
    thingsView_.Reset();
    bonesView_.Reset();
    thingsCapacity_ = drawsCapacity_ = bonesCapacity_ = 0;
    pictureSets_.clear();
    shaderSets_.clear();
    picture_.Reset();
    multisample_.Reset();
    rtv_.Reset();
    depthTex_.Reset();
    dsv_.Reset();
    depthSrv_.Reset();
    hdr_.Reset();
    hdrRtv_.Reset();
    hdrSrv_.Reset();
    post_ = PostEffects{};
    ao_ = AmbientOcclusion{};
    cloudTex_.Reset();
    cloudSrv_.Reset();
    reflections_.Reset();
    probeCamera_.reset();
    probesFailed_ = false;
    cloudSize_ = 0;
    cloudSent_.clear();
    width_ = height_ = 0;
    morphCs_.Reset();
    reachCs_.Reset();
    reachCb_.Reset();
    memoryCs_.Reset();
    memoryCb_.Reset();
    morphActive_.Reset();
    morphCb_.Reset();
    morphActiveView_.Reset();
    morphActiveCapacity_ = 0;
    deformJobs_.Reset();
    deformJobsView_.Reset();
    deformJobsCapacity_ = 0;
    deformed_.Reset();
    deformedView_.Reset();
    deformedUav_.Reset();
    deformedCapacity_ = 0;
    bundleCb_.Reset();
    patchCb_.Reset();
    patchNodes_.Reset();
    patchNodesView_.Reset();
    patchNodesCapacity_ = 0;
    patchGrid_.reset();
    if (device && device->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0) {
        // ブレンドシェイプとスキニングの Compute Shader (できなければ、形を動かさずに・骨は頂点シェーダーで描く: 止めない)。
        Ptr<ID3DBlob> cs;
        std::string why;
        if (Compile(kMorphCsHlsl, "morph", "MorphCS", "cs_5_0", cs, &why) &&
            SUCCEEDED(device->CreateComputeShader(cs->GetBufferPointer(), cs->GetBufferSize(), nullptr, &morphCs_))) {
            D3D11_BUFFER_DESC cd{};
            cd.ByteWidth = 16;
            cd.Usage = D3D11_USAGE_DEFAULT;
            cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            if (FAILED(device->CreateBuffer(&cd, nullptr, &morphCb_))) morphCs_.Reset();
        } else {
            morphCs_.Reset();
        }
        // 向きの地図の「まわりが開いている割合」を焼く (できなければ焼かない: 天候は地図を何か所も読む)。
        if (Compile(kReachCsHlsl, "reach", "ReachCS", "cs_5_0", cs, &why) &&
            SUCCEEDED(device->CreateComputeShader(cs->GetBufferPointer(), cs->GetBufferSize(), nullptr, &reachCs_))) {
            D3D11_BUFFER_DESC cd{};
            cd.ByteWidth = sizeof(ReachBakeConstants);
            cd.Usage = D3D11_USAGE_DEFAULT;
            cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            if (FAILED(device->CreateBuffer(&cd, nullptr, &reachCb_))) reachCs_.Reset();
        } else {
            reachCs_.Reset();
        }
        // 向きの地図の覚え (できなければ覚えない: MapKeptAt は今の地図だけで答える)。
        if (Compile(kMemoryCsHlsl, "memory", "MemoryCS", "cs_5_0", cs, &why) &&
            SUCCEEDED(device->CreateComputeShader(cs->GetBufferPointer(), cs->GetBufferSize(), nullptr, &memoryCs_))) {
            D3D11_BUFFER_DESC cd{};
            cd.ByteWidth = sizeof(MapMemoryConstants);
            cd.Usage = D3D11_USAGE_DEFAULT;
            cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            if (FAILED(device->CreateBuffer(&cd, nullptr, &memoryCb_))) memoryCs_.Reset();
        } else {
            memoryCs_.Reset();
        }
    }
    samples_ = 1;
    device_ = device;
    ownMaps_.reset();  // (前のデバイスのもの)
    static std::atomic<uint64_t> next{0};
    id_ = ++next;
    shared_.reset();
    std::lock_guard lock(g_sharedMutex);
    auto& map = SharedByDevice();
    std::erase_if(map, [](const auto& kv) { return kv.second.expired(); });
    if (auto found = map[device].lock()) {
        shared_ = std::move(found);
        gpu_ = shared_->gpu;
        return true;
    }
    auto made = std::make_shared<Shared>();
    made->device = device;
    static std::atomic<uint64_t> nextGpu{0};
    made->gpu = ++nextGpu;
    if (!made->Init(*this, error)) {
        map.erase(device);
        return false;
    }
    map[device] = made;
    shared_ = std::move(made);
    gpu_ = shared_->gpu;
    return true;
}

std::shared_ptr<const SkyProgram> Renderer::MakeSky(const std::string& hlsl, std::string* error) {
    if (!shared_) {
        if (error) *error = "3D の描画が始まっていません";
        return nullptr;
    }
    Shared& s = *shared_;
    {
        std::lock_guard lock(s.skyMutex);
        std::erase_if(s.skies, [](const auto& kv) { return kv.second.expired(); });
        if (const auto it = s.skies.find(hlsl); it != s.skies.end()) {
            if (auto found = it->second.lock()) return found;
        }
    }
    Microsoft::WRL::ComPtr<ID3DBlob> vs, ps;
    if (!Compile(hlsl, "sky", "SkyPS", "ps_4_0", ps, error) || !Compile(hlsl, "sky", "SkyVS", "vs_4_0", vs, error)) return nullptr;
    auto program = std::make_shared<SkyProgram>();
    if (FAILED(s.device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &program->vs)) ||
        FAILED(s.device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &program->ps))) {
        if (error) *error = "空のシェーダーを GPU に載せられませんでした";
        return nullptr;
    }
    std::lock_guard lock(s.skyMutex);
    s.skies[hlsl] = program;
    return program;
}

std::shared_ptr<const MaterialProgram> Renderer::MakeMaterial(const std::string& hlsl, std::string* error) {
    if (!shared_) {
        if (error) *error = "3D の描画が始まっていません";
        return nullptr;
    }
    Shared& s = *shared_;
    std::lock_guard lock(s.materialMutex);
    std::erase_if(s.materials, [](const auto& kv) { return kv.second.expired(); });
    if (const auto it = s.materials.find(hlsl); it != s.materials.end()) {
        if (auto found = it->second.lock()) return found;
    }
    auto program = std::make_shared<MaterialProgram>();
    program->text = hlsl;
    // (面の塗りの無いものを今作る: 間違いはここで分かる。面の塗りがあるフレームは、初めて描くときにもう 1 つ作る)
    if (!s.MaterialPs(*program, {}, error)) return nullptr;
    s.materials[hlsl] = program;
    return program;
}

std::shared_ptr<const GpuMesh> Renderer::Upload(const MeshData& mesh, std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return nullptr;
    };
    if (!device_) return fail("3D の描画が始まっていません");
    if (mesh.vertices.empty() || mesh.indices.size() < 3) return fail("形がありません");
    if (mesh.vertices.size() > UINT32_MAX / sizeof(MeshVertex) || mesh.indices.size() > UINT32_MAX / sizeof(uint32_t)) {
        return fail("頂点が多すぎて GPU に載せられません");
    }
    // プラグインが (リーダーを通さず) 直接作ったメッシュは、頂点の外を指しているかもしれない。
    // 下のパーツの箱は、CPU で vertices[indices[k]] を読む。
    if (std::string why; !IndicesInRange(mesh, &why)) {
        if (error) *error = why;
        return nullptr;
    }
    // 骨のあるメッシュ: シェーダーは骨の番号をそのまま読む (その描画の骨の行列の外を読まないこと)。
    if (mesh.skin) {
        const SkinData& sk = *mesh.skin;
        const size_t bones = sk.skeleton.bones.size();
        if (bones == 0) return fail("スキンに骨がありません");
        if (bones > kMaxBones) return fail("骨が多すぎて GPU に載せられません");
        if (sk.vertices.size() != mesh.vertices.size()) return fail("スキンの頂点の数がメッシュの頂点の数と違います");
        for (const SkinVertex& v : sk.vertices) {
            for (const uint16_t b : v.bone) {
                if (b >= bones) return fail("スキンの頂点が無い骨を指しています");
            }
        }
    }
    auto gpu = std::make_shared<GpuMesh>();
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_IMMUTABLE;  // 1 度だけ書き、変えない
    bd.ByteWidth = static_cast<UINT>(mesh.vertices.size() * sizeof(MeshVertex));
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    // ブレンドシェイプのあるメッシュ: Compute Shader が頂点を読めるように (生のバイトの口)。
    const bool morphs = !mesh.morphs.empty() && morphCs_ && mesh.skin;
    const bool deformable = morphCs_ && mesh.skin;  // (Compute Shader のスキニング: 頂点とウェイトを読む)
    if (deformable) {
        bd.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    }
    D3D11_SUBRESOURCE_DATA init{mesh.vertices.data(), 0, 0};
    if (FAILED(device_->CreateBuffer(&bd, &init, &gpu->vertices))) return fail("頂点を GPU に載せられませんでした (メモリーが足りない?)");
    bd.MiscFlags = 0;
    gpu->vertexCount = static_cast<uint32_t>(mesh.vertices.size());
    if (morphs) {
        // 形ごとに、動く頂点の最初から最後までの範囲の差 (位置 3・法線 3) を 1 本に並べる。
        std::vector<float> deltas;
        for (const MorphTarget& t : mesh.morphs) {
            GpuMesh::MorphRange r;
            r.offset = static_cast<uint32_t>(deltas.size());
            const size_t n = std::min(t.vertices.size(), t.position.size());
            // 範囲は一番小さい番号から一番大きい番号まで (並びを信じない: プラグインが直接作ったメッシュは小さい順とは
            // 限らない。頂点の外を指す番号は読まない)。
            uint32_t lo = std::numeric_limits<uint32_t>::max(), hi = 0;
            bool any = false;
            for (size_t i = 0; i < n; ++i) {
                if (t.vertices[i] >= mesh.vertices.size()) continue;
                lo = std::min(lo, t.vertices[i]), hi = std::max(hi, t.vertices[i]);
                any = true;
            }
            if (any) {
                r.first = lo;
                r.count = hi - lo + 1;
                deltas.resize(deltas.size() + static_cast<size_t>(r.count) * 6, 0.f);
                for (size_t i = 0; i < n; ++i) {
                    if (t.vertices[i] >= mesh.vertices.size()) continue;
                    float* d = &deltas[r.offset + static_cast<size_t>(t.vertices[i] - r.first) * 6];
                    d[0] = t.position[i].x, d[1] = t.position[i].y, d[2] = t.position[i].z;
                    if (i < t.normal.size()) d[3] = t.normal[i].x, d[4] = t.normal[i].y, d[5] = t.normal[i].z;
                }
            }
            gpu->morphRanges.push_back(r);
            gpu->morphReach.push_back(MorphReach(t));
        }
        if (deltas.empty()) deltas.resize(6, 0.f);
        D3D11_BUFFER_DESC md{};
        md.Usage = D3D11_USAGE_IMMUTABLE;
        md.ByteWidth = static_cast<UINT>(deltas.size() * sizeof(float));
        md.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        md.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        D3D11_SUBRESOURCE_DATA mi{deltas.data(), 0, 0};
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format = DXGI_FORMAT_R32_TYPELESS;
        sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
        sv.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
        sv.BufferEx.NumElements = static_cast<UINT>(deltas.size());
        if (FAILED(device_->CreateBuffer(&md, &mi, &gpu->morphDeltas)) || FAILED(device_->CreateShaderResourceView(gpu->morphDeltas.Get(), &sv, &gpu->morphView))) {
            return fail("ブレンドシェイプを GPU に載せられませんでした (メモリーが足りない?)");
        }
        gpu->morphCount = static_cast<uint32_t>(mesh.morphs.size());
    }
    // 自動の LOD の段 (docs/LOD.md): 段 0 の後ろに続けて 1 本のインデックスにする (形に合う段だけ: LodsValid)。
    const bool lodsOk = !mesh.lods.empty() && !mesh.parts.empty() && LodsValid(mesh);
    std::vector<uint32_t> joined;
    if (lodsOk) {
        size_t total = mesh.indices.size();
        for (const MeshLod& l : mesh.lods) total += l.indices.size();
        joined.reserve(total);
        joined = mesh.indices;
        for (const MeshLod& l : mesh.lods) joined.insert(joined.end(), l.indices.begin(), l.indices.end());
    }
    const std::vector<uint32_t>& allIndices = lodsOk ? joined : mesh.indices;
    bd.ByteWidth = static_cast<UINT>(allIndices.size() * sizeof(uint32_t));
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    init.pSysMem = allIndices.data();
    if (FAILED(device_->CreateBuffer(&bd, &init, &gpu->indices))) return fail("インデックスを GPU に載せられませんでした (メモリーが足りない?)");
    if (mesh.skin) {
        bd.ByteWidth = static_cast<UINT>(mesh.skin->vertices.size() * sizeof(SkinVertex));
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER | (deformable ? D3D11_BIND_SHADER_RESOURCE : 0u);
        bd.MiscFlags = deformable ? D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS : 0u;
        init.pSysMem = mesh.skin->vertices.data();
        if (FAILED(device_->CreateBuffer(&bd, &init, &gpu->skin))) return fail("骨のウェイトを GPU に載せられませんでした (メモリーが足りない?)");
        bd.MiscFlags = 0;
        if (deformable) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
            sv.Format = DXGI_FORMAT_R32_TYPELESS;
            sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
            sv.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
            sv.BufferEx.NumElements = static_cast<UINT>(mesh.skin->vertices.size() * sizeof(SkinVertex) / 4);
            if (FAILED(device_->CreateShaderResourceView(gpu->skin.Get(), &sv, &gpu->skinView))) return fail("骨のウェイトの口を作れませんでした");
            sv.BufferEx.NumElements = static_cast<UINT>(mesh.vertices.size() * sizeof(MeshVertex) / 4);
            if (FAILED(device_->CreateShaderResourceView(gpu->vertices.Get(), &sv, &gpu->vertexView))) return fail("頂点の口を作れませんでした");
        }
        gpu->skinned = true;
        gpu->boneCount = static_cast<uint32_t>(mesh.skin->skeleton.bones.size());
        gpu->boneBoxes = BoneBoxes(*mesh.skin);
    }
    if (const std::vector<Vec3> outline = OutlineNormals(mesh); !outline.empty()) {  // (アニメ塗りの輪郭線: 角で切れないように)
        bd.ByteWidth = static_cast<UINT>(outline.size() * sizeof(Vec3));
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.MiscFlags = 0;
        init.pSysMem = outline.data();
        if (FAILED(device_->CreateBuffer(&bd, &init, &gpu->outline))) return fail("輪郭線の法線を GPU に載せられませんでした (メモリーが足りない?)");
    }
    gpu->serial = ++g_meshSerial;
    gpu->min = mesh.min;
    gpu->max = mesh.max;
    gpu->indexCount = static_cast<uint32_t>(mesh.indices.size() / 3 * 3);
    // パーツはそのまま (インデックスの中に収まる完全な三角形だけ)。無いとき: パーツ 1 つ、マテリアル無し。
    std::vector<size_t> kept;  // (使った部品の番号: LOD の段も同じ部品を同じ並びで)
    for (size_t j = 0; j < mesh.parts.size(); ++j) {
        const MeshPart& part = mesh.parts[j];
        const uint64_t end = static_cast<uint64_t>(part.firstIndex) + part.indexCount;
        if (part.indexCount >= 3 && end <= gpu->indexCount) {
            gpu->parts.push_back({part.firstIndex, part.indexCount / 3 * 3, part.material});
            kept.push_back(j);
        }
    }
    if (gpu->parts.empty()) gpu->parts.push_back({0, gpu->indexCount, -1});
    if (lodsOk && kept.size() == gpu->parts.size()) {
        uint32_t offset = static_cast<uint32_t>(mesh.indices.size());
        for (const MeshLod& l : mesh.lods) {
            GpuMesh::Lod g;
            g.firstIndex = offset;
            g.indexCount = static_cast<uint32_t>(l.indices.size() / 3 * 3);
            g.screenSize = std::isfinite(l.screenSize) ? l.screenSize : 0.f;
            for (const size_t j : kept) {
                const MeshPart& p = l.parts[j];
                g.parts.push_back({offset + p.firstIndex, p.indexCount / 3 * 3, p.material});
            }
            gpu->lods.push_back(std::move(g));
            offset += static_cast<uint32_t>(l.indices.size());
        }
    }
    gpu->lodCull = std::isfinite(mesh.lodCull) ? std::clamp(mesh.lodCull, 0.f, 1.f) : 0.f;
    for (const MeshPart& part : gpu->parts) {
        Vec3 lo = mesh.vertices[mesh.indices[part.firstIndex]].position, hi = lo;
        for (uint32_t k = part.firstIndex; k < part.firstIndex + part.indexCount; ++k) {
            const Vec3 p = mesh.vertices[mesh.indices[k]].position;
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
        gpu->partCenters.push_back((lo + hi) * 0.5f);
    }
    return gpu;
}

std::shared_ptr<const GpuTexture> Renderer::UploadTexture(const platform::Image& rgba, bool srgb, std::string* error, const TextureSampling& sampling) {
    return UploadTexture(MakeTexturePixels(rgba, srgb), error, sampling);
}

std::shared_ptr<const GpuTexture> Renderer::UploadProbe(const ProbeFile& probe, std::string* error) {
    if (!device_ || probe.size == 0 || probe.levels == 0 || probe.pixels.size() < ProbePixelBytes(probe.size, probe.levels)) {
        if (error) *error = "焼いたプローブの中身が足りません";
        return nullptr;
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = probe.size;
    td.MipLevels = probe.levels;
    td.ArraySize = kCubeFaces;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    td.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
    std::vector<D3D11_SUBRESOURCE_DATA> init(static_cast<size_t>(kCubeFaces) * probe.levels);
    size_t at = 0;
    for (uint32_t face = 0; face < kCubeFaces; ++face) {
        for (uint32_t level = 0; level < probe.levels; ++level) {
            const size_t edge = std::max<size_t>(probe.size >> level, 1);
            D3D11_SUBRESOURCE_DATA& d = init[D3D11CalcSubresource(level, face, probe.levels)];
            d.pSysMem = probe.pixels.data() + at;
            d.SysMemPitch = static_cast<UINT>(edge * 8);
            at += edge * edge * 8;
        }
    }
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;  // (ビューが持ち続ける)
    auto out = std::make_shared<GpuTexture>();
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = td.Format;
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
    vd.TextureCube.MipLevels = probe.levels;
    if (FAILED(device_->CreateTexture2D(&td, init.data(), &tex)) || FAILED(device_->CreateShaderResourceView(tex.Get(), &vd, &out->view))) {
        if (error) *error = "焼いたプローブを GPU に置けません";
        return nullptr;
    }
    out->width = out->height = probe.size;
    out->levels = probe.levels;
    out->bytes = probe.pixels.size();
    out->madeBy = id_;
    return out;
}

namespace {

// ミップマップ・ストリーミング: これ以下の小さいレベルは、常に GPU にある。
constexpr uint32_t kStreamAlwaysKept = 64;
// 求められた細かいレベルは、それを必要とした最後の描画の後、この時間 (秒) 保つ。それだけの間
// どの描画にも要らなかったものは、常に保つレベルに戻る。
constexpr double kStreamKeepFine = 2.0;
constexpr double kStreamForget = 5.0;
// 1 フレームに GPU に載せる細かいレベルの上限 (残りは次のフレーム)。
constexpr int kStreamUploadsPerFrame = 8;

uint32_t SmallestKept(const TexturePixels& p) {
    uint32_t k = 0;
    while (k + 1 < p.levels.size() && std::max(p.levels[k].width, p.levels[k].height) > kStreamAlwaysKept) ++k;
    return k;
}

double StreamClock() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// 最上位 .. `pixels` の最後のレベルを 1 つのテクスチャーとして GPU に載せる。できないときは false と *why。
bool MakeTextureView(ID3D11Device* device, const TexturePixels& pixels, uint32_t top, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& view,
                     size_t& bytes, const char** why) {
    std::vector<D3D11_SUBRESOURCE_DATA> init;
    size_t total = 0;
    for (size_t k = top; k < pixels.levels.size(); ++k) {
        const platform::Image& l = pixels.levels[k];
        if (l.pixels.size() < LevelBytes(pixels.format, l.width, l.height)) {
            *why = "画像のデータが足りません";
            return false;
        }
        init.push_back({l.pixels.data(), static_cast<UINT>(RowPitch(pixels.format, l.width)), 0});
        total += l.pixels.size();
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = pixels.levels[top].width;
    td.Height = pixels.levels[top].height;
    td.MipLevels = static_cast<UINT>(init.size());
    td.ArraySize = 1;
    // sRGB の形式: GPU はリニアの光を読む。数は DXGI_FORMAT のもの (TextureFile.h)。
    td.Format = static_cast<DXGI_FORMAT>(DxgiFormatOf(pixels.format, pixels.srgb));
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> made;
    if (FAILED(device->CreateTexture2D(&td, init.data(), &tex)) || FAILED(device->CreateShaderResourceView(tex.Get(), nullptr, &made))) {
        *why = "画像を GPU に載せられませんでした (メモリーが足りない?)";
        return false;
    }
    view = std::move(made);
    bytes = total;
    return true;
}

}  // namespace

std::shared_ptr<const GpuTexture> Renderer::UploadTexture(const TexturePixels& pixels, std::string* error, const TextureSampling& sampling) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return nullptr;
    };
    // (Init が途中で失敗すると device_ だけ残る: 共有物も見る。下で shared_->streamMutex を使う)
    if (!device_ || !shared_) return fail("3D の描画が始まっていません");
    if (pixels.levels.empty()) return fail("画像が空です");
    const platform::Image& top = pixels.levels[0];
    if (top.width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || top.height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
        return fail("画像が大きすぎて GPU に載せられません");
    }
    if (pixels.format == TextureFormat::BC7 && !SupportsBC7()) return fail("この GPU は BC7 を読めません");
    auto gpu = std::make_shared<GpuTexture>();
    gpu->sampling = sampling;
    gpu->width = top.width;
    gpu->height = top.height;
    gpu->srgb = pixels.srgb;
    gpu->format = pixels.format;
    gpu->levels = static_cast<uint32_t>(pixels.levels.size());
    gpu->madeBy = id_;
    // ストリーミング (小さいコピーつき): 今は常に保つ小さいレベルだけ。細かいものは Render が足す。
    const bool streamed = sampling.streamed && pixels.levels.size() > 1;
    const uint32_t first = streamed ? SmallestKept(pixels) : 0;
    const char* why = nullptr;
    if (!MakeTextureView(device_.Get(), pixels, first, gpu->view, gpu->bytes, &why)) return fail(why);
    if (streamed) {
        gpu->stream_ = std::make_unique<GpuTexture::Stream>();
        gpu->stream_->pixels = std::make_shared<const TexturePixels>(pixels);
        gpu->stream_->top = first;
        gpu->stream_->want = first;
        std::lock_guard lock(shared_->streamMutex);
        shared_->streamed.push_back(gpu);
    }
    return gpu;
}

void GpuTerrainMaps::WriteCoarse(uint32_t x, uint32_t y, uint32_t w, uint32_t h, std::vector<uint16_t> heights, std::vector<uint8_t> holeBytes,
                                 std::vector<uint8_t> first, std::vector<uint8_t> second) {
    const size_t n = static_cast<size_t>(w) * h;
    if (w == 0 || h == 0 || x >= coarseWidth || y >= coarseHeight || w > coarseWidth - x || h > coarseHeight - y) return;
    if (heights.size() != n || first.size() != n * 4 || second.size() != n * 4 || (size.holes ? holeBytes.size() != n : !holeBytes.empty())) return;
    // 同じ四角をまだ送っていなければ、前の物は要らない (筆の間は同じ区画を何度も書き直す)。
    std::erase_if(pending_, [&](const Box& b) { return b.page == kNoPage && b.x == x && b.y == y && b.width == w && b.height == h; });
    pending_.push_back({x, y, w, h, kNoPage, std::move(heights), std::move(holeBytes), std::move(first), std::move(second)});
}

void GpuTerrainMaps::WritePage(uint32_t page, std::vector<uint16_t> heights, std::vector<uint8_t> holeBytes, std::vector<uint8_t> first,
                               std::vector<uint8_t> second) {
    const size_t n = static_cast<size_t>(kTerrainPagePoints) * kTerrainPagePoints;
    if (page >= size.pages || heights.size() != n || first.size() != n * 4 || second.size() != n * 4 || (size.holes ? holeBytes.size() != n : !holeBytes.empty())) {
        return;
    }
    std::erase_if(pending_, [&](const Box& b) { return b.page == page; });
    pending_.push_back({0, 0, kTerrainPagePoints, kTerrainPagePoints, page, std::move(heights), std::move(holeBytes), std::move(first), std::move(second)});
}

void GpuTerrainMaps::SetPage(uint32_t cx, uint32_t cz, uint32_t page) {
    if (cx >= chunksX || cz >= chunksZ || (page != kNoPage && page >= size.pages)) return;
    uint16_t& v = tableData_[static_cast<size_t>(cz) * chunksX + cx];
    const auto value = static_cast<uint16_t>(page == kNoPage ? 0 : page + 1);
    tableDirty_ = tableDirty_ || v != value;
    v = value;
}

uint32_t GpuTerrainMaps::PageOf(uint32_t cx, uint32_t cz) const {
    if (cx >= chunksX || cz >= chunksZ) return kNoPage;
    const uint16_t v = tableData_[static_cast<size_t>(cz) * chunksX + cx];
    return v == 0 ? kNoPage : v - 1u;
}

size_t GpuTerrainMaps::Bytes() const {
    const size_t perPoint = 2 + 8 + (size.holes ? 1 : 0);
    return static_cast<size_t>(coarseWidth) * coarseHeight * perPoint + static_cast<size_t>(size.pages) * kTerrainPagePoints * kTerrainPagePoints * perPoint +
           tableData_.size() * 2;
}

std::shared_ptr<GpuTerrainMaps> Renderer::MakeTerrainMaps(const TerrainMapsSize& size, std::span<const uint16_t> heights, std::span<const uint8_t> holes,
                                                          std::span<const uint8_t> first, std::span<const uint8_t> second, std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return nullptr;
    };
    if (!device_) return fail("3D の描画の準備ができていません");
    if (size.width < 2 || size.height < 2 || size.stride == 0 || (size.width - 1) % size.stride != 0 || (size.height - 1) % size.stride != 0) {
        return fail("地形の絵の大きさが合いません");
    }
    const uint32_t cw = (size.width - 1) / size.stride + 1, ch = (size.height - 1) / size.stride + 1;
    if (cw > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || ch > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || size.pages > D3D11_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION) {
        return fail("地形の絵の大きさが範囲の外です");
    }
    const size_t n = static_cast<size_t>(cw) * ch;
    if (heights.size() != n || (!holes.empty() && holes.size() != n) || (!first.empty() && first.size() != n * 4) || (!second.empty() && second.size() != n * 4)) {
        return fail("地形の絵の数が合いません");
    }
    auto out = std::make_shared<GpuTerrainMaps>();
    out->size = size;
    out->coarseWidth = cw;
    out->coarseHeight = ch;
    out->chunksX = (size.width - 1) / (kTerrainPagePoints - 1);
    out->chunksZ = (size.height - 1) / (kTerrainPagePoints - 1);
    out->madeBy = id_;
    out->madeOn = gpu_;
    out->tableData_.assign(static_cast<size_t>(std::max(out->chunksX, 1u)) * std::max(out->chunksZ, 1u), 0);
    const std::vector<uint8_t> zero(n * 4, 0);
    // (0: 高さ R16・1: 穴 R8・2, 3: 重み RGBA8)
    const DXGI_FORMAT formats[4] = {DXGI_FORMAT_R16_UNORM, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM};
    const uint32_t bytes[4] = {2, 1, 4, 4};
    for (int k = 0; k < 4; ++k) {
        if (k == 1 && !size.holes) continue;
        const void* src = k == 0 ? static_cast<const void*>(heights.data())
                          : k == 1 ? static_cast<const void*>(holes.empty() ? zero.data() : holes.data())
                          : k == 2 ? static_cast<const void*>(first.empty() ? zero.data() : first.data())
                                   : static_cast<const void*>(second.empty() ? zero.data() : second.data());
        D3D11_TEXTURE2D_DESC td{};
        td.Width = cw;
        td.Height = ch;
        td.MipLevels = td.ArraySize = 1;
        td.Format = formats[k];
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;  // (UpdateSubresource で四角だけ書き直す)
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = src;
        init.SysMemPitch = cw * bytes[k];
        if (FAILED(device_->CreateTexture2D(&td, &init, &out->textures_[k])) || FAILED(device_->CreateShaderResourceView(out->textures_[k].Get(), nullptr, &out->views_[k]))) {
            return fail("地形の絵を GPU に作れません");
        }
        if (size.pages == 0) continue;
        td.Width = td.Height = kTerrainPagePoints;
        td.ArraySize = size.pages;
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &out->pageTextures_[k])) ||
            FAILED(device_->CreateShaderResourceView(out->pageTextures_[k].Get(), nullptr, &out->pageViews_[k]))) {
            return fail("地形の区画の絵を GPU に作れません");
        }
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = std::max(out->chunksX, 1u);
    td.Height = std::max(out->chunksZ, 1u);
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R16_UINT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = out->tableData_.data();
    init.SysMemPitch = td.Width * 2;
    if (FAILED(device_->CreateTexture2D(&td, &init, &out->table_)) || FAILED(device_->CreateShaderResourceView(out->table_.Get(), nullptr, &out->tableView_))) {
        return fail("地形の区画の表を GPU に作れません");
    }
    return out;
}

void Renderer::Stream(const RenderFrame& f, const Vec3& eye) {
    Shared& s = *shared_;
    std::vector<std::shared_ptr<const GpuTexture>> all;
    {
        std::lock_guard lock(s.streamMutex);
        if (s.streamed.empty()) return;
        std::erase_if(s.streamed, [](const std::weak_ptr<const GpuTexture>& w) { return w.expired(); });
        for (const auto& w : s.streamed) {
            if (auto t = w.lock(); t && t->madeBy == id_) all.push_back(std::move(t));
        }
    }
    if (all.empty()) return;
    // この絵の中で、それぞれが見られる一番細かいレベル: 絵を、そのものの画面上の大きさ (その
    // 境界の球) に広げたもの。絵が繰り返されるものは 1 つ細かく。
    const bool ortho = f.projection.m[3][3] == 1.f;
    const float pixelsPerUnit = f.projection.m[1][1] * 0.5f * static_cast<float>(f.height);
    streamSeen_.clear();
    for (const Item& it : items_) {
        if (!it.seen || (it.materials.empty() && !it.terrain)) continue;
        const Vec3 c = (it.bounds.min + it.bounds.max) * 0.5f;
        const float r = Length(it.bounds.max - it.bounds.min) * 0.5f;
        const float d = std::max(Length(c - eye) - r, 0.05f);
        const float onScreen = std::max(1.f, 2.f * r * pixelsPerUnit / (ortho ? 1.f : d));
        // 塗り分けの層: 絵はワールドの繰り返しの大きさごと (物の広さ ÷ 繰り返しの大きさ だけ並ぶ)。
        const float extent = std::max(it.bounds.max.x - it.bounds.min.x, it.bounds.max.z - it.bounds.min.z);
        const size_t layers = it.terrain ? std::min<size_t>(it.terrain->count, kTerrainLayers) : 0;
        const std::span<const DrawMaterial> looks = it.terrain ? std::span<const DrawMaterial>(it.terrain->layers.data(), layers) : it.materials;
        for (size_t li = 0; li < looks.size(); ++li) {
            const DrawMaterial& m = looks[li];
            // 絵の繰り返し (uvScale) が大きいほど、1 回分の絵は画面で小さい。
            float tiles = std::max({std::fabs(m.uvScale.x), std::fabs(m.uvScale.y), 1e-3f});
            if (it.terrain) tiles *= std::max(extent / std::max(it.terrain->tile[li], 1e-3f), 1e-3f);
            for (const GpuTexture* t : {m.texture.get(), m.metalRough.get(), m.normal.get(), m.emission.get()}) {
                if (!t || !t->stream_) continue;
                const float ratio = static_cast<float>(std::max(t->width, t->height)) * tiles / onScreen;
                const uint32_t level = ratio <= 2.f ? 0u : static_cast<uint32_t>(std::floor(std::log2(ratio))) - 1u;
                auto [at, added] = streamSeen_.try_emplace(t, level);
                if (!added) at->second = std::min(at->second, level);
            }
        }
    }
    const double now = StreamClock();
    int uploads = 0;
    for (const auto& t : all) {
        GpuTexture::Stream& st = *t->stream_;
        const uint32_t smallest = SmallestKept(*st.pixels);
        if (const auto at = streamSeen_.find(t.get()); at != streamSeen_.end()) {
            const uint32_t level = std::min(at->second, smallest);
            if (level <= st.want || now - st.wantAt > kStreamKeepFine) {
                st.want = level;
                st.wantAt = now;
            }
        } else if (now - st.wantAt > kStreamForget) {
            st.want = smallest;  // しばらく描かれていない (どのレンダラーからも): 小さいレベルだけ
        }
        if (st.want == st.top) continue;
        if (st.want < st.top && uploads >= kStreamUploadsPerFrame) continue;
        const char* why = nullptr;
        size_t bytes = 0;
        if (MakeTextureView(device_.Get(), *st.pixels, st.want, t->view, bytes, &why)) {
            st.top = st.want;
            t->bytes = bytes;
            uploads += 1;
        }
    }
}

const GpuMesh* Renderer::ShapeOf(Shape shape) const {
    const size_t k = static_cast<size_t>(shape);
    return shared_ && k < shared_->shapes.size() ? shared_->shapes[k].get() : nullptr;
}

const GpuMesh* Renderer::ShapeOf(Shape shape, ArchParams arch) {
    arch = Clamped(arch);
    if (shape != Shape::Arch || arch == Clamped({}) || !shared_) return ShapeOf(shape);
    const std::pair<int, int> key{static_cast<int>(std::lround(arch.thickness * 100.f)), arch.segments};
    auto [it, fresh] = shared_->arches.try_emplace(key);
    if (fresh) {
        std::string why;
        it->second = Upload(ShapeMesh(Shape::Arch, arch), &why);
        if (!it->second) log::Warn("3D: アーチの形を GPU に置けません: {}", why);
    }
    return it->second ? it->second.get() : ShapeOf(shape);
}

bool Renderer::SupportsBC7() const { return device_ && device_->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0; }

bool Renderer::Resize(uint32_t width, uint32_t height) {
    if (width == width_ && height == height_ && picture_) return true;
    picture_.Reset();
    multisample_.Reset();
    rtv_.Reset();
    depthTex_.Reset();
    dsv_.Reset();
    depthSrv_.Reset();
    hdr_.Reset();
    hdrRtv_.Reset();
    hdrSrv_.Reset();
    width_ = height_ = 0;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;  // シェーダーリソース: Direct2D が描く
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &picture_))) return false;
    ID3D11Texture2D* target = picture_.Get();
    samples_ = msaa_ ? shared_->samples : 1;
    if (samples_ > 1) {
        td.SampleDesc.Count = samples_;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &multisample_))) return false;
        target = multisample_.Get();
    }
    if (FAILED(device_->CreateRenderTargetView(target, nullptr, &rtv_))) return false;
    // 場面を描く HDR の絵 (線形の光。仕上げが読む)。
    {
        D3D11_TEXTURE2D_DESC hd = td;
        hd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        hd.SampleDesc.Count = samples_;
        hd.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device_->CreateTexture2D(&hd, nullptr, &hdr_)) || FAILED(device_->CreateRenderTargetView(hdr_.Get(), nullptr, &hdrRtv_)) ||
            FAILED(device_->CreateShaderResourceView(hdr_.Get(), nullptr, &hdrSrv_))) {
            return false;
        }
    }
    // 深度: typeless にして、シェーダーからも読めるようにする (パーティクルは描かれたものと衝突する)。
    td.Format = DXGI_FORMAT_R24G8_TYPELESS;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    td.SampleDesc.Count = samples_;
    D3D11_DEPTH_STENCIL_VIEW_DESC dd{};
    dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dd.ViewDimension = samples_ > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &depthTex_)) || FAILED(device_->CreateDepthStencilView(depthTex_.Get(), &dd, &dsv_))) {
        // (深度バッファーを読めない GPU: 深度テスト専用に 1 つだけ)
        td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        depthTex_.Reset();
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &depthTex_)) || FAILED(device_->CreateDepthStencilView(depthTex_.Get(), nullptr, &dsv_))) {
            return false;
        }
    } else {
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        sd.ViewDimension = samples_ > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MipLevels = 1;
        if (FAILED(device_->CreateShaderResourceView(depthTex_.Get(), &sd, &depthSrv_))) depthSrv_.Reset();
    }
    width_ = width;
    height_ = height;
    return true;
}

bool Renderer::LineCapacity(size_t vertices) {
    if (vertices <= lineCapacity_ && lineVb_) return true;
    const size_t cap = std::max<size_t>(vertices, lineCapacity_ * 2) + 64;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = static_cast<UINT>(cap * sizeof(LineVertex));
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    lineVb_.Reset();
    if (FAILED(device_->CreateBuffer(&bd, nullptr, &lineVb_))) {
        lineCapacity_ = 0;
        return false;
    }
    lineCapacity_ = cap;
    return true;
}

namespace {

// `skin`: 骨のあるメッシュの 2 本目 (スロット 2)。null: 骨の無いメッシュ (スロット 2 は前のまま: その
// 入力レイアウトは読まない)。
void BindMesh(ID3D11DeviceContext* ctx, ID3D11Buffer* vb, ID3D11Buffer* ib, ID3D11Buffer* skin) {
    const UINT stride = sizeof(MeshVertex), offset = 0;
    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx->IASetIndexBuffer(ib, DXGI_FORMAT_R32_UINT, 0);
    if (skin) {
        const UINT skinStride = sizeof(SkinVertex);
        ctx->IASetVertexBuffers(2, 1, &skin, &skinStride, &offset);
    }
}

// 姿勢の版 (MeshDraw::poseVersion)。0 は「無し」なので出さない。
std::atomic<uint64_t> g_poseVersion{0};

void Put(std::array<float, 4>& out, Color c) { out = {c.r, c.g, c.b, c.a}; }

// CDLOD の格子 (PatchDraw): (kPatchQuads + 1)^2 頂点 (位置 = 格子の番号 (i, 0, j))。部品 0 = 全部のマス、部品 1 = 左下の
// 半分 x 半分のマス (子の場所を親の段で描く節)。マスは (i, j) と (i + 1, j + 1) を結ぶ対角線で分ける (TerrainData.h と同じ)。
MeshData PatchGridMesh() {
    MeshData m;
    const uint32_t n = kPatchQuads + 1;
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            MeshVertex v;
            v.position = {static_cast<float>(i), 0, static_cast<float>(j)};
            v.normal = {0, 1, 0};
            m.vertices.push_back(v);
        }
    }
    for (const uint32_t quads : {kPatchQuads, kPatchQuads / 2}) {
        const auto first = static_cast<uint32_t>(m.indices.size());
        for (uint32_t j = 0; j < quads; ++j) {
            for (uint32_t i = 0; i < quads; ++i) {
                const uint32_t a = j * n + i, b = a + 1, c = a + n, d = c + 1;  // a (i, j)・b (i + 1, j)・c (i, j + 1)・d (i + 1, j + 1)
                m.indices.insert(m.indices.end(), {a, d, b, a, c, d});
            }
        }
        m.parts.push_back(MeshPart{first, static_cast<uint32_t>(m.indices.size()) - first, 0});
    }
    ComputeBounds(m);
    return m;
}

// `bytes` 以上の大きさの動的バッファー (足りなければ、より大きく作り直す)。
bool EnsureDynamic(ID3D11Device* device, Microsoft::WRL::ComPtr<ID3D11Buffer>& buffer, size_t& capacity, size_t bytes, UINT bind) {
    if (buffer && capacity >= bytes) return true;
    const size_t cap = std::max(bytes, capacity * 2) + 4096;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = static_cast<UINT>(cap);
    bd.BindFlags = bind;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    buffer.Reset();
    capacity = 0;
    if (FAILED(device->CreateBuffer(&bd, nullptr, &buffer))) return false;
    capacity = cap;
    return true;
}

bool Fill(ID3D11DeviceContext* ctx, ID3D11Buffer* buffer, const void* data, size_t bytes) {
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return false;
    std::memcpy(map.pData, data, bytes);
    ctx->Unmap(buffer, 0);
    return true;
}

}  // namespace

uint32_t Renderer::AddThing(const Mat4& world, Color color, Color highlight, float dither) {
    const auto at = static_cast<uint32_t>(things_.size());
    const Mat4 n = NormalMatrix(world);
    for (int c = 0; c < 4; ++c) things_.push_back({world.m[c][0], world.m[c][1], world.m[c][2], world.m[c][3]});
    for (int c = 0; c < 3; ++c) things_.push_back({n.m[c][0], n.m[c][1], n.m[c][2], c == 0 ? dither : 0.f});  // (1 列目の w: LodDither)
    things_.emplace_back();
    Put(things_.back(), color);
    things_.emplace_back();
    Put(things_.back(), highlight);
    return at;
}

// 材質の面の数 (kSurfaceFloat4s。シェーダーの LoadLook と地形の層の ReadLayer が読む)。
static void PushSurface(std::vector<std::array<float, 4>>& things, const DrawMaterial& m) {
    const float mode = m.alpha == AlphaMode::Mask ? 1.f : m.alpha == AlphaMode::Blend ? 2.f : 0.f;
    things.emplace_back();
    Put(things.back(), m.color);
    // 絵のフラグ: 0 なし、1 絵あり、2 チャンネルが少ない絵 (BC5 の法線、BC4 の数)。
    auto flag = [](const TextureRef& t, int fewer) { return !t ? 0.f : ChannelsOf(t->format) == fewer ? 2.f : 1.f; };
    things.push_back({m.texture ? 1.f : 0.f, mode, m.alphaCutoff, flag(m.normal, 2)});
    things.push_back({m.metallic, m.roughness, m.normalScale, flag(m.metalRough, 1)});
    things.push_back({m.emissive.r, m.emissive.g, m.emissive.b, m.emission ? 1.f : 0.f});
    things.push_back({m.uvScale.x, m.uvScale.y, m.uvOffset.x, m.uvOffset.y});
}

uint32_t Renderer::AddMaterial(const DrawMaterial& m, bool shader) {
    const auto at = static_cast<uint32_t>(things_.size());
    PushSurface(things_, m);
    for (const auto& v : PackToon(m.toon)) things_.push_back(v);  // (アニメ塗り: シェーダーの LoadToon)
    if (shader && m.shader.program) {  // 材質のシェーダーの数の欄 (MaterialShader.h の AssembleMaterial が読む: kMaterialFloat4s の後ろ)
        const size_t n = std::min<size_t>(m.shader.values.size(), kMaterialShaderValues);
        things_.insert(things_.end(), m.shader.values.begin(), m.shader.values.begin() + static_cast<std::ptrdiff_t>(n));
    }
    return at;
}

uint32_t Renderer::AddTerrain(const TerrainLook& look) {
    if (const auto it = terrainLooks_.find(&look); it != terrainLooks_.end()) return it->second;
    const auto at = static_cast<uint32_t>(things_.size());
    // (見出し: 層の数・崖の bit・地形の絵の粗い絵の点の間・区画の絵がある)
    const GpuTerrainMaps* maps = look.maps && look.maps->madeOn == gpu_ ? look.maps.get() : nullptr;
    things_.push_back({static_cast<float>(std::clamp<uint32_t>(look.count, 1, kTerrainLayers)), static_cast<float>(look.triplanar & 0xFFu),
                       static_cast<float>(maps ? maps->size.stride : 1), maps && maps->size.pages > 0 ? 1.f : 0.f});
    things_.push_back({look.tile[0], look.tile[1], look.tile[2], look.tile[3]});
    things_.push_back({look.tile[4], look.tile[5], look.tile[6], look.tile[7]});
    for (const DrawMaterial& m : look.layers) PushSurface(things_, m);  // (層は面の数だけ: kTerrainFloat4s)
    terrainLooks_.emplace(&look, at);
    return at;
}

uint64_t NextPoseVersion() { return ++g_poseVersion; }

uint32_t Renderer::AddBefore(const Mat4& world, uint32_t beforeBones, uint32_t nowBones, uint32_t material) {
    const auto at = static_cast<uint32_t>(things_.size());
    for (int c = 0; c < 4; ++c) things_.push_back({world.m[c][0], world.m[c][1], world.m[c][2], world.m[c][3]});  // (AddThing と同じ並び)
    const uint32_t info[4] = {beforeBones, nowBones, material, 0};
    things_.emplace_back();
    std::memcpy(things_.back().data(), info, sizeof(info));
    return at;
}

uint32_t Renderer::AddDraw(uint32_t thing, uint32_t material, uint32_t bones, uint32_t deform) {
    const auto slot = static_cast<uint32_t>(draws_.size() / kDrawUints);
    draws_.insert(draws_.end(), {thing, material, bones, deform});
    return slot;
}

bool Renderer::UploadFrame(ID3D11DeviceContext* ctx) {
    const size_t thingBytes = things_.size() * sizeof(things_[0]), drawBytes = draws_.size() * sizeof(uint32_t);
    const bool grew = !thingsBuffer_ || thingsCapacity_ < thingBytes;
    if (!EnsureDynamic(device_.Get(), thingsBuffer_, thingsCapacity_, thingBytes, D3D11_BIND_SHADER_RESOURCE) ||
        !EnsureDynamic(device_.Get(), drawsBuffer_, drawsCapacity_, std::max<size_t>(drawBytes, sizeof(uint32_t) * kDrawUints), D3D11_BIND_VERTEX_BUFFER)) {
        return false;
    }
    // 骨の行列 (骨のあるものを描くフレームだけ。things と同じ作り: 大きくなるときだけ作り直す)。
    if (!bones_.empty()) {
        const size_t boneBytes = bones_.size() * sizeof(BoneMatrix);
        const bool bonesGrew = !bonesBuffer_ || bonesCapacity_ < boneBytes;
        if (!EnsureDynamic(device_.Get(), bonesBuffer_, bonesCapacity_, boneBytes, D3D11_BIND_SHADER_RESOURCE)) return false;
        if (bonesGrew || !bonesView_) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
            sv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            sv.Buffer.FirstElement = 0;
            sv.Buffer.NumElements = static_cast<UINT>(bonesCapacity_ / (sizeof(float) * 4));
            bonesView_.Reset();
            if (FAILED(device_->CreateShaderResourceView(bonesBuffer_.Get(), &sv, &bonesView_))) return false;
        }
        if (!Fill(ctx, bonesBuffer_.Get(), bones_.data(), boneBytes)) return false;
    }
    if (grew || !thingsView_) {
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        sv.Buffer.FirstElement = 0;
        sv.Buffer.NumElements = static_cast<UINT>(thingsCapacity_ / sizeof(things_[0]));
        thingsView_.Reset();
        if (FAILED(device_->CreateShaderResourceView(thingsBuffer_.Get(), &sv, &thingsView_))) return false;
    }
    return Fill(ctx, thingsBuffer_.Get(), things_.data(), thingBytes) && (draws_.empty() || Fill(ctx, drawsBuffer_.Get(), draws_.data(), drawBytes));
}

void Renderer::Emit(const GpuMesh* mesh, uint32_t firstIndex, uint32_t indexCount, uint32_t slot, const DrawMaterial* material, const TerrainLook* terrain) {
    if (cmds_.size() > mergeFloor_) {
        Cmd& last = cmds_.back();
        if (last.mesh == mesh && last.firstIndex == firstIndex && last.indexCount == indexCount && last.slot + last.instances == slot &&
            last.terrain == terrain && SamePictures(last.material, material)) {
            ++last.instances;  // 同じ描画の次のインスタンス
            return;
        }
    }
    cmds_.push_back({mesh, firstIndex, indexCount, slot, material, 1, terrain});
}

uint32_t Renderer::PictureSet(const DrawMaterial* m) {
    if (!m || (!m->texture && !m->metalRough && !m->normal && !m->emission && !m->shader.program)) return 0;
    // 材質のシェーダーとその絵の欄の組の番号 (0: シェーダー無し)。番号をそのまま鍵の 6 つ目に入れる。
    uintptr_t shaderSet = 0;
    if (m->shader.program) {
        std::array<const void*, 1 + kMaterialShaderTextures> sk{m->shader.program.get()};
        for (size_t k = 0; k < kMaterialShaderTextures; ++k) sk[1 + k] = m->shader.textures[k].get();
        shaderSet = shaderSets_.try_emplace(sk, static_cast<uint32_t>(shaderSets_.size() + 1)).first->second;
    }
    const std::array<const void*, 6> key{m->texture.get(), m->metalRough.get(), m->normal.get(), m->emission.get(),
                                         m->texture ? static_cast<const void*>(&kSamplerMark[SamplerIndex(m->texture->sampling)]) : nullptr,
                                         reinterpret_cast<const void*>(shaderSet)};
    const auto [it, added] = pictureSets_.try_emplace(key, static_cast<uint32_t>(pictureSets_.size() + 1));
    return it->second;
}

bool Renderer::ReserveDeform() {
    // 動かした頂点の置き場所 (頂点 1 つに float4 2 つ)・形の重みの表・仕事の表。足りなければ大きくする (使い回す)。
    // (`uav`: 書く口も作るか。ComPtr の & は中身を手放すので、口は deformedUav_ を直に指す。)
    auto grow = [&](Ptr<ID3D11Buffer>& buf, Ptr<ID3D11ShaderResourceView>& view, size_t& capacity, size_t need, DXGI_FORMAT format, bool uav) {
        if (need <= capacity && buf) return true;
        buf.Reset();
        view.Reset();
        if (uav) deformedUav_.Reset();
        const size_t cap = std::max<size_t>(64, need + need / 2);
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = static_cast<UINT>(cap * 16);
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | (uav ? D3D11_BIND_UNORDERED_ACCESS : 0u);
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format = format;
        sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        sv.Buffer.NumElements = static_cast<UINT>(cap);
        if (FAILED(device_->CreateBuffer(&bd, nullptr, &buf)) || FAILED(device_->CreateShaderResourceView(buf.Get(), &sv, &view))) {
            capacity = 0;
            return false;
        }
        if (uav) {
            D3D11_UNORDERED_ACCESS_VIEW_DESC uv{};
            uv.Format = format;
            uv.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
            uv.Buffer.NumElements = static_cast<UINT>(cap);
            if (FAILED(device_->CreateUnorderedAccessView(buf.Get(), &uv, deformedUav_.ReleaseAndGetAddressOf()))) {
                capacity = 0;
                return false;
            }
        }
        capacity = cap;
        return true;
    };
    return grow(deformed_, deformedView_, deformedCapacity_, size_t{deformedVertices_} * 2, DXGI_FORMAT_R32G32B32A32_FLOAT, true) &&
           grow(morphActive_, morphActiveView_, morphActiveCapacity_, std::max<size_t>(1, deformActive_.size()), DXGI_FORMAT_R32G32B32A32_UINT, false) &&
           grow(deformJobs_, deformJobsView_, deformJobsCapacity_, deformList_.size(), DXGI_FORMAT_R32G32B32A32_UINT, false);
}

void Renderer::Deform(ID3D11DeviceContext* ctx) {
    // 同じメッシュの仕事を並べ、メッシュごとに 1 回の Dispatch (x: 頂点 64 個ずつ、y: そのメッシュの描画)。
    std::stable_sort(deformList_.begin(), deformList_.end(), [](const DeformJob& x, const DeformJob& y) { return x.mesh->serial < y.mesh->serial; });
    std::vector<std::array<uint32_t, 4>> jobs;
    jobs.reserve(deformList_.size());
    for (const DeformJob& j : deformList_) jobs.push_back({j.activeFirst, j.activeCount, j.bones, j.out});
    const D3D11_BOX jobBox{0, 0, 0, static_cast<UINT>(jobs.size() * 16), 1, 1};
    ctx->UpdateSubresource(deformJobs_.Get(), 0, &jobBox, jobs.data(), 0, 0);
    if (!deformActive_.empty()) {
        const D3D11_BOX activeBox{0, 0, 0, static_cast<UINT>(deformActive_.size() * 16), 1, 1};
        ctx->UpdateSubresource(morphActive_.Get(), 0, &activeBox, deformActive_.data(), 0, 0);
    }
    ID3D11ShaderResourceView* noVs = nullptr;
    ctx->VSSetShaderResources(11, 1, &noVs);  // (前のフレームの置き場所を読む口を外してから書く)
    ID3D11UnorderedAccessView* uav = deformedUav_.Get();
    ID3D11Buffer* cbuf = morphCb_.Get();
    ctx->CSSetShader(morphCs_.Get(), nullptr, 0);
    ctx->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
    ctx->CSSetConstantBuffers(0, 1, &cbuf);
    for (size_t first = 0; first < deformList_.size();) {
        const GpuMesh& mesh = *deformList_[first].mesh;
        size_t end = first + 1;
        while (end < deformList_.size() && deformList_[end].mesh == &mesh && end - first < 65535) ++end;
        ID3D11ShaderResourceView* views[6] = {mesh.vertexView.Get(), mesh.morphView ? mesh.morphView.Get() : mesh.vertexView.Get(), morphActiveView_.Get(),
                                              mesh.skinView.Get(), bonesView_.Get(), deformJobsView_.Get()};
        ctx->CSSetShaderResources(0, 6, views);
        // x のグループは 65535 個まで (約 419 万頂点): それより大きいメッシュは頂点を区切って何回かに分ける。
        constexpr uint32_t kChunk = 65535u * 64u;
        for (uint32_t v0 = 0; v0 < mesh.vertexCount; v0 += kChunk) {
            const uint32_t cb[4] = {mesh.vertexCount, static_cast<uint32_t>(first), v0, 0};
            ctx->UpdateSubresource(morphCb_.Get(), 0, nullptr, cb, 0, 0);
            ctx->Dispatch((std::min(mesh.vertexCount - v0, kChunk) + 63) / 64, static_cast<UINT>(end - first), 1);
            ++stats_.deformDispatches;
        }
        first = end;
    }
    ID3D11ShaderResourceView* noViews[6] = {};
    ID3D11UnorderedAccessView* noUav = nullptr;
    ctx->CSSetShaderResources(0, 6, noViews);
    ctx->CSSetUnorderedAccessViews(0, 1, &noUav, nullptr);
    ctx->CSSetShader(nullptr, nullptr, 0);
}

// 雲の地図 (SkyDraw::clouds) を絵にして送る (小さい: 128 x 128 マス x 4 つの数。中身が変わったときだけ)。
ID3D11ShaderResourceView* Renderer::UploadClouds(ID3D11DeviceContext* ctx, const SkyDraw& sky) {
    const uint32_t n = sky.cloudCells;
    if (n == 0 || sky.clouds.size() != static_cast<size_t>(n) * n * 4) return nullptr;
    if (n != cloudSize_ || !cloudTex_) {
        cloudTex_.Reset();
        cloudSrv_.Reset();
        cloudSize_ = 0;
        cloudSent_.clear();
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = n;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (SUCCEEDED(device_->CreateTexture2D(&td, nullptr, &cloudTex_)) && SUCCEEDED(device_->CreateShaderResourceView(cloudTex_.Get(), nullptr, &cloudSrv_))) {
            cloudSize_ = n;
        } else {
            cloudTex_.Reset();
            cloudSrv_.Reset();
            return nullptr;
        }
    }
    // 前に送った物と同じなら送らない (天気が変わっていない間はたいてい同じ。256 KB)。
    if (cloudSent_.size() == sky.clouds.size() && std::memcmp(cloudSent_.data(), sky.clouds.data(), sky.clouds.size() * sizeof(float)) == 0) return cloudSrv_.Get();
    ctx->UpdateSubresource(cloudTex_.Get(), 0, nullptr, sky.clouds.data(), static_cast<UINT>(n * 4 * sizeof(float)), 0);
    cloudSent_.assign(sky.clouds.begin(), sky.clouds.end());
    return cloudSrv_.Get();
}

namespace {

// 空の中身の指紋 (映り込みの環境マップを撮り直すか): 空のシェーダー・絵・数値・雲の地図 (間引いて)。カメラの行列と場所と
// 秒は除く (秒で動く模様だけでは撮り直さない。時刻・天気・風・色が変われば撮り直す)。
uint64_t SkyPrint(const SkyDraw& sky) {
    uint64_t h = 0xC0FFEE11ull;
    auto mix = [&](uint64_t v) { h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2); };
    auto mixFloats = [&](const float* v, size_t count) {
        for (size_t k = 0; k < count; ++k) {
            uint32_t bits = 0;
            std::memcpy(&bits, &v[k], 4);
            mix(bits);
        }
    };
    mix(reinterpret_cast<uintptr_t>(sky.program.get()));
    for (const TextureRef& t : sky.textures) mix(reinterpret_cast<uintptr_t>(t.get()));
    const SkyConstants& k = sky.constants;
    mixFloats(k.sun, 3);
    mixFloats(k.moon, 4);
    mixFloats(k.info, 1);
    mixFloats(&k.param[0][0], kSkyParams * 4);
    mix(sky.cloudCells);
    const size_t step = std::max<size_t>(1, sky.clouds.size() / 1024);
    for (size_t i = 0; i < sky.clouds.size(); i += step) mixFloats(&sky.clouds[i], 1);
    return h;
}

// 指紋を混ぜる道具 (SkyPrint と同じ式)。
struct Print {
    uint64_t h = 0x9E3779B9ull;
    void Mix(uint64_t v) { h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2); }
    void Floats(const float* v, size_t count) {
        for (size_t k = 0; k < count; ++k) {
            uint32_t bits = 0;
            std::memcpy(&bits, &v[k], 4);
            Mix(bits);
        }
    }
    void Vec(Vec3 v) { Floats(&v.x, 1), Floats(&v.y, 1), Floats(&v.z, 1); }
    void Col(Color c) { Floats(&c.r, 1), Floats(&c.g, 1), Floats(&c.b, 1), Floats(&c.a, 1); }
    void Ptr(const void* p) { Mix(reinterpret_cast<uintptr_t>(p)); }
};

// 「その場で一度」のプローブが映すものの指紋: 動かない箱とモデル (形・置き場所・色・材質)・地形・草・光・環境光・空・霧。
uint64_t StillContentPrint(const RenderFrame& f, uint64_t skyPrint) {
    Print p;
    for (const Box& b : f.boxes) {
        if (b.moving) continue;
        p.Floats(&b.world.m[0][0], 16);
        p.Col(b.color);
    }
    for (const MeshDraw& m : f.meshes) {
        if (m.moving) continue;
        p.Ptr(m.mesh);
        p.Floats(&m.world.m[0][0], 16);
        p.Col(m.color);
        p.Ptr(m.terrain);
        for (const DrawMaterial& d : m.materials) {
            p.Col(d.color);
            p.Floats(&d.metallic, 1), p.Floats(&d.roughness, 1);
            p.Col(d.emissive);
            p.Ptr(d.texture.get());
            p.Ptr(d.shader.program.get());
        }
    }
    for (const PatchDraw& d : f.patches) p.Ptr(d.maps), p.Ptr(d.look), p.Floats(&d.world.m[0][0], 16);
    for (const BundleDraw& d : f.bundles) p.Ptr(d.mesh), p.Ptr(d.places), p.Mix(d.count), p.Floats(&d.world.m[0][0], 16);
    for (const Light& l : f.lights) {
        p.Mix(static_cast<uint64_t>(l.type));
        p.Vec(l.position);
        p.Vec(l.direction);
        p.Col(l.color);
        p.Floats(&l.intensity, 1), p.Floats(&l.range, 1), p.Floats(&l.spotAngle, 1);
        p.Mix(l.castShadow);
    }
    p.Vec(f.lightDirection);
    p.Col(f.ambient.sky), p.Col(f.ambient.ground), p.Floats(&f.ambient.intensity, 1);
    p.Col(f.clear), p.Col(f.fog);
    p.Mix(f.shadows);
    p.Mix(skyPrint);
    return p.h;
}

// プローブの撮り方の指紋 (変わったら全部すぐ撮り直す): 撮る点・解像度・焼き方。
uint64_t ProbeSettingsPrint(const ProbeDraw& d) {
    Print p;
    p.Vec(d.position);
    p.Mix(d.resolution);
    p.Mix(static_cast<uint64_t>(d.update));
    return p.h;
}

}  // namespace

// 反射プローブを撮る (RenderFrame::probes。docs/REFLECTIONS.md 6 章): 初めて・撮り方が変わったプローブは 6 面とぼかしをすぐ、
// 「その場で一度」は中身が変わったら 1 秒に 1 回まで 1 フレームに 1 面ずつ、「毎フレーム」は 1 フレームに 1 面ずつ。合わせて
// kProbeFacesPerFrame 面まで (サムネイル: 全部)。その後、描くときに使うものを選んで結ぶ用意をする。
void Renderer::UpdateProbes(ID3D11DeviceContext* ctx, const RenderFrame& f, uint64_t skyPrint) {
    if (f.hdrOnly || f.probes.empty()) {
        reflections_.BeginProbes();
        reflections_.EndProbes();
        reflections_.SetDrawn({}, {}, {});
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    int budget = f.dt <= 0 ? std::numeric_limits<int>::max() : kProbeFacesPerFrame;
    std::optional<uint64_t> still;  // (要るときに 1 回)
    auto stillPrint = [&] {
        if (!still) still = StillContentPrint(f, skyPrint);
        return *still;
    };
    auto fullBake = [&](const ProbeDraw& d, ProbeState& st, bool staticOnly) {
        for (int face = 0; face < kCubeFaces; ++face) {
            if (!CaptureProbeFace(ctx, f, d, st, face, staticOnly)) return false;
        }
        reflections_.FilterProbe(ctx, st);
        ++stats_.probeFilters;
        st.settings = ProbeSettingsPrint(d);
        st.content = staticOnly ? stillPrint() : 0;
        st.slicing = false;
        st.last = now;
        budget -= kCubeFaces;
        return true;
    };
    reflections_.BeginProbes();
    // 1 周目: 初めて・撮り方が変わったもの (全部すぐ)。2 周目: 少しずつ撮るもの。
    std::vector<std::pair<const ProbeDraw*, ProbeState*>> slices;
    for (const ProbeDraw& d : f.probes) {
        if (d.update == ProbeUpdate::File) continue;
        const uint32_t size = std::clamp<uint32_t>(d.resolution, kCubeSmallest, 1024);
        ProbeState* st = reflections_.Probe(device_.Get(), d.id, size);
        if (!st) continue;
        const bool staticOnly = d.update == ProbeUpdate::Once;
        if (!st->cube.ready || st->settings != ProbeSettingsPrint(d)) {
            if (budget >= kCubeFaces && !probesFailed_) fullBake(d, *st, staticOnly);
            continue;
        }
        slices.push_back({&d, st});
    }
    for (auto [d, st] : slices) {
        if (budget <= 0 || probesFailed_) break;
        if (d->update == ProbeUpdate::Once && !st->slicing) {
            const double since = std::chrono::duration<double>(now - st->last).count();
            if (st->content == stillPrint() || since < kProbeRebakeSeconds) continue;
            st->slicing = true;
            st->cube.nextFace = 0;
            st->pending = stillPrint();
        }
        const int face = st->cube.nextFace;
        if (!CaptureProbeFace(ctx, f, *d, *st, face, d->update == ProbeUpdate::Once)) break;
        --budget;
        st->cube.nextFace = (face + 1) % kCubeFaces;
        if (st->cube.nextFace == 0) {
            reflections_.FilterProbe(ctx, *st);
            ++stats_.probeFilters;
            st->content = d->update == ProbeUpdate::Once ? st->pending : 0;
            st->slicing = false;
            st->last = now;
        }
    }
    reflections_.EndProbes();
    // 描くものを選ぶ: 撮り終えた (ぼかした) もの・焼いたファイルのもの。
    std::vector<ProbeDraw> ready;
    std::vector<ID3D11ShaderResourceView*> readyViews;
    std::vector<uint32_t> readyLevels;
    for (const ProbeDraw& d : f.probes) {
        if (d.update == ProbeUpdate::File) {
            if (!d.baked || !d.baked->view || d.baked->madeBy != id_) continue;
            ready.push_back(d);
            readyViews.push_back(d.baked->view.Get());
            readyLevels.push_back(d.baked->levels > 0 ? d.baked->levels - 1 : 0);
            continue;
        }
        ProbeState* st = reflections_.FindProbe(d.id);
        if (!st || !st->cube.ready) continue;
        ready.push_back(d);
        readyViews.push_back(st->cube.view.Get());
        readyLevels.push_back(st->cube.levelCount - 1);
    }
    Vec3 eye{0, 0, 0};
    if (const auto toWorld = Inverse(f.view)) eye = TransformPoint(*toWorld, {0, 0, 0});
    const std::vector<size_t> chosen = ChooseProbes(ready, eye);
    std::vector<const ProbeDraw*> drawn;
    std::vector<ID3D11ShaderResourceView*> views;
    std::vector<uint32_t> levels;
    for (const size_t i : chosen) {
        drawn.push_back(&ready[i]);
        views.push_back(readyViews[i]);
        levels.push_back(readyLevels[i]);
    }
    reflections_.SetDrawn(drawn, views, levels);
    stats_.probesDrawn = reflections_.ProbesDrawn();
}

// プローブの面 `face` を中のレンダラーで撮って、その絵に写す。`staticOnly`: 動く物 (moving) を映さない。
bool Renderer::CaptureProbeFace(ID3D11DeviceContext* ctx, const RenderFrame& f, const ProbeDraw& p, ProbeState& state, int face, bool staticOnly) {
    if (probesFailed_) return false;
    if (!probeCamera_) {
        probeCamera_ = std::make_unique<Renderer>();
        std::string why;
        if (!probeCamera_->Init(device_.Get(), &why)) {
            log::Warn("反射プローブを撮るレンダラーを作れません (プローブは映りません): {}", why);
            probesFailed_ = true;
            probeCamera_.reset();
            return false;
        }
    }
    // 映すもの (選んだ縁の光は消す)。
    probeBoxes_.clear();
    probeMeshes_.clear();
    for (const Box& b : f.boxes) {
        if (!staticOnly || !b.moving) probeBoxes_.push_back(b);
    }
    for (const MeshDraw& m : f.meshes) {
        if (staticOnly && m.moving) continue;
        probeMeshes_.push_back(m);
        probeMeshes_.back().highlight = Color{0, 0, 0, 0};
    }
    RenderFrame c;
    c.width = c.height = state.cube.size;
    c.view = CubeFaceView(face, p.position);
    c.projection = CubeFaceProjection();
    c.clear = f.clear;
    c.boxes = probeBoxes_;
    c.meshes = probeMeshes_;
    c.bundles = f.bundles;
    c.patches = f.patches;
    c.lights = f.lights;
    c.lightDirection = f.lightDirection;
    c.ambient = f.ambient;
    c.shadows = f.shadows;
    c.shadowColor = f.shadowColor;
    c.fog = f.fog;
    c.sky = f.sky;
    c.surface = f.surface;
    c.dt = f.dt;
    c.time = f.time;
    c.hdrOnly = true;
    probeCamera_->reflections_.BorrowSky(reflections_.SkyView(), reflections_.SkyLevels());
    ID3D11Texture2D* hdr = probeCamera_->Render(ctx, c);
    if (!hdr) return false;
    reflections_.CopyFace(ctx, state, face, hdr);
    ++stats_.probeFaces;
    return true;
}


bool Renderer::StepMapMemory(ID3D11DeviceContext* ctx, const RenderFrame& f, uint32_t mapCount, const float (*viewProj)[16], const int32_t (*keys)[2]) {
    OwnMaps& own = *ownMaps_;
    const ShadowMaps& maps = own.direction;
    const auto make = [&](OwnMaps::MemoryTexture& t, bool written) {
        const uint32_t w = maps.size * maps.cols, h = maps.size * maps.rows;
        if (t.texture && t.width == w && t.height == h && (!written || t.uav)) return true;
        t = {};
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w;
        td.Height = h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R32G32_UINT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (written ? D3D11_BIND_UNORDERED_ACCESS : 0u);
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &t.texture)) || FAILED(device_->CreateShaderResourceView(t.texture.Get(), nullptr, &t.srv)) ||
            (written && FAILED(device_->CreateUnorderedAccessView(t.texture.Get(), nullptr, &t.uav)))) {
            t = {};
            return false;
        }
        t.width = w;
        t.height = h;
        t.cols = maps.cols;
        return true;
    };
    if (own.memoryEpoch != f.mapMemory.epoch) own.memoryTiles.clear();
    own.memoryEpoch = f.mapMemory.epoch;
    // 地図の数が増えて絵を作り直すとき: 前の絵をそのまま「前の覚え」に使う。
    const bool grown = own.memory.texture && (own.memory.width != maps.size * maps.cols || own.memory.height != maps.size * maps.rows);
    if (grown) {
        own.memoryBefore = std::move(own.memory);
        own.memory = {};
    }
    if (!make(own.memory, true) || (!grown && !make(own.memoryBefore, false))) {
        own.memoryTiles.clear();
        return false;
    }
    const std::vector<OwnMaps::MemoryTile> before = std::move(own.memoryTiles);
    own.memoryTiles.assign(mapCount, {});
    // どのタイルを、前のどのタイルから進めるか (向きで探す: 雨が止むと地図の並びが変わる)。
    struct Step {
        uint32_t tile;
        int from;
    };
    std::vector<Step> steps;
    static const float kSameWay = std::cos(0.25f * 3.14159265f / 180.f);
    const float dt = std::isfinite(f.mapMemory.dt) ? std::clamp(f.mapMemory.dt, 0.f, 1.f) : 0.f;
    for (uint32_t k = 0; k < mapCount; ++k) {
        if ((f.mapMemory.maps >> k & 1u) == 0) continue;
        const Vec3 way = Normalize(f.mapDirections[k]);
        int from = -1;
        for (uint32_t j = 0; j < before.size(); ++j) {
            if (!before[j].valid || Dot(before[j].way, way) < kSameWay) continue;
            if (from < 0 || j == k) from = static_cast<int>(j);
        }
        OwnMaps::MemoryTile& now = own.memoryTiles[k];
        if (from >= 0) now = before[static_cast<size_t>(from)];
        now.waiting += dt;
        if (from == static_cast<int>(k) && !grown && now.holds == maps.holds[k] && maps.holds[k] != 0 && now.waiting < kMapMemoryStep) continue;
        steps.push_back({k, from});
    }
    if (steps.empty()) return true;
    const auto corner = [&](uint32_t k, uint32_t cols) { return std::array<UINT, 2>{(k % cols) * maps.size, (k / cols) * maps.size}; };
    const uint32_t beforeCols = own.memoryBefore.cols;
    if (!grown) {
        for (const Step& s : steps) {
            if (s.from < 0) continue;
            const auto at = corner(static_cast<uint32_t>(s.from), beforeCols);
            const D3D11_BOX box{at[0], at[1], 0, at[0] + maps.size, at[1] + maps.size, 1};
            ctx->CopySubresourceRegion(own.memoryBefore.texture.Get(), 0, at[0], at[1], 0, own.memory.texture.Get(), 0, &box);
        }
    }
    ctx->OMSetRenderTargets(0, nullptr, nullptr);  // (地図の深度を読む: 書き先から外す)
    ID3D11ShaderResourceView* reads[3] = {maps.srv.Get(), maps.layerSrv.Get(), own.memoryBefore.srv.Get()};
    ID3D11UnorderedAccessView* uav = own.memory.uav.Get();
    ID3D11Buffer* cb = memoryCb_.Get();
    ctx->CSSetShader(memoryCs_.Get(), nullptr, 0);
    ctx->CSSetShaderResources(0, 3, reads);
    ctx->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
    ctx->CSSetConstantBuffers(0, 1, &cb);
    for (const Step& s : steps) {
        OwnMaps::MemoryTile& now = own.memoryTiles[s.tile];
        MapMemoryConstants mc{};
        const auto at = corner(s.tile, maps.cols);
        mc.at[0] = static_cast<int32_t>(at[0]);
        mc.at[1] = static_cast<int32_t>(at[1]);
        mc.from[2] = static_cast<int32_t>(maps.size);
        const float start = viewProj[s.tile][14];  // (PlanCover: -始まり / 深度の範囲)
        if (s.from >= 0) {
            const auto was = corner(static_cast<uint32_t>(s.from), beforeCols);
            mc.at[2] = static_cast<int32_t>(was[0]);
            mc.at[3] = static_cast<int32_t>(was[1]);
            mc.from[0] = keys[s.tile][0] - now.key[0];
            mc.from[1] = now.key[1] - keys[s.tile][1];  // (下のテクセルほどワールドの番号は小さい)
            mc.from[3] = 1;
            mc.step[3] = start - now.start;
        }
        // (量は溜めた秒の分をまとめて: 地図が毎コマ変わっても、量の段より小さくならない)
        if (now.waiting >= kMapMemoryStep) {
            if (s.tile < f.mapMemory.rates.size()) {
                const RenderFrame::MapMemorySettings::Rate& r = f.mapMemory.rates[s.tile];
                mc.step[0] = r.rise * now.waiting;
                mc.step[1] = r.fall * now.waiting;
                mc.step[2] = std::min(r.swell * now.waiting, 1.f);
            }
            now.waiting = 0;
        }
        mc.same[0] = kMapMemorySame / kCoverDepth;
        mc.same[1] = maps.layered[s.tile] && maps.layerSrv ? 1.f : 0.f;
        mc.same[2] = 0.02f / kCoverDepth;
        ctx->UpdateSubresource(cb, 0, nullptr, &mc, 0, 0);
        ctx->Dispatch((maps.size + 7) / 8, (maps.size + 7) / 8, 1);
        now.valid = true;
        now.way = Normalize(f.mapDirections[s.tile]);
        now.key[0] = keys[s.tile][0];
        now.key[1] = keys[s.tile][1];
        now.start = start;
        now.holds = maps.holds[s.tile];
        ++stats_.memoryStepped;
    }
    ID3D11ShaderResourceView* noSrvs[3] = {};
    ID3D11UnorderedAccessView* noUav = nullptr;
    ctx->CSSetShaderResources(0, 3, noSrvs);
    ctx->CSSetUnorderedAccessViews(0, 1, &noUav, nullptr);
    ctx->CSSetShader(nullptr, nullptr, 0);
    return true;
}

ID3D11Texture2D* Renderer::Render(ID3D11DeviceContext* ctx, const RenderFrame& frame) {
    // MSAA を使うか (仕上げの「ギザギザ取り」。変わったら描き先を作り直す)。
    if (const bool msaa = !frame.hdrOnly && (!frame.post || (frame.post->msaa && !frame.post->taa)); msaa != msaa_) {  // (TAA は 1 サンプルの絵で)
        msaa_ = msaa;
        picture_.Reset();
    }
    if (!Ready() || frame.width == 0 || frame.height == 0 || !Resize(frame.width, frame.height)) return nullptr;
    RM_PROFILE("3D の描画", profile::Category::Draw);
    // パスごとの時間 (CPU と GPU)。
    static const uint32_t kPrepare = profile::Intern("準備 (見える物・並べ替え・送る)"), kDeform = profile::Intern("頂点を動かす (Compute)"),
                          kShadows = profile::Intern("影"), kSky = profile::Intern("空"), kOpaque = profile::Intern("不透明"),
                          kSeeThrough = profile::Intern("半透明 ・ パーティクル"), kPost = profile::Intern("仕上げ"), kAo = profile::Intern("AO"),
                          kLines = profile::Intern("線"), kDirectionMapsPass = profile::Intern("向きの地図 (天候)"),
                          kReachPass = profile::Intern("向きの地図のまわりの割合を焼く (天候)"), kMemoryPass = profile::Intern("地面の濡れを覚える (天候)"),
                          kSolids = profile::Intern("プラグインの固い物 (積もった雪)"), kExtras = profile::Intern("プラグインが描く物 (粒・雨の幕)"),
                          kVelocity = profile::Intern("速度の絵"), kReflections = profile::Intern("映り込み (空の環境マップ)");
    std::optional<platform::PassScope> pass;
    pass.emplace(kPrepare);
    Shared& s = *shared_;
    stats_ = Stats{};
    // TAA: 場面は射影を少しずらして描く (Motion.h の TaaJitter)。線・overlays・デバッグ線はずらさない (frame のまま)。
    RenderFrame jittered;
    const bool taa = frame.post && frame.post->taa;
    if (taa) {
        jittered = frame;
        jittered.projection = JitterProjection(frame.projection, TaaJitter(jitterFrame_++), frame.width, frame.height);
    }
    const RenderFrame& f = taa ? jittered : frame;

    // 塗ったものすべて: 箱とモデル (それぞれ自分の場所と色)。骨のあるモデルは、そのスキンの行列を
    // フレームの骨の行列 (bones_) に足す (描画が DRAW.z で指す)。形の重みのある物・Compute Shader で骨を掛ける物は
    // 頂点を動かす仕事 (deformList_) にして、動かした頂点の置き場所の番号を DRAW.w で指す。
    items_.clear();
    bones_.clear();
    deformList_.clear();
    deformActive_.clear();
    deformedVertices_ = 0;
    for (const Box& b : f.boxes) {
        items_.push_back({s.cube.get(), &b.world, b.color, b.castShadow, {}, {0, 0, 0, 0}});
        items_.back().moving = b.moving;
        items_.back().motionId = b.motionId;
    }
    for (size_t mi = 0; mi < f.meshes.size(); ++mi) {
        const MeshDraw& m = f.meshes[mi];
        if (!m.mesh || m.mesh->indexCount == 0) continue;
        items_.push_back({m.mesh, &m.world, m.color, m.castShadow, m.materials, m.highlight});
        Item& it = items_.back();
        it.draw = static_cast<int>(mi);
        it.moving = m.moving;
        it.terrain = m.terrain;
        it.picture = m.picture;
        it.motionId = m.motionId;
        if (!m.bones.empty() && m.bones.size() != m.mesh->boneCount) ++stats_.wrongBoneCounts;  // (休みの姿勢で描く)
        if (!m.mesh->skinned) continue;
        ++stats_.skinnedDraws;
        // 重みの付いた形 (重み 0 は飛ばす)。見えるかの判定は、その差の長さだけ広げる。
        const size_t activeFirst = deformActive_.size();
        if (morphCs_ && m.mesh->morphView && m.mesh->vertexView) {
            for (size_t k = 0; k < m.morphWeights.size() && k < m.mesh->morphRanges.size(); ++k) {
                const float w = m.morphWeights[k];
                const GpuMesh::MorphRange& r = m.mesh->morphRanges[k];
                if (w == 0 || !std::isfinite(w) || r.count == 0) continue;
                uint32_t bits = 0;
                std::memcpy(&bits, &w, 4);
                deformActive_.push_back({r.first, r.count, r.offset, bits});
                it.reach += std::fabs(w) * (k < m.mesh->morphReach.size() ? m.mesh->morphReach[k] : 0.f);
            }
        }
        const auto activeCount = static_cast<uint32_t>(deformActive_.size() - activeFirst);
        const bool posed = !m.bones.empty() && m.bones.size() == m.mesh->boneCount;
        uint32_t boneRow = kNoBones;
        if (posed) {
            it.skin = m.bones;  // (見えるかの判定)
            boneRow = static_cast<uint32_t>(bones_.size() * 3);
            it.posedRow = boneRow;
            bones_.insert(bones_.end(), m.bones.begin(), m.bones.end());
            // 姿勢の版が無い: 毎フレーム変わるかもしれない (動くもの。その影は毎フレーム描く - 2 度出ない番号)。
            it.pose = m.poseVersion != 0 ? m.poseVersion : NextPoseVersion();
            if (m.poseVersion == 0) it.moving = true;
        }
        const bool csSkin = posed && ComputeSkinning() && m.mesh->skinView && m.mesh->vertexView;
        it.bones = csSkin ? kNoBones : boneRow;
        if (activeCount > 0 || csSkin) {
            it.deform = deformedVertices_;
            deformList_.push_back({m.mesh, static_cast<uint32_t>(activeFirst), activeCount, csSkin ? boneRow : kNoBones, deformedVertices_});
            deformedVertices_ += m.mesh->vertexCount;
            it.csBones = csSkin ? boneRow : kNoBones;
            if (activeCount > 0) {
                it.moving = true;  // (形が変わるかもしれない: 影の地図はそのつど描く。骨だけなら姿勢の版で決まる)
                ++stats_.morphedDraws;
            }
            if (csSkin) ++stats_.computeSkinned;
        }
    }
    // 置き場所が作れない (メモリーが足りない?): 形を動かさず、骨は頂点シェーダーで (描くのは止めない)。
    if (!deformList_.empty() && !ReserveDeform()) {
        for (Item& it : items_) {
            if (it.deform == kNoBones) continue;
            it.deform = kNoBones;
            if (it.csBones != kNoBones) it.bones = it.csBones;
        }
        deformList_.clear();
        stats_.morphedDraws = stats_.computeSkinned = 0;
    }
    stats_.bonesUploaded = bones_.size();
    // カリング (常に): カメラの視界の完全に外にあるものは、絵から外す。骨で動いているものは、骨ごとの
    // 箱を今の姿勢で動かした和 (Skinning.h。無ければメッシュの範囲)。
    const Mat4 viewProj = f.projection * f.view;
    stats_.things = items_.size();
    const Frustum camera = FrustumOf(viewProj);
    for (Item& it : items_) {
        Vec3 lo = it.mesh->min, hi = it.mesh->max;
        if (!it.skin.empty()) {
            if (const std::optional<Bounds> posed = SkinnedBounds(it.skin, it.mesh->boneBoxes)) lo = posed->min, hi = posed->max;
        }
        if (it.reach > 0) lo = lo - Vec3{it.reach, it.reach, it.reach}, hi = hi + Vec3{it.reach, it.reach, it.reach};
        it.bounds = WorldBounds(*it.world, lo, hi);
        it.seen = it.picture && BoxInFrustum(camera, it.bounds);  // (影だけの物: 絵には描かない)
        if (it.seen) ++stats_.drawn;
    }
    // 画面の上の高さの割合 (囲む球の半径 x 投影の縦の倍率 / 奥行き。遠い物の姿勢を間引く・自動の LOD の段を選ぶ)。
    screenSizes_.assign(f.meshes.size(), 0.f);
    {
        const auto toWorld = Inverse(f.view);
        const Vec3 camEye = toWorld ? TransformPoint(*toWorld, {0, 0, 0}) : Vec3{0, 0, 0};
        const Vec3 camFwd = toWorld ? Normalize(TransformDirection(*toWorld, {0, 0, 1})) : Vec3{0, 0, 1};
        const bool perspective = f.projection.m[2][3] != 0;
        const float scaleY = std::fabs(f.projection.m[1][1]);
        auto sizeOf = [&](const Item& it) {
            const Vec3 center = (it.bounds.min + it.bounds.max) * 0.5f;
            const float radius = Length(it.bounds.max - it.bounds.min) * 0.5f;
            const float depth = std::max(Dot(center - camEye, camFwd), 0.05f);
            return std::max(std::min(1.f, radius * scaleY / (perspective ? depth : 1.f)), 1e-6f);
        };
        for (const Item& it : items_) {
            if (it.draw < 0 || !it.seen) continue;
            screenSizes_[static_cast<size_t>(it.draw)] = sizeOf(it);
        }
        // 自動の LOD (docs/LOD.md 2-d): 段のあるメッシュは画面の大きさで段を選ぶ (映らない物も: 影)。段が変わった物は、2 つの段を
        // 網目で混ぜる (motionId のある物。前の段は写しの Item で描く・影は落とさない)。影は 1 つ粗い段。消す大きさより小さい物は
        // 描かない (影も)。サムネイル (dt 0) は混ぜずにすぐその段。
        ++lodFrame_;
        stats_.lodDrawn = {};
        stats_.lodFading = stats_.lodHidden = 0;
        std::vector<Item> fadingOut;
        for (Item& it : items_) {
            if (it.draw < 0 || it.mapOnly) continue;
            const GpuMesh& mesh = *it.mesh;
            if (mesh.lods.empty() && mesh.lodCull <= 0) continue;
            const MeshDraw& m = f.meshes[static_cast<size_t>(it.draw)];
            const int levels = static_cast<int>(mesh.lods.size());
            std::array<float, kMaxLods> screens{};
            for (int k = 0; k < levels && k < kMaxLods; ++k) screens[static_cast<size_t>(k)] = mesh.lods[static_cast<size_t>(k)].screenSize;
            LodSeen* memory = it.motionId != 0 && it.picture ? &lodFades_[it.motionId] : nullptr;
            const int current = memory ? memory->fade.shown : -2;
            const int target = m.lod >= 0 ? std::min(m.lod, levels)
                                          : SelectLod(sizeOf(it), std::span<const float>(screens.data(), static_cast<size_t>(std::min(levels, kMaxLods))),
                                                      f.lodBias, mesh.lodCull, current);
            LodFade fade;
            if (memory) {
                memory->frame = lodFrame_;
                if (f.dt > 0) {
                    StepLodFade(memory->fade, target, f.dt);
                } else {
                    memory->fade = LodFade{target, -2, 1};
                }
                fade = memory->fade;
            } else {
                fade.shown = target;
            }
            const bool fading = fade.Fading();
            if (fade.shown < 0 && !fading) {  // (小さすぎる: 描かない・影も落とさない)
                if (it.seen) --stats_.drawn;
                it.seen = false;
                it.castShadow = false;
                ++stats_.lodHidden;
                continue;
            }
            it.lod = std::max(fade.shown, 0);
            it.shadowLod = ShadowLod(fade.shown >= 0 ? fade.shown : fade.from, levels);
            if (!fading) continue;
            ++stats_.lodFading;
            if (fade.shown >= 0) it.dither = DitherValue(true, fade.t);
            if (fade.from < 0) continue;
            if (fade.shown < 0) {  // (消えていく: 前の段だけが薄れる)
                it.lod = fade.from;
                it.dither = DitherValue(false, fade.t);
                continue;
            }
            Item before = it;
            before.lod = fade.from;
            before.dither = DitherValue(false, fade.t);
            before.castShadow = false;
            fadingOut.push_back(before);
        }
        items_.insert(items_.end(), fadingOut.begin(), fadingOut.end());
        std::erase_if(lodFades_, [&](const auto& kv) { return kv.second.frame != lodFrame_; });
        for (const Item& it : items_) {
            if (it.draw >= 0 && it.seen) ++stats_.lodDrawn[static_cast<size_t>(std::clamp(it.lod, 0, kMaxLods))];
        }
    }
    // 向きの地図の形 (プラグインのもの: 天候のコライダー): 絵には出ず、その地図にだけ入る。
    for (const MapShape& b : f.mapShapes) {
        if (!b.mesh || b.mesh->indexCount == 0) continue;
        items_.push_back({b.mesh, &b.world, {1, 1, 1, 1}, false, {}, {0, 0, 0, 0}});
        Item& it = items_.back();
        it.moving = b.moving;
        it.mapOnly = true;
        it.seen = false;
        it.bounds = WorldBounds(b.world, b.mesh->min, b.mesh->max);
    }
    Vec3 eye{0, 0, 0}, forward{0, 0, 1};
    if (const auto toWorld = Inverse(f.view)) {
        eye = TransformPoint(*toWorld, {0, 0, 0});
        forward = Normalize(TransformDirection(*toWorld, {0, 0, 1}));
    }
    Stream(f, eye);  // ミップマップ・ストリーミング: ストリーミングの絵が今必要とするレベル
    // 光 (無いとき: 既定の平行光 1 つ。kMaxLights より多いとき: 一番近くて明るいもの) と環境光。
    LightSetup lights = MakeLights(f.lights, f.lightDirection, f.ambient, eye);

    // すべてのものとマテリアルの数を、フレームに 1 回 (描画は、どれかだけを言う)。
    things_.clear();
    draws_.clear();
    cmds_.clear();
    terrainLooks_.clear();
    partLooks_.clear();
    mergeFloor_ = 0;
    static const DrawMaterial kWhite;
    const uint32_t white = AddMaterial(kWhite);
    // LOD の段を色で見る (RenderFrame::lodColors): 段 1 緑・2 黄・3 赤。
    static constexpr Color kLodTints[kMaxLods] = {{0.35f, 1.f, 0.35f, 1}, {1.f, 0.95f, 0.25f, 1}, {1.f, 0.3f, 0.3f, 1}};
    for (Item& it : items_) {
        Color color = it.color;
        if (f.lodColors && it.lod > 0) {
            const Color t = kLodTints[static_cast<size_t>(std::min(it.lod, kMaxLods) - 1)];
            color = {color.r * t.r, color.g * t.g, color.b * t.b, color.a};
        }
        it.thing = AddThing(*it.world, color, it.highlight, it.dither);
        if (it.terrain) {  // 塗り分け: どの部品も同じ見た目の数値 (同じ見た目はフレームに 1 回)
            it.firstMaterial = AddTerrain(*it.terrain);
            continue;
        }
        it.firstLook = static_cast<uint32_t>(partLooks_.size());
        for (const MeshPart& part : it.mesh->parts) {
            partLooks_.push_back(AddMaterial(part.material >= 0 && static_cast<size_t>(part.material) < it.materials.size()
                                                 ? it.materials[static_cast<size_t>(part.material)]
                                                 : kWhite,
                                             true));
        }
    }
    auto materialOf = [](const Item& it, const MeshPart& part) -> const DrawMaterial& {
        return part.material >= 0 && static_cast<size_t>(part.material) < it.materials.size() ? it.materials[static_cast<size_t>(part.material)]
                                                                                               : kWhite;
    };
    auto isSeeThrough = [&](const Item& it, const MeshPart& part) {
        return !it.terrain && (it.color.a < 1.f || materialOf(it, part).alpha == AlphaMode::Blend);  // (塗り分けはいつも不透明)
    };
    // 部品 k の材質の数値の場所。自作のシェーダーの欄の分だけ長さが違うので、部品の番号からは数えられない (partLooks_ が覚える)。
    auto lookOf = [&](const Item& it, uint32_t k) { return it.terrain ? it.firstMaterial : partLooks_[it.firstLook + k]; };
    // 部品 k を、その物の LOD の段で (段の部品は段 0 の部品と同じ並び・同じ材質。減らして無くなった部品は描かない)。
    auto partDraw = [&](const Item& it, uint32_t k) {
        const MeshPart& part = it.mesh->PartsOf(it.lod)[k];
        if (part.indexCount == 0) return;
        Emit(it.mesh, part.firstIndex, part.indexCount, AddDraw(it.thing, lookOf(it, k), it.bones, it.deform),
             it.terrain ? nullptr : &materialOf(it, it.mesh->parts[k]), it.terrain);
    };

    // 影を落とすものを、メッシュごとにまとめる (安定: DrawOrder.h)。全部のマップに対して 1 回。
    // マップの中の 1 つのメッシュのものは、1 回のインスタンス描画になる。それぞれにメッシュと場所の指紋を付ける。
    // 向きの地図の形 (mapOrder_) にも同じことをする。
    for (const bool blocks : {false, true}) {
        keys_.clear();
        still_.clear();
        for (uint32_t i = 0; i < items_.size(); ++i) {
            Item& it = items_[i];
            if (blocks ? !it.mapOnly : !it.castShadow) continue;
            it.hash = HashWords(HashWords(kFingerprintStart, &it.mesh->serial, sizeof(it.mesh->serial)), it.world, sizeof(Mat4));
            if (it.shadowLod != 0) it.hash = HashWords(it.hash, &it.shadowLod, sizeof(it.shadowLod));  // (影に描く LOD の段)
            if (it.pose != 0) it.hash = HashWords(it.hash, &it.pose, sizeof(it.pose));  // 骨で動いた形 (MeshDraw::poseVersion)
            keys_.push_back({0, 0, it.mesh->serial, 0});
            still_.push_back(i);
        }
        SortDraws(keys_, order_);
        std::vector<uint32_t>& list = blocks ? mapOrder_ : casterOrder_;
        list.clear();
        for (const uint32_t k : order_) list.push_back(still_[k]);
    }
    mapMovingOrder_.clear();  // (動くものだけ: RenderFrame::mapMovingOnly)
    for (const uint32_t i : mapOrder_) {
        if (items_[i].moving) mapMovingOrder_.push_back(i);
    }

    // 1. 描くシャドウマップ: 影を落とすものを、各光から見る。マップの中にあるものだけをそこに描き
    // (各マップ自身の視界: 光の、カスケードの)、今と同じ内容になるマップ (同じ行列で、ものが同じ
    // 場所) は描き直さない。動くものを含むマップは、動かないものの層を保持して (それが変わった
    // ときだけ描き直す)、動くものの下に敷き戻す。
    ShadowConstants sc{};
    sc.viewForward[0] = forward.x, sc.viewForward[1] = forward.y, sc.viewForward[2] = forward.z;
    // 太陽のマップを合わせる箱: 動かないもの。動くものは段階的にだけ広げる
    // (Lighting.h の SunFitBounds: 1 つをドラッグしても、毎フレームマップが変わらない)。
    std::optional<Bounds> stillBox, movingBox;
    for (const uint32_t i : casterOrder_) {
        const Bounds& b = items_[i].bounds;
        std::optional<Bounds>& box = items_[i].moving ? movingBox : stillBox;
        box = box ? Bounds{{std::min(box->min.x, b.min.x), std::min(box->min.y, b.min.y), std::min(box->min.z, b.min.z)},
                           {std::max(box->max.x, b.max.x), std::max(box->max.y, b.max.y), std::max(box->max.z, b.max.z)}}
                  : b;
    }
    const std::optional<Bounds> fitted = SunFitBounds(stillBox, movingBox);
    const bool anyCaster = fitted.has_value();
    const Bounds casters = fitted.value_or(Bounds{});
    enum class MapMode { Whole, Layer, OverLayer };  // 全部 / 保持した層 / 敷き戻し + 動くもの
    struct MapWork {
        ShadowMaps* maps;
        uint32_t tile;
        Mat4 viewProj;
        size_t first, end;  // cmds_ の中のその描画
        MapMode mode;
    };
    std::vector<MapWork> layers, work;
    // 描き終えたらタイルが持つことになるもの - 描いた後に (下の手順 1 で) タイルに書き、ここでは
    // 書かない: 途中で止まったフレーム (フレームの数が GPU に送れなかった) では、タイルは本当に持って
    // いるものを言い続け、次回描き直される。
    struct Holds {
        std::vector<uint64_t>* of;  // ShadowMaps::holds または layerHolds
        uint32_t tile;
        uint64_t value;
    };
    std::vector<Holds> holds;
    auto emitCasters = [&](const std::vector<uint32_t>& list) {
        for (const uint32_t i : list) {
            const auto [first, count] = items_[i].mesh->RangeOf(items_[i].shadowLod);  // (LOD: 絵より 1 つ粗い段)
            if (count > 0) Emit(items_[i].mesh, first, count, AddDraw(items_[i].thing, white, items_[i].bones, items_[i].deform), nullptr);
        }
    };
    auto planMap = [&](ShadowMaps& maps, uint32_t tile, const Mat4& lightViewProj, const std::vector<uint32_t>& drawn) {
        const Frustum view = FrustumOf(lightViewProj);
        uint64_t still = HashWords(kFingerprintStart, &lightViewProj, sizeof(Mat4)), moving = kFingerprintStart;
        still_.clear();
        moving_.clear();
        for (const uint32_t i : drawn) {
            const Item& it = items_[i];
            if (!BoxInFrustum(view, it.bounds)) continue;
            if (it.moving) {
                moving = HashWords(moving, &it.hash, sizeof(it.hash));
                moving_.push_back(i);
            } else {
                still = HashWords(still, &it.hash, sizeof(it.hash));
                still_.push_back(i);
            }
        }
        const uint64_t whole = moving_.empty() ? still : HashWords(still, &moving, sizeof(moving));
        if (maps.holds[tile] == whole) {  // すでに描いた (このフレームの、前のフレームの、または別のレンダラーの)
            ++stats_.mapsKept;
            return;
        }
        holds.push_back({&maps.holds, tile, whole});
        ++stats_.mapsDrawn;
        mergeFloor_ = cmds_.size();
        const size_t first = cmds_.size();
        if (moving_.empty() || !s.EnsureLayer(maps)) {
            emitCasters(still_);
            emitCasters(moving_);
            work.push_back({&maps, tile, lightViewProj, first, cmds_.size(), MapMode::Whole});
            maps.layered[tile] = 0;
            return;
        }
        if (maps.layerHolds[tile] != still) {
            holds.push_back({&maps.layerHolds, tile, still});
            emitCasters(still_);
            layers.push_back({&maps, tile, lightViewProj, first, cmds_.size(), MapMode::Layer});
            ++stats_.layersDrawn;
        }
        mergeFloor_ = cmds_.size();
        const size_t movingFirst = cmds_.size();
        emitCasters(moving_);
        work.push_back({&maps, tile, lightViewProj, movingFirst, cmds_.size(), MapMode::OverLayer});
        maps.layered[tile] = 1;
    };
    // 太陽: 影を落とすものに合わせた 1 枚、または視界に沿ったカスケード。
    int sunMaps = 0;
    if (f.shadows && anyCaster && lights.shadowLight >= 0) {
        const SunShadowPlan plan = PlanSunShadows(lights.shadowDirection, casters, f.view, f.projection, kShadowMapSize);
        if (plan.count > 0 && s.EnsureMaps(s.sun, static_cast<uint32_t>(plan.count), kShadowMapSize)) {
            sunMaps = plan.count;
            for (size_t m = 0; m < static_cast<size_t>(plan.count); ++m) {
                CopyMatrix(sc.sunViewProj[m], plan.viewProj[m]);
                // バイアスは 1 テクセルほど: 法線方向のずらしはワールドで、深度のものはマップで。
                sc.sunInfo[m][0] = plan.splitFar[m];
                sc.sunInfo[m][1] = plan.texel[m] * 1.5f;
                sc.sunInfo[m][2] = plan.texel[m] / std::max(plan.depthRange[m], 1e-6f);
                planMap(s.sun, static_cast<uint32_t>(m), plan.viewProj[m], casterOrder_);
            }
        }
    }
    sc.shadowInfo[0] = static_cast<float>(sunMaps);
    sc.shadowInfo[1] = 1.f / static_cast<float>(kShadowMapSize);
    // 点光源とスポット。
    bool localMaps = false;
    if (f.shadows && anyCaster && lights.localSlices > 0 && s.EnsureMaps(s.local, static_cast<uint32_t>(kLocalShadowSlices), kLocalShadowSize)) {
        localMaps = true;
        for (size_t m = 0; m < lights.localSlices; ++m) {
            CopyMatrix(sc.localViewProj[m], lights.localViewProj[m]);
            planMap(s.local, static_cast<uint32_t>(m), lights.localViewProj[m], casterOrder_);
        }
    }
    sc.shadowInfo[2] = 1.f / static_cast<float>(kLocalShadowSize);
    sc.atlas[0] = static_cast<float>(std::max(s.sun.cols, 1u)), sc.atlas[1] = static_cast<float>(std::max(s.sun.rows, 1u));
    sc.atlas[2] = static_cast<float>(std::max(s.local.cols, 1u)), sc.atlas[3] = static_cast<float>(std::max(s.local.rows, 1u));
    // マップを描かなかった光には影が無い。
    for (size_t i = 0; i < kMaxLights; ++i) {
        if (sunMaps == 0) lights.block.color[i][3] = 0;
        if (!localMaps) lights.block.shadow[i][0] = -1;
    }
    const bool shadows = sunMaps > 0 || localMaps;
    // 向きの地図: 求められた各向きに沿って見た、隠れた形 (プラグインのもの: 天候の雨、雪、濡れた
    // 所)。形が無いとき: なし (すべて開けている、と MapPast が言う)。
    DirectionMapConstants dm{};
    const uint32_t mapCount = static_cast<uint32_t>(std::min<size_t>(f.mapDirections.size(), kDirectionMaps));
    dm.size[0] = static_cast<float>(kCoverSize);
    dm.size[1] = static_cast<float>(mapCount);
    dm.reach[0] = f.mapReach.radius;
    dm.reach[1] = f.mapReach.soft;
    dm.reach[3] = kMapReachBand;
    // 割合を焼くときの、タイルの左上のテクセルのワールドでの番号 (ReachBakeConstants::tile.zw) と、水平な面の傾き (flat.xy)。
    std::array<std::array<int32_t, 2>, kDirectionMaps> reachKeys{};
    std::array<std::array<float, 2>, kDirectionMaps> reachFlat{};
    bool directionMaps = false;
    if (!ownMaps_) ownMaps_ = std::make_shared<OwnMaps>();
    ShadowMaps& coverMaps = ownMaps_->direction;
    if (mapCount > 0 && !mapOrder_.empty() && s.EnsureMaps(coverMaps, mapCount, kCoverSize)) {
        directionMaps = true;
        for (uint32_t k = 0; k < mapCount; ++k) {
            const CoverPlan plan = PlanCover(eye, f.mapDirections[k]);
            CopyMatrix(dm.viewProj[k], plan.viewProj);
            dm.info[k][0] = 1;
            dm.info[k][1] = static_cast<float>((k % coverMaps.cols) * kCoverSize);
            dm.info[k][2] = static_cast<float>((k / coverMaps.cols) * kCoverSize);
            dm.info[k][3] = plan.range;
            const bool movingOnly = k < f.mapMovingOnly.size() && f.mapMovingOnly[k] != 0;
            planMap(coverMaps, k, plan.viewProj, movingOnly ? mapMovingOrder_ : mapOrder_);
            // (PlanCover の行列の 4 行目は -真ん中 / 半分: 真ん中から左の縁と上の縁へ)
            constexpr float half = kCoverSide * 0.5f;
            const Mat4& m = plan.viewProj;
            reachKeys[k] = {static_cast<int32_t>(std::lround((-m.m[3][0] * half - half) / kCoverTexel)),
                            static_cast<int32_t>(std::lround((-m.m[3][1] * half + half) / kCoverTexel))};
            // 水平な面の上で 1 テクセル動くときの深度の差: 行列の列は、向きに直角な 2 つの軸 a, b (/ 半分の辺) と降る向き d
            // (/ 深度の範囲)。右へ 1 テクセル = a へ texel、下へ 1 テクセル = b へ -texel。高さを保つには d へ -(移動の上向き) / d.y。
            const float ay = m.m[1][0] * half, by = m.m[1][1] * half, dy = m.m[1][2] * plan.range;
            if (std::fabs(dy) > 0.1f) reachFlat[k] = {-kCoverTexel * ay / dy / plan.range, kCoverTexel * by / dy / plan.range};
        }
    }
    // 割合を焼くか: 地図があり、求められ、Compute Shader と絵が作れる (向きの地図と同じ大きさ)。
    bool reachBaked = false;
    if (directionMaps && f.mapReach.bake && f.mapReach.radius > 0 && f.mapReach.soft > 0 && reachCs_) {
        OwnMaps& own = *ownMaps_;
        const uint32_t w = coverMaps.size * coverMaps.cols, h = coverMaps.size * coverMaps.rows;
        if (!own.reach || own.reachWidth != w || own.reachHeight != h) {
            own.reach.Reset();
            own.reachSrv.Reset();
            own.reachUav.Reset();
            D3D11_TEXTURE2D_DESC td{};
            td.Width = w;
            td.Height = h;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R32G32_UINT;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
            if (SUCCEEDED(device_->CreateTexture2D(&td, nullptr, &own.reach)) &&
                SUCCEEDED(device_->CreateShaderResourceView(own.reach.Get(), nullptr, &own.reachSrv)) &&
                SUCCEEDED(device_->CreateUnorderedAccessView(own.reach.Get(), nullptr, &own.reachUav))) {
                own.reachWidth = w;
                own.reachHeight = h;
            } else {
                own.reach.Reset();
                own.reachSrv.Reset();
                own.reachUav.Reset();
                own.reachWidth = own.reachHeight = 0;
            }
            own.reachHolds.clear();
        }
        if (own.reachRadius != f.mapReach.radius || own.reachSoft != f.mapReach.soft) {
            own.reachHolds.clear();
            own.reachRadius = f.mapReach.radius;
            own.reachSoft = f.mapReach.soft;
        }
        own.reachHolds.resize(coverMaps.tiles, 0);
        reachBaked = own.reachUav != nullptr;
    }
    dm.reach[2] = reachBaked ? 1.f : 0.f;

    // 2. 絵の描画: 透けないもの (並べ替える: 絵、次にメッシュとパーツ - 手前にあるものは深度テストが
    // 決める)、床の影、次に透けるもの。一番遠いものから (パーツの真ん中で)。
    const size_t opaqueFirst = cmds_.size();
    mergeFloor_ = opaqueFirst;
    keys_.clear();
    refs_.clear();
    pictureSets_.clear();
    shaderSets_.clear();
    for (uint32_t i = 0; i < items_.size(); ++i) {
        const Item& it = items_[i];
        if (!it.seen) continue;
        for (uint32_t k = 0; k < it.mesh->parts.size(); ++k) {
            const MeshPart& part = it.mesh->parts[k];
            if (isSeeThrough(it, part)) continue;
            if (it.terrain) {  // 塗り分け: シェーダーの種類 1 (ふつうの物の後に、見た目ごとにまとめて)
                const std::array<const void*, 6> key{it.terrain, nullptr, nullptr, nullptr, &kTerrainMark, nullptr};
                const auto [set, added] = pictureSets_.try_emplace(key, static_cast<uint32_t>(pictureSets_.size() + 1));
                keys_.push_back({1, set->second, it.mesh->serial, k});
            } else {
                // (LOD の段ごとにまとめる: 同じ段の物が続くと 1 回のインスタンス描画になる)
                keys_.push_back({0, PictureSet(&materialOf(it, part)), it.mesh->serial, k + (static_cast<uint32_t>(it.lod) << 24)});
            }
            refs_.push_back({i, k});
        }
    }
    SortDraws(keys_, order_);
    for (const uint32_t o : order_) partDraw(items_[refs_[o].first], refs_[o].second);
    const size_t opaqueEnd = cmds_.size();
    mergeFloor_ = cmds_.size();
    if (shadows) {
        const uint32_t floorThing = AddThing(Mat4{}, f.shadowColor, {0, 0, 0, 0});
        Emit(s.floor.get(), 0, s.floor->indexCount, AddDraw(floorThing, white), nullptr);
    }
    const size_t floorEnd = cmds_.size();
    mergeFloor_ = cmds_.size();
    seeThrough_.clear();
    for (size_t i = 0; i < items_.size(); ++i) {
        if (!items_[i].seen) continue;
        for (const MeshPart& part : items_[i].mesh->parts) {
            if (isSeeThrough(items_[i], part)) seeThrough_.push_back({i, &part});
        }
    }
    if (!seeThrough_.empty()) {
        centers_.clear();
        for (const auto& [i, part] : seeThrough_) {
            const GpuMesh& m = *items_[i].mesh;
            centers_.push_back(TransformPoint(*items_[i].world, m.partCenters[static_cast<size_t>(part - m.parts.data())]));
        }
        // (同じメッシュ、パーツ、絵がこの順に続くものは、やはり 1 回の描画になる)
        for (const size_t k : BackToFront(centers_, eye)) {
            const Item& it = items_[seeThrough_[k].first];
            partDraw(it, static_cast<uint32_t>(seeThrough_[k].second - it.mesh->parts.data()));
        }
    }
    const size_t seeThroughEnd = cmds_.size();
    stats_.drawCalls = cmds_.size();
    {
        std::unordered_set<const GpuTexture*> used;
        for (const Cmd& cmd : cmds_) {
            stats_.triangles += static_cast<size_t>(cmd.indexCount / 3) * cmd.instances;
            if (cmd.terrain) {
                stats_.terrainDraws += cmd.instances;
                for (uint32_t k = 0; k < std::min<uint32_t>(cmd.terrain->count, kTerrainLayers); ++k) {
                    const DrawMaterial& m = cmd.terrain->layers[k];
                    for (const TextureRef* t : {&m.texture, &m.metalRough, &m.normal, &m.emission}) {
                        if (!*t || !used.insert(t->get()).second) continue;
                        ++stats_.textures;
                        stats_.textureBytes += (*t)->bytes;
                    }
                }
                continue;
            }
            if (!cmd.material) continue;
            for (const TextureRef* t : {&cmd.material->texture, &cmd.material->metalRough, &cmd.material->normal, &cmd.material->emission}) {
                if (!*t || !used.insert(t->get()).second) continue;
                ++stats_.textures;
                stats_.textureBytes += (*t)->bytes;
                if ((*t)->sampling.streamed) {
                    ++stats_.streamed;
                    if ((*t)->TopLevel() > 0) ++stats_.streamedCut;
                }
            }
        }
    }

    // 速度の絵 (Velocity.h): 前のフレームから動いた物の不透明な部品を、物のパスでもう 1 度描く (それ以外の所はカメラの動きだけ:
    // 仕上げが深度から書く)。前の骨の行列もフレームの骨の行列に足す。そのあと今の置き場所を覚える (映らない物も)。
    const bool velocity = WantsVelocity(f.post) && depthSrv_;
    const size_t velocityFirst = cmds_.size();
    mergeFloor_ = velocityFirst;
    if (velocity) {
        for (const Item& it : items_) {
            if (!it.seen || it.motionId == 0) continue;
            const MotionMemory::Before* before = motion_.Find(it.motionId);
            if (!before || !Moved(*before, *it.world, it.skin)) continue;
            uint32_t beforeBones = kNoBones, nowBones = kNoBones;
            if (it.posedRow != kNoBones && before->bones.size() == it.skin.size()) {
                beforeBones = static_cast<uint32_t>(bones_.size() * 3);
                bones_.insert(bones_.end(), before->bones.begin(), before->bones.end());
                nowBones = it.posedRow;
            }
            for (uint32_t k = 0; k < it.mesh->parts.size(); ++k) {
                const MeshPart& part = it.mesh->parts[k];
                if (isSeeThrough(it, part)) continue;
                const uint32_t look = it.terrain ? white : lookOf(it, k);  // (塗り分け: マスクは無い)
                const MeshPart& drawn = it.mesh->PartsOf(it.lod)[k];  // (LOD の段)
                if (drawn.indexCount == 0) continue;
                Emit(it.mesh, drawn.firstIndex, drawn.indexCount, AddDraw(it.thing, AddBefore(before->world, beforeBones, nowBones, look), it.bones, it.deform),
                     it.terrain ? nullptr : &materialOf(it, part));
            }
        }
        for (const Item& it : items_) {
            if (it.motionId != 0) motion_.Remember(it.motionId, *it.world, it.skin);
        }
        motion_.NextFrame();
    } else {
        motion_.Forget();
    }
    const size_t velocityEnd = cmds_.size();
    stats_.velocity = velocity;
    stats_.velocityDraws = velocityEnd - velocityFirst;

    // 草の束: カメラに映るものの物と、部品ごとの材質 (フレームの数値)。
    bundleCmds_.clear();
    for (const BundleDraw& b : f.bundles) {
        if (!b.mesh || !b.places || b.places->madeOn != gpu_ || b.mesh->indexCount == 0) continue;
        const uint32_t count = std::min(b.count, b.places->count);
        if (count == 0 || !BoxInFrustum(camera, WorldBounds(b.world, b.min, b.max))) continue;
        BundleCmd bc{&b, AddThing(b.world, b.color, {0, 0, 0, 0}), static_cast<uint32_t>(things_.size())};
        for (const MeshPart& part : b.mesh->parts) {
            DrawMaterial m = part.material >= 0 && static_cast<size_t>(part.material) < b.materials.size() ? b.materials[static_cast<size_t>(part.material)] : kWhite;
            if (m.alpha == AlphaMode::Blend) m.alpha = AlphaMode::Mask;  // (不透明のパスで描く: 切り抜きにする)
            AddMaterial(m);
            stats_.triangles += static_cast<size_t>(part.indexCount / 3) * count;
        }
        stats_.drawCalls += b.mesh->parts.size();
        ++stats_.bundles;
        stats_.bundlePlants += count;
        bundleCmds_.push_back(bc);
    }
    if (!bundleCmds_.empty() && !bundleCb_) {
        D3D11_BUFFER_DESC cd{};
        cd.ByteWidth = 64;  // (uint4 物と材質・float4 揺れ・float4 時間・float4 板)
        cd.Usage = D3D11_USAGE_DEFAULT;
        cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(device_->CreateBuffer(&cd, nullptr, &bundleCb_))) bundleCmds_.clear();
    }

    // CDLOD の地形: カメラに映るものの物と見た目 (フレームの数値) と、節の列。
    patchCmds_.clear();
    patchNodeList_.clear();
    for (const PatchDraw& p : f.patches) {
        if (!p.maps || p.maps->madeOn != gpu_ || !p.look || p.nodes.empty()) continue;
        if (!BoxInFrustum(camera, WorldBounds(p.world, p.min, p.max))) continue;
        PatchCmd pc{&p, AddThing(p.world, {1, 1, 1, 1}, {0, 0, 0, 0}), AddTerrain(*p.look), static_cast<uint32_t>(patchNodeList_.size()), 0, 0};
        for (const PatchNode& n : p.nodes) {
            if (n.quads >= static_cast<float>(kPatchQuads)) ++pc.full;
        }
        pc.half = static_cast<uint32_t>(p.nodes.size()) - pc.full;
        patchNodeList_.insert(patchNodeList_.end(), p.nodes.begin(), p.nodes.end());
        ++stats_.patches;
        stats_.patchNodes += p.nodes.size();
        stats_.triangles += (static_cast<size_t>(pc.full) * kPatchQuads * kPatchQuads + static_cast<size_t>(pc.half) * kPatchQuads * kPatchQuads / 4) * 2;
        stats_.drawCalls += (pc.full > 0 ? 1 : 0) + (pc.half > 0 ? 1 : 0);
        patchCmds_.push_back(pc);
    }
    if (!patchCmds_.empty()) {
        std::string why;
        if (!patchGrid_) patchGrid_ = Upload(PatchGridMesh(), &why);
        if (!patchCb_) {
            D3D11_BUFFER_DESC cd{};
            cd.ByteWidth = 48;  // (uint4 物と見た目と最初の節・float4 マスと高さ・float4 点の数と穴)
            cd.Usage = D3D11_USAGE_DEFAULT;
            cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            if (FAILED(device_->CreateBuffer(&cd, nullptr, &patchCb_))) patchCb_.Reset();
        }
        const size_t bytes = patchNodeList_.size() * sizeof(PatchNode);
        const bool grew = !patchNodes_ || patchNodesCapacity_ < bytes;
        bool ok = patchGrid_ && patchCb_ && EnsureDynamic(device_.Get(), patchNodes_, patchNodesCapacity_, bytes, D3D11_BIND_SHADER_RESOURCE);
        if (ok && (grew || !patchNodesView_)) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
            sv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            sv.Buffer.FirstElement = 0;
            sv.Buffer.NumElements = static_cast<UINT>(patchNodesCapacity_ / (sizeof(float) * 4));
            patchNodesView_.Reset();
            ok = SUCCEEDED(device_->CreateShaderResourceView(patchNodes_.Get(), &sv, &patchNodesView_));
        }
        if (!ok || !Fill(ctx, patchNodes_.Get(), patchNodeList_.data(), bytes)) patchCmds_.clear();
    }

    // フレームの数を一度に GPU へ送る。
    if (!UploadFrame(ctx)) return nullptr;
    // 地形の絵: 書き直した粗い絵の四角 (UpdateSubresource の箱)・区画の絵 (配列の 1 枚)・区画の表。
    auto sendMaps = [&](GpuTerrainMaps* m) {
        if (!m || m->madeOn != gpu_) return;
        for (const GpuTerrainMaps::Box& b : m->pending_) {
            const bool page = b.page != GpuTerrainMaps::kNoPage;
            const D3D11_BOX box{b.x, b.y, 0, b.x + b.width, b.y + b.height, 1};
            const UINT sub = page ? D3D11CalcSubresource(0, b.page, 1) : 0;
            const D3D11_BOX* where = page ? nullptr : &box;
            const Microsoft::WRL::ComPtr<ID3D11Texture2D>* tex = page ? m->pageTextures_ : m->textures_;
            if (!tex[0]) continue;
            ctx->UpdateSubresource(tex[0].Get(), sub, where, b.heights.data(), b.width * 2, 0);
            if (m->size.holes && tex[1]) ctx->UpdateSubresource(tex[1].Get(), sub, where, b.holes.data(), b.width, 0);
            ctx->UpdateSubresource(tex[2].Get(), sub, where, b.first.data(), b.width * 4, 0);
            ctx->UpdateSubresource(tex[3].Get(), sub, where, b.second.data(), b.width * 4, 0);
            ++(page ? stats_.terrainPages : stats_.terrainBoxes);
        }
        m->pending_.clear();
        if (m->tableDirty_ && m->table_) {
            ctx->UpdateSubresource(m->table_.Get(), 0, nullptr, m->tableData_.data(), std::max(m->chunksX, 1u) * 2, 0);
            m->tableDirty_ = false;
        }
    };
    for (const Item& it : items_) sendMaps(it.terrain ? it.terrain->maps.get() : nullptr);
    for (const PatchCmd& pc : patchCmds_) {
        sendMaps(const_cast<GpuTerrainMaps*>(pc.draw->maps));  // (送るのは Render: 描く側は書き直しを頼むだけ)
        sendMaps(pc.draw->look->maps.get());
    }
    if (!deformList_.empty()) {
        pass.emplace(kDeform);
        Deform(ctx);  // (骨の行列を送った後: Compute Shader も bones_ を読む)
        pass.emplace(kPrepare);
    }
    // 映り込み (Reflections.h): 空の環境マップを進める (空が変わったときだけ、1 フレームに 1 面)。描き先や状態を変えるので、
    // 絵のパスの状態を結ぶ前に。サムネイル (dt 0) は 6 面とぼかしをすぐ。
    const bool skyOn = f.sky && f.sky->program;
    ID3D11ShaderResourceView* skyClouds = skyOn ? UploadClouds(ctx, *f.sky) : nullptr;
    const uint64_t skyPrint = skyOn ? SkyPrint(*f.sky) : 0;
    {
        pass.emplace(kReflections);
        SkyFaceSource source;
        if (skyOn) {
            source.vs = f.sky->program->vs.Get();
            source.ps = f.sky->program->ps.Get();
            source.constantBuffer = s.skyFrame.Get();
            source.constants = f.sky->constants;
            source.constants.info[1] = eye.x, source.constants.info[2] = eye.y, source.constants.info[3] = eye.z;  // (SkyInput::eye)
            for (size_t k = 0; k < kSkyTextures; ++k) source.views[k] = f.sky->textures[k] ? f.sky->textures[k]->view.Get() : nullptr;
            source.views[kSkyCloudSlot] = skyClouds;
            source.samplers = {s.samplers[0].Get(), s.edgeSampler.Get()};
            source.fingerprint = skyPrint;
        }
        const float* a = lights.block.ambientSky;  // (環境光の 2 色: 強さを掛けたもの。Shade と同じ)
        const float* g = lights.block.ambientGround;
        const Color up{a[0], a[1], a[2], 1}, down{g[0], g[1], g[2], 1};
        reflections_.UpdateSky(device_.Get(), ctx, skyOn ? &source : nullptr, up, down, f.dt <= 0);
        stats_.reflectionFaces = reflections_.FacesDrawn();
        stats_.reflectionFilters = reflections_.Filtered();
        pass.reset();  // (中のレンダラーが自分のパスを数える)
        UpdateProbes(ctx, f, skyPrint);
        pass.emplace(kPrepare);
    }
    FrameConstants fc{};
    CopyMatrix(fc.viewProj, viewProj);
    fc.eye[0] = eye.x, fc.eye[1] = eye.y, fc.eye[2] = eye.z;
    fc.screen[0] = static_cast<float>(f.width), fc.screen[1] = static_cast<float>(f.height);
    if (f.fog.a > 0 && std::isfinite(f.fog.a)) {
        fc.fog[0] = f.fog.r, fc.fog[1] = f.fog.g, fc.fog[2] = f.fog.b, fc.fog[3] = std::min(f.fog.a, 10.f);
    }
    ctx->UpdateSubresource(s.lights.Get(), 0, nullptr, &lights.block, 0, 0);
    ctx->UpdateSubresource(s.shadows.Get(), 0, nullptr, &sc, 0, 0);
    ctx->UpdateSubresource(s.directionCb.Get(), 0, nullptr, &dm, 0, 0);
    if (f.surface) {
        float data[4 * kSurfaceData] = {};
        std::copy_n(f.surface->data.begin(), std::min<size_t>(f.surface->data.size(), std::size(data)), data);
        ctx->UpdateSubresource(s.surfaceCb.Get(), 0, nullptr, data, 0, 0);
    }
    const std::string_view surfaceCode = f.surface ? std::string_view(f.surface->code) : std::string_view();
    ID3D11PixelShader* meshPs = s.PsFor("MeshPS", surfaceCode);
    // 塗り分けのシェーダー (描く物があるフレームだけ。初めてのときに作る)。
    ID3D11PixelShader* terrainPs = stats_.terrainDraws > 0 ? s.PsFor("TerrainPS", surfaceCode) : nullptr;
    ID3D11PixelShader* patchPs = !patchCmds_.empty() ? s.PsFor("PatchPS", surfaceCode) : nullptr;
    ID3D11Buffer* frameCb = s.frame.Get();
    ID3D11Buffer* cbs[3] = {frameCb, s.lights.Get(), s.shadows.Get()};
    ctx->VSSetConstantBuffers(0, 1, &frameCb);
    ctx->PSSetConstantBuffers(0, 3, cbs);
    reflections_.Bind(ctx);  // (b10・t56・s5: Shade の映り込み)
    ID3D11ShaderResourceView* noSrvs[8] = {};
    ctx->PSSetShaderResources(0, 8, noSrvs);  // マップがまだ読む用に結びついているかもしれない: 先に書く
    ctx->PSSetShaderResources(8, 1, noSrvs);
    ctx->VSSetShaderResources(8, 1, noSrvs);  // (プラグインの描画が、そこで向きの地図を読んだかもしれない)
    ID3D11ShaderResourceView* thingsView = thingsView_.Get();
    ID3D11ShaderResourceView* bonesView = bones_.empty() ? nullptr : bonesView_.Get();  // (無いとき: 骨のある描画は全部 kNoBones)
    ctx->VSSetShaderResources(6, 1, &thingsView);
    ctx->PSSetShaderResources(6, 1, &thingsView);
    ctx->VSSetShaderResources(10, 1, &bonesView);
    ID3D11ShaderResourceView* deformedView = deformList_.empty() ? nullptr : deformedView_.Get();  // (DRAW.w: 動かした頂点)
    ctx->VSSetShaderResources(11, 1, &deformedView);
    ctx->IASetInputLayout(s.meshLayout.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    {
        const UINT stride = sizeof(uint32_t) * kDrawUints, offset = 0;
        ID3D11Buffer* db = drawsBuffer_.Get();
        ctx->IASetVertexBuffers(1, 1, &db, &stride, &offset);
    }
    const float factor[4] = {0, 0, 0, 0};
    ctx->OMSetBlendState(s.blend.Get(), factor, 0xFFFFFFFF);

    // 描画を実行する: メッシュは変わったときに、絵は変わったときに結ぶ。各描画はそのインスタンスを
    // 全部一度に描く。頂点シェーダーと入力レイアウトはメッシュに骨があるかで選ぶ (`plainVs` /
    // `skinnedVs` / `deformedVs` (Compute Shader で骨を掛けるとき): そのパスのもの)。
    const GpuMesh* bound = nullptr;
    const bool csSkinning = ComputeSkinning();
    bool terrainBound = false;  // 塗り分けの絵 (t12..) を結んだ (最後に外す)
    // 塗り分けの見た目の絵: 重み 2 枚 (粗い絵。区画の絵の配列と区画の表は t48..t50) と、層ごとの 色・金属 / ラフネス・法線・
    // 発光。層の絵はいつも繰り返し・滑らか (s1)、重みは端で止まる・線形 (s2)。
    auto bindTerrain = [&](const TerrainLook& look) {
        std::array<ID3D11ShaderResourceView*, kTerrainSlots> views{};
        ID3D11ShaderResourceView* pages[3] = {};
        if (look.maps && look.maps->madeOn == gpu_) {
            views[0] = look.maps->views_[2].Get();
            views[1] = look.maps->views_[3].Get();
            pages[0] = look.maps->pageViews_[2].Get();
            pages[1] = look.maps->pageViews_[3].Get();
            pages[2] = look.maps->tableView_.Get();
        }
        ctx->PSSetShaderResources(kTerrainPageSlot, 3, pages);
        auto view = [](const TextureRef& t) -> ID3D11ShaderResourceView* { return t ? t->view.Get() : nullptr; };
        for (uint32_t k = 0; k < std::min<uint32_t>(look.count, kTerrainLayers); ++k) {
            const DrawMaterial& m = look.layers[k];
            views[2 + k] = view(m.texture);
            views[2 + kTerrainLayers + k] = view(m.metalRough);
            views[2 + kTerrainLayers * 2 + k] = view(m.normal);
            views[2 + kTerrainLayers * 3 + k] = view(m.emission);
        }
        ctx->PSSetShaderResources(kTerrainFirstSlot, kTerrainSlots, views.data());
        ID3D11SamplerState* samplers[2] = {s.samplers[0].Get(), s.edgeSampler.Get()};
        ctx->PSSetSamplers(1, 2, samplers);
        terrainBound = true;
    };
    // solidOnly: 不透明の材質のものだけ (AO の深度。穴の開く材質・透ける材質は描かない)。
    // 材質のシェーダーの MeshPS (作れない: null。わけはコンソールに 1 回: MaterialPs は同じ組を 2 度作ろうとしない)。
    auto materialPs = [&](const MaterialProgram& program) -> ID3D11PixelShader* {
        std::string why;
        ID3D11PixelShader* ps = s.MaterialPs(program, surfaceCode, &why);
        if (!ps && !why.empty()) {
            std::replace(why.begin(), why.end(), '\n', ' ');
            log::Error("材質のシェーダーを作れません (その材質はシェーダーなしで描きます): {}", why);
        }
        return ps;
    };
    // 材質のシェーダーが読む秒 (b4) とサンプラー (s3 なめらか・s4 くっきり。どちらも繰り返し)。絵を描くパスの前に。
    auto bindMaterialFrame = [&] {
        ID3D11Buffer* mcb = s.materialFrame.Get();
        ctx->PSSetConstantBuffers(4, 1, &mcb);
        TextureSampling sharp;
        sharp.filter = asset::TextureFilter::Sharp;
        ID3D11SamplerState* ms[2] = {s.samplers[SamplerIndex(TextureSampling{})].Get(), s.samplers[SamplerIndex(sharp)].Get()};
        ctx->PSSetSamplers(3, 2, ms);
    };
    {
        const float mf[4] = {std::isfinite(f.time) ? f.time : 0.f, 0, 0, 0};
        ctx->UpdateSubresource(s.materialFrame.Get(), 0, nullptr, mf, 0, 0);
    }
    bool materialBound = false;  // 材質のシェーダーの絵 (t48..) を結んだ (最後に外す)
    auto run = [&](size_t first, size_t end, bool painted, ID3D11VertexShader* plainVs, ID3D11VertexShader* skinnedVs, ID3D11VertexShader* deformedVs,
                   bool solidOnly = false) {
        const DrawMaterial* pictures = nullptr;
        bool any = false;
        const TerrainLook* terrainNow = nullptr;
        ID3D11VertexShader* vsNow = nullptr;
        ID3D11PixelShader* psNow = painted ? meshPs : nullptr;  // (呼ぶ側が絵のパスの前に meshPs を結んでいる)
        for (size_t k = first; k < end; ++k) {
            const Cmd& cmd = cmds_[k];
            if (painted && cmd.terrain && !terrainPs) continue;  // (塗り分けのシェーダーが作れない: 描かない)
            if (solidOnly && !cmd.terrain && cmd.material && cmd.material->alpha != AlphaMode::Opaque) continue;
            const bool vsSkin = cmd.mesh->skinned && !csSkinning;  // (Compute Shader で掛けた物: 動かした頂点を読むだけ)
            ID3D11VertexShader* vs = !cmd.mesh->skinned ? plainVs : vsSkin ? skinnedVs : deformedVs;
            if (vs != vsNow) {
                ctx->VSSetShader(vs, nullptr, 0);
                ctx->IASetInputLayout(vsSkin ? s.skinnedLayout.Get() : s.meshLayout.Get());
                vsNow = vs;
            }
            if (cmd.mesh != bound) {
                BindMesh(ctx, cmd.mesh->vertices.Get(), cmd.mesh->indices.Get(), vsSkin ? cmd.mesh->skin.Get() : nullptr);
                bound = cmd.mesh;
            }
            if (painted && cmd.terrain) {
                if (cmd.terrain != terrainNow) {
                    if (!terrainNow) ctx->PSSetShader(terrainPs, nullptr, 0);
                    psNow = terrainPs;
                    bindTerrain(*cmd.terrain);
                    terrainNow = cmd.terrain;
                }
            } else if (painted && terrainNow) {  // (塗り分けの後のふつうの物: シェーダーと絵を戻す)
                ctx->PSSetShader(meshPs, nullptr, 0);
                psNow = meshPs;
                terrainNow = nullptr;
                any = false;
            }
            if (painted && !cmd.terrain && (!any || !SamePictures(pictures, cmd.material))) {
                const DrawMaterial& mat = cmd.material ? *cmd.material : kWhite;
                auto view = [](const GpuTexture* t) -> ID3D11ShaderResourceView* { return t ? t->view.Get() : nullptr; };
                ID3D11ShaderResourceView* views[4] = {view(mat.texture.get()), view(mat.metalRough.get()), view(mat.normal.get()),
                                                      view(mat.emission.get())};
                ctx->PSSetShaderResources(1, 4, views);
                // (色の絵が決める: フィルタと端の扱いは、画像の取り込みの設定)
                ID3D11SamplerState* sampler = s.samplers[mat.texture ? SamplerIndex(mat.texture->sampling) : 0].Get();
                ctx->PSSetSamplers(1, 1, &sampler);
                // 材質のシェーダー (MaterialShader.h): そのシェーダーと絵の欄。作れないシェーダー: エンジンの塗り。
                ID3D11PixelShader* want = mat.shader.program ? materialPs(*mat.shader.program) : nullptr;
                if (want) {
                    ID3D11ShaderResourceView* own[kMaterialShaderTextures];
                    for (size_t t = 0; t < kMaterialShaderTextures; ++t) own[t] = view(mat.shader.textures[t].get());
                    ctx->PSSetShaderResources(kMaterialShaderFirstSlot, kMaterialShaderTextures, own);
                    materialBound = true;
                }
                if (!want) want = meshPs;
                if (want != psNow) {
                    ctx->PSSetShader(want, nullptr, 0);
                    psNow = want;
                }
                pictures = cmd.material;
                any = true;
            }
            ctx->DrawIndexedInstanced(cmd.indexCount, cmd.instances, cmd.firstIndex, 0, cmd.slot);
        }
        // (材質のシェーダーで終わった: 後に描く物 - 草の束・プラグインの物 - のために、ふつうの MeshPS に戻す)
        if (painted && psNow != meshPs && psNow != terrainPs) ctx->PSSetShader(meshPs, nullptr, 0);
    };

    // CDLOD の地形: 格子 1 つを節ごとに (インスタンス)。頂点シェーダー (PatchVS) が高さの絵 (粗い絵 t46・区画の表 t50・区画の
    // 絵の配列 t51) と節の列 (t13) を読み、ピクセルシェーダー (PatchPS) が穴の絵 (t47・t52) で穴を捨てて塗り分ける。描く物
    // ごとの数は b8。
    // depthOnly: AO の深度だけ (色は塗らない。穴のある地形だけ PatchPS で穴を捨てる)。終わると PS は meshPs (depthOnly: なし)。
    auto drawPatches = [&](bool depthOnly) {
        if (patchCmds_.empty() || !patchPs) return;
        ctx->VSSetShader(s.patchVs.Get(), nullptr, 0);
        ctx->IASetInputLayout(s.meshLayout.Get());
        ID3D11Buffer* pcb = patchCb_.Get();
        ctx->VSSetConstantBuffers(8, 1, &pcb);
        ctx->PSSetConstantBuffers(8, 1, &pcb);
        ID3D11ShaderResourceView* nodesView = patchNodesView_.Get();
        ctx->VSSetShaderResources(13, 1, &nodesView);
        BindMesh(ctx, patchGrid_->vertices.Get(), patchGrid_->indices.Get(), nullptr);
        for (const PatchCmd& pc : patchCmds_) {
            const PatchDraw& p = *pc.draw;
            const GpuTerrainMaps& m = *p.maps;
            const bool paint = !depthOnly || m.size.holes;
            ctx->PSSetShader(paint ? patchPs : nullptr, nullptr, 0);
            if (paint) bindTerrain(*p.look);
            ID3D11ShaderResourceView* heightView = m.views_[0].Get();
            ID3D11ShaderResourceView* holeView = m.size.holes ? m.views_[1].Get() : nullptr;
            ID3D11ShaderResourceView* tableView = m.tableView_.Get();
            ID3D11ShaderResourceView* pageHeights = m.pageViews_[0].Get();
            ID3D11ShaderResourceView* pageHoles = m.size.holes ? m.pageViews_[1].Get() : nullptr;
            ctx->VSSetShaderResources(46, 1, &heightView);
            ctx->VSSetShaderResources(kTerrainPageSlot + 2, 1, &tableView);
            ctx->VSSetShaderResources(kTerrainPageSlot + 3, 1, &pageHeights);
            ctx->PSSetShaderResources(47, 1, &holeView);
            ctx->PSSetShaderResources(kTerrainPageSlot + 4, 1, &pageHoles);
            const float paged = m.size.pages > 0 ? 1.f : 0.f;
            const float range = std::isfinite(p.high - p.low) ? p.high - p.low : 0.f;
            for (const bool full : {true, false}) {
                const uint32_t count = full ? pc.full : pc.half;
                if (count == 0) continue;
                struct {
                    uint32_t draw[4];
                    float grid[4];
                    float size[4];
                } cb{{pc.thing, pc.look, pc.first + (full ? 0 : pc.full), 0},
                     {p.cell, p.low, range, paged},
                     {static_cast<float>(m.size.width), static_cast<float>(m.size.height), m.size.holes ? 1.f : 0.f, static_cast<float>(m.size.stride)}};
                ctx->UpdateSubresource(pcb, 0, nullptr, &cb, 0, 0);
                const MeshPart& part = patchGrid_->parts[full ? 0 : 1];
                ctx->DrawIndexedInstanced(part.indexCount, count, part.firstIndex, 0, 0);
            }
        }
        ID3D11ShaderResourceView* none = nullptr;
        ctx->VSSetShaderResources(13, 1, &none);
        ctx->VSSetShaderResources(46, 1, &none);
        ctx->PSSetShaderResources(47, 1, &none);
        ID3D11ShaderResourceView* nones[2] = {};
        ctx->VSSetShaderResources(kTerrainPageSlot + 2, 2, nones);
        ctx->PSSetShaderResources(kTerrainPageSlot + 4, 1, nones);
        ctx->VSSetShader(s.meshVs.Get(), nullptr, 0);
        ctx->PSSetShader(depthOnly ? nullptr : meshPs, nullptr, 0);
        bound = nullptr;
    };
    // 草の束ごとの数 (b7) を部品 `k` のものにする。`before`: 前のフレームの時間 (速度の絵の BundleVelocityVS。ほかは読まない)。
    auto bundleConstants = [&](const BundleCmd& bc, size_t k, float before) {
        const BundleDraw& b = *bc.draw;
        struct {
            uint32_t draw[4];
            float sway[4];
            float time[4];
            float board[4];
        } cb{{bc.thing, bc.firstMaterial + static_cast<uint32_t>(k) * kMaterialFloat4s, 0, 0},
             {b.sway.x, b.swaySpeed, b.sway.y, std::max(b.swayTop, 1e-3f)},
             {std::isfinite(b.time) ? b.time : 0.f, before, 0, 0},
             {b.board.radius, b.board.bottom, b.board.top, static_cast<float>(std::min(b.boardDirections, 16u))}};
        ctx->UpdateSubresource(bundleCb_.Get(), 0, nullptr, &cb, 0, 0);
    };
    // 草の束: 置き場所の列を頂点シェーダー (BundleVS) が読む。物と材質の場所は束ごとの数 (b7)。
    // solidOnly: AO の深度だけ (不透明の材質の部分だけ。草の板・遠い木の板のような穴の開く材質は描かない: run と同じ)。
    auto drawBundles = [&](bool solidOnly) {
        if (bundleCmds_.empty()) return;
        if (!solidOnly && terrainBound) {  // (塗り分けの後: ふつうのシェーダーに戻す)
            ctx->PSSetShader(meshPs, nullptr, 0);
        }
        ctx->VSSetShader(s.bundleVs.Get(), nullptr, 0);
        ctx->IASetInputLayout(s.meshLayout.Get());
        ID3D11Buffer* bcb = bundleCb_.Get();
        ctx->VSSetConstantBuffers(7, 1, &bcb);
        for (const BundleCmd& bc : bundleCmds_) {
            const BundleDraw& b = *bc.draw;
            ID3D11ShaderResourceView* placesView = b.places->view_.Get();
            ctx->VSSetShaderResources(12, 1, &placesView);
            BindMesh(ctx, b.mesh->vertices.Get(), b.mesh->indices.Get(), nullptr);
            for (size_t k = 0; k < b.mesh->parts.size(); ++k) {
                const MeshPart& part = b.mesh->parts[k];
                const DrawMaterial& mat = part.material >= 0 && static_cast<size_t>(part.material) < b.materials.size() ? b.materials[static_cast<size_t>(part.material)] : kWhite;
                if (solidOnly && mat.alpha != AlphaMode::Opaque) continue;
                bundleConstants(bc, k, 0.f);
                if (!solidOnly) {
                    auto view = [](const GpuTexture* t) -> ID3D11ShaderResourceView* { return t ? t->view.Get() : nullptr; };
                    ID3D11ShaderResourceView* views[4] = {view(mat.texture.get()), view(mat.metalRough.get()), view(mat.normal.get()), view(mat.emission.get())};
                    ctx->PSSetShaderResources(1, 4, views);
                    ID3D11SamplerState* sampler = s.samplers[mat.texture ? SamplerIndex(mat.texture->sampling) : 0].Get();
                    ctx->PSSetSamplers(1, 1, &sampler);
                }
                ctx->DrawIndexedInstanced(part.indexCount, std::min(b.count, b.places->count), part.firstIndex, 0, 0);
            }
        }
        ID3D11ShaderResourceView* none = nullptr;
        ctx->VSSetShaderResources(12, 1, &none);
        bound = nullptr;
    };

    // アニメ塗りの輪郭線 (Toon.h: 裏返しの殻): 不透明のパスの物のうち、線のある材質の部品をもう 1 度 (同じ描画の番号: 物・材質・骨)。
    // 平均の法線はスロット 3 (無いメッシュは頂点バッファの法線の所を結ぶ)。色の絵は切り抜きの穴のため。終わると MeshVS / MeshPS。
    auto drawOutlines = [&] {
        auto wants = [](const Cmd& cmd) { return !cmd.terrain && cmd.material && cmd.material->toon.HasOutline() && cmd.material->alpha != AlphaMode::Blend; };
        if (std::none_of(cmds_.begin() + static_cast<std::ptrdiff_t>(opaqueFirst), cmds_.begin() + static_cast<std::ptrdiff_t>(opaqueEnd), wants)) return;
        ctx->PSSetShader(s.outlinePs.Get(), nullptr, 0);
        ID3D11VertexShader* vsNow = nullptr;
        const DrawMaterial* pictures = nullptr;
        bound = nullptr;
        for (size_t k = opaqueFirst; k < opaqueEnd; ++k) {
            const Cmd& cmd = cmds_[k];
            if (!wants(cmd)) continue;
            const bool vsSkin = cmd.mesh->skinned && !csSkinning;
            ID3D11VertexShader* vs = !cmd.mesh->skinned ? s.outlineVs.Get() : vsSkin ? s.skinnedOutlineVs.Get() : s.deformedOutlineVs.Get();
            if (vs != vsNow) {
                ctx->VSSetShader(vs, nullptr, 0);
                ctx->IASetInputLayout(vsSkin ? s.skinnedOutlineLayout.Get() : s.outlineLayout.Get());
                vsNow = vs;
            }
            if (cmd.mesh != bound) {
                BindMesh(ctx, cmd.mesh->vertices.Get(), cmd.mesh->indices.Get(), vsSkin ? cmd.mesh->skin.Get() : nullptr);
                ID3D11Buffer* normals = cmd.mesh->outline ? cmd.mesh->outline.Get() : cmd.mesh->vertices.Get();
                const UINT stride = cmd.mesh->outline ? static_cast<UINT>(sizeof(Vec3)) : static_cast<UINT>(sizeof(MeshVertex));
                const UINT offset = cmd.mesh->outline ? 0u : static_cast<UINT>(offsetof(MeshVertex, normal));
                ctx->IASetVertexBuffers(3, 1, &normals, &stride, &offset);
                bound = cmd.mesh;
            }
            if (cmd.material != pictures) {
                ID3D11ShaderResourceView* view = cmd.material->texture ? cmd.material->texture->view.Get() : nullptr;
                ctx->PSSetShaderResources(1, 1, &view);
                ID3D11SamplerState* sampler = s.samplers[cmd.material->texture ? SamplerIndex(cmd.material->texture->sampling) : 0].Get();
                ctx->PSSetSamplers(1, 1, &sampler);
                pictures = cmd.material;
            }
            ctx->DrawIndexedInstanced(cmd.indexCount, cmd.instances, cmd.firstIndex, 0, cmd.slot);
            ++stats_.outlineDraws;
        }
        ID3D11Buffer* none = nullptr;
        const UINT zero = 0;
        ctx->IASetVertexBuffers(3, 1, &none, &zero, &zero);
        ctx->VSSetShader(s.meshVs.Get(), nullptr, 0);
        ctx->IASetInputLayout(s.meshLayout.Get());
        ctx->PSSetShader(meshPs, nullptr, 0);
        bound = nullptr;
    };

    // 1. 変わったシャドウマップ: まず保持した層 (動かないもの)、次に各マップのタイルを - 消して
    // (深度 1) 丸ごと描く、または層から敷き戻して、その上に動くものを描く。
    if (!layers.empty() || !work.empty()) {
        pass.emplace(kShadows);
        ctx->RSSetState(s.shadowRaster.Get());
        ctx->PSSetShader(nullptr, nullptr, 0);  // 深度だけ
        ID3D11DepthStencilView* target = nullptr;
        auto begin = [&](ID3D11DepthStencilView* dsv, const MapWork& w) {
            if (dsv != target) {
                ctx->OMSetRenderTargets(0, nullptr, dsv);
                target = dsv;
            }
            const float size = static_cast<float>(w.maps->size);
            const D3D11_VIEWPORT svp{static_cast<float>(w.tile % w.maps->cols) * size, static_cast<float>(w.tile / w.maps->cols) * size, size, size, 0, 1};
            ctx->RSSetViewports(1, &svp);
        };
        auto clearTile = [&] {
            ctx->OMSetDepthStencilState(s.depthClear.Get(), 0);
            ctx->VSSetShader(s.clearVs.Get(), nullptr, 0);
            ctx->Draw(3, 0);
            ctx->OMSetDepthStencilState(s.depth.Get(), 0);
        };
        auto drawCasters = [&](const MapWork& w) {
            CopyMatrix(fc.lightViewProj, w.viewProj);
            ctx->UpdateSubresource(frameCb, 0, nullptr, &fc, 0, 0);
            run(w.first, w.end, false, s.shadowVs.Get(), s.skinnedShadowVs.Get(), s.deformedShadowVs.Get());
        };
        // (向きの地図は別の区切りで測る: 天候の重さ)
        uint32_t passNow = kShadows;
        const auto passFor = [&](const MapWork& w) {
            const uint32_t want = w.maps == &ownMaps_->direction ? kDirectionMapsPass : kShadows;
            if (want != passNow) {
                pass.emplace(want);
                passNow = want;
            }
        };
        for (const MapWork& w : layers) {
            passFor(w);
            begin(w.maps->layerDsv.Get(), w);
            clearTile();
            drawCasters(w);
        }
        for (const MapWork& w : work) {
            passFor(w);
            begin(w.maps->dsv.Get(), w);
            if (w.mode == MapMode::OverLayer) {
                // 層の深度をそのまま (CopyDepthPS)、その上に動くものを描く。(テクスチャー全体はコピーできない:
                // ほかのマップのタイルも中にあるため。)
                ID3D11ShaderResourceView* layer = w.maps->layerSrv.Get();
                ctx->RSSetState(s.raster.Get());  // コピーした深度には深度バイアスを掛けない
                ctx->OMSetDepthStencilState(s.depthClear.Get(), 0);
                ctx->VSSetShader(s.clearVs.Get(), nullptr, 0);
                ctx->PSSetShader(s.copyPs.Get(), nullptr, 0);
                ctx->PSSetShaderResources(7, 1, &layer);
                ctx->Draw(3, 0);
                ctx->PSSetShaderResources(7, 1, noSrvs);
                ctx->PSSetShader(nullptr, nullptr, 0);
                ctx->RSSetState(s.shadowRaster.Get());
                ctx->OMSetDepthStencilState(s.depth.Get(), 0);
            } else {
                clearTile();
            }
            drawCasters(w);
        }
    }
    // 今描いたタイルは、計画したものを持っている。
    for (const Holds& h : holds) (*h.of)[h.tile] = h.value;
    ctx->UpdateSubresource(frameCb, 0, nullptr, &fc, 0, 0);

    // 1-1. 描き直した向きの地図のタイルの「まわりが開いている割合」を焼く (RenderFrame::mapReach。同じ中身のタイルは前のまま)。
    if (reachBaked) {
        OwnMaps& own = *ownMaps_;
        bool started = false;
        for (uint32_t k = 0; k < mapCount; ++k) {
            if ((f.mapReach.maps >> k & 1u) == 0 || (own.reachHolds[k] == coverMaps.holds[k] && coverMaps.holds[k] != 0)) continue;
            if (!started) {
                pass.emplace(kReachPass);
                ctx->OMSetRenderTargets(0, nullptr, nullptr);  // (地図の深度を読む: 書き先から外す)
                ID3D11ShaderResourceView* depth = coverMaps.srv.Get();
                ID3D11UnorderedAccessView* uav = own.reachUav.Get();
                ID3D11Buffer* cb = reachCb_.Get();
                ctx->CSSetShader(reachCs_.Get(), nullptr, 0);
                ctx->CSSetShaderResources(0, 1, &depth);
                ctx->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
                ctx->CSSetConstantBuffers(0, 1, &cb);
                started = true;
            }
            ReachBakeConstants rc{};
            rc.bake[0] = f.mapReach.radius / kCoverTexel;
            rc.bake[1] = f.mapReach.soft;
            rc.bake[2] = dm.info[k][3];
            rc.bake[3] = static_cast<float>(coverMaps.size);
            rc.tile[0] = static_cast<int32_t>(dm.info[k][1]);
            rc.tile[1] = static_cast<int32_t>(dm.info[k][2]);
            rc.tile[2] = reachKeys[k][0];
            rc.tile[3] = reachKeys[k][1];
            rc.slope[0] = kMapSlopeBias;
            rc.slope[1] = 2.f / dm.info[k][3];  // (多くて 2 m: 両隣とも段の縁でも大きく戻しすぎない)
            rc.slope[2] = kMapReachBand / dm.info[k][3];
            rc.flat[0] = reachFlat[k][0];
            rc.flat[1] = reachFlat[k][1];
            ctx->UpdateSubresource(reachCb_.Get(), 0, nullptr, &rc, 0, 0);
            ctx->Dispatch((coverMaps.size + 7) / 8, (coverMaps.size + 7) / 8, 1);
            own.reachHolds[k] = coverMaps.holds[k];
            ++stats_.reachBaked;
        }
        if (started) {
            ID3D11ShaderResourceView* noSrv = nullptr;
            ID3D11UnorderedAccessView* noUav = nullptr;
            ctx->CSSetShaderResources(0, 1, &noSrv);
            ctx->CSSetUnorderedAccessViews(0, 1, &noUav, nullptr);
            ctx->CSSetShader(nullptr, nullptr, 0);
        }
    }

    // 1-1b. 向きの地図の覚え (RenderFrame::mapMemory)。
    bool remembers = false;
    if (directionMaps && f.mapMemory.on && memoryCs_) {
        pass.emplace(kMemoryPass);
        remembers = StepMapMemory(ctx, f, mapCount, dm.viewProj, reinterpret_cast<const int32_t(*)[2]>(reachKeys.data()));
    } else if (ownMaps_) {
        ownMaps_->memoryTiles.clear();  // (覚えない間に変わった物は分からない)
    }

    // 1-2. AO (仕上げの「すき間の影」。AmbientOcclusion.h): 不透明な物の深度だけを先に 1 サンプルの絵へ描き、半分の大きさの
    // AO を作る。モデルと地形のシェーダーが t9 で読み、環境光にだけ掛ける。
    ID3D11ShaderResourceView* aoView = nullptr;
    if (f.post && f.post->ao && f.post->aoIntensity > 0 && (opaqueEnd > opaqueFirst || !patchCmds_.empty() || !bundleCmds_.empty())) {
        pass.emplace(kAo);
        std::string why;
        if (ao_.BeginDepth(device_.Get(), ctx, f.width, f.height, &why)) {
            ctx->RSSetState(s.raster.Get());
            ctx->OMSetDepthStencilState(s.depth.Get(), 0);
            ctx->PSSetShader(nullptr, nullptr, 0);  // 深度だけ
            run(opaqueFirst, opaqueEnd, false, s.meshVs.Get(), s.skinnedMeshVs.Get(), s.deformedMeshVs.Get(), true);
            // 地形 (CDLOD) と草木の束も (無いと、地形に AO が掛からず、地形の上に立つ物の根元も暗くならない)
            drawPatches(true);
            drawBundles(true);
            AmbientOcclusion::Input ai;
            ai.projection = f.projection;
            ai.radius = f.post->aoRadius;
            ai.intensity = f.post->aoIntensity;
            aoView = ao_.Compute(device_.Get(), ctx, ai, &why);
            stats_.ao = aoView != nullptr;
        }
        if (!aoView && !aoWarned_) {
            log::Warn("AO (すき間の影) を作れません (AO なしで描きます): {}", why);
            aoWarned_ = true;
        }
        // (こちらのものを戻す: AO は入力レイアウト・PS の b0・混ぜ方を変えた。混ぜ方を戻さないと、床の影 (FloorPS: 色は影の色、
        // 透けぐあいはアルファ) が混ぜずに塗られ、y = 0 より低い地形が影の色 (黒) で埋まった。透けるものも透けなかった)
        ctx->IASetInputLayout(s.meshLayout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->PSSetConstantBuffers(0, 3, cbs);
        ctx->OMSetBlendState(s.blend.Get(), factor, 0xFFFFFFFF);
        if (aoView) {
            fc.ao[0] = 1;
            fc.ao[1] = static_cast<float>(ao_.AoWidth());
            fc.ao[2] = static_cast<float>(ao_.AoHeight());
            ctx->UpdateSubresource(frameCb, 0, nullptr, &fc, 0, 0);
        }
    }

    // 2. 絵。
    pass.emplace(kSky);
    // 場面は HDR の絵に、線形の光で (仕上げが 8 ビットの rtv_ にする)。
    ID3D11RenderTargetView* rtv = hdrRtv_.Get();
    ctx->OMSetRenderTargets(1, &rtv, dsv_.Get());
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(f.width), static_cast<float>(f.height), 0, 1};
    ctx->RSSetViewports(1, &vp);
    // (クリア色は画面の色: 線形の光にする。a < 1: 何かの上に重ねる絵 - サムネイル)
    float clear[4] = {ScreenToLinear(f.clear.r), ScreenToLinear(f.clear.g), ScreenToLinear(f.clear.b), f.clear.a};
    // 空が無い (背景の色) ときの霧: 背景は無限に遠いので霧の色そのもの (遠い物が霧の色へ消えるのと同じ式の果て)。
    // しないと、霧で灰色になった地形の上に背景の色が残り、木や丘の形に切り抜かれて見えた (2026-12-07)。
    if (!(f.sky && f.sky->program) && fc.fog[3] > 0) clear[0] = fc.fog[0], clear[1] = fc.fog[1], clear[2] = fc.fog[2];
    ctx->ClearRenderTargetView(rtv, clear);
    ctx->ClearDepthStencilView(dsv_.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.f, 0);
    ctx->RSSetState(s.raster.Get());
    // 空は、すべての後ろ: 絵の上に三角形 1 つ、深度テストはオフ (何も書かない)。
    if (skyOn) {
        SkyConstants skyK = f.sky->constants;
        skyK.info[1] = eye.x, skyK.info[2] = eye.y, skyK.info[3] = eye.z;  // (SkyInput::eye)
        Mat4 turn = f.view;  // カメラの回転だけ: 空は無限に遠い
        turn.m[3][0] = turn.m[3][1] = turn.m[3][2] = 0;
        if (const auto inv = Inverse(f.projection * turn)) {
            CopyMatrix(skyK.invViewProj, *inv);
            ctx->UpdateSubresource(s.skyFrame.Get(), 0, nullptr, &skyK, 0, 0);
            ID3D11Buffer* skyCb = s.skyFrame.Get();
            ctx->PSSetConstantBuffers(3, 1, &skyCb);
            ID3D11ShaderResourceView* views[kSkyTextures] = {};
            for (size_t k = 0; k < kSkyTextures; ++k) views[k] = f.sky->textures[k] ? f.sky->textures[k]->view.Get() : nullptr;
            ctx->PSSetShaderResources(0, static_cast<UINT>(kSkyTextures), views);
            ID3D11ShaderResourceView* cloudView = skyClouds;  // (雲の地図 t6: 映り込みのところで送った)
            ctx->PSSetShaderResources(kSkyCloudSlot, 1, &cloudView);
            ID3D11SamplerState* samplers[2] = {s.samplers[0].Get(), s.edgeSampler.Get()};
            ctx->PSSetSamplers(1, 2, samplers);
            ctx->OMSetDepthStencilState(s.depthOff.Get(), 0);
            ctx->VSSetShader(f.sky->program->vs.Get(), nullptr, 0);
            ctx->PSSetShader(f.sky->program->ps.Get(), nullptr, 0);
            ctx->Draw(3, 0);
            ctx->PSSetShaderResources(0, static_cast<UINT>(kSkyTextures) + 1, noSrvs);  // (と雲の地図)
            // 雲の地図は t6 (モデルの things と同じ番号): 外したので、モデルのものを結び直す
            // (しないと、空がある絵ではモデルが things を読めず、1 つも出ない)。
            ctx->PSSetShaderResources(6, 1, &thingsView);
        }
    }
    ctx->OMSetDepthStencilState(s.depth.Get(), 0);
    pass.emplace(kOpaque);
    if (shadows) {
        ID3D11ShaderResourceView* sunSrv = s.sun.srv.Get();
        ID3D11ShaderResourceView* localSrv = s.local.srv.Get();
        ID3D11SamplerState* sampler = s.shadowSampler.Get();
        ctx->PSSetShaderResources(0, 1, &sunSrv);
        ctx->PSSetShaderResources(5, 1, &localSrv);
        ctx->PSSetSamplers(0, 1, &sampler);
    }
    // 向きの地図 (b6、t8) と、プラグインの面の数 (b5): モデルと、プラグインが描くもの用。
    ID3D11ShaderResourceView* mapsSrv = directionMaps ? ownMaps_->direction.srv.Get() : nullptr;
    ID3D11Buffer* extraCbs[2] = {s.surfaceCb.Get(), s.directionCb.Get()};
    ctx->PSSetShaderResources(8, 1, &mapsSrv);
    ID3D11ShaderResourceView* reachSrv = reachBaked ? ownMaps_->reachSrv.Get() : nullptr;
    ctx->PSSetShaderResources(kDirectionReachSlot, 1, &reachSrv);  // (焼いた割合: MapReach。無い: 外す - dm.reach[2] が 0)
    ID3D11ShaderResourceView* memorySrv = remembers ? ownMaps_->memory.srv.Get() : nullptr;
    ctx->PSSetShaderResources(kDirectionMemorySlot, 1, &memorySrv);
    ctx->PSSetConstantBuffers(5, 2, extraCbs);
    ID3D11ShaderResourceView* surfaceSrv = f.surface ? f.surface->texture : nullptr;
    ctx->PSSetShaderResources(10, 1, &surfaceSrv);  // (面の手の絵。無い: 外す)
    ctx->PSSetShaderResources(9, 1, &aoView);  // (無い: 外す。frame の ao.x が 0)
    ctx->PSSetShader(meshPs, nullptr, 0);
    bindMaterialFrame();
    run(opaqueFirst, opaqueEnd, true, s.meshVs.Get(), s.skinnedMeshVs.Get(), s.deformedMeshVs.Get());
    drawPatches(false);
    drawBundles(false);
    drawOutlines();
    const std::span<const uint64_t> mapStamps = directionMaps ? std::span<const uint64_t>(ownMaps_->direction.holds).first(mapCount) : std::span<const uint64_t>{};
    // プラグインが固い物として描くもの (RenderFrame::solids: 天候の雪)。モデルと同じに光を当てる。
    // その後、こちらのものをもう一度設定する。
    if (!f.solids.empty()) {
        pass.emplace(kSolids);
        const ExtraDrawContext ec{ctx, f.view, f.projection, eye, f.width, f.height, nullptr, samples_, s.directionCb.Get(), mapsSrv, mapStamps};
        for (const ExtraDraw& draw : f.solids) {
            if (draw) draw(ec);
        }
        ctx->OMSetRenderTargets(1, hdrRtv_.GetAddressOf(), dsv_.Get());
        ctx->OMSetBlendState(s.blend.Get(), factor, 0xFFFFFFFF);
        ctx->OMSetDepthStencilState(s.depth.Get(), 0);
        ctx->RSSetState(s.raster.Get());
        ctx->VSSetConstantBuffers(0, 1, &frameCb);
        ctx->PSSetConstantBuffers(0, 3, cbs);
        ctx->GSSetShader(nullptr, nullptr, 0);
        ctx->IASetInputLayout(s.meshLayout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        {
            const UINT stride = sizeof(uint32_t) * kDrawUints, offset = 0;
            ID3D11Buffer* db = drawsBuffer_.Get();
            ctx->IASetVertexBuffers(1, 1, &db, &stride, &offset);
        }
        ctx->VSSetShaderResources(6, 1, &thingsView);
        ctx->PSSetShaderResources(6, 1, &thingsView);
        ctx->VSSetShaderResources(10, 1, &bonesView);
        ctx->VSSetShaderResources(11, 1, &deformedView);
        ctx->PSSetShaderResources(9, 1, &aoView);
        ctx->PSSetShader(meshPs, nullptr, 0);
        bound = nullptr;
    }
    // 床の影: 透けて、すでに描いたものの上に (深度テストは、ものの後ろの床をやはり隠す)、深度は
    // 書かない (グリッドが床の上にある)。
    if (floorEnd > opaqueEnd) {
        ctx->OMSetDepthStencilState(s.depthNoWrite.Get(), 0);
        ctx->RSSetState(s.floorRaster.Get());  // 少し奥へ: 床と同じ高さの物 (平面) があれば、その物の影だけが見える
        ctx->PSSetShader(s.floorPs.Get(), nullptr, 0);
        run(opaqueEnd, floorEnd, false, s.meshVs.Get(), s.skinnedMeshVs.Get(), s.deformedMeshVs.Get());
        ctx->RSSetState(s.raster.Get());
        ctx->OMSetDepthStencilState(s.depth.Get(), 0);
    }

    // 3. 透けるもの: ほかのすべての上に、深度は書かない (ほかの透けるパーツの後ろにあるものも、
    // それを通して見える)。
    pass.emplace(kSeeThrough);
    if (seeThroughEnd > floorEnd) {
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->OMSetDepthStencilState(s.depthNoWrite.Get(), 0);
        ctx->PSSetShader(meshPs, nullptr, 0);
        bindMaterialFrame();  // (プラグインの固い物が変えたかもしれない)
        run(floorEnd, seeThroughEnd, true, s.meshVs.Get(), s.skinnedMeshVs.Get(), s.deformedMeshVs.Get());
        ctx->OMSetDepthStencilState(s.depth.Get(), 0);
    }

    // 3-2. プラグインが自分で描くもの (パーティクル: 透けて、深度テストをし、深度は書かない)。
    // その後、こちらのものを線用にもう一度設定する。
    if (!f.extras.empty()) {
        pass.emplace(kExtras);
        ctx->OMSetDepthStencilState(s.depthNoWrite.Get(), 0);
        const ExtraDrawContext ec{ctx, f.view, f.projection, eye, f.width, f.height, depthSrv_.Get(), samples_, s.directionCb.Get(), mapsSrv, mapStamps};
        for (const ExtraDraw& draw : f.extras) {
            if (draw) draw(ec);
        }
        ctx->OMSetRenderTargets(1, hdrRtv_.GetAddressOf(), dsv_.Get());
        ctx->OMSetBlendState(s.blend.Get(), factor, 0xFFFFFFFF);
        ctx->OMSetDepthStencilState(s.depth.Get(), 0);
        ctx->RSSetState(s.raster.Get());
        ctx->VSSetConstantBuffers(0, 1, &frameCb);
        ctx->PSSetConstantBuffers(0, 3, cbs);
        ctx->GSSetShader(nullptr, nullptr, 0);
        bound = nullptr;
    }

    // こちらのものは何も結んだまま残らない (次に Direct2D が絵を描く・外のレンダラーが続きを描く)。
    auto unbindAll = [&] {
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->PSSetShaderResources(0, 8, noSrvs);
        ctx->PSSetShaderResources(8, 2, noSrvs);  // (と AO の絵 t9)
        ctx->PSSetShaderResources(10, 1, noSrvs);
        ctx->PSSetShaderResources(kDirectionReachSlot, 1, noSrvs);
        ctx->PSSetShaderResources(kDirectionMemorySlot, 1, noSrvs);
        if (materialBound) ctx->PSSetShaderResources(kMaterialShaderFirstSlot, kMaterialShaderTextures, noSrvs);
        if (terrainBound) {
            const std::array<ID3D11ShaderResourceView*, kTerrainSlots> none{};
            ctx->PSSetShaderResources(kTerrainFirstSlot, kTerrainSlots, none.data());
            ID3D11ShaderResourceView* pages[5] = {};
            ctx->PSSetShaderResources(kTerrainPageSlot, 5, pages);
        }
        ctx->VSSetShaderResources(6, 1, noSrvs);
        ID3D11Buffer* noCbs[7] = {};
        ctx->PSSetConstantBuffers(0, 7, noCbs);
        ctx->VSSetShaderResources(8, 1, noSrvs);
        ctx->VSSetShaderResources(10, 1, noSrvs);
        ID3D11Buffer* noVb[2] = {};
        const UINT zero[2] = {};
        ctx->IASetVertexBuffers(1, 2, noVb, zero, zero);
        Reflections::Unbind(ctx);
    };
    // プローブを撮る中のレンダラー: HDR の場面の絵で終わる (仕上げ・線は無い)。
    if (f.hdrOnly) {
        pass.reset();
        unbindAll();
        return hdr_.Get();
    }

    // 3-3. 速度の絵 (Velocity.h): 仕上げがカメラの動きを絵全体に書き、動いた物と揺れる草の束をもう 1 度描いて上書きする
    // (場面の深度で、同じ所だけ)。仕上げ (TAA・動きのブレ) が読む。
    if (velocity) {
        pass.emplace(kVelocity);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->PSSetShaderResources(0, 8, noSrvs);
        PostEffects::Input vin;
        vin.samples = samples_;
        vin.width = f.width;
        vin.height = f.height;
        vin.settings = f.post;
        vin.dt = f.dt;
        vin.depthView = depthSrv_.Get();
        vin.projection = f.projection;
        vin.view = f.view;
        vin.cleanProjection = frame.projection;
        std::string why;
        ID3D11RenderTargetView* velocityTarget = post_.BeginVelocity(device_.Get(), ctx, vin, &why);
        bundleTimesNow_.clear();
        const bool objects = velocityEnd > velocityFirst || !bundleCmds_.empty();
        if (velocityTarget && objects && s.EnsureVelocity(&why)) {
            ctx->OMSetRenderTargets(1, &velocityTarget, dsv_.Get());
            ctx->RSSetViewports(1, &vp);
            ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
            ctx->OMSetDepthStencilState(s.depthNoWrite.Get(), 0);
            ctx->RSSetState(s.velocityRaster.Get());
            VelocityConstants vc{};
            const Mat4 now = frame.projection * frame.view;
            CopyMatrix(vc.now, now);
            CopyMatrix(vc.before, post_.PreviousViewProj() ? *post_.PreviousViewProj() : now);
            ctx->UpdateSubresource(s.velocityCb.Get(), 0, nullptr, &vc, 0, 0);
            ID3D11Buffer* vcb = s.velocityCb.Get();
            ctx->VSSetConstantBuffers(9, 1, &vcb);
            ctx->VSSetConstantBuffers(0, 1, &frameCb);
            ctx->GSSetShader(nullptr, nullptr, 0);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            {
                const UINT stride = sizeof(uint32_t) * kDrawUints, offset = 0;
                ID3D11Buffer* db = drawsBuffer_.Get();
                ctx->IASetVertexBuffers(1, 1, &db, &stride, &offset);
            }
            ctx->VSSetShaderResources(6, 1, &thingsView);
            ctx->PSSetShaderResources(6, 1, &thingsView);
            ID3D11ShaderResourceView* velocityBones = bones_.empty() ? nullptr : bonesView_.Get();
            ctx->VSSetShaderResources(10, 1, &velocityBones);
            ctx->VSSetShaderResources(11, 1, &deformedView);
            ctx->PSSetShader(s.velocityPs.Get(), nullptr, 0);
            // マスクの材質: 色の絵のアルファで穴を開ける (絵のパスと同じ所)。
            auto bindMask = [&](const DrawMaterial& mat) {
                ID3D11ShaderResourceView* base = mat.texture ? mat.texture->view.Get() : nullptr;
                ctx->PSSetShaderResources(1, 1, &base);
                ID3D11SamplerState* sampler = s.samplers[mat.texture ? SamplerIndex(mat.texture->sampling) : 0].Get();
                ctx->PSSetSamplers(1, 1, &sampler);
            };
            ID3D11VertexShader* vsNow = nullptr;
            bound = nullptr;
            for (size_t k = velocityFirst; k < velocityEnd; ++k) {
                const Cmd& cmd = cmds_[k];
                const bool skinned = cmd.mesh->skinned;  // (骨の頂点とウェイトを読む: 前の骨で動かした差)
                ID3D11VertexShader* vs = skinned ? s.skinnedVelocityVs.Get() : s.velocityVs.Get();
                if (vs != vsNow) {
                    ctx->VSSetShader(vs, nullptr, 0);
                    ctx->IASetInputLayout(skinned ? s.skinnedLayout.Get() : s.meshLayout.Get());
                    vsNow = vs;
                }
                if (cmd.mesh != bound) {
                    BindMesh(ctx, cmd.mesh->vertices.Get(), cmd.mesh->indices.Get(), skinned ? cmd.mesh->skin.Get() : nullptr);
                    bound = cmd.mesh;
                }
                if (cmd.material && cmd.material->alpha == AlphaMode::Mask) bindMask(*cmd.material);
                ctx->DrawIndexedInstanced(cmd.indexCount, cmd.instances, cmd.firstIndex, 0, cmd.slot);
            }
            // 揺れる草の束 (前のフレームの時間で揺らした場所との差。遠い木の板は揺れない)。
            if (!bundleCmds_.empty()) {
                ctx->VSSetShader(s.bundleVelocityVs.Get(), nullptr, 0);
                ctx->IASetInputLayout(s.meshLayout.Get());
                ID3D11Buffer* bcb = bundleCb_.Get();
                ctx->VSSetConstantBuffers(7, 1, &bcb);
                for (const BundleCmd& bc : bundleCmds_) {
                    const BundleDraw& b = *bc.draw;
                    const float swayTime = std::isfinite(b.time) ? b.time : 0.f;
                    const auto found = bundleTimes_.find(b.places);
                    const float before = found != bundleTimes_.end() ? found->second : swayTime;
                    bundleTimesNow_[b.places] = swayTime;
                    if (before == swayTime || (b.sway.x == 0 && b.sway.y == 0) || b.boardDirections > 0) continue;
                    ID3D11ShaderResourceView* placesView = b.places->view_.Get();
                    ctx->VSSetShaderResources(12, 1, &placesView);
                    BindMesh(ctx, b.mesh->vertices.Get(), b.mesh->indices.Get(), nullptr);
                    for (size_t k = 0; k < b.mesh->parts.size(); ++k) {
                        const MeshPart& part = b.mesh->parts[k];
                        bundleConstants(bc, k, before);
                        bindMask(part.material >= 0 && static_cast<size_t>(part.material) < b.materials.size() ? b.materials[static_cast<size_t>(part.material)] : kWhite);
                        ctx->DrawIndexedInstanced(part.indexCount, std::min(b.count, b.places->count), part.firstIndex, 0, 0);
                        ++stats_.velocityDraws;
                    }
                }
                ID3D11ShaderResourceView* none = nullptr;
                ctx->VSSetShaderResources(12, 1, &none);
            }
            ID3D11Buffer* noCb = nullptr;
            ctx->VSSetConstantBuffers(9, 1, &noCb);
            ctx->OMSetRenderTargets(0, nullptr, nullptr);
            bound = nullptr;
        }
        if ((!velocityTarget || (objects && !s.velocityPs)) && !velocityWarned_) {
            log::Warn("速度の絵を作れません (TAA と動きのブレは物の動きを見ません): {}", why);
            velocityWarned_ = true;
        }
    }
    std::swap(bundleTimes_, bundleTimesNow_);
    if (!velocity) bundleTimes_.clear();

    // 4. 仕上げ (PostEffects.h): HDR の絵 -> 8 ビットの rtv_ (同じサンプル数)。シェーダーが読むので、HDR の絵を描き先から外す。
    pass.emplace(kPost);
    {
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->PSSetShaderResources(0, 8, noSrvs);  // (仕上げの読む口と重なる、場面の絵たち)
        PostEffects::Input in;
        in.hdr = hdr_.Get();
        in.hdrView = hdrSrv_.Get();
        in.samples = samples_;
        in.width = f.width;
        in.height = f.height;
        in.target = rtv_.Get();
        in.settings = f.post;
        in.dt = f.dt;
        in.depthView = depthSrv_.Get();
        in.projection = f.projection;
        in.view = f.view;
        in.cleanProjection = frame.projection;
        std::string why;
        if (!post_.Run(device_.Get(), ctx, in, &why)) {
            if (!postWarned_) log::Error("絵の仕上げができません (絵は黒くなります): {}", why);
            postWarned_ = true;
            const float black[4] = {0, 0, 0, 1};
            ctx->ClearRenderTargetView(rtv_.Get(), black);
        }
        // 線のために、こちらのものを戻す。
        ctx->OMSetRenderTargets(1, rtv_.GetAddressOf(), dsv_.Get());
        ctx->RSSetViewports(1, &vp);
        ctx->OMSetBlendState(s.blend.Get(), factor, 0xFFFFFFFF);
        ctx->OMSetDepthStencilState(s.depth.Get(), 0);
        ctx->RSSetState(s.raster.Get());
        ctx->PSSetConstantBuffers(0, 3, cbs);
        bound = nullptr;
    }

    pass.emplace(kLines);
    if (taa) {  // (線は揺らさない: 揺らした場面は TAA が止まって見せる)
        CopyMatrix(fc.viewProj, frame.projection * frame.view);
        ctx->UpdateSubresource(frameCb, 0, nullptr, &fc, 0, 0);
    }
    // 5. 線は仕上げの後に、画面の色のまま (グリッドやギズモがにじんだり色が変わったりしない)。深度テストは場面の深度で。
    // グリッドなどの線 (透けていて、深度テストは、その後ろにあるものに隠す)。
    if (!f.lines.empty() && LineCapacity(f.lines.size())) {
        D3D11_MAPPED_SUBRESOURCE map{};
        if (SUCCEEDED(ctx->Map(lineVb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
            std::memcpy(map.pData, f.lines.data(), f.lines.size() * sizeof(LineVertex));
            ctx->Unmap(lineVb_.Get(), 0);
            ctx->IASetInputLayout(s.lineLayout.Get());
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
            const UINT stride = sizeof(LineVertex), offset = 0;
            ID3D11Buffer* vb = lineVb_.Get();
            ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
            bound = nullptr;
            ctx->VSSetShader(s.lineVs.Get(), nullptr, 0);
            ctx->PSSetShader(s.linePs.Get(), nullptr, 0);
            // (深度テストはするが書かない: 深度を読むもの - 衝突するパーティクル - にはグリッドが見えない)
            ctx->OMSetDepthStencilState(s.depthNoWrite.Get(), 0);
            ctx->Draw(static_cast<UINT>(f.lines.size() & ~size_t{1}), 0);
            ctx->OMSetDepthStencilState(s.depth.Get(), 0);
        }
    }

    // 仕上げの後の、画面の色のまま描くもの (3D の世界の UI)。その後、こちらのものをデバッグ線用にもう一度設定する。
    if (!f.overlays.empty()) {
        RM_PROFILE("仕上げの後に描く物 (3D の世界の UI)", profile::Category::Draw);
        const ExtraDrawContext ec{ctx, frame.view, frame.projection, eye, f.width, f.height, nullptr, samples_, nullptr, nullptr};
        for (const ExtraDraw& draw : f.overlays) {
            if (draw) draw(ec);
        }
        ctx->OMSetRenderTargets(1, rtv_.GetAddressOf(), dsv_.Get());
        ctx->RSSetViewports(1, &vp);
        ctx->OMSetBlendState(s.blend.Get(), factor, 0xFFFFFFFF);
        ctx->OMSetDepthStencilState(s.depth.Get(), 0);
        ctx->RSSetState(s.raster.Get());
        ctx->VSSetConstantBuffers(0, 1, &frameCb);
        ctx->PSSetConstantBuffers(0, 3, cbs);
        ctx->GSSetShader(nullptr, nullptr, 0);
        bound = nullptr;
    }

    // デバッグ線をすべての上に: 何も隠していない部分はそのまま、隠れた部分は薄く (同じ線をもう
    // 一度、4 分の 1 の強さで、深度テストが手前に何かあると言う所に)。
    if (const size_t n = f.debugLines.size() & ~size_t{1}; n > 0 && LineCapacity(n * 2)) {
        D3D11_MAPPED_SUBRESOURCE map{};
        if (SUCCEEDED(ctx->Map(lineVb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
            auto* out = static_cast<LineVertex*>(map.pData);
            std::memcpy(out, f.debugLines.data(), n * sizeof(LineVertex));
            for (size_t k = 0; k < n; ++k) {
                out[n + k] = f.debugLines[k];
                out[n + k].color.a *= 0.25f;
            }
            ctx->Unmap(lineVb_.Get(), 0);
            ctx->IASetInputLayout(s.lineLayout.Get());
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
            const UINT stride = sizeof(LineVertex), offset = 0;
            ID3D11Buffer* vb = lineVb_.Get();
            ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
            bound = nullptr;
            ctx->VSSetShader(s.lineVs.Get(), nullptr, 0);
            ctx->PSSetShader(s.linePs.Get(), nullptr, 0);
            ctx->OMSetDepthStencilState(s.depthNoWrite.Get(), 0);
            ctx->Draw(static_cast<UINT>(n), 0);
            ctx->OMSetDepthStencilState(s.depthBehind.Get(), 0);
            ctx->Draw(static_cast<UINT>(n), static_cast<UINT>(n));
            ctx->OMSetDepthStencilState(s.depth.Get(), 0);
        }
    }

    if (samples_ > 1) {
        RM_PROFILE("MSAA の絵を 1 枚に", profile::Category::Draw);
        ctx->ResolveSubresource(picture_.Get(), 0, multisample_.Get(), 0, DXGI_FORMAT_B8G8R8A8_UNORM);
    }
    pass.reset();
    unbindAll();
    return picture_.Get();
}

}  // namespace rm::space3d

