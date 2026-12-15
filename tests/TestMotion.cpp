// 動き (docs/POST_EFFECTS.md 14 章): TAA の揺らし (Halton・範囲)・射影をずらすとちょうど指定のピクセルだけ動き深度は変わらない・
// 前の置き場所の覚え方 (今のフレームに出なかった物は忘れる)・動いたかの判定・TAA の混ぜ方 (YCoCg・明るい点を丸める・箱に収める・
// 速いほど今の絵)・動きのブレの四角の数・速度の絵が要るか・設定「仕上げ」から。速度の絵のシェーダーがコンパイルできる。

#include "Test.h"

#include "rm_engine/game_x_3d/runtime/Finish.h"
#include "rm_engine/space3d/runtime/Motion.h"
#include "rm_engine/space3d/runtime/PostEffects.h"
#include "rm_engine/space3d/runtime/PostMath.h"
#include "rm_engine/space3d/runtime/RendererShaders.h"
#include "rm_engine/space3d/runtime/View.h"

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cmath>
#include <set>
#include <string>
#include <vector>

#pragma comment(lib, "d3dcompiler.lib")

using namespace rm;
using namespace rm::space3d;

namespace {

bool Near(float a, float b, float eps = 1e-5f) { return std::fabs(a - b) <= eps; }

struct ClipPoint {
    float x, y, z, w;
};
ClipPoint Apply(const Mat4& m, Vec3 p) {
    ClipPoint c{};
    float* out[4] = {&c.x, &c.y, &c.z, &c.w};
    for (int r = 0; r < 4; ++r) *out[r] = m.m[0][r] * p.x + m.m[1][r] * p.y + m.m[2][r] * p.z + m.m[3][r];
    return c;
}

bool CompilesMotion(const std::string& hlsl, const char* entry, const char* target, std::string* error) {
    Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
    const HRESULT hr = D3DCompile(hlsl.data(), hlsl.size(), "motion", nullptr, nullptr, entry, target, D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors);
    if (FAILED(hr) && errors) *error += static_cast<const char*>(errors->GetBufferPointer());
    return SUCCEEDED(hr);
}

}  // namespace

// 揺らし: 8 フレームで 1 周・どれも -0.5 .. 0.5・全部違う点・平均はほぼ真ん中 (片寄らない)。
RM_TEST(Motion_JitterHalton) {
    std::set<std::pair<float, float>> seen;
    float sx = 0, sy = 0;
    for (uint32_t i = 0; i < kJitterCount; ++i) {
        const Vec2 j = TaaJitter(i);
        CHECK(j.x >= -0.5f && j.x <= 0.5f && j.y >= -0.5f && j.y <= 0.5f);
        seen.insert({j.x, j.y});
        sx += j.x;
        sy += j.y;
        CHECK(TaaJitter(i + kJitterCount) == j);
    }
    CHECK(seen.size() == kJitterCount);
    CHECK(std::fabs(sx / kJitterCount) < 0.1f && std::fabs(sy / kJitterCount) < 0.1f);
    CHECK(Near(TaaJitter(0).x, 0.0f) && Near(TaaJitter(0).y, 1.f / 3 - 0.5f));  // Halton (2, 3) の 1 番目 = (1/2, 1/3)
}

// 射影をずらす: 割り算の後の絵の場所がちょうど指定のピクセル (x 右・y 下) だけ動き、深度と w は変わらない。平行の射影でも同じ。
RM_TEST(Motion_JitterProjectionShiftsPixels) {
    const uint32_t w = 1280, h = 720;
    Mat4 ortho;
    ortho.m[0][0] = 0.1f;
    ortho.m[1][1] = 0.2f;
    ortho.m[2][2] = 0.01f;
    for (const Mat4& proj : {Perspective(60, 16.f / 9, 0.1f, 500), ortho}) {
        const Mat4 j = JitterProjection(proj, {0.25f, -0.5f}, w, h);
        for (const Vec3 p : {Vec3{0, 0, 5}, Vec3{3, -2, 40}, Vec3{-1, 1, 0.5f}}) {
            const ClipPoint a = Apply(proj, p), b = Apply(j, p);
            CHECK(Near(a.z, b.z) && Near(a.w, b.w));
            const float pxA = (a.x / a.w * 0.5f + 0.5f) * w, pxB = (b.x / b.w * 0.5f + 0.5f) * w;
            const float pyA = (0.5f - a.y / a.w * 0.5f) * h, pyB = (0.5f - b.y / b.w * 0.5f) * h;
            CHECK(Near(pxB - pxA, 0.25f, 1e-3f) && Near(pyB - pyA, -0.5f, 1e-3f));
        }
    }
    const Mat4 same = JitterProjection(ortho, {0.3f, 0.3f}, 0, 0);  // (大きさ 0: そのまま)
    CHECK(same.m[0][0] == ortho.m[0][0] && same.m[3][0] == ortho.m[3][0]);
}

