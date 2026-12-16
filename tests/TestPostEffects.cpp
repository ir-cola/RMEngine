// 絵の仕上げ (docs/POST_EFFECTS.md): トーンマップの式 (ニュートラルは丸め始めまで恒等・どれも単調で 1 を超えない)・
// 自動露出の式 (中間の灰色に合わせる・範囲で切る・慣れる速さ)・ブルームの段の数とやわらかいしきい値・
// 色の調整 (白の釣り合い・コントラスト・彩度)・ビネット・色の表 (.cube の読み取りと読み直し)・設定「仕上げ」からレンダラーの数へ・カメラの上書き・
// 仕上げのシェーダーと、線形の光を書くようにした場面のシェーダーがコンパイルできる (描くときと同じやり方)。

#include "Test.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/Finish.h"
#include "rm_engine/space3d/runtime/AmbientOcclusion.h"
#include "rm_engine/space3d/runtime/PostEffects.h"
#include "rm_engine/space3d/runtime/PostMath.h"
#include "rm_engine/space3d/runtime/RendererShaders.h"
#include "rm_engine/space3d/runtime/SkyShader.h"

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cmath>
#include <format>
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

// ブルームの「広がり」: 戻る段の混ぜる割合は 0 にも 1 にもならない (1 だと細かい段が捨てられ、にじみが消えた)。
// 広がりを上げるほど増え、範囲の外と NaN は切る。
RM_TEST(Post_BloomMixKeepsEveryLevel) {
    CHECK(Near(BloomMix(0), kBloomMixMin) && Near(BloomMix(1), kBloomMixMax));
    CHECK(BloomMix(1) < 1 && BloomMix(0) > 0);
    CHECK(Near(BloomMix(5), kBloomMixMax) && Near(BloomMix(-1), kBloomMixMin));
    const float nan = BloomMix(std::nanf(""));
    CHECK(nan > kBloomMixMin && nan < kBloomMixMax);
    float before = 0;
    for (int i = 0; i <= 20; ++i) {
        const float m = BloomMix(i * 0.05f);
        CHECK(m > before);
        before = m;
    }
}

// 色の調整: 既定はそのまま。白の釣り合いは明るさを変えない。コントラストは中間の灰色を動かさない。彩度 0 は灰色。
RM_TEST(Post_GradeAndVignette) {
    const PostSettings plain;
    for (const Vec3 c : {Vec3{0, 0, 0}, Vec3{0.18f, 0.18f, 0.18f}, Vec3{0.7f, 0.1f, 0.05f}, Vec3{3, 2, 1}}) {
        const Vec3 g = Grade(c, plain);
        CHECK(Near(g.x, c.x, 1e-4f) && Near(g.y, c.y, 1e-4f) && Near(g.z, c.z, 1e-4f));
    }
    const Vec3 neutral = WhiteBalance(0, 0);
    CHECK(Near(neutral.x, 1) && Near(neutral.y, 1) && Near(neutral.z, 1));
    const Vec3 warm = WhiteBalance(100, 0), cold = WhiteBalance(-100, 0), magenta = WhiteBalance(0, 100);
    CHECK(warm.x > warm.z && cold.z > cold.x && magenta.y < magenta.x);
    CHECK(Near(Luminance(warm), 1) && Near(Luminance(cold), 1) && Near(Luminance(magenta), 1));
    CHECK(Near(WhiteBalance(1000, 0).x, warm.x));  // 範囲で切る

    PostSettings s;
    s.contrast = 1.5f;
    CHECK(Near(Grade({kMiddleGray, kMiddleGray, kMiddleGray}, s).x, kMiddleGray, 1e-4f));
    CHECK(Grade({0.5f, 0.5f, 0.5f}, s).x > 0.5f && Grade({0.05f, 0.05f, 0.05f}, s).x < 0.05f);  // 明るい所はより明るく、暗い所はより暗く
    s = {};
    s.saturation = 0;
    const Vec3 gray = Grade({0.7f, 0.1f, 0.05f}, s);
    CHECK(Near(gray.x, gray.y) && Near(gray.y, gray.z) && Near(gray.x, Luminance(Vec3{0.7f, 0.1f, 0.05f})));
    s.saturation = 2;
    const Vec3 rich = Grade({0.7f, 0.1f, 0.05f}, s);
    CHECK(rich.x > 0.7f && rich.y >= 0 && rich.z >= 0);
    const Vec3 bad = Grade({std::nanf(""), -1, 0.5f}, PostSettings{});
    CHECK(bad.x == 0 && bad.y == 0 && Near(bad.z, 0.5f, 1e-4f));

    // ビネット: 真ん中 0、四隅で強さ、外へ行くほど強い。やわらかいほど真ん中寄りから効く。
    CHECK(VignetteAmount(0.5f, 0.5f, 16.f / 9, 0.8f, 0.5f) == 0);
    CHECK(Near(VignetteAmount(0, 0, 16.f / 9, 0.8f, 0.5f), 0.8f));
    CHECK(Near(VignetteAmount(1, 1, 16.f / 9, 0.8f, 0), 0.8f));
    float before = 0;
    for (int i = 0; i <= 50; ++i) {
        const float v = VignetteAmount(0.5f + i * 0.01f, 0.5f, 16.f / 9, 1, 0.5f);
        CHECK(v >= before);
        before = v;
    }
    CHECK(VignetteAmount(0.8f, 0.5f, 1, 1, 1) > VignetteAmount(0.8f, 0.5f, 1, 1, 0));
    CHECK(VignetteAmount(0, 0, 1, 0, 0.5f) == 0);
    CHECK(Near(VignettePower(0), 8) && Near(VignettePower(1), 1));
}

