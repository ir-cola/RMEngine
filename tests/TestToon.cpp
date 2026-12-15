// アニメ塗り (plugins/rm_engine/space3d/runtime/Toon.h・docs/TOON.md) のテスト: 式の HLSL (kToonHlsl) を GPU (無ければ WARP) で
// 動かす (CPU に同じ式を 2 回書かない)・材質の数の並び・輪郭線の法線・レンダラーがアニメ塗りの材質を描くこと
// (影が影の色より暗くならない・光で白く飛ばない・逆光で縁が光る)・マテリアル (.rmmat) の欄から描く形へ・焼いたモデルに残ること。

#include "Test.h"

#include "rm_engine/game_x_3d/runtime/Material.h"
#include "rm_engine/space3d/runtime/MeshBake.h"
#include "rm_engine/space3d/runtime/Primitives.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"
#include "rm_engine/space3d/runtime/Texture.h"
#include "rm_engine/space3d/runtime/Toon.h"
#include "rm_engine/space3d/runtime/View.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")

using namespace rm;
using namespace rm::space3d;
using Microsoft::WRL::ComPtr;

namespace {

ComPtr<ID3D11Device> ToonDevice(ComPtr<ID3D11DeviceContext>& ctx) {
    ComPtr<ID3D11Device> device;
    D3D_FEATURE_LEVEL fl{};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &ctx);
    if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &ctx);
    if (FAILED(hr)) device.Reset();
    return device;
}

// kToonHlsl の関数を呼ぶ Compute Shader (1 スレッド) の結果 (float4 を `count` 個)。
std::vector<std::array<float, 4>> RunToonHlsl(ID3D11Device* device, ID3D11DeviceContext* ctx, const std::string& body, UINT count) {
    const std::string text = std::string(kToonHlsl) + "\nRWStructuredBuffer<float4> o : register(u0);\n[numthreads(1, 1, 1)] void TestCS() {\n" + body + "\n}\n";
    ComPtr<ID3DBlob> code, errors;
    if (FAILED(D3DCompile(text.data(), text.size(), "toon", nullptr, nullptr, "TestCS", "cs_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors))) {
        if (errors) std::printf("%s\n", static_cast<const char*>(errors->GetBufferPointer()));
        return {};
    }
    ComPtr<ID3D11ComputeShader> cs;
    if (FAILED(device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &cs))) return {};
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = count * 16;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = 16;
    ComPtr<ID3D11Buffer> buffer, staging;
    ComPtr<ID3D11UnorderedAccessView> uav;
    if (FAILED(device->CreateBuffer(&bd, nullptr, &buffer)) || FAILED(device->CreateUnorderedAccessView(buffer.Get(), nullptr, &uav))) return {};
    D3D11_BUFFER_DESC sd = bd;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device->CreateBuffer(&sd, nullptr, &staging))) return {};
    ctx->CSSetShader(cs.Get(), nullptr, 0);
    ID3D11UnorderedAccessView* uavs[1] = {uav.Get()};
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
    ctx->Dispatch(1, 1, 1);
    uavs[0] = nullptr;
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
    ctx->CopyResource(staging.Get(), buffer.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return {};
    std::vector<std::array<float, 4>> out(count);
    std::memcpy(out.data(), map.pData, count * 16);
    ctx->Unmap(staging.Get(), 0);
    return out;
}

float Luma(const std::array<float, 4>& c) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; }
float Chroma(const std::array<float, 4>& c) { return std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]}); }

// 絵 (B8G8R8A8) の 1 ピクセル (r, g, b, a: 0..255)。
std::array<int, 4> PixelAt(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* picture, int x, int y) {
    D3D11_TEXTURE2D_DESC td{};
    picture->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &staging))) return {-1, -1, -1, -1};
    ctx->CopyResource(staging.Get(), picture);
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return {-1, -1, -1, -1};
    const auto* row = static_cast<const uint8_t*>(map.pData) + static_cast<size_t>(y) * map.RowPitch;
    const std::array<int, 4> p{row[x * 4 + 2], row[x * 4 + 1], row[x * 4], row[x * 4 + 3]};
    ctx->Unmap(staging.Get(), 0);
    return p;
}

}  // namespace

