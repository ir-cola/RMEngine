// エフェクト (docs/EFFECTS.md) のテスト: ファイルの読み書き (知らないキーを残す)、時間 (長さ・帯の中の割合・くり返し)、
// 値の変わり方、板と輪の三角形、粒が消えるまでの目安、板と輪のシェーダーのコンパイル、システム「エフェクト」(始める・
// 終わりの EffectDone・その場に出した物を消す・スクリプトの表)。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/effects/runtime/Effect.h"
#include "rm_engine/effects/runtime/EffectShapes.h"
#include "rm_engine/effects/runtime/ShapeDraw.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_effects/runtime/EffectSource.h"
#include "rm_engine/game_x_effects/runtime/EffectWorld.h"
#include "rm_engine/game_x_effects/runtime/Id.h"
#include "rm_engine/game_x_effects/runtime/Register.h"
#include "rm_engine/game_x_effects/runtime/ScriptEffects.h"
#include "rm_engine/game_x_effects/runtime/sdk/RMEffectsAbi.h"
#include "rm_engine/particles/runtime/ParticleEffect.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>
#include <utility>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")

using namespace rm;
using namespace rm::effects;
using game_production::Scene;
using game_production::SystemRunner;
using game_x_effects::EffectSource;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

EffectItem Item(ItemKind kind, float start, float duration) {
    EffectItem i;
    i.kind = kind;
    i.start = start;
    i.duration = duration;
    return i;
}

template <class T>
T& Get(Scene& s, int id) {
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}
template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return Get<T>(s, id);
}

// 1 つのエフェクトのファイルを guid "fx" として読ませるホスト。
struct Host {
    RuntimeRegistry registry;
    std::string bytes;
    game_production::AssetAccess assets;
    SystemRunner runner;
    Host() {
        registry.BeginPlugin(game_x_effects::kPluginId.Id());
        game_x_effects::RegisterRuntime(registry);
        registry.EndPlugin();
        assets.bytes = [this](const AssetRef& ref) -> std::optional<std::string> {
            if (ref.guid == "fx") return bytes;
            return std::nullopt;
        };
        assets.name = [](const AssetRef& ref) { return ref.guid == "fx" ? std::string("Boom") : std::string(); };
        runner.SetSystems(game_production::RegisteredSystems(registry));
        runner.SetRegistry(&registry);
        runner.SetAssets(assets);
    }
};

void Types(Scene& s) { s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<EffectSource>()}); }

}  // namespace

RM_TEST(Effects_FileRoundTripKeepsUnknownKeys) {
    Effect e = NewEffect();
    e.loop = true;
    const std::string text = WriteEffect(e);
    std::string err;
    const auto back = ReadEffect(text, &err);
    CHECK(back && back->loop && back->items.size() == e.items.size());
    CHECK(back && back->items[0].kind == e.items[0].kind && back->items[1].kind == ItemKind::Ring);
    // 知らないキー (後の版の欄) は捨てずに書き戻す。
    std::string withMore = text;
    withMore.insert(withMore.find('{') + 1, "\"later\":42,");
    reflect::Unknowns unknowns;
    const auto more = ReadEffect(withMore, &err, &unknowns);
    CHECK(more.has_value());
    CHECK(more && WriteEffect(*more, &unknowns).find("\"later\"") != std::string::npos);
    CHECK(!ReadEffect("{\"kind\":\"something.else\",\"format\":1}", &err).has_value());
    // 見本はどれも読み書きできて、長さがある。
    for (const EffectPreset& p : EffectPresets()) {
        const auto made = ReadEffect(WriteEffect(p.make()), &err);
        CHECK(made && EffectLength(*made) > 0);
    }
}

RM_TEST(Effects_LengthProgressAndSteps) {
    Effect e;
    e.items = {Item(ItemKind::Board, 0.2f, 0.5f), Item(ItemKind::Ring, 0, 0.4f)};
    CHECK(Near(EffectLength(e), 0.7f));
    EffectItem off = Item(ItemKind::Board, 0, 5);
    off.enabled = false;
    e.items.push_back(off);
    CHECK(Near(EffectLength(e), 0.7f));  // 使わない材料は長さに入らない
    CHECK(Near(EffectLength(Effect{}), 0));
    const EffectItem& a = e.items[0];
    CHECK(!ItemProgress(a, 0.1f).has_value());
    CHECK(ItemProgress(a, 0.2f) && Near(*ItemProgress(a, 0.2f), 0));
    CHECK(ItemProgress(a, 0.45f) && Near(*ItemProgress(a, 0.45f), 0.5f));
    CHECK(!ItemProgress(a, 0.7f).has_value());  // 終わりちょうどは外
    CHECK(!ItemActive(off, 1));
    const Stepped loop = StepTime(0.9f, 0.3f, 1, true);
    CHECK(Near(loop.time, 0.2f) && loop.wraps == 1);
    const Stepped many = StepTime(0, 2.5f, 1, true);
    CHECK(Near(many.time, 0.5f) && many.wraps == 2);
    const Stepped once = StepTime(0.9f, 0.3f, 1, false);
    CHECK(Near(once.time, 1.2f) && once.wraps == 0);
    const Stepped empty = StepTime(0, 1, 0, true);
    CHECK(Near(empty.time, 0) && empty.wraps == 0);
}

