// 映り込み (docs/REFLECTIONS.md): 段の数と粗さ・立方体の面の向き (描く行列と Direct3D の読み方が合う)・環境の BRDF の近似・
// プローブの重みと箱の補正・シェーダーがコンパイルできる・GPU で、空が金属に映る (上は空の上の色、下は下の色) と、空の
// 環境マップを 1 フレーム 1 面ずつ描き直すこと。反射プローブ: 選び方・部品からの形・GPU で部屋の壁が球に映ること。

#include "Test.h"

#include "rm_engine/game_x_3d/runtime/ReflectionProbe.h"
#include "rm_engine/space3d/runtime/Primitives.h"
#include "rm_engine/space3d/runtime/Reflections.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"
#include "rm_engine/space3d/runtime/RendererShaders.h"
#include "rm_engine/space3d/runtime/SkyShader.h"
#include "rm_engine/space3d/runtime/View.h"

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#pragma comment(lib, "d3dcompiler.lib")

using namespace rm;
using namespace rm::space3d;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }
bool Near(Vec3 a, Vec3 b, float eps = 1e-4f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }

bool Compiles(const std::string& hlsl, const char* entry, const char* target, std::string* error = nullptr) {
    Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
    const HRESULT hr = D3DCompile(hlsl.data(), hlsl.size(), "reflections", nullptr, nullptr, entry, target, D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors);
    if (FAILED(hr) && error && errors) *error = static_cast<const char*>(errors->GetBufferPointer());
    return SUCCEEDED(hr);
}

Microsoft::WRL::ComPtr<ID3D11Device> TestDevice(Microsoft::WRL::ComPtr<ID3D11DeviceContext>& ctx) {
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    D3D_FEATURE_LEVEL fl{};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &ctx);
    if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &ctx);
    if (FAILED(hr)) device.Reset();
    return device;
}

// 絵 (B8G8R8A8) の全部のピクセル。
std::vector<uint8_t> PixelsOf(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* picture) {
    D3D11_TEXTURE2D_DESC td{};
    picture->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &staging))) return {};
    ctx->CopyResource(staging.Get(), picture);
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return {};
    std::vector<uint8_t> out(static_cast<size_t>(td.Width) * td.Height * 4);
    for (UINT y = 0; y < td.Height; ++y) {
        const auto* row = static_cast<const uint8_t*>(map.pData) + static_cast<size_t>(y) * map.RowPitch;
        std::copy(row, row + td.Width * 4, out.begin() + static_cast<ptrdiff_t>(y) * td.Width * 4);
    }
    ctx->Unmap(staging.Get(), 0);
    return out;
}

}  // namespace

// 段の数: 一辺が 4 になるまで。粗さ <-> 段は互いに逆で、0 は鏡 (段 0)、1 は一番ぼかした段。
RM_TEST(Reflect_LevelsAndRoughness) {
    CHECK(CubeLevels(128) == 6);
    CHECK(CubeLevels(64) == 5);
    CHECK(CubeLevels(256) == 7);
    CHECK(CubeLevels(4) == 1);
    CHECK(Near(RoughnessLevel(0, 6), 0));
    CHECK(Near(RoughnessLevel(1, 6), 5));
    CHECK(Near(RoughnessLevel(2, 6), 5));   // (範囲の外は端)
    CHECK(Near(RoughnessLevel(-1, 6), 0));
    for (uint32_t l = 0; l < 6; ++l) CHECK(Near(RoughnessLevel(LevelRoughness(l, 6), 6), static_cast<float>(l)));
    CHECK(Near(RoughnessLevel(0.5f, 1), 0));
}