RM_TEST(Toon_HlslFormulas) {
    ComPtr<ID3D11DeviceContext> ctx;
    const auto device = ToonDevice(ctx);
    CHECK(device);
    if (!device) return;
    const std::string body = R"(
    for (int k = 0; k <= 20; ++k) o[k] = float4(ToonBand(k / 20.0, 0.5, 0.05), ToonBand(k / 20.0, 0.5, 0), ToonBand(k / 20.0, 0.3, 0.2), 0);
    o[21] = float4(ToonAutoShade(float3(0.8, 0.4, 0.2), 0, float3(0.6, 0.52, 1)), 0);
    o[22] = float4(ToonAutoShade(float3(0.8, 0.4, 0.2), 0.35, float3(0.5, 0.5, 0.5)), 0);
    o[23] = float4(ToonAutoShade(float3(0.5, 0.5, 0.5), 0.35, float3(0.6, 0.52, 1)), 0);
    o[24] = float4(ToonAutoShade(float3(0.5, 0.5, 0.5), 1, float3(0.6, 0.52, 1)), 0);
    const float3 v = float3(0, 0, -1);
    o[25] = float4(ToonRim(0.1, 3, 0, 0.3) * ToonBacklight(float3(0, 0, 1), v, 0.2, 1.5),
                   ToonRim(0.1, 3, 0, 0.3) * ToonBacklight(float3(0, 0, -1), v, 0.2, 1.5),
                   ToonRim(0.95, 3, 0, 0.3), ToonRim(0.1, 3, 0, 1));
    o[26] = float4(ToonLightCap(float3(3, 1.5, 0), true), 0);
    o[27] = float4(ToonLightCap(float3(3, 1.5, 0), false), 0);
    o[28] = float4(ToonTurnLike(float3(0, 1, 0), float3(1, 0, 0), float3(0, 1, 0)), 0);
    o[29] = float4(ToonTurnLike(float3(0, 1, 0), float3(1, 0, 0), float3(0, 0, 1)), 0);
)";
    const auto r = RunToonHlsl(device.Get(), ctx.Get(), body, 30);
    CHECK(r.size() == 30);
    if (r.size() != 30) return;
    // 段: 0..1 で減らない・境目の前は 0・後ろは 1・ぼかし 0 はくっきり (0 か 1)。
    bool monotonic = true, hard = true;
    for (int k = 1; k <= 20; ++k) {
        monotonic = monotonic && r[k][0] >= r[k - 1][0] && r[k][2] >= r[k - 1][2];
        hard = hard && (r[k][1] == 0.f || r[k][1] == 1.f);
    }
    CHECK(monotonic && hard);
    CHECK(r[0][0] == 0.f && r[8][0] == 0.f && r[12][0] == 1.f && r[20][0] == 1.f);
    CHECK(r[9][1] == 0.f && r[10][1] == 1.f);
    // 自動の影の色: 暗さ 0 は元の色・明るさが下がる・彩度 (色の差の割合) が上がる・灰色の色みは色相を変えない・灰色は色みへ寄る。
    CHECK(std::abs(r[21][0] - 0.8f) < 1e-5f && std::abs(r[21][1] - 0.4f) < 1e-5f && std::abs(r[21][2] - 0.2f) < 1e-5f);
    CHECK(Luma(r[22]) < 0.8f * Luma({0.8f, 0.4f, 0.2f, 0}));
    CHECK(Chroma(r[22]) / std::max(Luma(r[22]), 1e-6f) > 0.6f / Luma({0.8f, 0.4f, 0.2f, 0}));
    CHECK(r[22][0] > r[22][1] && r[22][1] > r[22][2]);
    CHECK(r[23][2] > r[23][0] && r[23][2] > r[23][1] && Luma(r[23]) < 0.5f);
    CHECK(Luma(r[24]) < 1e-5f);  // (暗さ 1: 黒)
    // リム: 逆光で強い・目に向いた面には出ない・ぼかし 1 はなめらかな値 (0 でも 1 でもない)。
    CHECK(r[25][0] > r[25][1] * 3 && r[25][1] > 0);
    CHECK(r[25][2] == 0.f);
    CHECK(r[25][3] > 0.f && r[25][3] < 1.f);
    // 光の強さの止め: 一番大きい成分を 1 に (色の比は保つ)。止めない: そのまま。
    CHECK(std::abs(r[26][0] - 1) < 1e-5f && std::abs(r[26][1] - 0.5f) < 1e-5f && r[26][2] == 0.f);
    CHECK(r[27][0] == 3.f && r[27][1] == 1.5f);
    // 法線の回し方: from を to へ回すのと同じ回転 (軸の向きは変わらない)。
    CHECK(std::abs(r[28][0] - 1) < 1e-5f && std::abs(r[28][1]) < 1e-5f);
    CHECK(std::abs(r[29][2] - 1) < 1e-5f && std::abs(r[29][0]) < 1e-5f);
}