RM_TEST(Effects_TracksEaseAndMixColors) {
    const FloatTrack lin{0, 10, EffectEase::Linear};
    CHECK(Near(Sample(lin, 0), 0) && Near(Sample(lin, 0.5f), 5) && Near(Sample(lin, 1), 10));
    const FloatTrack out{0, 10, EffectEase::Out};
    CHECK(Sample(out, 0.5f) > 5);  // 速く出てゆっくり止まる
    CHECK(Near(Sample(out, 1), 10));
    ColorTrack c;
    c.from = {1, 0, 0, 1};
    c.to = {0, 0, 1, 0};
    const Color mid = Sample(c, 0.5f);
    CHECK(Near(mid.r, 0.5f) && Near(mid.b, 0.5f) && Near(mid.a, 0.5f));
}

RM_TEST(Effects_ShapesMakeTriangles) {
    space3d::Mat4 base;
    base.m[3][1] = 2;  // エフェクトの所: 高さ 2
    EffectItem board = Item(ItemKind::Board, 0, 1);
    board.size = {2, 2, EffectEase::Linear};
    board.offset = {1, 0, 0};
    const auto s = SampleShape(board, 0.5f, base);
    CHECK(s.has_value());
    CHECK(s && Near(s->place.m[3][0], 1) && Near(s->place.m[3][1], 2) && Near(s->size, 2));
    CHECK(!SampleShape(board, 1.5f, base).has_value());                          // 帯の外
    CHECK(!SampleShape(Item(ItemKind::Particle, 0, 1), 0.5f, base).has_value());  // 形ではない
    std::vector<ShapeVertex> v;
    AppendShape(*s, {1, 0, 0}, {0, 1, 0}, v);
    CHECK(v.size() == 6);
    // カメラを向く板: カメラの右と上に広がる (大きさ 2: 中心から 1)。
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    for (const ShapeVertex& p : v) {
        minX = std::min(minX, p.position[0]), maxX = std::max(maxX, p.position[0]);
        minY = std::min(minY, p.position[1]), maxY = std::max(maxY, p.position[1]);
    }
    CHECK(Near(minX, 0) && Near(maxX, 2) && Near(minY, 1) && Near(maxY, 3));

    EffectItem ring = Item(ItemKind::Ring, 0, 1);
    ring.facing = Facing::Flat;
    ring.segments = 8;
    ring.radius = {2, 2, EffectEase::Linear};
    ring.width = {1, 1, EffectEase::Linear};
    const auto r = SampleShape(ring, 0, space3d::Mat4{});
    v.clear();
    AppendShape(*r, {1, 0, 0}, {0, 1, 0}, v);
    CHECK(v.size() == 8 * 6);
    for (const ShapeVertex& p : v) {
        const float d = std::sqrt(p.position[0] * p.position[0] + p.position[2] * p.position[2]);
        CHECK(Near(p.position[1], 0) && d > 1.49f && d < 2.51f);  // 寝かせた輪: 半径 1.5 〜 2.5 の XZ の面
    }
    // 筒 (光の柱): 上は透明。
    ring.height = {3, 3, EffectEase::Linear};
    v.clear();
    AppendShape(*SampleShape(ring, 0, space3d::Mat4{}), {1, 0, 0}, {0, 1, 0}, v);
    CHECK(v.size() == 8 * 6);
    bool topClear = true;
    for (const ShapeVertex& p : v) {
        if (p.position[1] > 2.9f) topClear = topClear && p.color[3] == 0;
    }
    CHECK(topClear);
    // 透明・大きさ 0 は足さない。
    board.color.from.a = 0;
    board.color.to.a = 0;
    v.clear();
    AppendShape(*SampleShape(board, 0.5f, base), {1, 0, 0}, {0, 1, 0}, v);
    CHECK(v.empty());
}