// 動きのブレ: 1/60 秒あたりにそろえる (60 fps で強さそのまま、120 fps で 2 倍)。時間が進まないとブレない。上限。
RM_TEST(Post_MotionBlurScale) {
    CHECK(Near(MotionScale(1, 1.f / 60), 1) && Near(MotionScale(0.5f, 1.f / 120), 1) && Near(MotionScale(1, 1.f / 30), 0.5f));
    CHECK(MotionScale(1, 0) == 0 && MotionScale(1, -1) == 0 && MotionScale(0, 1.f / 60) == 0 && MotionScale(1, std::nanf("")) == 0);
    CHECK(MotionScale(4, 1e-6f) == 8);
    CHECK(Near(MotionLimit(1000, 4), 40) && Near(MotionLimit(1000, 100), 250) && MotionLimit(1000, -1) == 0);
}

// 被写界深度: ピントの幅の中は 0、奥はピントの距離だけ離れると 1、手前は目に近づくほど 1。外へ行くほど強い。
RM_TEST(Post_DepthOfFieldAmount) {
    CHECK(DofAmount(10, 10, 3, true) == 0);
    CHECK(DofAmount(11.4f, 10, 3, true) == 0 && DofAmount(8.6f, 10, 3, true) == 0);  // 幅の中 (8.5 .. 11.5)
    CHECK(Near(DofAmount(21.5f, 10, 3, true), 1) && DofAmount(1000, 10, 3, true) == 1);
    CHECK(Near(DofAmount(16.5f, 10, 3, true), 0.5f));
    CHECK(Near(DofAmount(0, 10, 3, true), 1) && Near(DofAmount(4.25f, 10, 3, true), 0.5f));
    CHECK(DofAmount(2, 10, 3, false) == 0);  // 手前はぼかさない
    float before = 0;
    for (int i = 0; i <= 100; ++i) {
        const float a = DofAmount(11.5f + i * 0.2f, 10, 3, true);
        CHECK(a >= before);
        before = a;
    }
    CHECK(DofAmount(std::nanf(""), 10, 3, true) == 1);  // (深度の無い所: 空と同じく一番遠い)
    CHECK(Near(DofRadius(1080, 1), 10.8f) && Near(DofRadius(1080, 100), 0.06f * 1080) && DofRadius(1080, 0) == 0);
}