RM_TEST(Toon_PackAndOff) {
    ToonLook t;
    auto p = PackToon(t);
    CHECK(p[0][3] == 0.f && p[5][1] == 0.f);  // (リアル: 0。線も無い)
    t.on = true;
    t.outline = ToonOutline::World;
    t.outlineWidth = 0.01f;
    p = PackToon(t);
    CHECK(p[0][3] == 1.f && p[5][1] == 2.f && p[5][2] == 0.01f);
    t.autoShade = true;
    t.outline = ToonOutline::Screen;
    CHECK(PackToon(t)[0][3] == 2.f && PackToon(t)[5][1] == 1.f);
    t.outlineWidth = 0;  // (太さ 0: 線は無い)
    CHECK(!t.HasOutline() && PackToon(t)[5][1] == 0.f);
    // 材質の数は面の数のすぐ後ろ。地形の層は面の数だけ。
    CHECK(kMaterialFloat4s == kSurfaceFloat4s + kToonFloat4s && kTerrainFloat4s == 3 + kTerrainLayers * kSurfaceFloat4s);
}

RM_TEST(Toon_OutlineNormals) {
    // 箱: 角で頂点が分かれる (面ごとの法線) -> 同じ場所の法線の平均 (角では斜め)。
    const MeshData box = ShapeMesh(Shape::Box);
    const std::vector<Vec3> n = OutlineNormals(box);
    CHECK(n.size() == box.vertices.size());
    bool diagonal = !n.empty();
    for (size_t i = 0; i < n.size(); ++i) {
        const Vec3 p = box.vertices[i].position;
        const float len = std::sqrt(n[i].x * n[i].x + n[i].y * n[i].y + n[i].z * n[i].z);
        diagonal = diagonal && std::abs(len - 1) < 1e-4f && n[i].x * p.x > 0 && n[i].y * p.y > 0 && n[i].z * p.z > 0;
    }
    CHECK(diagonal);
    // 頂点が分かれていない: 空 (頂点の法線のまま)。
    MeshData one;
    one.vertices = {{{0, 0, 0}, {0, 1, 0}, {0, 0}}, {{1, 0, 0}, {0, 1, 0}, {1, 0}}, {{0, 0, 1}, {0, 1, 0}, {0, 1}}};
    one.indices = {0, 1, 2};
    CHECK(OutlineNormals(one).empty());
}