RM_TEST(Effects_ShapeShaderCompiles) {
    const std::string hlsl(ShapeShaderHlsl());
    for (const auto& [entry, target] : {std::pair{"ShapeVS", "vs_5_0"}, std::pair{"ShapePS", "ps_5_0"}}) {
        Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
        const HRESULT hr = D3DCompile(hlsl.data(), hlsl.size(), "shape", nullptr, nullptr, entry, target, D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors);
        if (FAILED(hr) && errors) std::printf("%s\n", static_cast<const char*>(errors->GetBufferPointer()));
        CHECK(SUCCEEDED(hr));
    }
}

namespace {

constexpr int kShot = 64;

// 板と輪を、そのままの座標 (-1..1) で 64 x 64 の黒い絵に描いて読む (赤だけ)。空: GPU が使えない。
std::vector<int> ShapeShot(ID3D11Device* device, ID3D11DeviceContext* ctx, std::span<const ShapeState> shapes) {
    using Microsoft::WRL::ComPtr;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = kShot;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target, copy;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &target)) || FAILED(device->CreateRenderTargetView(target.Get(), nullptr, &rtv))) return {};
    td.BindFlags = 0;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &copy))) return {};
    const float black[4] = {0, 0, 0, 1};
    ctx->ClearRenderTargetView(rtv.Get(), black);
    ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
    const D3D11_VIEWPORT vp{0, 0, kShot, kShot, 0, 1};
    ctx->RSSetViewports(1, &vp);
    ShapeRenderer renderer;
    ShapeView view{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, {1, 0, 0}, {0, 1, 0}};
    renderer.Draw(ctx, shapes, view);
    CHECK(renderer.TakeProblems().empty());
    ctx->CopyResource(copy.Get(), target.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m))) return {};
    std::vector<int> out;
    for (int y = 0; y < kShot; ++y) {
        const auto* row = static_cast<const uint8_t*>(m.pData) + static_cast<size_t>(y) * m.RowPitch;
        for (int x = 0; x < kShot; ++x) out.push_back(row[x * 4]);
    }
    ctx->Unmap(copy.Get(), 0);
    return out;
}

}  // namespace

// 2 つ目からの形も自分の頂点で描く (Direct3D 11 の SV_VertexID は Draw の始まりの番号を含まない: 前は輪の番に、先頭の板を
// 輪の塗り方でもう一度描き、爆発の真ん中に四角が出ていた)。
RM_TEST(Effects_EachShapeDrawsItsOwnVertices) {
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    D3D_FEATURE_LEVEL fl{};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &ctx);
    if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &ctx);
    CHECK(SUCCEEDED(hr));
    if (FAILED(hr)) return;
    ShapeState ball;  // ぼんやりした丸 (画面の真ん中の半分)
    ball.size = 1;
    ShapeState ring;
    ring.kind = ItemKind::Ring;
    ring.radius = 0.8f;
    ring.width = 0.2f;
    const ShapeState both[] = {ball, ring};
    const auto a = ShapeShot(device.Get(), ctx.Get(), std::span(both, 1));
    const auto b = ShapeShot(device.Get(), ctx.Get(), std::span(both + 1, 1));
    const auto ab = ShapeShot(device.Get(), ctx.Get(), both);
    CHECK(a.size() == kShot * kShot && b.size() == a.size() && ab.size() == a.size());
    if (a.empty() || b.size() != a.size() || ab.size() != a.size()) return;
    const auto at = [](const std::vector<int>& p, int x, int y) { return p[static_cast<size_t>(y) * kShot + x]; };
    CHECK(at(a, 32, 32) > 200);
    CHECK(at(b, 57, 33) > 200);  // (輪の最後の区切り: 右、少し下)
    int worst = 0;
    for (size_t i = 0; i < a.size(); ++i) worst = std::max(worst, std::abs(std::min(a[i] + b[i], 255) - ab[i]));
    CHECK(worst <= 2);  // 重ねた絵 = 別々に描いた絵の和
    CHECK(at(ab, 18, 18) <= 2);  // 板の四角の角は黒いまま
}

