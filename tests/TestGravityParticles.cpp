// 重力の場 G4c (docs/GRAVITY.md) のテスト: パーティクルの粒の重力 (particles の HLSL: GravityFieldsHlsl) が、物理の GravityAt
// (C++) と同じ答えになるか (★ 憲法 2 の例外: 同じ式が 2 か所にある。ユーザーの決定 2026-12-17)。GPU (無ければ WARP) で
// 点ごとに重力を出し、C++ と比べる。コネクター パーティクル × 物理 の並べ方と、絵の空間に居ない物の場を入れないことも。

#include "Test.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/particles/runtime/ParticleShader.h"
#include "rm_engine/particles_x_physics/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Gravity.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::physics;
using Microsoft::WRL::ComPtr;

namespace {

ComPtr<ID3D11Device> TestDevice(ComPtr<ID3D11DeviceContext>& ctx) {
    ComPtr<ID3D11Device> device;
    D3D_FEATURE_LEVEL fl{};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &ctx);
    if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &ctx);
    if (FAILED(hr)) device.Reset();
    return device;
}

// 試しのカーネル: 点ごとに GravityFieldsAt (倍率 1)。
constexpr char kTestKernel[] = R"(
StructuredBuffer<float4> TestPoints : register(t0);
RWStructuredBuffer<float4> TestOut : register(u0);
cbuffer TestCB : register(b0) {
    float3 TestFallback;
    uint TestCount;
    uint TestFields;
    float3 TestPad;
};
[numthreads(64, 1, 1)]
void TestMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= TestCount) return;
    TestOut[id.x] = float4(GravityFieldsAt(TestPoints[id.x].xyz, TestFallback, 1, TestFields), 0);
}
)";

ComPtr<ID3D11Buffer> Structured(ID3D11Device* device, const void* data, UINT stride, UINT count, bool writable) {
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = stride * count;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = writable ? D3D11_BIND_UNORDERED_ACCESS : D3D11_BIND_SHADER_RESOURCE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = stride;
    D3D11_SUBRESOURCE_DATA init{data, 0, 0};
    ComPtr<ID3D11Buffer> b;
    if (FAILED(device->CreateBuffer(&bd, data ? &init : nullptr, &b))) b.Reset();
    return b;
}