RM_TEST(Toon_RendererShades) {
    ComPtr<ID3D11DeviceContext> ctx;
    const auto device = ToonDevice(ctx);
    CHECK(device);
    if (!device) return;
    Renderer r;
    std::string error;
    CHECK(r.Init(device.Get(), &error));
    if (!r.Ready()) return;
    const GpuMesh* sphere = r.ShapeOf(Shape::Sphere);
    CHECK(sphere);
    if (!sphere) return;
    constexpr int kSize = 64;
    RenderFrame f;
    f.width = f.height = kSize;
    f.view = LookAt({0, 0, -1.5f}, {0, 0, 0}, {0, 1, 0});
    f.projection = Perspective(60, 1, 0.1f, 100);
    f.clear = {0, 0, 0, 0};
    Light sun;
    sun.direction = {-1, 0, 0};  // (+X から -X へ: +X の側が明るい)
    sun.castShadow = false;
    f.lights = std::span<const Light>(&sun, 1);
    DrawMaterial real;
    real.color = {0.25f, 0.25f, 0.25f, 1};
    DrawMaterial toon = real;
    toon.toon.on = true;
    MeshDraw d;
    d.mesh = sphere;
    d.castShadow = false;
    f.meshes = std::span<const MeshDraw>(&d, 1);
    const Mat4 viewProj = f.projection * f.view;
    const int y = kSize / 2;
    auto column = [&](Vec3 p) {
        float c[4];
        for (int k = 0; k < 4; ++k) c[k] = viewProj.m[0][k] * p.x + viewProj.m[1][k] * p.y + viewProj.m[2][k] * p.z + viewProj.m[3][k];
        return static_cast<int>((c[0] / c[3] * 0.5f + 0.5f) * kSize);
    };
    const int lit = column({0.35f, 0, -0.35f});
    const int dark = kSize - 1 - lit;
    const int edge = column({0.43f, 0, -0.255f}) - 2;  // (縁の近く: 面が目に背を向けかける)
    auto shoot = [&](const DrawMaterial& m, float strength, Vec3 dir) {
        d.materials = std::span<const DrawMaterial>(&m, 1);
        sun.intensity = strength;
        sun.direction = dir;
        ID3D11Texture2D* picture = r.Render(ctx.Get(), f);
        std::array<std::array<int, 4>, 4> out{};
        if (picture) {
            out[0] = PixelAt(device.Get(), ctx.Get(), picture, lit, y);
            out[1] = PixelAt(device.Get(), ctx.Get(), picture, dark, y);
            out[2] = PixelAt(device.Get(), ctx.Get(), picture, kSize / 2, y);
            out[3] = PixelAt(device.Get(), ctx.Get(), picture, edge, y);
        }
        return out;
    };
    const auto real1 = shoot(real, 1, {-1, 0, 0});
    const auto toon1 = shoot(toon, 1, {-1, 0, 0});
    CHECK(real1[0][3] == 255 && toon1[1][3] == 255);
    // 影の側: リアルは環境光だけ、アニメ塗りは影の色 (少し青い灰色) で止まる。
    CHECK(toon1[1][0] > real1[1][0] + 10);
    CHECK(toon1[1][2] > toon1[1][0]);
    // 明るい側: 正面から当たった明るさはそろう (同じ 0.85)。
    CHECK(std::abs(toon1[0][0] - real1[0][0]) < 40);
    // 光を 3 倍: リアルは明るくなり、アニメ塗りは明るい色で止まる (白く飛ばない)。
    const auto real3 = shoot(real, 3, {-1, 0, 0});
    const auto toon3 = shoot(toon, 3, {-1, 0, 0});
    CHECK(real3[0][0] > real1[0][0] + 30);
    CHECK(std::abs(toon3[0][0] - toon1[0][0]) < 12);
    // 逆光 (光が物の向こうから目へ): 縁が真ん中より明るく光る。
    toon.toon.rimBack = 2;
    toon.toon.rimLift = 0.3f;  // (縁の内側まで: 小さい絵でも数ピクセルに出る)
    const auto back = shoot(toon, 1, {0, 0, -1});
    CHECK(back[3][3] == 255 && back[3][0] > back[2][0] + 20);
}

RM_TEST(Toon_OutlineDraws) {
    ComPtr<ID3D11DeviceContext> ctx;
    const auto device = ToonDevice(ctx);
    CHECK(device);
    if (!device) return;
    Renderer r;
    std::string error;
    CHECK(r.Init(device.Get(), &error));
    if (!r.Ready()) return;
    // 箱 (角で頂点が分かれる: 平均の法線を持つ) と球 (分かれない: 頂点の法線)。
    std::string why;
    const auto box = r.Upload(ShapeMesh(Shape::Box), &why);
    CHECK(box);
    const GpuMesh* sphere = r.ShapeOf(Shape::Sphere);
    CHECK(sphere);
    if (!box || !sphere) return;
    constexpr int kSize = 64;
    RenderFrame f;
    f.width = f.height = kSize;
    f.view = LookAt({0, 0, -1.5f}, {0, 0, 0}, {0, 1, 0});
    f.projection = Perspective(60, 1, 0.1f, 100);
    f.clear = {0, 0, 0, 0};
    DrawMaterial m;
    m.color = {1, 1, 1, 1};
    m.toon.on = true;
    MeshDraw d;
    d.castShadow = false;
    d.materials = std::span<const DrawMaterial>(&m, 1);
    f.meshes = std::span<const MeshDraw>(&d, 1);
    const int y = kSize / 2;
    // 球の縁 (51 列目まで) の外 2 ピクセル: 線が無いと何も無く、画面で同じ太さの線 (絵の高さの 5% = 3 ピクセル) があると線の色。
    auto at = [&](int x) {
        ID3D11Texture2D* picture = r.Render(ctx.Get(), f);
        return picture ? PixelAt(device.Get(), ctx.Get(), picture, x, y) : std::array<int, 4>{-1, -1, -1, -1};
    };
    d.mesh = sphere;
    const auto plain = at(53);
    CHECK(plain[3] == 0 && r.LastStats().outlineDraws == 0);
    m.toon.outline = ToonOutline::Screen;
    m.toon.outlineWidth = 0.05f;
    m.toon.outlineColor = {0, 0, 0, 1};
    const auto lined = at(53);
    CHECK(lined[3] == 255 && lined[0] < 30 && r.LastStats().outlineDraws == 1);
    // 線は物を隠さない (真ん中は物の色のまま)。
    CHECK(at(kSize / 2)[0] > 60);
    // 世界で同じ太さ (メートル): 5 cm の殻 (この近さで約 1.5 ピクセル)。リアルの材質には線を描かない。
    m.toon.outline = ToonOutline::World;
    m.toon.outlineWidth = 0.05f;
    CHECK(at(52)[3] == 255);
    m.toon.on = false;
    CHECK(at(53)[3] == 0 && r.LastStats().outlineDraws == 0);
    // 箱 (平均の法線): 角の外にも線が出る (切れない)。
    d.mesh = box.get();
    d.world = AxisAngle({0, 1, 0}, 45);  // (縦の角が 55 列目あたり)
    CHECK(at(60)[3] == 0);
    m.toon.on = true;
    m.toon.outline = ToonOutline::Screen;
    CHECK(at(59)[3] == 255 && r.LastStats().outlineDraws == 1);
}