RM_TEST(Effects_ParticleTailFromLifeAndTrail) {
    particles::ParticleEffect p;
    particles::ParticleEmitter e;
    particles::ParticleModule initial;
    initial.builtin = "initial";
    initial.values = {particles::ParticleValue{"life", 1, 3, 0, 0}};
    e.modules = {initial};
    p.emitters = {e};
    CHECK(Near(game_x_effects::ParticleTail(p), 3));
    p.emitters[0].trail = true;
    p.emitters[0].trailTime = 0.5f;
    CHECK(Near(game_x_effects::ParticleTail(p), 3.5f));
    p.emitters[0].modules[0].values.clear();
    p.emitters[0].trail = false;
    CHECK(Near(game_x_effects::ParticleTail(p), 1.5f));  // 「はじめの値」の既定
    p.emitters[0].modules.clear();
    CHECK(Near(game_x_effects::ParticleTail(p), 5));  // 寿命が分からない
}

RM_TEST(Effects_SystemPlaysFinishesAndRemovesSpawned) {
    Host h;
    Effect e;
    e.items = {Item(ItemKind::Board, 0, 1)};
    h.bytes = WriteEffect(e);

    Scene s;
    Types(s);
    const int boom = s.Create("爆発");
    Add<space3d::Transform>(s, boom);
    Add<EffectSource>(s, boom).effect.guid = "fx";
    const int idle = s.Create("待つ");
    Add<space3d::Transform>(s, idle);
    EffectSource& later = Add<EffectSource>(s, idle);
    later.effect.guid = "fx";
    later.playOnStart = false;

    h.runner.Advance(s, 0.0, 0);
    const game_x_effects::EffectWorld* world = game_x_effects::FindEffectWorld(s);
    CHECK(world != nullptr);
    if (!world) return;
    const game_x_effects::EffectPlayback* p = world->Find(boom);
    CHECK(p && p->playing && p->effect && Near(p->length, 1) && Near(p->tail, 0));
    CHECK(world->Find(idle) && !world->Find(idle)->playing);
    h.runner.Advance(s, 0.5, 0);
    CHECK(Near(world->Find(boom)->time, 0.5f) && h.runner.Events().empty());
    h.runner.Advance(s, 0.6, 0);  // 長さを過ぎた: EffectDone (粒は無い: すぐ止まる)
    CHECK(h.runner.Events().size() == 1 && h.runner.Events()[0].name == game_x_effects::kEffectDoneEvent && h.runner.Events()[0].target == boom &&
          h.runner.Events()[0].text == "Boom");
    CHECK(!world->Find(boom)->playing);
    h.runner.Advance(s, 0.5, 0);
    CHECK(h.runner.Events().empty());

    // スクリプトの表: Play・Spawn (終わったら物ごと消える)。
    game_production::ScriptWorld w;
    w.scene = &s;
    w.registry = &h.registry;
    const auto* api = static_cast<const RmEffectsApi*>(game_x_effects::ScriptEffectsPart().table);
    const int plain = s.Create("ただの物");
    CHECK(api->command(&w, static_cast<uint64_t>(plain), RM_EFFECTS_PLAY) == 0);  // 部品が無い
    CHECK(api->command(&w, static_cast<uint64_t>(idle), RM_EFFECTS_PLAY) == 1);
    const uint64_t spawned = api->spawn(&w, "fx", 1, 2, 3, 0, 0, 1, 0);
    CHECK(spawned != 0);
    CHECK(api->spawn(&w, "", 0, 0, 0, 0, 0, 0, 0) == 0);
    const int sp = static_cast<int>(spawned);
    CHECK(s.Find(sp) && Near(Get<space3d::Transform>(s, sp).position.z, 3) && Get<EffectSource>(s, sp).spawned);
    h.runner.Advance(s, 0.1, 0);
    CHECK(world->Find(idle)->playing && api->query(&w, static_cast<uint64_t>(idle), RM_EFFECTS_PLAYING) == 1.f);
    CHECK(world->Find(sp) && world->Find(sp)->playing);
    h.runner.Advance(s, 1.0, 0);  // どちらも終わり: その場の物は消える (EffectDone は部品の物だけ)
    CHECK(s.Find(sp) == nullptr);
    CHECK(h.runner.Events().size() == 1 && h.runner.Events()[0].target == idle);
    // Stop: 材料を出すのをやめ、粒が消えたら止まる (EffectDone は届かない)。
    CHECK(api->command(&w, static_cast<uint64_t>(idle), RM_EFFECTS_PLAY) == 1);
    h.runner.Advance(s, 0.1, 0);
    CHECK(api->command(&w, static_cast<uint64_t>(idle), RM_EFFECTS_STOP) == 1);
    h.runner.Advance(s, 0.1, 0);
    CHECK(!world->Find(idle)->playing && h.runner.Events().empty());
}
