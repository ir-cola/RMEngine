// プロファイラ (base/Profiler): 入れ子・まとめ方・カテゴリー・記録しないときと記録するときの 1 区切りの重さ。

#include "Test.h"

#include "base/Profiler.h"
#include "platform/GpuProfiler.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <span>
#include <string>
#include <thread>

#pragma comment(lib, "d3d11.lib")

using namespace rm;

namespace {

void Spin(double ms) {
    const auto t0 = std::chrono::steady_clock::now();
    while (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() < ms) {
    }
}

const profile::Node* Child(const profile::Tree& t, const std::vector<int>& from, const char* name) {
    for (const int i : from) {
        if (profile::NameOf(t.nodes[static_cast<size_t>(i)].name) == name) return &t.nodes[static_cast<size_t>(i)];
    }
    return nullptr;
}

}  // namespace

RM_TEST(Profiler_NestsAndSums) {
    profile::SetRecording(false);
    profile::Clear();
    {
        RM_PROFILE("記録しない", profile::Category::Editor);
    }
    CHECK(profile::NewFrame() == 0);
    profile::SetRecording(true);
    const uint64_t first = profile::NewFrame();
    CHECK(first != 0);
    {
        RM_PROFILE("ゲーム", profile::Category::Editor);
        {
            const profile::Scope scripts(profile::Intern("スクリプト", profile::Category::Scripts));
            for (int i = 0; i < 3; ++i) {
                const profile::Scope one("敵", profile::Category::Inherit);
                Spin(0.2);
            }
        }
        {
            RM_PROFILE("システム", profile::Category::Systems);
            Spin(0.3);
        }
        // ほかのスレッドの区切りは記録しない。
        std::thread([] { const profile::Scope other("別のスレッド", profile::Category::Inherit); }).join();
        {
            const profile::Suppress quiet;
            RM_PROFILE("隠した区切り", profile::Category::Editor);
        }
    }
    CHECK(profile::NewFrame() == first + 1);
    CHECK(profile::History().size() == 1);
    const profile::Frame& f = profile::History().back();
    CHECK(f.number == first && f.samples.size() == 6 && f.intervalMs >= 0.8f && !f.truncated);
    const profile::Tree t = profile::BuildTree(f);
    CHECK(t.roots.size() == 1);
    const profile::Node* game = Child(t, t.roots, "ゲーム");
    CHECK(game != nullptr);
    if (game) {
        const profile::Node* scripts = Child(t, game->children, "スクリプト");
        CHECK(scripts && scripts->calls == 1 && scripts->children.size() == 1);
        if (scripts && !scripts->children.empty()) {
            const profile::Node& enemy = t.nodes[static_cast<size_t>(scripts->children[0])];
            CHECK(enemy.calls == 3 && enemy.ms >= 0.55f && enemy.depth == 2);
            CHECK(scripts->ms >= enemy.ms && game->ms >= scripts->ms);
        }
        CHECK(!Child(t, game->children, "別のスレッド") && !Child(t, game->children, "隠した区切り"));
        // 多い順: スクリプト (0.6 ms) がシステム (0.3 ms) より前。
        CHECK(!game->children.empty() && profile::NameOf(t.nodes[static_cast<size_t>(game->children[0])].name) == "スクリプト");
    }
    const profile::ByCategory by = profile::Categories(f);
    CHECK(by.ms[static_cast<size_t>(profile::Category::Scripts)] >= 0.55f);   // (「敵」は親の色を継ぐ)
    CHECK(by.ms[static_cast<size_t>(profile::Category::Systems)] >= 0.25f);
    CHECK((profile::Depths(f) == std::vector<int>{0, 1, 2, 2, 2, 1}));
    // 2 フレーム分を合わせると 1 フレームあたりになる。
    const profile::Frame* twice[] = {&f, &f};
    const profile::Tree both = profile::BuildTree(std::span<const profile::Frame* const>(twice, 2));
    const profile::Node* again = Child(both, both.roots, "ゲーム");
    CHECK(again && game && std::abs(again->ms - game->ms) < 0.001f && again->calls == 1);
    profile::AttachGpu(first, 2.5f, {{profile::Intern("影"), 0, 1.0f}});
    CHECK(profile::History().back().gpuMs == 2.5f && profile::History().back().gpu.size() == 1);
    // 区切りの無いフレームは履歴に入れない。
    profile::NewFrame();
    CHECK(profile::History().size() == 1);
    profile::SetRecording(false);
    profile::Clear();
}

RM_TEST(Profiler_KeepsAtMostSomeSamplesAndFrames) {
    profile::SetRecording(true);
    profile::NewFrame();
    const uint32_t name = profile::Intern("たくさん");
    for (size_t i = 0; i < profile::kMaxSamples + 10; ++i) {
        const profile::Scope s(name);
    }
    profile::NewFrame();
    CHECK(profile::History().back().samples.size() == profile::kMaxSamples && profile::History().back().truncated);
    for (size_t i = 0; i < profile::kHistory + 5; ++i) {
        const profile::Scope s(name);
        profile::NewFrame();
    }
    CHECK(profile::History().size() == profile::kHistory);
    profile::SetRecording(false);
    profile::Clear();
}