RM_TEST(Toon_MaterialFields) {
    // 前のファイル (塗り方の欄が無い): リアル。
    std::string error;
    const auto old = game_x_3d::ReadMaterial(R"({"kind": "rm_engine.material", "format": 1, "color": [1, 1, 1, 1]})", &error);
    CHECK(old && old->shading == game_x_3d::MaterialShading::Real && !game_x_3d::MaterialLook(*old).toon.on);
    // アニメ塗り: 色は線形へ・線の太さは % -> 割合、cm -> m。書いて読み戻すと同じ。
    game_x_3d::Material m;
    m.shading = game_x_3d::MaterialShading::Toon;
    m.toon.shadeColor = {1, 1, 1, 1};
    m.toon.outlineScreen = 0.5f;
    space3d::ToonLook t = game_x_3d::MaterialLook(m).toon;
    CHECK(t.on && std::abs(t.shade.r - 1) < 1e-5f && t.outline == ToonOutline::Screen && std::abs(t.outlineWidth - 0.005f) < 1e-6f);
    m.toon.outline = game_x_3d::MaterialOutline::World;
    m.toon.outlineWorld = 2;
    m.toon.shadeMode = game_x_3d::MaterialShadeColor::Auto;
    t = game_x_3d::MaterialLook(m).toon;
    CHECK(t.autoShade && t.outline == ToonOutline::World && std::abs(t.outlineWidth - 0.02f) < 1e-6f);
    const auto back = game_x_3d::ReadMaterial(game_x_3d::WriteMaterial(m), &error);
    CHECK(back && back->shading == game_x_3d::MaterialShading::Toon && back->toon.outline == game_x_3d::MaterialOutline::World &&
          back->toon.outlineWorld == 2.f && back->toon.shadeMode == game_x_3d::MaterialShadeColor::Auto);
}

RM_TEST(Toon_BakedModelKeepsToon) {
    MeshData mesh = ShapeMesh(Shape::Box);
    mesh.materials.resize(2);
    mesh.materials[1].toon.on = true;
    mesh.materials[1].toon.autoShade = true;
    mesh.materials[1].toon.rimBack = 3;
    mesh.materials[1].toon.outline = ToonOutline::World;
    mesh.materials[1].toon.outlineWidth = 0.02f;
    std::string error;
    const std::string baked = WriteBakedMesh(mesh, {});
    const auto back = ReadBakedMesh(baked, &error);
    CHECK(back && back->materials.size() == 2);
    if (!back || back->materials.size() != 2) return;
    CHECK(!back->materials[0].toon.on);
    const ToonLook& t = back->materials[1].toon;
    CHECK(t.on && t.autoShade && t.rimBack == 3.f && t.outline == ToonOutline::World && t.outlineWidth == 0.02f);
    CHECK(MaterialNumbers(back->materials[1]).toon.on);
}