namespace {
// 何もしない色の表 (各点がその場所の色)。
std::string IdentityCube(int n, const char* head = "") {
    std::string text = std::format("# test\nTITLE \"id\"\n{}LUT_3D_SIZE {}\n", head, n);
    for (int b = 0; b < n; ++b)
        for (int g = 0; g < n; ++g)
            for (int r = 0; r < n; ++r) text += std::format("{} {} {}\r\n", r / float(n - 1), g / float(n - 1), b / float(n - 1));
    return text;
}
}  // namespace

// .cube: 3D の表を読む (赤が一番速く回る・コメント・見出し・DOMAIN)。数の合わない表・1D の表・数でない行は読まない。
RM_TEST(Post_CubeLutParses) {
    std::string error;
    const auto lut = ParseCube(IdentityCube(3), &error);
    CHECK(lut.has_value());
    if (lut) {
        CHECK(lut->size == 3 && lut->data.size() == 27);
        CHECK(Near(lut->data[1].x, 0.5f) && lut->data[1].y == 0);  // r が一番速い
        CHECK(Near(lut->data[3].y, 0.5f) && lut->data[3].x == 0);
        CHECK(lut->data[26].x == 1 && lut->data[26].y == 1 && lut->data[26].z == 1);
        CHECK(lut->domainMin.x == 0 && lut->domainMax.z == 1);
    }
    const auto ranged = ParseCube(IdentityCube(2, "DOMAIN_MIN 0 0 0\nDOMAIN_MAX 2 2 2\n"), &error);
    CHECK(ranged && ranged->domainMax.y == 2);
    CHECK(ParseCube("\xEF\xBB\xBF" + IdentityCube(2), &error).has_value());  // (BOM 付き)

    error.clear();
    CHECK(!ParseCube("LUT_1D_SIZE 4\n0 0 0\n", &error) && !error.empty());
    CHECK(!ParseCube("LUT_3D_SIZE 2\n0 0 0\n1 1 1\n", &error));    // 8 個のはず
    CHECK(!ParseCube("LUT_3D_SIZE 1\n0 0 0\n", &error));            // 小さすぎ
    CHECK(!ParseCube("LUT_3D_SIZE 2.5\n", &error));
    CHECK(!ParseCube("0 0 0\n", &error));                            // 大きさが無い
    CHECK(!ParseCube("", &error));
    std::string broken = IdentityCube(2);
    broken.replace(broken.rfind("1 1 1"), 5, "1 x 1");
    CHECK(!ParseCube(broken, &error));
    CHECK(!ParseCube(IdentityCube(2, "DOMAIN_MIN 1 0 0\nDOMAIN_MAX 1 1 1\n"), &error));  // 幅 0
}

