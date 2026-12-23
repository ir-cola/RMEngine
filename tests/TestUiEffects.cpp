// ゲーム UI の影・発光・ぼかしを取っておく (UiRenderer) のテスト。窓なしで Direct2D のビットマップに描いて比べる (GPU が要る)。

#include "Test.h"

#include "core/reflect/Data.h"
#include "platform/Gfx.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_ui/runtime/UiLayout.h"
#include "rm_engine/game_ui/runtime/UiRenderer.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace rm;
using namespace rm::game_ui;
using game_production::Scene;

namespace {

template <class T>
T* Part(Scene& s, int id) {
    game_production::Component* c = s.Find(id)->FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}
template <class T>
T* Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return Part<T>(s, id);
}

// UI を窓なしで Direct2D のビットマップに描き、ピクセル (BGRA) を読む。
struct UiCanvasShot {
    UINT width_ = 320, height_ = 200;
    platform::Gfx gfx;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> dc;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> target, copy;
    UiCanvasShot() = default;
    UiCanvasShot(UINT width, UINT height) : width_(width), height_(height) {}
    bool Init() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (!gfx.Init() || FAILED(gfx.D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc))) return false;
        const auto props = [](D2D1_BITMAP_OPTIONS o) { return D2D1::BitmapProperties1(o, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 120, 120); };
        dc->SetDpi(120, 120);  // (画面の拡大率 125%)
        return SUCCEEDED(dc->CreateBitmap({width_, height_}, nullptr, 0, props(D2D1_BITMAP_OPTIONS_TARGET), &target)) &&
               SUCCEEDED(dc->CreateBitmap({width_, height_}, nullptr, 0, props(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW), &copy));
    }
    bool Paint(UiRenderer& r, const Scene& s, const Affine& to) {
        dc->SetTarget(target.Get());
        dc->BeginDraw();
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        dc->Clear(D2D1::ColorF(0.2f, 0.35f, 0.3f, 1));
        UiScreen screen;
        screen.size = {static_cast<float>(width_) * 0.8f, static_cast<float>(height_) * 0.8f};  // (DIP: 120 dpi)
        r.Draw(dc.Get(), gfx, BuildUi(s, screen), to, {});
        return SUCCEEDED(dc->EndDraw());
    }
    std::vector<uint8_t> Draw(UiRenderer& r, const Scene& s, const Affine& to = {}) {
        std::vector<uint8_t> out;
        if (!Paint(r, s, to) || FAILED(copy->CopyFromBitmap(nullptr, target.Get(), nullptr))) return out;
        D2D1_MAPPED_RECT m{};
        if (FAILED(copy->Map(D2D1_MAP_OPTIONS_READ, &m))) return out;
        for (UINT y = 0; y < height_; ++y) out.insert(out.end(), m.bits + size_t{y} * m.pitch, m.bits + size_t{y} * m.pitch + width_ * 4);
        copy->Unmap();
        return out;
    }
};
// 一番違うピクセルの差 (0 .. 255。大きさが違う・空: 999)。
int MostApart(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    if (a.empty() || a.size() != b.size()) return 999;
    int most = 0;
    for (size_t i = 0; i < a.size(); ++i) most = std::max(most, std::abs(int{a[i]} - int{b[i]}));
    return most;
}

}  // namespace