// 面を描く行列 (CubeFaceView・CubeFaceProjection) で、面の絵の点 (u, v) の向きを写すと、絵のその点に来る: 描いた絵が
// そのまま Direct3D の読むキューブマップの面になる。
RM_TEST(Reflect_FaceMatricesMatchCubeLayout) {
    for (int face = 0; face < kCubeFaces; ++face) {
        const Mat4 viewProj = CubeFaceProjection(0.1f, 100.f) * CubeFaceView(face, {0, 0, 0});
        for (const auto [u, v] : {std::pair{0.5f, 0.5f}, {0.2f, 0.3f}, {0.9f, 0.1f}, {0.15f, 0.85f}, {0.7f, 0.6f}}) {
            const Vec3 d = CubeTexelDirection(face, u, v);
            CHECK(Near(Length(d), 1.f));
            const Vec3 p = d * 10.f;
            // クリップ空間 (列ベクトル: m[列][行])
            float c[4] = {};
            for (int r = 0; r < 4; ++r) c[r] = viewProj.m[0][r] * p.x + viewProj.m[1][r] * p.y + viewProj.m[2][r] * p.z + viewProj.m[3][r];
            CHECK(c[3] > 0);  // (目の前)
            const float su = c[0] / c[3] * 0.5f + 0.5f, sv = -c[1] / c[3] * 0.5f + 0.5f;
            CHECK(Near(su, u, 1e-3f));
            CHECK(Near(sv, v, 1e-3f));
        }
    }
    // 面の真ん中は面の向き (+X, -X, +Y, -Y, +Z, -Z)。
    CHECK(Near(CubeTexelDirection(0, 0.5f, 0.5f), {1, 0, 0}));
    CHECK(Near(CubeTexelDirection(3, 0.5f, 0.5f), {0, -1, 0}));
    CHECK(Near(CubeTexelDirection(5, 0.5f, 0.5f), {0, 0, -1}));
}

// 環境の BRDF: 磨いた面を正面から見ると f0 をほぼそのまま映し、斜めから見るとほぼ全部 (Fresnel)。粗いほど斜めの映り込みは減る。
// どれも 0 .. 1 の中。
RM_TEST(Reflect_EnvBrdf) {
    const Vec2 front = EnvBrdf(0, 1);
    CHECK(Near(front.x + front.y * 0, 0.994f, 0.01f));
    CHECK(front.y < 0.02f);
    const Vec2 grazing = EnvBrdf(0, 0);
    CHECK(grazing.x * 0.04f + grazing.y > 0.9f);  // (ほとんど映らない誘電体でも、すれすれではよく映る)
    CHECK(EnvBrdf(1, 0).y < grazing.y);
    for (float rough = 0; rough <= 1.001f; rough += 0.1f) {
        for (float nv = 0; nv <= 1.001f; nv += 0.1f) {
            const Vec2 ab = EnvBrdf(rough, nv);
            CHECK(ab.x + ab.y >= 0 && ab.x + ab.y <= 1.06f);  // (f0 = 1)
            CHECK(ab.y >= -1e-3f && ab.y <= 1.06f);           // (f0 = 0)
        }
    }
}

// プローブの重み: 箱の真ん中は 1、縁から内へぼかしの幅で 0 から 1 へ、外は 0。幅 0 は箱の中ならどこも 1。
RM_TEST(Reflect_ProbeWeight) {
    const Vec3 c{1, 2, 3}, half{5, 5, 5};
    CHECK(Near(ProbeWeight(c, c, half, 1), 1));
    CHECK(Near(ProbeWeight(c + Vec3{4.5f, 0, 0}, c, half, 1), 0.5f));
    CHECK(Near(ProbeWeight(c + Vec3{0, -4.75f, 0}, c, half, 1), 0.25f));
    CHECK(Near(ProbeWeight(c + Vec3{0, 0, 5.1f}, c, half, 1), 0));
    CHECK(Near(ProbeWeight(c + Vec3{4.9f, 0, 0}, c, half, 0), 1));
    CHECK(Near(ProbeWeight(c + Vec3{6, 0, 0}, c, half, 0), 0));
}

// 箱の補正: 線が当たる壁の点を、撮った点から見た向き。箱の外はそのまま。
RM_TEST(Reflect_BoxProject) {
    const Vec3 c{0, 0, 0}, half{5, 5, 5};
    CHECK(Near(BoxProject({0, 0, 0}, {1, 0, 0}, c, half, {0, 0, 0}), {5, 0, 0}));
    CHECK(Near(BoxProject({2, 0, 0}, {0, 0, 1}, c, half, {0, 0, 0}), {2, 0, 5}));
    CHECK(Near(BoxProject({2, 0, 0}, {0, 0, 1}, c, half, {0, 1, 0}), {2, -1, 5}));
    CHECK(Near(BoxProject({0, 0, 0}, Normalize({1, 1, 0}), c, half, {0, 0, 0}), {5, 5, 0}, 1e-3f));
    CHECK(Near(BoxProject({0, 0, 0}, {0, -1, 0}, {0, 1, 0}, {5, 2, 5}, {0, 1, 0}), {0, -2, 0}));  // (床は撮った点の 2 m 下)
    CHECK(Near(BoxProject({9, 0, 0}, {0, 1, 0}, c, half, {0, 0, 0}), {0, 1, 0}));                // (外: 向きのまま)
}