// 前の置き場所: 覚えたものは次のフレームに「前」として見える。そのフレームに出なかった物は忘れる。同じ番号 2 度は後のもの。
RM_TEST(Motion_MemoryRemembersOneFrame) {
    MotionMemory memory;
    Mat4 a, b;
    a.m[3][0] = 1;
    b.m[3][0] = 2;
    const std::vector<BoneMatrix> bones(3);
    memory.Remember(1, a, {});
    memory.Remember(2, a, bones);
    memory.Remember(2, b, bones);
    CHECK(memory.Find(1) == nullptr);  // (まだ今のフレーム)
    memory.NextFrame();
    CHECK(memory.Size() == 2);
    CHECK(memory.Find(1) && memory.Find(1)->world.m[3][0] == 1 && memory.Find(1)->bones.empty());
    CHECK(memory.Find(2) && memory.Find(2)->world.m[3][0] == 2 && memory.Find(2)->bones.size() == 3);
    memory.Remember(2, a, {});
    memory.NextFrame();
    CHECK(memory.Find(1) == nullptr && memory.Find(2) && memory.Find(2)->bones.empty());
    memory.Forget();
    CHECK(memory.Size() == 0 && memory.Find(2) == nullptr);
}

// 動いたか: 置き場所・骨の数・骨の行列のどれかが違えば動いた。
RM_TEST(Motion_MovedComparesPlaceAndBones) {
    MotionMemory::Before before;
    before.bones.resize(2);
    std::vector<BoneMatrix> bones(2);
    CHECK(!Moved(before, before.world, bones));
    Mat4 moved = before.world;
    moved.m[3][1] = 0.001f;
    CHECK(Moved(before, moved, bones));
    bones[1].row[0][3] = 0.5f;
    CHECK(Moved(before, before.world, bones));
    CHECK(Moved(before, before.world, std::vector<BoneMatrix>(1)));
    before.bones.clear();
    CHECK(!Moved(before, before.world, {}));
}

// TAA の混ぜ方: 止まった所は今の絵が少し・速いほど多く (上限あり)。YCoCg と明るい点の丸めは元へ戻る。箱の中はそのまま・外は箱のふちへ。
RM_TEST(Motion_TaaBlendMath) {
    CHECK(Near(TaaCurrentWeight(0), kTaaStill) && Near(TaaCurrentWeight(kTaaFastPixels), kTaaMoving));
    CHECK(Near(TaaCurrentWeight(1000), kTaaMoving) && Near(TaaCurrentWeight(-3), kTaaStill) && Near(TaaCurrentWeight(std::nanf("")), kTaaMoving));
    float before = 0;
    for (int i = 0; i <= 20; ++i) {
        const float k = TaaCurrentWeight(i * 0.5f);
        CHECK(k >= before);
        before = k;
    }
    for (const Vec3 c : {Vec3{0.2f, 0.5f, 0.9f}, Vec3{0, 0, 0}, Vec3{8, 2, 0.5f}}) {
        const Vec3 back = FromYCoCg(ToYCoCg(c));
        CHECK(Near(back.x, c.x, 1e-4f) && Near(back.y, c.y, 1e-4f) && Near(back.z, c.z, 1e-4f));
        const Vec3 round = TaaExpand(TaaCompress(c));
        CHECK(Near(round.x, c.x, 1e-3f * (1 + c.x)) && Near(round.y, c.y, 1e-3f * (1 + c.y)) && Near(round.z, c.z, 1e-3f * (1 + c.z)));
        CHECK(Luminance(TaaCompress(c)) < 1);  // (明るい点も 1 未満)
    }
    CHECK(Near(ToYCoCg({1, 1, 1}).x, 1) && Near(ToYCoCg({1, 1, 1}).y, 0) && Near(ToYCoCg({1, 1, 1}).z, 0));  // 灰色は色が 0
    const Vec3 inside = ClipToBox({0.1f, 0.2f, 0}, {0, 0, 0}, {0.5f, 0.5f, 0.5f});
    CHECK(inside.x == 0.1f && inside.y == 0.2f);
    const Vec3 clipped = ClipToBox({2, 1, 0}, {0, 0, 0}, {0.5f, 1, 1});  // x が 4 倍はみ出す: 線の上で 1/4 へ
    CHECK(Near(clipped.x, 0.5f) && Near(clipped.y, 0.25f) && clipped.z == 0);
    const Vec3 flat = ClipToBox({1, 0, 0}, {0, 0, 0}, {0, 0, 0});  // 幅 0: 真ん中へ
    CHECK(Near(flat.x, 0, 1e-5f));
}

