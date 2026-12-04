// 絵の仕上げ (docs/POST_EFFECTS.md): トーンマップの式 (ニュートラルは丸め始めまで恒等・どれも単調で 1 を超えない)・
// 自動露出の式 (中間の灰色に合わせる・範囲で切る・慣れる速さ)・ブルームの段の数とやわらかいしきい値・設定「仕上げ」からレンダラーの数へ・カメラの上書き・
// 仕上げのシェーダーと、線形の光を書くようにした場面のシェーダーがコンパイルできる (描くときと同じやり方)。

#include "Test.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/Finish.h"
#include "rm_engine/space3d/runtime/PostEffects.h"
#include "rm_engine/space3d/runtime/PostMath.h"
#include "rm_engine/space3d/runtime/RendererShaders.h"
#include "rm_engine/space3d/runtime/SkyShader.h"

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cmath>
#include <string>

#pragma comment(lib, "d3dcompiler.lib")

using namespace rm;
using namespace rm::space3d;

namespace {

bool Compiles(const std::string& hlsl, const char* entry, const char* target, std::string* error = nullptr) {
    Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
    const HRESULT hr = D3DCompile(hlsl.data(), hlsl.size(), "post", nullptr, nullptr, entry, target, D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors);
    if (FAILED(hr) && error && errors) *error = static_cast<const char*>(errors->GetBufferPointer());
    return SUCCEEDED(hr);
}

bool Near(float a, float b, float eps = 1e-5f) { return std::fabs(a - b) <= eps; }

}  // namespace

// ニュートラル: 一番大きい成分が丸め始め (0.76) より小さい色はそのまま (選んだ色が変わらない)。
RM_TEST(Post_NeutralKeepsColorsBelowTheStart) {
    for (const Vec3 c : {Vec3{0, 0, 0}, Vec3{0.18f, 0.18f, 0.18f}, Vec3{0.7f, 0.1f, 0.05f}, Vec3{0.02f, 0.5f, 0.75f}}) {
        const Vec3 t = ToneMap(ToneCurve::Neutral, c);
        CHECK(Near(t.x, c.x) && Near(t.y, c.y) && Near(t.z, c.z));
    }
}

// どの丸め方も、明るくすると明るく (単調)、1 を超えない。とても明るい白は 1 に近づく。負の数と NaN は 0。
RM_TEST(Post_ToneCurvesAreMonotonicAndBounded) {
    for (const ToneCurve curve : {ToneCurve::None, ToneCurve::Neutral, ToneCurve::Aces}) {
        float before = -1;
        for (int i = 0; i <= 400; ++i) {
            const float v = i * 0.05f;  // 0 .. 20
            const Vec3 t = ToneMap(curve, {v, v, v});
            CHECK(t.x >= before - 1e-6f);
            CHECK(t.x >= 0 && t.x <= 1);
            before = t.x;
        }
        CHECK(ToneMap(curve, {1000, 1000, 1000}).x > 0.97f);
        const Vec3 bad = ToneMap(curve, {-1, std::nanf(""), 0});
        CHECK(bad.x == 0 && bad.y == 0 && bad.z == 0);
    }
    // ニュートラルは明るい色を白へ寄せる (色の差が縮む) が、色の順番は保つ。
    const Vec3 t = ToneMap(ToneCurve::Neutral, {4.f, 1.f, 0.2f});
    CHECK(t.x > t.y && t.y > t.z);
    CHECK(t.x <= 1);
    // ACES は中間の灰色を少し暗くする (映画風)。
    CHECK(AcesTone(0.18f) < 0.18f);
    CHECK(Near(ToneMap(ToneCurve::None, {0.5f, 2, -1}).y, 1));
}

// 自動露出: 平均が中間の灰色なら 0 EV、暗いほど上げる。範囲で切る。前の値から速さに応じて近づく。
RM_TEST(Post_AutoExposureTargetsMiddleGrayAndAdapts) {
    CHECK(Near(TargetEv(std::log2(kMiddleGray), -4, 4), 0));
    CHECK(Near(TargetEv(std::log2(kMiddleGray) - 2, -4, 4), 2));      // 4 倍暗い: 2 EV 上げる
    CHECK(Near(TargetEv(std::log2(kMiddleGray) - 10, -4, 4), 4));     // 範囲で切る
    CHECK(Near(TargetEv(std::log2(kMiddleGray) + 10, 4, -4), -4));    // (最小と最大が逆でも)
    CHECK(Near(TargetEv(std::nanf(""), -4, 4), 0));
    CHECK(Near(AdaptEv(0, 2, 0, 1, 3), 2));          // dt 0: すぐ合わせる
    const float darkStep = AdaptEv(0, 2, 0.1f, 1, 3);  // 暗い所へ (EV が上がる): ゆっくり
    const float brightStep = AdaptEv(2, 0, 0.1f, 1, 3);  // 明るい所へ (EV が下がる): 速く
    CHECK(darkStep > 0 && darkStep < 2);
    CHECK(Near(darkStep, 2 * (1 - std::exp(-0.1f))));
    CHECK(2 - brightStep > darkStep);
    float ev = 0;
    for (int i = 0; i < 600; ++i) ev = AdaptEv(ev, 2, 1.f / 60, 1, 3);  // 10 秒
    CHECK(Near(ev, 2, 1e-3f));
}