// シェーダー: 映り込みの入った場面のシェーダー (MeshPS・TerrainPS) と、環境マップを作るシェーダーがコンパイルできる。
RM_TEST(Reflect_ShadersCompile) {
    std::string error;
    CHECK(Compiles(RendererShaderText(), "MeshPS", "ps_4_0", &error));
    CHECK(error.empty());
    CHECK(Compiles(RendererShaderText(), "TerrainPS", "ps_4_0", &error));
    CHECK(error.empty());
    const std::string env = kEnvironmentHlsl;
    CHECK(Compiles(env, "FaceVS", "vs_4_0", &error));
    CHECK(Compiles(env, "GradientPS", "ps_4_0", &error));
    CHECK(Compiles(env, "PrefilterPS", "ps_4_0", &error));
    CHECK(error.empty());
}

// GPU: 磨いた金属の球に空が映る (上半分は空の上の色 = 赤、下半分は下の色 = 青)。光と環境光は無し (前は黒かった)。
// 空の環境マップは、初めて (dt 0) は 6 面とぼかしを全部、同じ空なら描かない、変わったら 1 フレームに 1 面で 6 フレーム目にぼかす。
RM_TEST(Reflect_SkyOnMetalBall) {
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    const auto device = TestDevice(ctx);
    CHECK(device);
    if (!device) return;
    Renderer r;
    std::string error;
    CHECK(r.Init(device.Get(), &error));
    if (!r.Ready()) return;
    SkyDraw sky;
    sky.program = r.MakeSky(AssembleSky("float3 Sky(SkyInput i) { return i.dir.y > 0 ? float3(1, 0, 0) : float3(0, 0, 1); }", "test"), &error);
    CHECK(sky.program);
    if (!sky.program) return;
    sky.constants.info[0] = 1;  // 明るさ
    constexpr int kSize = 64;
    RenderFrame f;
    f.width = f.height = kSize;
    f.view = LookAt({0, 0, -3}, {0, 0, 0}, {0, 1, 0});
    f.projection = Perspective(45, 1, 0.1f, 100);
    f.sky = &sky;
    Light dark;
    dark.intensity = 0;
    dark.castShadow = false;
    f.lights = std::span(&dark, 1);
    f.ambient.sky = f.ambient.ground = {0, 0, 0, 1};
    DrawMaterial metal;
    metal.metallic = 1;
    metal.roughness = 0.05f;
    MeshDraw ball;
    ball.mesh = r.ShapeOf(Shape::Sphere);
    ball.materials = std::span(&metal, 1);
    ball.castShadow = false;
    f.meshes = std::span(&ball, 1);
    CHECK(ball.mesh);
    if (!ball.mesh) return;

    ID3D11Texture2D* picture = r.Render(ctx.Get(), f);
    CHECK(picture);
    if (!picture) return;
    CHECK(r.LastStats().reflectionFaces == 6);
    CHECK(r.LastStats().reflectionFilters == 1);
    const std::vector<uint8_t> px = PixelsOf(device.Get(), ctx.Get(), picture);
    CHECK(px.size() == static_cast<size_t>(kSize) * kSize * 4);
    if (px.empty()) return;
    auto at = [&](int x, int y, int c) { return static_cast<int>(px[(static_cast<size_t>(y) * kSize + x) * 4 + c]); };  // (B, G, R)
    const int x = kSize / 2, top = kSize / 2 - 6, bottom = kSize / 2 + 6;
    CHECK(at(x, top, 2) > 100 && at(x, top, 2) > at(x, top, 0) + 60);           // 上: 赤
    CHECK(at(x, bottom, 0) > 100 && at(x, bottom, 0) > at(x, bottom, 2) + 60);  // 下: 青

    // 同じ空: 描かない。
    f.dt = 1.f / 60;
    r.Render(ctx.Get(), f);
    CHECK(r.LastStats().reflectionFaces == 0);
    CHECK(r.LastStats().reflectionFilters == 0);
    // 空が変わった: 1 フレームに 1 面。6 面目でぼかす。その後は描かない。
    sky.constants.param[0][0] = 1;
    for (int k = 0; k < 6; ++k) {
        r.Render(ctx.Get(), f);
        CHECK(r.LastStats().reflectionFaces == 1);
        CHECK(r.LastStats().reflectionFilters == (k == 5 ? 1 : 0));
    }
    r.Render(ctx.Get(), f);
    CHECK(r.LastStats().reflectionFaces == 0);
}

