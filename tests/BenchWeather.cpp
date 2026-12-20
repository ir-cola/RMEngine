// 天候の重さの計測 (docs/FIX_LIST.md 1): シーンビューと同じ流れ (描き手の PrepareFrame / Prepare → space3d::Renderer::Render)
// を窓を出さずに回し、天候なしと比べる。GPU と時間が要るので、ふつうのテストの実行では何もしない:
//
//   powershell -NoProfile -ExecutionPolicy Bypass -File tools\benchweather\run.ps1 [-Counts 500,1000,2000] [-Frames 90] [-Size 1920x1080]
//
// (run.ps1 が RM_BENCH_WEATHER=1 にして RMTests.exe Bench_Weather を走らせる)。出すもの (中央値、1 フレーム):
//   frame      1 フレームの長さ (中央値。GPU を 3 フレームまで先に流す: CPU と GPU の遅いほう - シーンビューの FPS は
//              およそ 1000 / これ)
//   天候 CPU   描き手の PrepareFrame + Prepare (当たる形を集める・見本の地図・場所の格子 ...)
//   描く CPU   Renderer::Render (向きの地図の準備・天候の ExtraDraw の CPU の分を含む)
//   GPU        Render の GPU の時間 (タイムスタンプ)
//   地図       影と向きの地図を描いた枚数 / そのまま使った枚数 (平均)。ways: 天候が頼んだ向きの地図の数
//
// 場面: 地面 (200 m 四方) と箱 N 個 (2.5 m おき)。太陽 1 つ (影つき)。カメラは
//   move  まわりをゆっくり回る (1 フレームに約 10 cm: シーンビューでカメラを動かしている間)
//   still 止まったまま描き直す (ギズモにさわっている間など)
//   pair  move に加えて、別の所から見る 2 枚目の絵 (ゲームビューやカメラのプレビュー) を毎フレーム描く
// RM_BENCH_LOOKUP=linear: シーンビューの 0.0.188 までの「id から置き場所」(一覧を頭から探す) をまねる。既定は索引。
// RM_BENCH_MESH=ball: 物を細かい球 (三角形 3072 個: モデルの代わり) にする。既定は箱 (12 個)。
// RM_BENCH_IMAGE=<フォルダ>: 各場合の最後のフレームの絵を <天気>_<数>_<カメラ>.ppm に書く (直す前後の絵の比較)。
// RM_BENCH_DROP=surface,solids,extras,shapes: 天候が出した物のうち、その名前の物を外して描く (どれがどれだけ重いかの切り分け。
//   surface: 面の濡れと雪 / solids: 積もった雪の層 / extras: 降る粒・雨の幕・稲妻 / shapes: 向きの地図の当たる形)。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "platform/Gfx.h"
#include "platform/Win.h"
#include "rm_engine/climate/runtime/Climate.h"
#include "rm_engine/climate/runtime/Register.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_3d/runtime/WorldDraw.h"
#include "rm_engine/space3d/runtime/Mesh.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"
#include "rm_engine/weather/runtime/Register.h"
#include "rm_engine/weather/runtime/Weather.h"
#include "rm_engine/weather_x_climate/runtime/Register.h"

#include <d3d11.h>
#include <objbase.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "ole32.lib")

using namespace rm;
using namespace rm::space3d;
using Microsoft::WRL::ComPtr;