// ブルーム: 段は短い辺が 8 ピクセルを切る前まで (最大 6)。大きさは半分ずつ (0 にならない)。
// しきい値: 下は 0、上は 1 に近づき、間は単調。やわらかさ 0 はくっきり。
RM_TEST(Post_BloomLevelsAndThreshold) {
    CHECK(BloomLevels(1920, 1080) == kBloomLevels);
    CHECK(BloomLevels(64, 64) == 3);  // 32, 16, 8
    CHECK(BloomLevels(15, 900) == 0);
    CHECK(BloomLevels(0, 0) == 0);
    CHECK(BloomSize(1920, 0) == 960 && BloomSize(1080, 2) == 135);
    CHECK(BloomSize(3, 5) == 1);
    for (uint32_t l = 0; l < BloomLevels(1280, 720); ++l) CHECK(BloomSize(720, l) >= kBloomSmallest);

    CHECK(BloomPart(0, 1, 0.5f) == 0);
    CHECK(BloomPart(0.3f, 1, 0.5f) == 0);  // やわらかさの範囲 (0.5 .. 1) より下
    CHECK(BloomPart(0.8f, 1, 0.5f) > 0);   // しきい値の少し下から
    CHECK(BloomPart(0.8f, 1, 0) == 0);      // くっきり: しきい値まで 0
    CHECK(Near(BloomPart(2, 1, 0), 0.5f));  // 超えた分だけ
    CHECK(BloomPart(100, 1, 0.5f) > 0.98f);
    CHECK(BloomPart(std::nanf(""), 1, 0.5f) == 0);
    float before = 0;
    for (int i = 1; i <= 400; ++i) {
        const float b = i * 0.01f;  // 0 .. 4 の明るさ x (明るさに対する割合) = 取り出す光
        const float out = BloomPart(b, 1, 0.5f) * b;
        CHECK(out >= before - 1e-6f);
        before = out;
    }
    CHECK(Near(SrgbToLinear(1), 1) && SrgbToLinear(0) == 0 && Near(SrgbToLinear(0.5f), 0.2140f, 1e-3f));
}

// 設定「仕上げ」-> レンダラーの数。使わない: 無し。カメラが上書きしていればカメラの仕上げ。
RM_TEST(Post_FinishSettingsAndCameraOverride) {
    game_x_3d::Finish finish;
    auto s = game_x_3d::PostSettingsOf(finish);
    CHECK(s.has_value());
    CHECK(s->tone == ToneCurve::Neutral);  // (ユーザーが決めた既定: 2026-12-04)
    CHECK(s->exposure == 0 && !s->autoExposure);
    finish.tone = game_x_3d::FinishTone::Aces;
    finish.exposure = 1.5f;
    finish.autoExposure.enabled = true;
    finish.autoExposure.minEv = -2;
    s = game_x_3d::PostSettingsOf(finish);
    CHECK(s->tone == ToneCurve::Aces && s->exposure == 1.5f && s->autoExposure && s->autoMin == -2);
    CHECK(s->bloom && s->bloomIntensity == 0.3f && s->bloomThreshold == 1.f);  // ブルームは最初から使う
    finish.bloom.tint = {0.5f, 1, 0, 1};
    finish.bloom.scatter = 0.2f;
    s = game_x_3d::PostSettingsOf(finish);
    CHECK(Near(s->bloomTint.x, SrgbToLinear(0.5f)) && s->bloomTint.y == 1 && s->bloomTint.z == 0 && s->bloomScatter == 0.2f);
    finish.bloom.enabled = false;
    CHECK(!game_x_3d::PostSettingsOf(finish)->bloom);
    finish.enabled = false;
    CHECK(!game_x_3d::PostSettingsOf(finish).has_value());

    game_production::Scene scene;  // (設定の型が出ていない: シーンの仕上げは無い)
    game_x_3d::Camera camera;
    CHECK(game_x_3d::FinishOf(&camera, scene) == nullptr);
    CHECK(game_x_3d::FinishOf(nullptr, scene) == nullptr);
    camera.ownFinish = true;
    CHECK(game_x_3d::FinishOf(&camera, scene) == &camera.finish);
}

// 仕上げのシェーダー (1 サンプルと MSAA 4x) と、線形の光を書く場面のシェーダー・空がコンパイルできる。
RM_TEST(Post_ShadersCompile) {
    std::string error;
    for (const unsigned samples : {1u, 4u}) {
        const std::string text = PostShaderText(samples);
        CHECK(Compiles(text, "FullVS", "vs_4_0", &error));
        CHECK(Compiles(text, "FinishPS", "ps_4_0", &error));
        CHECK(Compiles(text, "LumPS", "ps_4_0", &error));
        CHECK(Compiles(text, "AdaptPS", "ps_4_0", &error));
        CHECK(Compiles(text, "BloomDownPS", "ps_4_0", &error));
        CHECK(Compiles(text, "BloomUpPS", "ps_4_0", &error));
    }
    const std::string scene = RendererShaderText();
    CHECK(Compiles(scene, "MeshPS", "ps_4_0", &error));
    CHECK(Compiles(scene, "TerrainPS", "ps_4_0", &error));
    CHECK(Compiles(scene, "FloorPS", "ps_4_0", &error));
    CHECK(Compiles(AssembleSky("float3 Sky(SkyInput i) { return i.dir * 0.5 + 0.5; }", "test.rmsky"), "SkyPS", "ps_4_0", &error));
    if (!error.empty()) std::printf("%s\n", error.c_str());
}