// GPU: 空が無い: 環境光の 2 色の空が映る (上 = 上からの色)。
RM_TEST(Reflect_AmbientGradientWithoutSky) {
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    const auto device = TestDevice(ctx);
    CHECK(device);
    if (!device) return;
    Renderer r;
    std::string error;
    CHECK(r.Init(device.Get(), &error));
    if (!r.Ready()) return;
    constexpr int kSize = 64;
    RenderFrame f;
    f.width = f.height = kSize;
    f.view = LookAt({0, 0, -3}, {0, 0, 0}, {0, 1, 0});
    f.projection = Perspective(45, 1, 0.1f, 100);
    Light dark;
    dark.intensity = 0;
    dark.castShadow = false;
    f.lights = std::span(&dark, 1);
    f.ambient.sky = {0, 1, 0, 1};
    f.ambient.ground = {0, 0, 0, 1};
    DrawMaterial metal;
    metal.metallic = 1;
    metal.roughness = 0.05f;
    MeshDraw ball;
    ball.mesh = r.ShapeOf(Shape::Sphere);
    ball.materials = std::span(&metal, 1);
    ball.castShadow = false;
    f.meshes = std::span(&ball, 1);
    if (!ball.mesh) return;
    ID3D11Texture2D* picture = r.Render(ctx.Get(), f);
    CHECK(picture);
    if (!picture) return;
    CHECK(r.LastStats().reflectionFaces == 6);
    const std::vector<uint8_t> px = PixelsOf(device.Get(), ctx.Get(), picture);
    if (px.empty()) return;
    auto at = [&](int x, int y, int c) { return static_cast<int>(px[(static_cast<size_t>(y) * kSize + x) * 4 + c]); };
    const int x = kSize / 2;
    CHECK(at(x, kSize / 2 - 8, 1) > at(x, kSize / 2 + 8, 1) + 40);  // 上を映す所は緑、下を映す所は暗い
    // 色が変わらなければ描き直さない。変わったら (2 色の空は軽い) すぐ全部。
    f.dt = 1.f / 60;
    r.Render(ctx.Get(), f);
    CHECK(r.LastStats().reflectionFaces == 0);
    f.ambient.sky = {1, 0, 0, 1};
    r.Render(ctx.Get(), f);
    CHECK(r.LastStats().reflectionFaces == 6);
}

// プローブを選ぶ: 箱が目に近い順に 8 つ、それを大切さ → 小さい箱の順。箱の中は距離 0。
RM_TEST(Reflect_ChooseProbes) {
    CHECK(Near(BoxDistance({0, 0, 0}, {0, 0, 0}, {1, 1, 1}), 0));
    CHECK(Near(BoxDistance({4, 0, 0}, {0, 0, 0}, {1, 1, 1}), 3));
    CHECK(Near(BoxDistance({4, 5, 0}, {0, 0, 0}, {1, 1, 1}), 5));
    std::vector<ProbeDraw> probes(10);
    for (size_t i = 0; i < probes.size(); ++i) {
        probes[i].position = {static_cast<float>(i) * 20.f, 0, 0};  // 0 番が目の所。遠いほど番号が大きい
        probes[i].size = {10, 10, 10};
    }
    probes[3].importance = 5;                      // 大切: 前に
    probes[1].size = {4, 4, 4};                    // 小さい: 同じ大切さの中で前に
    probes[0].size = {100, 100, 100};              // (目を囲む大きな箱)
    const std::vector<size_t> chosen = ChooseProbes(probes, {0, 0, 0});
    CHECK(chosen.size() == kMaxProbesDrawn);
    CHECK(std::find(chosen.begin(), chosen.end(), size_t{8}) == chosen.end());  // 遠い 2 つは選ばれない
    CHECK(std::find(chosen.begin(), chosen.end(), size_t{9}) == chosen.end());
    CHECK(chosen[0] == 3);
    CHECK(chosen[1] == 1);
    CHECK(chosen.back() == 0);  // 一番大きい箱は最後 (残りを埋める)
    CHECK(ChooseProbes({}, {0, 0, 0}).empty());
}