namespace {

std::string Env(const char* name) {
    char buffer[512];
    const DWORD n = GetEnvironmentVariableA(name, buffer, sizeof(buffer));
    return n > 0 && n < sizeof(buffer) ? std::string(buffer, n) : std::string();
}

std::vector<int> Numbers(const std::string& text, std::vector<int> fallback) {
    std::vector<int> out;
    size_t at = 0;
    while (at < text.size()) {
        const size_t end = text.find_first_of(",x ", at);
        const std::string part = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
        if (!part.empty()) out.push_back(std::atoi(part.c_str()));
        if (end == std::string::npos) break;
        at = end + 1;
    }
    return out.empty() ? fallback : out;
}

double Median(std::vector<double> v) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

enum class Sky { None, Rain, Snow, Blizzard, Climate };
const char* NameOf(Sky s) {
    switch (s) {
        case Sky::None: return "none";
        case Sky::Rain: return "rain";
        case Sky::Snow: return "snow";
        case Sky::Blizzard: return "blizzard";
        case Sky::Climate: return "climate";
    }
    return "?";
}

// 場面 1 つ (シーンと、エンティティの置き場所・形)。
struct Stage {
    game_production::Scene scene;
    struct Placed {
        int id = 0;
        Mat4 world;
    };
    std::vector<Placed> placed;
    std::unordered_map<int, size_t> index;
    std::vector<MeshDraw> meshes;
    std::vector<DrawMaterial> materials{DrawMaterial{}};
    const GpuMesh* shape = nullptr;  // 物の形 (箱か、RM_BENCH_MESH=ball のときは細かい球)
};

// 細かい球 (三角形 `around` x `up` x 2 ほど: モデルの代わり。向きの地図の描き直しが重くなる)。
MeshData Ball(int around, int up) {
    MeshData ball;
    for (int j = 0; j <= up; ++j) {
        for (int i = 0; i <= around; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(around) * 6.2831853f, v = static_cast<float>(j) / static_cast<float>(up) * 3.1415926f;
            const Vec3 n{std::sin(v) * std::cos(u), std::cos(v), std::sin(v) * std::sin(u)};
            ball.vertices.push_back({n * 0.5f, n, {static_cast<float>(i) / static_cast<float>(around), static_cast<float>(j) / static_cast<float>(up)}});
        }
    }
    for (int j = 0; j < up; ++j) {
        for (int i = 0; i < around; ++i) {
            const uint32_t a = static_cast<uint32_t>(j * (around + 1) + i), b = a + 1, c = a + static_cast<uint32_t>(around) + 1, d = c + 1;
            ball.indices.insert(ball.indices.end(), {a, c, b, b, c, d});
        }
    }
    ComputeBounds(ball);
    return ball;
}

void Build(Stage& s, Sky sky, int count, const GpuMesh* box, const GpuMesh* ball) {
    using namespace rm::weather;
    s.scene.SetComponentTypes({&reflect::TypeOf<space3d::Transform>()});
    if (sky == Sky::Climate) {
        s.scene.SetSettingTypes({&reflect::TypeOf<climate::ClimateSettings>(), &reflect::TypeOf<climate::ClimateMap>(), &reflect::TypeOf<Weather>()});
        // 気候あり: 1 ℃ (気候があるときは場所の気温で雨と雪に分ける: 両方の粒を用意する)。
        s.scene.Setting<climate::ClimateSettings>()->temperature = 1.f;
    } else if (sky != Sky::None) {
        s.scene.SetSettingTypes({&reflect::TypeOf<Weather>()});
    }
    if (Weather* w = s.scene.Setting<Weather>()) {
        ApplyPreset(*w, sky == Sky::Snow ? WeatherPreset::Snow : sky == Sky::Blizzard ? WeatherPreset::Blizzard : WeatherPreset::Rain);
    }
    s.materials[0].color = {0.7f, 0.7f, 0.72f, 1};
    auto add = [&](const Transform& t) {
        const int id = s.scene.Create("箱");
        s.index[id] = s.placed.size();
        s.placed.push_back({id, LocalMatrix(t)});
    };
    Transform ground;
    ground.position = {0, -0.1f, 0};
    ground.scale = {200, 0.2f, 200};
    add(ground);
    const int cols = static_cast<int>(std::ceil(std::sqrt(static_cast<float>(count))));
    for (int i = 0; i < count; ++i) {
        Transform t;
        t.position = {(static_cast<float>(i % cols) - cols * 0.5f) * 2.5f, 0.5f + static_cast<float>(i % 3), (static_cast<float>(i / cols) - cols * 0.5f) * 2.5f};
        t.rotation = {0, static_cast<float>(i * 13 % 90), 0};
        if (i % 17 == 0) t.scale = {2.4f, 0.2f, 2.4f}, t.position.y = 3.5f;  // (屋根: 下に雨が届かない)
        add(t);
    }
    s.shape = ball ? ball : box;
    for (const Stage::Placed& p : s.placed) {
        MeshDraw m;
        m.mesh = p.id == s.placed.front().id ? box : s.shape;  // (地面は箱)
        m.world = p.world;
        m.materials = s.materials;
        s.meshes.push_back(m);
    }
}

void SavePicture(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* picture, const std::string& path) {
    if (!picture) return;
    D3D11_TEXTURE2D_DESC td{};
    picture->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &staging))) return;
    ctx->CopyResource(staging.Get(), picture);
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return;
    FILE* out = nullptr;
    if (fopen_s(&out, path.c_str(), "wb") == 0 && out) {
        std::fprintf(out, "P6\n%u %u\n255\n", td.Width, td.Height);
        std::vector<uint8_t> row(td.Width * 3);
        for (UINT y = 0; y < td.Height; ++y) {
            const auto* src = static_cast<const uint8_t*>(map.pData) + static_cast<size_t>(y) * map.RowPitch;
            for (UINT x = 0; x < td.Width; ++x) row[x * 3] = src[x * 4 + 2], row[x * 3 + 1] = src[x * 4 + 1], row[x * 3 + 2] = src[x * 4];
            std::fwrite(row.data(), 1, row.size(), out);
        }
        std::fclose(out);
    }
    ctx->Unmap(staging.Get(), 0);
}