// 色の表を読む係: 中身が変わったときだけ読み直す。無い・読めない: null。参照を外す: null。
RM_TEST(Post_LutReaderRereadsOnlyWhenChanged) {
    std::optional<std::string> file = IdentityCube(2);
    int reads = 0;
    game_x_3d::LutReader reader;
    game_x_3d::LutReader::Sources src;
    src.text = [&](const AssetRef&) {
        ++reads;
        return file;
    };
    src.readEvery = 1;
    const AssetRef ref{"lut-guid"};
    const auto first = reader.Read(ref, src);
    CHECK(first && first->size == 2);
    src.now = 0.5;
    CHECK(reader.Read(ref, src) == first && reads == 1);  // (間隔の前は読まない)
    src.now = 1.5;
    CHECK(reader.Read(ref, src) == first && reads == 2);  // 読んだが同じ中身: 同じもの
    file = IdentityCube(3);
    src.now = 3;
    const auto second = reader.Read(ref, src);
    CHECK(second && second != first && second->size == 3);
    file = "not a cube";
    src.now = 5;
    CHECK(reader.Read(ref, src) == nullptr);
    file.reset();
    src.now = 7;
    CHECK(reader.Read(ref, src) == nullptr);
    CHECK(reader.Read(AssetRef{}, src) == nullptr);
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
    // 色の調整とビネット: 既定はそのまま (掛ける色 1・コントラスト 1・彩度 1・ビネット 0)。
    CHECK(Near(s->colorScale.x, 1) && Near(s->colorScale.z, 1) && s->contrast == 1 && s->saturation == 1 && s->vignette == 0 && !s->lut);
    finish.color.temperature = 50;
    finish.color.filter = {0.5f, 1, 1, 1};
    finish.color.contrast = 1.2f;
    finish.vignette.intensity = 0.4f;
    finish.vignette.color = {1, 0, 0, 1};
    s = game_x_3d::PostSettingsOf(finish);
    const Vec3 warm = WhiteBalance(50, 0);
    CHECK(Near(s->colorScale.x, warm.x * SrgbToLinear(0.5f)) && Near(s->colorScale.z, warm.z));
    CHECK(s->contrast == 1.2f && s->vignette == 0.4f && s->vignetteColor.x == 1 && s->vignetteColor.y == 0);
    // AO: 最初は使わない (重さ)。入れると強さと半径が渡る。
    CHECK(!s->ao);
    finish.ao.enabled = true;
    finish.ao.intensity = 2;
    finish.ao.radius = 1.5f;
    s = game_x_3d::PostSettingsOf(finish);
    CHECK(s->ao && s->aoIntensity == 2 && s->aoRadius == 1.5f);
    // ギザギザ取り: 最初は MSAA 4x だけ (前と同じ)。4 つの選び方。
    CHECK(s->msaa && !s->fxaa);
    finish.antiAlias = game_x_3d::FinishAntiAlias::MsaaFxaa;
    CHECK(game_x_3d::PostSettingsOf(finish)->msaa && game_x_3d::PostSettingsOf(finish)->fxaa);
    finish.antiAlias = game_x_3d::FinishAntiAlias::Fxaa;
    CHECK(!game_x_3d::PostSettingsOf(finish)->msaa && game_x_3d::PostSettingsOf(finish)->fxaa);
    finish.antiAlias = game_x_3d::FinishAntiAlias::None;
    CHECK(!game_x_3d::PostSettingsOf(finish)->msaa && !game_x_3d::PostSettingsOf(finish)->fxaa);
    CHECK(PostSettings{}.msaa && !PostSettings{}.fxaa);
    // 被写界深度: 最初は使わない。入れると数が渡る。
    CHECK(!s->dof);
    finish.depthOfField.enabled = true;
    finish.depthOfField.focusDistance = 5;
    finish.depthOfField.nearBlur = false;
    s = game_x_3d::PostSettingsOf(finish);
    CHECK(s->dof && s->dofFocus == 5 && s->dofRange == 3 && !s->dofNear);
    // 動きのブレ: 最初は使わない。
    CHECK(!s->motionBlur);
    finish.motionBlur.enabled = true;
    finish.motionBlur.strength = 1;
    s = game_x_3d::PostSettingsOf(finish);
    CHECK(s->motionBlur && s->motionStrength == 1 && s->motionMax == 4);
    CHECK(AoSize(1920) == 960 && AoSize(1081) == 541 && AoSize(1) == 1 && AoSize(0) == 1);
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
        CHECK(Compiles(text, "FxaaPS", "ps_4_0", &error));
        CHECK(Compiles(text, "DofDownPS", "ps_4_0", &error));
        CHECK(Compiles(text, "DofBlurPS", "ps_4_0", &error));
    }
    const std::string ao = AoShaderText();
    CHECK(Compiles(ao, "FullVS", "vs_4_0", &error));
    CHECK(Compiles(ao, "AoPS", "ps_4_0", &error));
    CHECK(Compiles(ao, "AoBlurPS", "ps_4_0", &error));
    const std::string scene = RendererShaderText();
    CHECK(Compiles(scene, "MeshPS", "ps_4_0", &error));
    CHECK(Compiles(scene, "TerrainPS", "ps_4_0", &error));
    CHECK(Compiles(scene, "FloorPS", "ps_4_0", &error));
    CHECK(Compiles(AssembleSky("float3 Sky(SkyInput i) { return i.dir * 0.5 + 0.5; }", "test.rmsky"), "SkyPS", "ps_4_0", &error));
    if (!error.empty()) std::printf("%s\n", error.c_str());
}