// 動きのブレの四角: 端の半端も 1 つ・0 でも 1 つ。
RM_TEST(Motion_TileCount) {
    CHECK(MotionTiles(0) == 1 && MotionTiles(1) == 1 && MotionTiles(16) == 1 && MotionTiles(17) == 2 && MotionTiles(1920) == 120 && MotionTiles(1081) == 68);
}

// 速度の絵が要るか: TAA・動きのブレ・速度の絵を見る のどれか。設定「仕上げ」の「速度の絵を見る」が渡る。
RM_TEST(Motion_WantsVelocity) {
    PostSettings s;
    CHECK(!WantsVelocity(nullptr) && !WantsVelocity(&s));
    s.motionBlur = true;
    CHECK(WantsVelocity(&s));
    s = {};
    s.taa = true;
    CHECK(WantsVelocity(&s));
    s = {};
    s.showVelocity = true;
    CHECK(WantsVelocity(&s));
    game_x_3d::Finish finish;
    CHECK(!game_x_3d::PostSettingsOf(finish)->showVelocity);
    finish.showVelocity = true;
    CHECK(game_x_3d::PostSettingsOf(finish)->showVelocity);
}

// 速度の絵のシェーダー: 場面のシェーダーの物・骨つき・草の束の頂点と、点の色。仕上げのカメラの動き (1 サンプルと MSAA 4x)。
RM_TEST(Motion_VelocityShadersCompile) {
    std::string error;
    const std::string scene = RendererShaderText();
    CHECK(CompilesMotion(scene, "VelocityVS", "vs_4_0", &error));
    CHECK(CompilesMotion(scene, "SkinnedVelocityVS", "vs_4_0", &error));
    CHECK(CompilesMotion(scene, "BundleVelocityVS", "vs_4_0", &error));
    CHECK(CompilesMotion(scene, "VelocityPS", "ps_4_0", &error));
    CHECK(CompilesMotion(scene, "BundleVS", "vs_4_0", &error));
    CHECK(CompilesMotion(scene, "SkinnedMeshVS", "vs_4_0", &error));
    for (const unsigned samples : {1u, 4u}) CHECK(CompilesMotion(PostShaderText(samples), "CameraVelocityPS", "ps_4_0", &error));
    if (!error.empty()) std::printf("%s\n", error.c_str());
}

// TAA: 設定「仕上げ」のギザギザ取りで TAA を選ぶと、MSAA と FXAA は使わない。くっきりが渡る。TAA のシェーダーがコンパイルできる。
RM_TEST(Motion_TaaSettingsAndShader) {
    game_x_3d::Finish finish;
    CHECK(!game_x_3d::PostSettingsOf(finish)->taa);
    finish.antiAlias = game_x_3d::FinishAntiAlias::Taa;
    finish.taaSharpness = 0.6f;
    const auto s = game_x_3d::PostSettingsOf(finish);
    CHECK(s->taa && !s->msaa && !s->fxaa && s->taaSharpness == 0.6f && WantsVelocity(&*s));
    std::string error;
    for (const unsigned samples : {1u, 4u}) {
        const std::string text = PostShaderText(samples);
        CHECK(CompilesMotion(text, "TaaPS", "ps_4_0", &error));
        CHECK(CompilesMotion(text, "FinishPS", "ps_4_0", &error));
    }
    if (!error.empty()) std::printf("%s\n", error.c_str());
}

// 物ごとの動きのブレ: 「カメラの動きでもブレる」(既定オン) が渡る。四角のシェーダーと仕上げがコンパイルできる。
RM_TEST(Motion_BlurSettingsAndShader) {
    game_x_3d::Finish finish;
    CHECK(game_x_3d::PostSettingsOf(finish)->motionCamera && PostSettings{}.motionCamera);
    finish.motionBlur.enabled = true;
    finish.motionBlur.cameraMotion = false;
    const auto s = game_x_3d::PostSettingsOf(finish);
    CHECK(s->motionBlur && !s->motionCamera && WantsVelocity(&*s));
    std::string error;
    for (const unsigned samples : {1u, 4u}) {
        const std::string text = PostShaderText(samples);
        CHECK(CompilesMotion(text, "MotionTilePS", "ps_4_0", &error));
        CHECK(CompilesMotion(text, "MotionNeighborPS", "ps_4_0", &error));
        CHECK(CompilesMotion(text, "FinishPS", "ps_4_0", &error));
    }
    if (!error.empty()) std::printf("%s\n", error.c_str());
}