// 1 つの絵 (シーンビューの絵 1 枚ぶん: レンダラーと描き手)。
struct View {
    Renderer renderer;
    std::vector<std::unique_ptr<game_x_3d::WorldDrawer>> drawers;
    std::vector<ExtraDraw> extras;
};

struct Times {
    std::vector<double> weather, render, gpu;
    double drawn = 0, kept = 0, ways = 0;
};

// GPU の時間: フレームごとのタイムスタンプ (3 フレームまで先に流す。毎フレーム待つと、ノートの GPU は待つ間に
// 速さを落とし、重い場合ほど速く見えた)。
struct GpuClock {
    struct Slot {
        ComPtr<ID3D11Query> disjoint, begin, end;
        bool used = false, counted = false;
    };
    Slot slots[4];
    size_t next = 0;
    void Begin(ID3D11Device* device, ID3D11DeviceContext* ctx, Times* times) {
        Slot& s = slots[next % 4];
        Read(ctx, s, times);
        if (!s.disjoint) {
            D3D11_QUERY_DESC dq{D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, tq{D3D11_QUERY_TIMESTAMP, 0};
            device->CreateQuery(&dq, &s.disjoint);
            device->CreateQuery(&tq, &s.begin);
            device->CreateQuery(&tq, &s.end);
        }
        ctx->Begin(s.disjoint.Get());
        ctx->End(s.begin.Get());
    }
    void End(ID3D11DeviceContext* ctx, bool counted) {
        Slot& s = slots[next % 4];
        ctx->End(s.end.Get());
        ctx->End(s.disjoint.Get());
        s.used = true;
        s.counted = counted;
        ++next;
    }
    static void Read(ID3D11DeviceContext* ctx, Slot& s, Times* times) {
        if (!s.used) return;
        s.used = false;
        // (待つ間は流し直さない: GetData を休みなく呼ぶと毎回コマンドを GPU へ送り直し、それだけで何 ms も遅れた)
        ctx->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
        while (ctx->GetData(s.disjoint.Get(), &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_FALSE) Sleep(0);
        UINT64 a = 0, b = 0;
        while (ctx->GetData(s.begin.Get(), &a, sizeof(a), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_FALSE) Sleep(0);
        while (ctx->GetData(s.end.Get(), &b, sizeof(b), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_FALSE) Sleep(0);
        if (s.counted && times && !dj.Disjoint && dj.Frequency > 0) times->gpu.push_back(static_cast<double>(b - a) * 1000.0 / static_cast<double>(dj.Frequency));
    }
    void Drain(ID3D11DeviceContext* ctx, Times* times) {
        for (Slot& s : slots) Read(ctx, s, times);
    }
};

ID3D11Texture2D* DrawOne(platform::Gfx& gfx, Stage& s, View& v, const RuntimeRegistry& reg, bool linear, Vec3 eye, uint32_t width, uint32_t height,
                         Times* times, GpuClock* clock, Times* gpuTimes) {
    ID3D11DeviceContext* ctx = gfx.D3DContext();
    game_x_3d::WorldDrawFrame wf{s.scene, gfx,
                                 [&s, linear](int id) -> const Mat4* {
                                     if (linear) {
                                         for (const Stage::Placed& p : s.placed) {
                                             if (p.id == id) return &p.world;
                                         }
                                         return nullptr;
                                     }
                                     const auto it = s.index.find(id);
                                     return it == s.index.end() ? nullptr : &s.placed[it->second].world;
                                 },
                                 1.f / 60.f, false, {}, {}, {}, &reg, "scene"};
    const GpuMesh* box = v.renderer.ShapeOf(Shape::Box);
    wf.model = [&s, box, linear](int id) -> const GpuMesh* {
        const GpuMesh* shape = id == s.placed.front().id ? box : s.shape;
        if (linear) {
            for (const Stage::Placed& p : s.placed) {
                if (p.id == id) return shape;
            }
            return nullptr;
        }
        return s.index.contains(id) ? shape : nullptr;
    };
    RenderFrame f;
    f.width = width;
    f.height = height;
    f.clear = {0.55f, 0.6f, 0.66f, 1};
    f.view = LookAt(eye, {0, 1, 0}, {0, 1, 0});
    f.projection = Perspective(60, static_cast<float>(width) / static_cast<float>(height), 0.1f, 1000);
    f.meshes = s.meshes;
    Light sun;
    sun.direction = {-0.45f, -1.f, 0.3f};
    f.lights = std::span(&sun, 1);
    f.shadows = true;
    f.dt = 1.f / 60.f;
    const auto c0 = std::chrono::steady_clock::now();
    v.extras.clear();
    for (const auto& d : v.drawers) {
        game_x_3d::FrameAdditions add;
        d->PrepareFrame(wf, add);
        if (f.mapDirections.empty() && !add.mapDirections.empty()) {
            f.mapDirections = add.mapDirections;
            f.mapShapes = add.mapShapes;
            f.mapMovingOnly = add.mapMovingOnly;
            f.mapReach = add.mapReach;
        }
        if (!f.surface) f.surface = add.surface;
        if (f.solids.empty()) f.solids = add.solids;
        if (!(f.fog.a > 0)) f.fog = add.fog;
    }
    for (const auto& d : v.drawers) d->Prepare(wf, v.extras);
    f.extras = v.extras;
    static const std::string drop = Env("RM_BENCH_DROP");  // (切り分け: 天候の出した物を外して描く)
    if (drop.find("shapes") != std::string::npos) f.mapShapes = {};
    if (drop.find("surface") != std::string::npos) f.surface = nullptr;
    if (drop.find("extras") != std::string::npos) f.extras = {};
    if (drop.find("solids") != std::string::npos) f.solids = {};
    const auto c1 = std::chrono::steady_clock::now();
    if (clock) clock->Begin(gfx.D3D(), ctx, gpuTimes);
    ID3D11Texture2D* picture = v.renderer.Render(ctx, f);
    if (clock) clock->End(ctx, times != nullptr);
    const auto c2 = std::chrono::steady_clock::now();
    if (times) {
        times->weather.push_back(std::chrono::duration<double, std::milli>(c1 - c0).count());
        times->render.push_back(std::chrono::duration<double, std::milli>(c2 - c1).count());
        times->drawn += static_cast<double>(v.renderer.LastStats().mapsDrawn);
        times->kept += static_cast<double>(v.renderer.LastStats().mapsKept);
        times->ways += static_cast<double>(f.mapDirections.size());
    }
    return picture;
}

}  // namespace

RM_TEST(Bench_Weather) {
    if (Env("RM_BENCH_WEATHER") != "1") return;  // (ふつうのテストの実行では何もしない)
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    platform::Gfx gfx;
    if (!gfx.Init()) {
        std::printf("  no graphics device\n");
        return;
    }
    const std::vector<int> counts = Numbers(Env("RM_BENCH_COUNTS"), {500, 1000, 2000});
    const int frames = std::max(Numbers(Env("RM_BENCH_FRAMES"), {90})[0], 5);
    const std::vector<int> size = Numbers(Env("RM_BENCH_SIZE"), {1920, 1080});
    const uint32_t width = static_cast<uint32_t>(std::max(size[0], 64)), height = static_cast<uint32_t>(std::max(size.size() > 1 ? size[1] : size[0], 64));
    const bool linear = Env("RM_BENCH_LOOKUP") == "linear";
    const bool heavy = Env("RM_BENCH_MESH") == "ball";
    const std::string imageDir = Env("RM_BENCH_IMAGE");
    std::vector<std::string> skies = {"none", "rain", "snow", "blizzard", "climate"}, cameras = {"move", "still", "pair"};
    if (const std::string only = Env("RM_BENCH_SKIES"); !only.empty()) {
        skies.clear();
        for (size_t at = 0; at <= only.size();) {
            const size_t end = only.find(',', at);
            skies.push_back(only.substr(at, end == std::string::npos ? std::string::npos : end - at));
            if (end == std::string::npos) break;
            at = end + 1;
        }
    }
    if (const std::string only = Env("RM_BENCH_CAMERAS"); !only.empty()) {
        cameras.clear();
        for (size_t at = 0; at <= only.size();) {
            const size_t end = only.find(',', at);
            cameras.push_back(only.substr(at, end == std::string::npos ? std::string::npos : end - at));
            if (end == std::string::npos) break;
            at = end + 1;
        }
    }
    RuntimeRegistry reg;
    weather::RegisterRuntime(reg);
    climate::RegisterRuntime(reg);
    weather_x_climate::RegisterRuntime(reg);
    std::printf("  GPU: %s / %ux%u / %d frames / lookup %s / %s\n", gfx.GpuName().c_str(), width, height, frames, linear ? "linear" : "index",
                heavy ? "balls (3072 triangles)" : "boxes");
    std::printf("  %-9s %5s %-6s %9s %9s %9s %9s %9s %13s %5s\n", "weather", "count", "camera", "frame", "wthr-CPU", "draw-CPU", "GPU", "GPU-max", "maps drawn/kept", "ways");
    for (const int count : counts) {
        for (const std::string& skyName : skies) {
            Sky sky = Sky::None;
            for (const Sky k : {Sky::None, Sky::Rain, Sky::Snow, Sky::Blizzard, Sky::Climate}) {
                if (skyName == NameOf(k)) sky = k;
            }
            for (const std::string& camera : cameras) {
                View scene, game;
                std::string error;
                if (!scene.renderer.Init(gfx.D3D(), &error) || !game.renderer.Init(gfx.D3D(), &error)) {
                    std::printf("  renderer: %s\n", error.c_str());
                    return;
                }
                for (View* v : {&scene, &game}) {
                    for (const auto& d : reg.Contributions<game_x_3d::WorldDrawInfo>(game_x_3d::kWorldDrawPoint)) {
                        if (d.item->create) v->drawers.push_back(d.item->create());
                    }
                }
                Stage stage;
                std::shared_ptr<const GpuMesh> ball;
                if (heavy) ball = scene.renderer.Upload(Ball(64, 24), &error);  // (三角形 3072 個)
                Build(stage, sky, count, scene.renderer.ShapeOf(Shape::Box), ball.get());
                const bool move = camera != "still", pair = camera == "pair";
                Times t;
                GpuClock clock;
                ID3D11Texture2D* last = nullptr;
                std::vector<double> walls;  // フレームの始まりから次の始まりまで
                auto before = std::chrono::steady_clock::now();
                for (int frame = 0; frame < frames + 15; ++frame) {
                    const auto now = std::chrono::steady_clock::now();
                    if (frame > 15) walls.push_back(std::chrono::duration<double, std::milli>(now - before).count());
                    before = now;
                    const float a = move ? static_cast<float>(frame) * 0.004f : 0.f;
                    const Vec3 eye{std::sin(a) * 25.f, 8.f, std::cos(a) * 25.f};
                    last = DrawOne(gfx, stage, scene, reg, linear, eye, width, height, frame >= 15 ? &t : nullptr, &clock, &t);
                    if (pair) DrawOne(gfx, stage, game, reg, linear, {-30.f, 5.f, 10.f}, 1280, 720, nullptr, nullptr, nullptr);
                }
                clock.Drain(gfx.D3DContext(), &t);
                // 1 フレームの長さ (CPU と GPU の遅いほう: シーンビューの FPS は 1000 / これ)。
                const double wall = Median(walls);
                if (!imageDir.empty()) {
                    // (最後の絵: 止めた所からもう一度。move は最後の角度のまま)
                    SavePicture(gfx.D3D(), gfx.D3DContext(), last, imageDir + "\\" + skyName + "_" + std::to_string(count) + "_" + camera + ".ppm");
                }
                const double n = static_cast<double>(std::max<size_t>(t.weather.size(), 1));
                std::printf("  %-9s %5d %-6s %9.2f %9.2f %9.2f %9.2f %9.2f %6.1f / %4.1f %5.1f\n", skyName.c_str(), count, camera.c_str(), wall, Median(t.weather), Median(t.render),
                            Median(t.gpu), t.gpu.empty() ? 0.0 : *std::max_element(t.gpu.begin(), t.gpu.end()), t.drawn / n, t.kept / n, t.ways / n);
                std::fflush(stdout);
            }
        }
    }
}