// GPU で点 `points` の重力 (場は GpuFieldsOf の並べ方で)。失敗: 空。
std::vector<Vec3> GpuGravity(std::span<const GravitySource> sources, const std::vector<Vec3>& points, Vec3 fallback) {
    ComPtr<ID3D11DeviceContext> ctx;
    const ComPtr<ID3D11Device> device = TestDevice(ctx);
    CHECK(device);
    if (!device) return {};
    const std::string hlsl = std::string(particles::GravityFieldsHlsl()) + kTestKernel;
    ComPtr<ID3DBlob> code, errors;
    const HRESULT hr = D3DCompile(hlsl.data(), hlsl.size(), "gravity", nullptr, nullptr, "TestMain", "cs_5_0",
                                  D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    CHECK(SUCCEEDED(hr));
    if (FAILED(hr)) {
        if (errors) std::printf("%s\n", static_cast<const char*>(errors->GetBufferPointer()));
        return {};
    }
    ComPtr<ID3D11ComputeShader> cs;
    CHECK(SUCCEEDED(device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &cs)));
    const std::vector<particles::GravityFieldGpu> fields = particles_x_physics::GpuFieldsOf(sources);
    std::vector<float> packed;
    for (const Vec3& p : points) packed.insert(packed.end(), {p.x, p.y, p.z, 0});
    const UINT n = static_cast<UINT>(points.size());
    const auto pointBuf = Structured(device.Get(), packed.data(), 16, n, false);
    const auto fieldBuf = Structured(device.Get(), fields.empty() ? nullptr : fields.data(), sizeof(particles::GravityFieldGpu),
                                     std::max<UINT>(1, static_cast<UINT>(fields.size())), false);
    const auto outBuf = Structured(device.Get(), nullptr, 16, n, true);
    ComPtr<ID3D11ShaderResourceView> pointView, fieldView;
    ComPtr<ID3D11UnorderedAccessView> outView;
    CHECK(pointBuf && fieldBuf && outBuf);
    if (!pointBuf || !fieldBuf || !outBuf) return {};
    device->CreateShaderResourceView(pointBuf.Get(), nullptr, &pointView);
    device->CreateShaderResourceView(fieldBuf.Get(), nullptr, &fieldView);
    device->CreateUnorderedAccessView(outBuf.Get(), nullptr, &outView);
    struct {
        float fallback[3];
        uint32_t count;
        uint32_t fields;
        float pad[3];
    } cb{{fallback.x, fallback.y, fallback.z}, n, static_cast<uint32_t>(fields.size()), {}};
    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(cb);
    cbd.Usage = D3D11_USAGE_DEFAULT;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA cbInit{&cb, 0, 0};
    ComPtr<ID3D11Buffer> cbBuf;
    CHECK(SUCCEEDED(device->CreateBuffer(&cbd, &cbInit, &cbBuf)));
    ID3D11ShaderResourceView* t0 = pointView.Get();
    ID3D11ShaderResourceView* t8 = fieldView.Get();
    ID3D11UnorderedAccessView* u0 = outView.Get();
    ID3D11Buffer* b0 = cbBuf.Get();
    ctx->CSSetShader(cs.Get(), nullptr, 0);
    ctx->CSSetShaderResources(0, 1, &t0);
    ctx->CSSetShaderResources(8, 1, &t8);
    ctx->CSSetUnorderedAccessViews(0, 1, &u0, nullptr);
    ctx->CSSetConstantBuffers(0, 1, &b0);
    ctx->Dispatch((n + 63) / 64, 1, 1);
    D3D11_BUFFER_DESC sd{};
    sd.ByteWidth = 16 * n;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Buffer> staging;
    CHECK(SUCCEEDED(device->CreateBuffer(&sd, nullptr, &staging)));
    if (!staging) return {};
    ctx->CopyResource(staging.Get(), outBuf.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    std::vector<Vec3> out;
    if (SUCCEEDED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) {
        const auto* f = static_cast<const float*>(map.pData);
        for (UINT i = 0; i < n; ++i) out.push_back({f[i * 4], f[i * 4 + 1], f[i * 4 + 2]});
        ctx->Unmap(staging.Get(), 0);
    }
    return out;
}

GravitySource Source(Vec3 at, GravityShape shape, GravityReach reach, float radius) {
    GravitySource s;
    s.position = at;
    s.field.shape = shape;
    s.field.reach = reach;
    s.field.radius = radius;
    return s;
}

// Z のまわりに `degrees` 回した向き。
void TurnZ(GravitySource& s, float degrees) {
    const float r = degrees * 3.14159265f / 180, c = std::cos(r), n = std::sin(r);
    s.x = {c, n, 0};
    s.y = {-n, c, 0};
}

float Len(Vec3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

// C++ と GPU を点 `points` で比べ、違った点の数 (`flatZ`: C++ は z を 0 にした点で出す - 2D の場)。
int Mismatches(std::span<const GravitySource> sources, const std::vector<Vec3>& points, Vec3 fallback, bool flatZ = false) {
    const std::vector<Vec3> gpu = GpuGravity(sources, points, fallback);
    CHECK(gpu.size() == points.size());
    if (gpu.size() != points.size()) return -1;
    int bad = 0;
    for (size_t i = 0; i < points.size(); ++i) {
        const Vec3 p = flatZ ? Vec3{points[i].x, points[i].y, 0} : points[i];
        const Vec3 want = GravityAt(sources, p, fallback).gravity;
        const Vec3 d{gpu[i].x - want.x, gpu[i].y - want.y, gpu[i].z - want.z};
        if (Len(d) > 2e-3f * std::max(1.f, Len(want))) {
            if (bad < 5) {
                std::printf("    (%.3f, %.3f, %.3f): C++ (%.4f, %.4f, %.4f) GPU (%.4f, %.4f, %.4f)\n", points[i].x, points[i].y, points[i].z, want.x, want.y,
                            want.z, gpu[i].x, gpu[i].y, gpu[i].z);
            }
            ++bad;
        }
    }
    return bad;
}

// 格子の点 (境目にちょうど乗らないように半端な間隔で)。
std::vector<Vec3> Grid(Vec3 lo, Vec3 hi, int nx, int ny, int nz) {
    std::vector<Vec3> out;
    for (int i = 0; i < nx; ++i) {
        for (int j = 0; j < ny; ++j) {
            for (int k = 0; k < nz; ++k) {
                const float tx = (static_cast<float>(i) + 0.37f) / static_cast<float>(nx), ty = (static_cast<float>(j) + 0.61f) / static_cast<float>(ny),
                            tz = (static_cast<float>(k) + 0.29f) / static_cast<float>(nz);
                out.push_back({lo.x + (hi.x - lo.x) * tx, lo.y + (hi.y - lo.y) * ty, lo.z + (hi.z - lo.z) * tz});
            }
        }
    }
    return out;
}

}  // namespace

// 全部の形・範囲・弱まり方・働き・混ぜ方・境目・優先度で、C++ と GPU の重力が同じ。
RM_TEST(Gravity_ParticlesMatchTheEngine) {
    std::vector<GravitySource> s;
    s.push_back(Source({0, 0, 0}, GravityShape::Point, GravityReach::Sphere, 10));  // 球の星
    {
        GravitySource box = Source({22, 0, 0}, GravityShape::Direction, GravityReach::Box, 0);
        box.field.size = {10, 10, 10};
        box.field.direction = {0, 1, 0};
        box.field.priority = 1;
        TurnZ(box, 30);
        s.push_back(box);
    }
    {
        GravitySource tube = Source({0, 22, 0}, GravityShape::Line, GravityReach::Capsule, 6);
        tube.field.height = 20;
        tube.field.falloff = GravityFalloff::InverseSquare;
        tube.field.edgeBlend = 2;
        TurnZ(tube, 70);
        s.push_back(tube);
    }
    {
        GravitySource hollow = Source({-22, 0, 0}, GravityShape::Outward, GravityReach::Sphere, 8);
        hollow.field.outwardFrom = GravityOutwardFrom::Point;
        hollow.field.falloff = GravityFalloff::InverseSquare;
        s.push_back(hollow);
    }
    {
        GravitySource pipe = Source({-22, 22, 0}, GravityShape::Outward, GravityReach::Box, 0);
        pipe.field.size = {12, 12, 12};
        pipe.scale = {1.2f, 1, 0.8f};
        s.push_back(pipe);
    }
    {
        GravitySource pull = Source({5, 5, 0}, GravityShape::Point, GravityReach::Sphere, 15);
        pull.field.work = GravityWork::Pull;
        pull.field.strength = 3;
        pull.field.edgeBlend = 4;
        s.push_back(pull);
    }
    {
        GravitySource cube = Source({0, -24, 0}, GravityShape::Point, GravityReach::Box, 0);
        cube.field.size = {14, 10, 14};
        cube.field.falloff = GravityFalloff::InverseSquare;
        cube.field.edgeRatio = 0.1f;
        s.push_back(cube);
    }
    for (const auto& [x, blend] : {std::pair{44.f, GravityBlend::Distance}, std::pair{44.f + 30, GravityBlend::Add}}) {
        GravitySource a = Source({x, 0, 0}, GravityShape::Point, GravityReach::Sphere, 9);
        a.field.blend = blend;
        a.field.edgeBlend = 1.5f;
        GravitySource b = Source({x + 7, 1, 0}, GravityShape::Point, GravityReach::Sphere, 8);
        b.field.blend = blend;
        s.push_back(a);
        s.push_back(b);
    }
    {
        GravitySource everywhere = Source({0, 0, 0}, GravityShape::Direction, GravityReach::Everywhere, 0);
        everywhere.field.direction = {1, 0, 0};
        everywhere.field.strength = 2;
        everywhere.field.priority = -1;
        s.push_back(everywhere);
    }
    s.push_back(Source({100, 100, 100}, GravityShape::Surface, GravityReach::Sphere, 5));  // (面: 両方とも中心の点へ)
    s.back().position = {30, -24, 0};
    const std::vector<Vec3> points = Grid({-34, -36, -9}, {90, 36, 9}, 62, 36, 4);
    CHECK(Mismatches(s, points, {0, -1, 0}) == 0);
    // 場の無いところ: 範囲の外は fallback。
    s.pop_back();
    s.pop_back();
    CHECK(Mismatches(s, Grid({-34, -36, -9}, {90, 36, 9}, 20, 12, 2), {0.5f, -2, 0}) == 0);
}

// 2D の場: 平面 z = 0 の中で考える (粒が奥行きに散っても、z を 0 にした点の重力・z は 0)。
RM_TEST(Gravity_ParticlesFlatFields) {
    std::vector<GravitySource> s;
    GravitySource planet = Source({0, 0, 0}, GravityShape::Point, GravityReach::Sphere, 12);
    planet.flat = true;
    s.push_back(planet);
    GravitySource wind = Source({20, 0, 0}, GravityShape::Direction, GravityReach::Box, 0);
    wind.flat = true;
    wind.field.size = {10, 10, 1};
    wind.field.direction = {1, 0, 0};
    s.push_back(wind);
    const std::vector<Vec3> points = Grid({-15, -15, -40}, {30, 15, 40}, 30, 20, 3);
    CHECK(Mismatches(s, points, {0, -1, 0}, true) == 0);
}

// コネクター: 優先度の大きい順 → 範囲のある物が先 (同じ組の中は元の順)。切った場は入れない。絵の空間に居ない物の場も入れない。
RM_TEST(Gravity_ParticlesGatherAndOrder) {
    std::vector<GravitySource> s;
    s.push_back(Source({1, 0, 0}, GravityShape::Point, GravityReach::Everywhere, 0));
    s.push_back(Source({2, 0, 0}, GravityShape::Point, GravityReach::Sphere, 1));
    s.push_back(Source({3, 0, 0}, GravityShape::Point, GravityReach::Sphere, 1));
    s.back().field.priority = 2;
    s.push_back(Source({4, 0, 0}, GravityShape::Point, GravityReach::Sphere, 1));
    s.back().field.enabled = false;
    s.push_back(Source({5, 0, 0}, GravityShape::Point, GravityReach::Sphere, 1));
    const auto gpu = particles_x_physics::GpuFieldsOf(s);
    CHECK(gpu.size() == 4);
    if (gpu.size() == 4) CHECK(gpu[0].position[0] == 3 && gpu[1].position[0] == 2 && gpu[2].position[0] == 5 && gpu[3].position[0] == 1);

    game_production::Scene scene;
    scene.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<GravityField>()});
    const int a = scene.Create("3D の星");
    scene.AddComponent(a, reflect::TypeOf<space3d::Transform>());
    scene.AddComponent(a, reflect::TypeOf<GravityField>());
    const int b = scene.Create("2D の星");
    scene.AddComponent(b, reflect::TypeOf<space2d::Transform2D>());
    scene.AddComponent(b, reflect::TypeOf<GravityField>());
    space3d::Mat4 here;
    std::vector<particles::GravityFieldGpu> out;
    particles_x_physics::GatherGravity(scene, [&](int id) { return id == b ? &here : nullptr; }, out);  // (2D の絵: 2D の物だけ居る)
    CHECK(out.size() == 1 && out[0].flat == 1);
}