// 計らないときの負担はほぼ無く、計るときも軽い (1 区切りあたりの時間を出し、上限を確かめる)。
RM_TEST(Profiler_CostPerScope) {
    const uint32_t name = profile::Intern("重さ");
    profile::SetRecording(false);
    profile::Clear();
    volatile uint64_t sink = 0;
    auto run = [&](int count, bool scoped) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < count; ++i) {
            if (scoped) {
                const profile::Scope s(name);
                sink = sink + 1;
            } else {
                sink = sink + 1;
            }
        }
        return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / count;
    };
    constexpr int kOff = 5'000'000;
    // (ほかの仕事に押されても揺れないように、何回かの一番速いもの)
    double bare = 1e9, off = 1e9;
    for (int i = 0; i < 3; ++i) {
        bare = std::min(bare, run(kOff, false));
        off = std::min(off, run(kOff, true));
    }
    profile::SetRecording(true);
    double on = 0;
    constexpr int kFrames = 50, kPerFrame = 2000;
    for (int f = 0; f < kFrames; ++f) {
        profile::NewFrame();
        on += run(kPerFrame, true);
    }
    on /= kFrames;
    profile::SetRecording(false);
    profile::Clear();
    std::printf("    1 区切り: 記録しないとき %.2f ns (区切りなし %.2f ns) / 記録するとき %.1f ns\n", off, bare, on);
#ifdef _DEBUG
    CHECK(off - bare < 100 && on < 5000);
#else
    CHECK(off - bare < 5 && on < 500);
#endif
}

// GPU のタイムスタンプ (WARP: GPU の無い PC でも動く): 区切りが何フレームか後でそのフレームに付く。
RM_TEST(Profiler_GpuSectionsArrive) {
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context))) {
        std::printf("    (Direct3D 11 が使えないので飛ばしました)\n");
        return;
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = 256;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
    CHECK(SUCCEEDED(device->CreateTexture2D(&td, nullptr, &texture)));
    CHECK(SUCCEEDED(device->CreateRenderTargetView(texture.Get(), nullptr, &target)));
    profile::Clear();
    profile::SetRecording(true);
    const uint32_t name = profile::Intern("GPU のテスト");
    auto& gpu = platform::GpuProfiler::Get();
    bool arrived = false;
    for (int i = 0; i < 200 && !arrived; ++i) {
        const uint64_t frame = profile::NewFrame();
        gpu.BeginFrame(device.Get(), context.Get(), frame);
        {
            RM_PROFILE("CPU の区切り", profile::Category::Draw);
            const platform::PassScope pass(name);
            const float red[4] = {1, 0, 0, 1};
            if (target) context->ClearRenderTargetView(target.Get(), red);
        }
        gpu.EndFrame();
        context->Flush();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        for (const profile::Frame& f : profile::History()) {
            if (f.gpuMs >= 0 && f.gpu.size() == 1 && f.gpu[0].name == name && f.gpu[0].ms >= 0 && f.gpu[0].ms <= f.gpuMs + 0.001f) arrived = true;
        }
    }
    CHECK(arrived);
    gpu.Release();
    profile::SetRecording(false);
    profile::Clear();
}

// 起きたこと (Note): どのスレッドからでも、その時のフレームに入り、同じ名前は足す。長いコマ (SlowFrames) と区切りの外の時間
// (Unrecorded)。ときどき長くなるコマの原因を探す道 (docs/FIX_LIST.md 5-g)。
RM_TEST(Profiler_NotesAndSlowFrames) {
    profile::Clear();
    profile::Note("記録しない間", 1);  // (記録していない: 入らない)
    profile::SetRecording(true);
    profile::NewFrame();
    {
        RM_PROFILE("ふつう", profile::Category::Editor);
        profile::Note("ファイル", 2);
        std::thread([] {
            profile::Note("ファイル", 3);
            profile::Note("作業スレッド", 1);
        }).join();
        Spin(1);
    }
    for (int i = 0; i < 9; ++i) {
        profile::NewFrame();
        RM_PROFILE("ふつう", profile::Category::Editor);
        Spin(1);
    }
    profile::NewFrame();
    {
        RM_PROFILE("ふつう", profile::Category::Editor);
        Spin(1);
    }
    Spin(8);  // (区切りの外で長くなるコマ)
    profile::NewFrame();
    {
        RM_PROFILE("ふつう", profile::Category::Editor);
        Spin(1);
    }
    profile::NewFrame();
    profile::SetRecording(false);
    const auto& h = profile::History();
    CHECK(h.size() == 12);
    if (h.size() != 12) return;
    CHECK(h[0].notes.size() == 2);
    float file = 0, work = 0;
    int fileCalls = 0;
    for (const profile::Happening& n : h[0].notes) {
        if (profile::NameOf(n.name) == "ファイル") file = n.amount, fileCalls = n.count;
        if (profile::NameOf(n.name) == "作業スレッド") work = n.amount;
        CHECK(profile::NameOf(n.name) != "記録しない間");
    }
    CHECK(file == 5 && fileCalls == 2 && work == 1);
    CHECK(h[1].notes.empty());
    std::vector<const profile::Frame*> frames;
    for (const profile::Frame& f : h) frames.push_back(&f);
    const std::vector<size_t> slow = profile::SlowFrames(frames, 4);
    // (本当の時間を測る: PC が忙しいとほかのコマも長くなるので、わざと長くしたコマが入っていることを見る)
    CHECK(std::find(slow.begin(), slow.end(), size_t{10}) != slow.end());
    CHECK(profile::Unrecorded(h[10]) > 6.f && profile::Unrecorded(h[1]) < 1.f);
    bool told = false;
    for (const std::string& line : profile::ReportBody(frames)) told = told || line.starts_with("長いコマ 10 番目");
    CHECK(told);
    profile::Clear();
}