// 部品「反射プローブ」-> レンダラーの形: 撮る点はエンティティの位置 (回転と大きさは使わない)、解像度、撮り方。
RM_TEST(Reflect_ProbeComponent) {
    game_x_3d::ReflectionProbe probe;
    probe.size = {-4, 6, 8};
    probe.resolution = game_x_3d::ProbeResolution::High;
    probe.bake = game_x_3d::ProbeBake::EveryFrame;
    Mat4 world;
    world.m[0][0] = 3;  // (大きさ: 使わない)
    world.m[3][0] = 1, world.m[3][1] = 2, world.m[3][2] = 3;
    const ProbeDraw d = game_x_3d::ToProbeDraw(probe, world, 42);
    CHECK(d.id == 42);
    CHECK(Near(d.position, {1, 2, 3}));
    CHECK(Near(d.size, {4, 6, 8}));
    CHECK(d.resolution == 256);
    CHECK(d.update == ProbeUpdate::EveryFrame);
    CHECK(game_x_3d::ProbePixels(game_x_3d::ProbeResolution::Low) == 64);
    CHECK(game_x_3d::ToProbeDraw(game_x_3d::ReflectionProbe{}, world, 1).update == ProbeUpdate::Once);
    probe.bake = game_x_3d::ProbeBake::File;
    CHECK(game_x_3d::ToProbeDraw(probe, world, 1).update == ProbeUpdate::File);
}

// GPU: 赤い空の下、磨いた金属の球の後ろ (カメラの後ろ) に緑に光る壁がある。プローブが無いと球の真ん中は空 (赤) を映し、
// プローブがあると壁 (緑) を映す。初めては 6 面とぼかしをすぐ、同じなら撮らない。「毎フレーム」は 1 フレームに 1 面。
RM_TEST(Reflect_ProbeShowsTheRoom) {
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    const auto device = TestDevice(ctx);
    CHECK(device);
    if (!device) return;
    Renderer r;
    std::string error;
    CHECK(r.Init(device.Get(), &error));
    if (!r.Ready()) return;
    SkyDraw sky;
    sky.program = r.MakeSky(AssembleSky("float3 Sky(SkyInput i) { return float3(1, 0, 0); }", "test"), &error);
    CHECK(sky.program);
    if (!sky.program) return;
    sky.constants.info[0] = 1;
    constexpr int kSize = 64;
    RenderFrame f;
    f.width = f.height = kSize;
    f.view = LookAt({0, 0, -3}, {0, 0, 0}, {0, 1, 0});
    f.projection = Perspective(45, 1, 0.1f, 100);
    f.sky = &sky;
    Light dark;
    dark.intensity = 0;
    dark.castShadow = false;
    f.lights = std::span(&dark, 1);
    f.ambient.sky = f.ambient.ground = {0, 0, 0, 1};
    DrawMaterial metal;
    metal.metallic = 1;
    metal.roughness = 0.05f;
    DrawMaterial glow;
    glow.color = {0, 0, 0, 1};
    glow.emissive = {0, 1, 0, 1};
    std::vector<MeshDraw> meshes(2);
    meshes[0].mesh = r.ShapeOf(Shape::Sphere);
    meshes[0].materials = std::span(&metal, 1);
    meshes[0].castShadow = false;
    meshes[1].mesh = r.ShapeOf(Shape::Box);  // 壁: z = -6 に 20 x 20 m
    meshes[1].materials = std::span(&glow, 1);
    meshes[1].castShadow = false;
    meshes[1].world.m[0][0] = 20, meshes[1].world.m[1][1] = 20, meshes[1].world.m[2][2] = 0.2f;
    meshes[1].world.m[3][2] = -6;
    f.meshes = meshes;
    if (!meshes[0].mesh || !meshes[1].mesh) return;
    auto centre = [&](ID3D11Texture2D* picture) {
        const std::vector<uint8_t> px = PixelsOf(device.Get(), ctx.Get(), picture);
        const size_t at = (static_cast<size_t>(kSize / 2) * kSize + kSize / 2) * 4;
        return px.size() > at + 2 ? std::array<int, 3>{px[at + 2], px[at + 1], px[at]} : std::array<int, 3>{};  // (R, G, B)
    };
    ID3D11Texture2D* picture = r.Render(ctx.Get(), f);
    CHECK(picture);
    if (!picture) return;
    const auto skyOnly = centre(picture);
    CHECK(skyOnly[0] > 150 && skyOnly[1] < 60);  // 空 (赤)
    CHECK(r.LastStats().probesDrawn == 0);

    ProbeDraw probe;
    probe.id = 7;
    probe.position = {0, 0, -1.5f};  // (球の外: 球とカメラの間)
    probe.size = {30, 30, 30};
    probe.boxProjection = false;
    f.probes = std::span(&probe, 1);
    picture = r.Render(ctx.Get(), f);
    CHECK(picture);
    if (!picture) return;
    CHECK(r.LastStats().probeFaces == 6);
    CHECK(r.LastStats().probeFilters == 1);
    CHECK(r.LastStats().probesDrawn == 1);
    const auto room = centre(picture);
    CHECK(room[1] > 150 && room[0] < 60);  // 壁 (緑)
    if (!(room[1] > 150 && room[0] < 60)) std::printf("  room: %d %d %d\n", room[0], room[1], room[2]);
    // 同じ中身: 撮らない。
    f.dt = 1.f / 60;
    r.Render(ctx.Get(), f);
    CHECK(r.LastStats().probeFaces == 0);
    CHECK(r.LastStats().probesDrawn == 1);
    // 毎フレーム: 撮り方が変わった (全部すぐ)、その後は 1 フレームに 1 面。
    probe.update = ProbeUpdate::EveryFrame;
    r.Render(ctx.Get(), f);
    CHECK(r.LastStats().probeFaces == 6);
    for (int k = 0; k < 6; ++k) {
        r.Render(ctx.Get(), f);
        CHECK(r.LastStats().probeFaces == 1);
        CHECK(r.LastStats().probeFilters == (k == 5 ? 1 : 0));
    }
    // 焼く: 撮った絵を読み、ファイルにして読み直し、GPU に置いて「ファイルから」で描く (撮らない)。
    std::string why;
    CHECK(!r.ReadProbe(ctx.Get(), 99, &why) && !why.empty());  // (撮っていない)
    const auto read = r.ReadProbe(ctx.Get(), probe.id, &why);
    CHECK(read);
    if (read) {
        CHECK(read->size == 128 && read->levels == CubeLevels(128));
        const auto again = ReadProbeFile(WriteProbeFile(*read), &why);
        CHECK(again && again->pixels == read->pixels);
        ProbeDraw baked = probe;
        baked.id = 8;
        baked.update = ProbeUpdate::File;
        baked.baked = again ? r.UploadProbe(*again, &why) : nullptr;
        CHECK(baked.baked);
        f.probes = std::span(&baked, 1);
        picture = r.Render(ctx.Get(), f);
        CHECK(r.LastStats().probeFaces == 0);
        CHECK(r.LastStats().probesDrawn == 1);
        if (picture) {
            const auto fromFile = centre(picture);
            CHECK(fromFile[1] > 150 && fromFile[0] < 60);  // 壁 (緑)
        }
        // ほかの描き手の絵は使わない (別の GPU かもしれない)。
        Renderer other;
        if (other.Init(device.Get(), &error) && other.Ready()) {
            other.Render(ctx.Get(), f);
            CHECK(other.LastStats().probesDrawn == 0);
        }
    }
    // プローブが無くなった: 絵を捨てて、空に戻る。
    f.probes = {};
    picture = r.Render(ctx.Get(), f);
    CHECK(r.LastStats().probesDrawn == 0);
    if (picture) CHECK(centre(picture)[0] > 150);
}