// 影・発光・ぼかしの絵を取っておく (docs/FIX_LIST.md 5-i): 同じ見た目が 2 コマ続いたらエフェクトに通さない。取っておいた絵で
// 描いた画面は、毎回エフェクトに通した画面と同じ。中身が変わったら、そのコマから新しい見た目になる。
RM_TEST(GameUi_EffectsAreKeptWhileNothingChanges) {
    UiCanvasShot shot;
    if (!shot.Init()) {
        std::printf("  no graphics device\n");
        return;
    }
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<UiCanvas>(), &reflect::TypeOf<UiRect>(), &reflect::TypeOf<UiText>(), &reflect::TypeOf<UiImage>(), &reflect::TypeOf<UiBar>(),
                         &reflect::TypeOf<UiStyle>()},
                        {});
    const int canvas = s.Create("キャンバス");
    UiCanvas* c = Add<UiCanvas>(s, canvas);
    c->reference = {256, 160};
    const auto make = [&](Vec2 pos, Vec2 size, float turn) {
        const int id = s.Create("物", canvas);
        UiRect* r = Add<UiRect>(s, id);
        r->position = pos;
        r->size = size;
        r->rotation = turn;
        UiStyle* st = Add<UiStyle>(s, id);
        st->background.enabled = false;
        return id;
    };
    // 影 + 発光の文字 (少し回す)・影 (ずれ) のバー・ぼかした四角・画面の端にはみ出す光る絵。
    const int text = make({-40, -30}, {120, 40}, 7);
    Add<UiText>(s, text)->text = "光 Aa";
    Part<UiStyle>(s, text)->shadow.enabled = Part<UiStyle>(s, text)->glow.enabled = true;
    const int bar = make({40, 30}, {90, 20}, 0);
    Add<UiBar>(s, bar)->value = 0.6f;
    Part<UiStyle>(s, bar)->shadow.enabled = true;
    Part<UiStyle>(s, bar)->shadow.offset = {5, 7};
    const int blur = make({-70, 40}, {50, 40}, 0);
    Add<UiImage>(s, blur)->color = {0.9f, 0.3f, 0.2f, 0.8f};
    Part<UiStyle>(s, blur)->blur.enabled = true;
    Part<UiStyle>(s, blur)->blur.radius = 6;
    const int edge = make({110, -60}, {60, 40}, 0);
    Add<UiImage>(s, edge)->color = {0.4f, 0.6f, 1, 0.9f};
    Part<UiStyle>(s, edge)->glow.enabled = true;
    Part<UiStyle>(s, edge)->glow.radius = 20;

    UiRenderer kept;
    const auto fresh = [&](const Affine& to = {}) {  // (毎回新しいレンダラー: 必ずエフェクトに通す)
        UiRenderer r;
        std::vector<uint8_t> out = shot.Draw(r, s, to);
        CHECK(r.LastEffects().filtered == 4 && r.LastEffects().reused == 0);
        return out;
    };
    const auto draw = [&](int filtered, int reused, const Affine& to = {}) {
        const std::vector<uint8_t> out = shot.Draw(kept, s, to);
        CHECK(kept.LastEffects().filtered == filtered && kept.LastEffects().reused == reused);
        const int apart = MostApart(out, fresh(to));
        if (apart > 2) std::printf("  apart %d\n", apart);
        CHECK(apart <= 2);
        return out;
    };
    const std::vector<uint8_t> first = draw(4, 0);
    draw(0, 4);
    CHECK(kept.LastEffects().baked == 4);
    CHECK(MostApart(draw(0, 4), first) <= 2 && kept.LastEffects().baked == 0);
    // 中身・色・場所が変わった物だけ、そのコマはエフェクトに通す。次のコマでまた取っておく。
    Part<UiText>(s, text)->text = "影 Bb";
    CHECK(MostApart(draw(1, 3), first) > 20);
    draw(0, 4);
    Part<UiText>(s, text)->visible = 1;  // (文字送り: 保存しない欄)
    draw(1, 3);
    Part<UiBar>(s, bar)->value = 0.3f;
    Part<UiStyle>(s, blur)->blur.radius = 9;
    draw(2, 2);
    Part<UiRect>(s, edge)->position.y += 3;
    draw(1, 3);
    draw(0, 4);
    // 薄さだけが変わる絵 (光が脈打つ): 取っておいた絵のまま、薄く描く。文字は作り直す。
    for (const float a : {0.8f, 0.35f, 0.6f}) {
        Part<UiRect>(s, edge)->live.alpha = a;
        draw(0, 4);
    }
    // 画面ごと動いた・大きさが変わった: 全部。
    draw(4, 0, Translate({3.3f, -2}));
    draw(0, 4, Translate({3.3f, -2}));
    // 絵を読み直す (Forget) と、取っておいた物も捨てる。
    kept.Forget();
    draw(4, 0);
}

// 計測 (環境変数 RM_BENCH_UI=1 のときだけ。窓を出さない): 2560 x 1440 に、光るロゴの大きさの絵 (1200 x 400) を 1 枚。
// 1 コマ = 描いて GPU が終わるまで。止まっている (取っておいた絵) と、毎コマ少し動く (毎コマエフェクト)。
RM_TEST(Bench_UiGlow) {
    char* on = nullptr;
    size_t length = 0;
    const bool run = _dupenv_s(&on, &length, "RM_BENCH_UI") == 0 && on && *on == '1';
    std::free(on);
    if (!run) return;
    UiCanvasShot shot(2560, 1440);
    if (!shot.Init()) return;
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<UiCanvas>(), &reflect::TypeOf<UiRect>(), &reflect::TypeOf<UiImage>(), &reflect::TypeOf<UiStyle>()}, {});
    const int canvas = s.Create("キャンバス");
    Add<UiCanvas>(s, canvas);
    const int logo = s.Create("ロゴ", canvas);
    Add<UiRect>(s, logo)->size = {1200, 400};
    Add<UiImage>(s, logo);
    UiStyle* st = Add<UiStyle>(s, logo);
    st->background.enabled = false;
    st->glow.enabled = true;
    st->glow.radius = 26;
    D3D11_QUERY_DESC qd{D3D11_QUERY_EVENT, 0};
    Microsoft::WRL::ComPtr<ID3D11Query> done;
    if (FAILED(shot.gfx.D3D()->CreateQuery(&qd, &done))) return;
    for (const bool moves : {true, false, true, false}) {
        UiRenderer r;
        std::vector<double> ms;
        for (int frame = 0; frame < 220; ++frame) {
            if (moves) Part<UiRect>(s, logo)->position.x = static_cast<float>(frame % 7) * 0.4f;
            const auto from = std::chrono::steady_clock::now();
            shot.Paint(r, s, {});
            shot.gfx.D3DContext()->End(done.Get());
            while (shot.gfx.D3DContext()->GetData(done.Get(), nullptr, 0, 0) == S_FALSE) {}
            if (frame >= 20) ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
        }
        std::sort(ms.begin(), ms.end());
        std::printf("  glow %-6s median %.2f ms / 95%% %.2f ms (effects %d, kept %d)\n", moves ? "moves" : "still", ms[ms.size() / 2], ms[ms.size() * 95 / 100],
                    r.LastEffects().filtered, r.LastEffects().reused);
    }
}