// 焼いたプローブのファイル (DDS のキューブマップ): 書いて読むと同じ。ほかのものは読まない。
RM_TEST(Reflect_ProbeFile) {
    CHECK(ProbePixelBytes(4, 3) == (16 + 4 + 1) * 8 * 6);
    ProbeFile p;
    p.size = 4;
    p.levels = 3;
    p.pixels.resize(ProbePixelBytes(4, 3));
    for (size_t i = 0; i < p.pixels.size(); ++i) p.pixels[i] = static_cast<uint8_t>(i * 7);
    const std::vector<uint8_t> bytes = WriteProbeFile(p);
    CHECK(bytes.size() == 148 + p.pixels.size());
    CHECK(bytes[0] == 'D' && bytes[1] == 'D' && bytes[2] == 'S' && bytes[3] == ' ');
    std::string why;
    const auto back = ReadProbeFile(bytes, &why);
    CHECK(back && back->size == 4 && back->levels == 3 && back->pixels == p.pixels);
    CHECK(!ReadProbeFile(std::span(bytes).first(bytes.size() - 1), &why) && !why.empty());  // 切れている
    std::vector<uint8_t> bad = bytes;
    bad[0] = 'X';
    CHECK(!ReadProbeFile(bad, &why));
    bad = bytes;
    bad[136] = 0;  // キューブマップでない
    CHECK(!ReadProbeFile(bad, &why));
    bad = bytes;
    bad[28] = 9;  // 段が多すぎる (一辺 4 は 3 段まで)
    CHECK(!ReadProbeFile(bad, &why));
    CHECK(!ReadProbeFile({}, &why));
}
