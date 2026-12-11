// スクリプトのカメラ・光・物の色・デバッグの文字のテスト: 揺れの計算 (game_production/runtime/CameraShake)、デバッグの
// 文字の置き場 (DebugDraw)、ゲーム制作の部品 (rm::Object・rm::Debug::Text: ScriptLook)、3D の部品 (rm::Camera・rm::Light:
// game_x_3d/runtime/ScriptLook3D)、カメラ (2D) の版 2 (game_x_2d/runtime/ScriptCamera2D)。

#include "Test.h"

#include "base/Json.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/CameraShake.h"
#include "rm_engine/game_production/runtime/DebugDraw.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/ScriptLook.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/Id.h"
#include "rm_engine/game_x_2d/runtime/Register.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_x_2d/runtime/sdk/RM2DAbi.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/Id.h"
#include "rm_engine/game_x_3d/runtime/Light.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_3d/runtime/Register.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_3d/runtime/sdk/RM3DAbi.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <string>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

template <class T>
T* Part(Scene& s, int id) {
    SceneEntity* e = s.Find(id);
    Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

// 3D と 2D のつなぎのランタイムを入れた口 (スクリプトの部品・色の口・システム)。
struct Plugins {
    RuntimeRegistry registry;
    std::vector<ScriptApiPart> parts;
    Plugins() {
        registry.BeginPlugin(game_x_3d::kPluginId.Id());
        game_x_3d::RegisterRuntime(registry);
        registry.EndPlugin();
        registry.BeginPlugin(game_x_2d::kPluginId.Id());
        game_x_2d::RegisterRuntime(registry);
        registry.EndPlugin();
        parts = ScriptApiParts(registry);
    }
    template <class T>
    const T* Find(const char* name, uint32_t version) const {
        return static_cast<const T*>(FindScriptApiPart(parts, name, version));
    }
};

// 3D のシーン (Transform・カメラ・光・メッシュ) と 2D のシーン (Transform 2D・カメラ (2D)・スプライト) の型。
void Types3D(Scene& s) {
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Camera>(), &reflect::TypeOf<game_x_3d::Light>(),
                         &reflect::TypeOf<game_x_3d::MeshRenderer>(), &reflect::TypeOf<space2d::Transform2D>(),
                         &reflect::TypeOf<game_x_2d::Camera2D>(), &reflect::TypeOf<game_x_2d::Sprite>()});
}

int Make(Scene& s, const char* name, std::initializer_list<const reflect::TypeDesc*> types) {
    const int id = s.Create(name);
    for (const reflect::TypeDesc* t : types) s.AddComponent(id, *t);
    return id;
}

// その物の +Z (前) がワールドで向く先。
Vec3 Forward(const Scene& s, int id) {
    const space3d::Mat4 w = game_x_3d::WorldMatrixOf(s, id);
    return {w.m[2][0], w.m[2][1], w.m[2][2]};
}

}  // namespace

// --- 揺れの計算 -------------------------------------------------------------------------------------------------
RM_TEST(CameraShake_StrongerWinsAndFades) {
    CameraShake s;
    CHECK(ShakeAmount(s) == 0);
    CHECK(ShakeOffsetOf(s).move.x == 0 && ShakeOffsetOf(s).turnDegrees.z == 0);  // 揺れていない: ずれは 0
    CHECK(StartShake(s, 0.5f, 1.0f) && Near(ShakeAmount(s), 0.5f));
    AdvanceShake(s, 0.5f);
    CHECK(Near(ShakeAmount(s), 0.25f));  // まっすぐ弱まる
    CHECK(!StartShake(s, 0.2f, 3.0f) && Near(ShakeAmount(s), 0.25f));  // 今の揺れの方が強い: そのまま
    const float clock = s.clock;
    CHECK(StartShake(s, 0.3f, 2.0f) && Near(ShakeAmount(s), 0.3f) && Near(s.seconds, 2.0f));  // 強い方が勝つ
    CHECK(Near(s.clock, clock));  // (形は続ける: 置き換えてもぴくっとしない)
    AdvanceShake(s, 1.0f);
    CHECK(Near(ShakeAmount(s), 0.15f));
    AdvanceShake(s, 5.0f);
    CHECK(ShakeAmount(s) == 0 && s.left == 0 && s.clock == 0);  // 終わった: 元に戻る
    // 使えない値: 何もしない。大きすぎる値は上限で止める。
    CHECK(!StartShake(s, 0, 1) && !StartShake(s, 1, 0) && !StartShake(s, -1, 1) && !StartShake(s, kNaN, 1) && !StartShake(s, 1, kNaN));
    CHECK(ShakeAmount(s) == 0);
    CHECK(StartShake(s, 1e9f, 1e9f) && s.strength == kShakeMaxStrength && s.seconds == kShakeMaxSeconds);
    StopShake(s);
    CHECK(ShakeAmount(s) == 0);
    // ずれは強さの中に収まり、時間で形が変わる。回転は強さに比べて小さく、上限がある。
    StartShake(s, 0.4f, 10.0f);
    bool moved = false;
    Vec3 first = ShakeOffsetOf(s).move;
    for (int i = 0; i < 120; ++i) {
        AdvanceShake(s, 1.0f / 60.0f);
        const ShakeOffset o = ShakeOffsetOf(s);
        const float a = ShakeAmount(s);
        CHECK(std::fabs(o.move.x) <= a + 1e-5f && std::fabs(o.move.y) <= a + 1e-5f && std::fabs(o.move.z) <= a + 1e-5f);
        CHECK(std::fabs(o.turnDegrees.z) <= a * kShakeTurnDegreesPerUnit + 1e-5f);
        moved = moved || std::fabs(o.move.x - first.x) > 0.01f;
    }
    CHECK(moved);
    StartShake(s, 500.0f, 1.0f);
    CHECK(std::fabs(ShakeOffsetOf(s).turnDegrees.x) <= kShakeMaxTurnDegrees);
    // 時間が進まない・数でない dt: 変わらない。
    const float left = s.left;
    AdvanceShake(s, 0);
    AdvanceShake(s, kNaN);
    AdvanceShake(s, -1);
    CHECK(s.left == left);
}

// --- デバッグの文字 ------------------------------------------------------------------------------------------------
RM_TEST(DebugDraw_TextsLikeLines) {
    DebugDraw d;
    CHECK(d.Empty());
    CHECK(d.AddText(DebugSpace::Screen, {10, 20, 0}, "速さ 5", {1, 1, 1, 1}, 0, 0));
    CHECK(d.AddText(DebugSpace::Space3D, {1, 2, 3}, "HP 3", {1, 0, 0, 1}, 20, 0.5));
    CHECK(!d.AddText(DebugSpace::Space2D, {0, 0, 0}, "", {}, 14, 0));  // 空の文字: 足さない
    CHECK(d.Texts().size() == 2 && !d.Empty() && d.Lines().empty());
    CHECK(d.Texts()[0].size == DebugDraw::kDefaultTextSize && d.Texts()[1].size == 20);  // 0 以下: 既定の大きさ
    CHECK(d.AddText(DebugSpace::Screen, {0, 0, 0}, "x", {}, 5000, 0) && d.Texts().back().size == 200);  // (大きさの上限)
    CHECK(d.AddText(DebugSpace::Screen, {0, 0, 0}, "y", {}, kNaN, 0) && d.Texts().back().size == DebugDraw::kDefaultTextSize);
    d.BeginFrame(0.2);  // このフレームだけのものは消え、秒数のものは残る
    CHECK(d.Texts().size() == 1 && d.Texts()[0].text == "HP 3");
    d.BeginFrame(0.4);
    CHECK(d.Texts().empty());
    // いっぱい: 捨てて 1 回だけ知らせる。Stop で全部消える。
    for (size_t i = 0; i < DebugDraw::kMaxTexts; ++i) d.AddText(DebugSpace::Screen, {0, 0, 0}, "a", {}, 14, 10);
    CHECK(!d.AddText(DebugSpace::Screen, {0, 0, 0}, "a", {}, 14, 10) && d.Texts().size() == DebugDraw::kMaxTexts);
    CHECK(d.TakeOverflowNotice() && !d.TakeOverflowNotice());
    d.Clear();
    CHECK(d.Empty());
}

RM_TEST(ScriptLook_DebugTextPart) {
    DebugDraw d;
    ScriptWorld w;
    const RmApi api = MakeScriptApi(w);
    const auto* t = static_cast<const RmDebugTextApi*>(api.part(api.ctx, RM_PART_DEBUG_TEXT, RM_PART_DEBUG_TEXT_VERSION));
    CHECK(t != nullptr);
    if (!t) return;
    const float at[3] = {1, 2, 3}, red[4] = {1, 0, 0, 1};
    t->text(&w, RM_DEBUG_TEXT_3D, at, "敵", red, 16, 0);  // 置き場が無い (書き出したゲーム): 何もしない
    w.debug = &d;
    t->text(&w, RM_DEBUG_TEXT_3D, at, "敵", red, 16, 0);
    t->text(&w, RM_DEBUG_TEXT_2D, at, "床", red, 0, 2);
    t->text(&w, RM_DEBUG_TEXT_SCREEN, at, "点 10", red, 0, 0);
    t->text(&w, RM_DEBUG_TEXT_SCREEN, at, "", red, 0, 0);       // 空
    t->text(&w, RM_DEBUG_TEXT_SCREEN, at, nullptr, red, 0, 0);  // null
    const float bad[3] = {kNaN, 0, 0};
    t->text(&w, RM_DEBUG_TEXT_3D, bad, "x", red, 0, 0);  // 場所が数でない
    CHECK(d.Texts().size() == 3);
    CHECK(d.Texts()[0].space == DebugSpace::Space3D && d.Texts()[0].at.z == 3 && d.Texts()[0].text == "敵" && d.Texts()[0].size == 16);
    CHECK(d.Texts()[1].space == DebugSpace::Space2D && d.Texts()[1].at.z == 0 && !d.Texts()[1].oneFrame);  // (2D は z = 0)
    CHECK(d.Texts()[2].space == DebugSpace::Screen && d.Texts()[2].at.x == 1 && d.Texts()[2].color.r == 1);
}

// --- 物の色 (3D のメッシュ・2D のスプライト) ------------------------------------------------------------------------
RM_TEST(ScriptLook_ObjectColorBothSpaces) {
    Plugins p;
    Scene s;
    Types3D(s);
    const int cube = Make(s, "cube", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::MeshRenderer>()});
    const int hero = Make(s, "hero", {&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_2d::Sprite>()});
    const int empty = Make(s, "empty", {&reflect::TypeOf<space3d::Transform>()});
    ScriptWorld w;
    w.scene = &s;
    w.registry = &p.registry;
    const RmApi api = MakeScriptApi(w);
    const auto* o = static_cast<const RmObjectApi*>(api.part(api.ctx, RM_PART_OBJECT, RM_PART_OBJECT_VERSION));
    CHECK(o != nullptr);
    if (!o) return;
    float c[4] = {9, 9, 9, 9};
    CHECK(o->color(&w, static_cast<RmEntityId>(cube), c) == 1 && c[0] == 1 && c[3] == 1);  // 白 (既定)
    const float red[4] = {1, 0.2f, 0.2f, 0.5f};
    CHECK(o->setColor(&w, static_cast<RmEntityId>(cube), red) == 1);
    CHECK(Near(Part<game_x_3d::MeshRenderer>(s, cube)->color.g, 0.2f) && Near(Part<game_x_3d::MeshRenderer>(s, cube)->color.a, 0.5f));
    const float wild[4] = {2, -1, kNaN, 0.25f};  // 0..1 に収める (数でない成分は 1)
    CHECK(o->setColor(&w, static_cast<RmEntityId>(hero), wild) == 1);
    const Color sc = Part<game_x_2d::Sprite>(s, hero)->color;
    CHECK(sc.r == 1 && sc.g == 0 && sc.b == 1 && Near(sc.a, 0.25f));
    CHECK(o->color(&w, static_cast<RmEntityId>(hero), c) == 1 && Near(c[3], 0.25f));
    // 色を持つ部品が無い・無い物: 0 (out はそのまま)。
    c[0] = 7;
    CHECK(o->color(&w, static_cast<RmEntityId>(empty), c) == 0 && c[0] == 7);
    CHECK(o->setColor(&w, static_cast<RmEntityId>(empty), red) == 0 && o->setColor(&w, 9999, red) == 0 && o->setColor(&w, 0, red) == 0);
    w.registry = nullptr;  // (口が無い: どれも答えない)
    CHECK(o->setColor(&w, static_cast<RmEntityId>(cube), red) == 0);
}

// --- カメラ (3D) ---------------------------------------------------------------------------------------------------
RM_TEST(ScriptLook_Camera3DFields) {
    Plugins p;
    const auto* api = p.Find<RmCamera3DApi>(RM_PART_CAMERA3D, RM_PART_CAMERA3D_VERSION);
    CHECK(api != nullptr);
    if (!api) return;
    Scene s;
    Types3D(s);
    const int cam = Make(s, "cam", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Camera>()});
    const int other = Make(s, "other", {&reflect::TypeOf<space3d::Transform>()});
    ScriptWorld w;
    w.scene = &s;
    const auto id = static_cast<uint64_t>(cam);
    CHECK(api->has(&w, id) == 1 && api->has(&w, static_cast<uint64_t>(other)) == 0 && api->has(&w, 0) == 0);
    CHECK(Near(api->get(&w, id, RM_CAMERA3D_FIELD_OF_VIEW), 60));
    api->set(&w, id, RM_CAMERA3D_FIELD_OF_VIEW, 40);
    api->set(&w, id, RM_CAMERA3D_NEAR, 0.5f);
    api->set(&w, id, RM_CAMERA3D_FAR, 200);
    api->set(&w, id, RM_CAMERA3D_ORTHO_SIZE, 3);
    const game_x_3d::Camera& c = *Part<game_x_3d::Camera>(s, cam);
    CHECK(c.fieldOfView == 40 && c.nearClip == 0.5f && c.farClip == 200 && c.orthographicSize == 3);
    api->set(&w, id, RM_CAMERA3D_FIELD_OF_VIEW, 500);  // 欄の範囲に収める
    CHECK(c.fieldOfView == 179);
    api->set(&w, id, RM_CAMERA3D_FIELD_OF_VIEW, kNaN);  // 数でない: そのまま
    CHECK(c.fieldOfView == 179);
    api->set(&w, id, 99, 1);  // (知らない欄)
    CHECK(api->get(&w, id, 99) == 0);
    CHECK(api->orthographic(&w, id) == 0);
    api->setOrthographic(&w, id, 1);
    CHECK(api->orthographic(&w, id) == 1 && c.projection == game_x_3d::CameraProjection::Orthographic);
    float bg[4] = {0, 0, 0, 0};
    CHECK(api->background(&w, id, bg) == 0);  // (ゲームの背景の色を使っている)
    const float blue[4] = {0, 0, 1, 1};
    api->setBackground(&w, id, blue);
    CHECK(api->background(&w, id, bg) == 1 && bg[2] == 1 && c.ownBackground);
    api->useGameBackground(&w, id);
    CHECK(!c.ownBackground && c.background.b == 1);
    // 持たない物: 何もしない。
    api->set(&w, static_cast<uint64_t>(other), RM_CAMERA3D_FIELD_OF_VIEW, 10);
    CHECK(api->get(&w, static_cast<uint64_t>(other), RM_CAMERA3D_FIELD_OF_VIEW) == 0);
}

RM_TEST(ScriptLook_Camera3DShakeOnlyMovesTheView) {
    Plugins p;
    const auto* api = p.Find<RmCamera3DApi>(RM_PART_CAMERA3D, RM_PART_CAMERA3D_VERSION);
    CHECK(api != nullptr);
    if (!api) return;
    Scene s;
    Types3D(s);
    const int cam = Make(s, "cam", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Camera>()});
    Part<space3d::Transform>(s, cam)->position = {1, 2, 3};
    ScriptWorld w;
    w.scene = &s;
    const auto id = static_cast<uint64_t>(cam);
    const game_x_3d::Camera& c = *Part<game_x_3d::Camera>(s, cam);
    const space3d::Mat4 world = game_x_3d::WorldMatrixOf(s, cam);
    CHECK(api->shaking(&w, id) == 0);
    const space3d::Mat4 still = game_x_3d::SeenFrom(c, world);
    CHECK(std::memcmp(&still, &world, sizeof world) == 0);  // 揺れていない: そのまま
    api->shake(&w, id, 0.5f, 1.0f);
    CHECK(Near(api->shaking(&w, id), 0.5f));
    SystemContext ctx{s};
    ctx.dt = 0.25f;
    game_x_3d::RunCameraMotion(ctx);  // システムが進める
    CHECK(Near(api->shaking(&w, id), 0.375f));
    const space3d::Mat4 seen = game_x_3d::SeenFrom(c, world);
    const Vec3 off{seen.m[3][0] - 1, seen.m[3][1] - 2, seen.m[3][2] - 3};
    CHECK(std::fabs(off.x) + std::fabs(off.y) + std::fabs(off.z) > 0);  // 映す所はずれる ...
    CHECK(std::fabs(off.x) <= 0.375f + 1e-4f && std::fabs(off.y) <= 0.375f + 1e-4f && std::fabs(off.z) <= 0.375f + 1e-4f);
    CHECK(Part<space3d::Transform>(s, cam)->position.x == 1);  // ... が Transform は変わらない
    api->shake(&w, id, 0.1f, 5.0f);  // 弱い揺れは強い揺れを消さない
    CHECK(Near(api->shaking(&w, id), 0.375f));
    api->stopShake(&w, id);
    CHECK(api->shaking(&w, id) == 0);
}

RM_TEST(ScriptLook_Camera3DKeepLooking) {
    Plugins p;
    const auto* api = p.Find<RmCamera3DApi>(RM_PART_CAMERA3D, RM_PART_CAMERA3D_VERSION);
    CHECK(api != nullptr);
    if (!api) return;
    Scene s;
    Types3D(s);
    const int cam = Make(s, "cam", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Camera>()});
    const int boss = Make(s, "boss", {&reflect::TypeOf<space3d::Transform>()});
    Part<space3d::Transform>(s, boss)->position = {10, 0, 0};
    ScriptWorld w;
    w.scene = &s;
    const auto id = static_cast<uint64_t>(cam);
    const float none[3] = {0, 0, 0};
    api->keepLookingAt(&w, id, static_cast<uint64_t>(boss), none);
    CHECK(api->looking(&w, id) == 1);
    Vec3 f = Forward(s, cam);
    CHECK(Near(f.x, 1) && Near(f.z, 0));  // すぐに向く
    Part<space3d::Transform>(s, boss)->position = {0, 0, -10};  // 動いた: システムが毎フレーム向け直す
    SystemContext ctx{s};
    ctx.dt = 1.0f / 60.0f;
    game_x_3d::RunCameraMotion(ctx);
    f = Forward(s, cam);
    CHECK(Near(f.z, -1) && Near(f.x, 0));
    CHECK(Part<space3d::Transform>(s, cam)->position.x == 0);  // (位置は変えない)
    // 点を見続ける。
    const float point[3] = {0, 10, 0.001f};
    api->keepLookingAt(&w, id, 0, point);
    game_x_3d::RunCameraMotion(ctx);
    CHECK(Near(Forward(s, cam).y, 1, 1e-2f));
    // 外すと、もう回さない。
    api->stopLooking(&w, id);
    CHECK(api->looking(&w, id) == 0);
    Part<space3d::Transform>(s, cam)->rotation = {0, 0, 0};
    game_x_3d::RunCameraMotion(ctx);
    CHECK(Near(Forward(s, cam).z, 1));
    // 追う物が消えた: 外れる。自分自身・無い物は向けない。
    api->keepLookingAt(&w, id, static_cast<uint64_t>(boss), none);
    const int gone[] = {boss};
    s.Delete(gone);
    game_x_3d::RunCameraMotion(ctx);
    CHECK(api->looking(&w, id) == 0);
    api->keepLookingAt(&w, id, id, none);
    api->keepLookingAt(&w, id, 9999, none);
    CHECK(api->looking(&w, id) == 0);
}

RM_TEST(ScriptLook_Camera3DScreen) {
    Plugins p;
    const auto* api = p.Find<RmCamera3DApi>(RM_PART_CAMERA3D, RM_PART_CAMERA3D_VERSION);
    CHECK(api != nullptr);
    if (!api) return;
    Scene s;
    Types3D(s);
    const int cam = Make(s, "cam", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Camera>()});
    ScriptWorld w;
    w.scene = &s;
    w.screen = {1600, 900};
    const auto id = static_cast<uint64_t>(cam);
    // カメラは原点で +Z を見る: 前の点は画面の真ん中、奥行きはその距離。
    const float ahead[3] = {0, 0, 10};
    float out[3] = {0, 0, 0};
    CHECK(api->worldToScreen(&w, id, ahead, out) == 1 && Near(out[0], 800) && Near(out[1], 450) && Near(out[2], 10));
    const float up[3] = {0, 1, 10};  // 上の点は画面の上 (y は下向き)
    CHECK(api->worldToScreen(&w, id, up, out) == 1 && Near(out[0], 800) && out[1] < 450);
    const float behind[3] = {0, 0, -10};
    CHECK(api->worldToScreen(&w, id, behind, out) == 0 && out[0] == 0);
    // 画面の真ん中からの光線は前へ。右の端は右へ傾く。
    const float center[2] = {800, 450}, right[2] = {1600, 450};
    float o[3], d[3];
    CHECK(api->screenRay(&w, id, center, o, d) == 1 && Near(d[2], 1) && Near(d[0], 0));
    CHECK(api->screenRay(&w, id, right, o, d) == 1 && d[0] > 0.1f);
    // 行って戻る: 光線の上の点は同じ画面の点に映る。
    const float at[2] = {300, 200};
    CHECK(api->screenRay(&w, id, at, o, d) == 1);
    const float pt[3] = {o[0] + d[0] * 7, o[1] + d[1] * 7, o[2] + d[2] * 7};
    CHECK(api->worldToScreen(&w, id, pt, out) == 1 && Near(out[0], 300, 0.05f) && Near(out[1], 200, 0.05f));
    // 揺れても変わらない (揺れは映すときだけ)。
    api->shake(&w, id, 1, 1);
    CHECK(api->worldToScreen(&w, id, ahead, out) == 1 && Near(out[0], 800));
}

// --- 光 ---------------------------------------------------------------------------------------------------------
RM_TEST(ScriptLook_Light3D) {
    Plugins p;
    const auto* api = p.Find<RmLight3DApi>(RM_PART_LIGHT3D, RM_PART_LIGHT3D_VERSION);
    CHECK(api != nullptr);
    if (!api) return;
    Scene s;
    Types3D(s);
    const int lamp = Make(s, "lamp", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Light>()});
    const int other = Make(s, "other", {&reflect::TypeOf<space3d::Transform>()});
    ScriptWorld w;
    w.scene = &s;
    const auto id = static_cast<uint64_t>(lamp);
    const game_x_3d::Light& l = *Part<game_x_3d::Light>(s, lamp);
    CHECK(api->has(&w, id) == 1 && api->has(&w, static_cast<uint64_t>(other)) == 0);
    CHECK(api->enabled(&w, id) == 1 && game_x_3d::LightShown(l));  // 既定は点いている
    api->setEnabled(&w, id, 0);
    CHECK(api->enabled(&w, id) == 0 && !game_x_3d::LightShown(l));
    api->setKind(&w, id, 2);
    CHECK(api->kind(&w, id) == 2 && l.kind == game_x_3d::LightKind::Spot);
    api->setKind(&w, id, 7);  // 知らない種類: そのまま
    CHECK(l.kind == game_x_3d::LightKind::Spot);
    const float warm[4] = {1, 0.8f, 2, 1};
    api->setColor(&w, id, warm);
    float c[4];
    CHECK(api->color(&w, id, c) == 1 && Near(c[1], 0.8f) && c[2] == 1);  // (0..1 に収める)
    api->set(&w, id, RM_LIGHT3D_INTENSITY, 3);
    api->set(&w, id, RM_LIGHT3D_RANGE, 25);
    api->set(&w, id, RM_LIGHT3D_SPOT_ANGLE, 45);
    CHECK(l.intensity == 3 && l.range == 25 && l.spotAngle == 45);
    CHECK(api->get(&w, id, RM_LIGHT3D_RANGE) == 25);
    api->set(&w, id, RM_LIGHT3D_INTENSITY, -5);
    api->set(&w, id, RM_LIGHT3D_SPOT_ANGLE, 400);
    CHECK(l.intensity == 0 && l.spotAngle == 179);
    api->setCastShadows(&w, id, 0);
    CHECK(api->castShadows(&w, id) == 0 && !l.castShadows);
    api->setEnabled(&w, static_cast<uint64_t>(other), 0);  // (持たない物: 何もしない)
    CHECK(api->enabled(&w, static_cast<uint64_t>(other)) == 0);
}

// 「点ける」の欄は保存され、前のファイル (欄が無い) は点いたまま読む。
RM_TEST(ScriptLook_LightEnabledSaved) {
    Scene s;
    Types3D(s);
    const int lamp = Make(s, "lamp", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Light>()});
    Part<game_x_3d::Light>(s, lamp)->enabled = false;
    const json::Value saved = s.Save();
    Scene back;
    Types3D(back);
    reflect::Warnings warnings;
    back.Load(saved, &warnings);
    const SceneEntity* e = back.Find(lamp);
    const Component* c = e ? e->FindComponent(reflect::TypeOf<game_x_3d::Light>().name) : nullptr;
    CHECK(c && !static_cast<const game_x_3d::Light*>(c->value.Get())->enabled);
    CHECK(game_x_3d::Light{}.enabled);
}

// --- カメラ (2D) の版 2 ---------------------------------------------------------------------------------------------
RM_TEST(ScriptLook_Camera2DVersion2) {
    Plugins p;
    const auto* api = p.Find<RmCamera2DApi2>(RM_PART_CAMERA2D, RM_PART_CAMERA2D_VERSION2);
    CHECK(api != nullptr && p.Find<RmCamera2DApi>(RM_PART_CAMERA2D, RM_PART_CAMERA2D_VERSION) != nullptr);  // (版 1 も残る)
    if (!api) return;
    Scene s;
    Types3D(s);
    const int cam = Make(s, "cam", {&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_2d::Camera2D>()});
    Part<space2d::Transform2D>(s, cam)->position = {3, 4};
    ScriptWorld w;
    w.scene = &s;
    w.screen = {1600, 900};
    const auto id = static_cast<uint64_t>(cam);
    CHECK(api->v1.has(&w, id) == 1 && Near(api->v1.size(&w, id), 5));
    // カメラの場所が画面の真ん中。見える大きさ 5 = 縦の半分が 5 単位 (450 DIP)。
    const float center[2] = {3, 4}, above[2] = {3, 9};
    float out[2];
    CHECK(api->worldToScreen(&w, id, center, out) == 1 && Near(out[0], 800) && Near(out[1], 450));
    CHECK(api->worldToScreen(&w, id, above, out) == 1 && Near(out[1], 0));
    const float corner[2] = {0, 0};
    CHECK(api->screenToWorld(&w, id, corner, out) == 1 && Near(out[0], 3 - 5 * 1600.f / 900.f) && Near(out[1], 9));
    // 揺れ: 見え方だけ (Transform 2D は変わらない。画面との行き来も揺れを含めない)。
    game_x_2d::Camera2D& c = *Part<game_x_2d::Camera2D>(s, cam);
    const space2d::Mat3 world = space2d::LocalMatrix(*Part<space2d::Transform2D>(s, cam));
    const space2d::Camera2D still = game_x_2d::ViewOf(c, world, 900);
    api->shake(&w, id, 0.5f, 1);
    CHECK(Near(api->shaking(&w, id), 0.5f));
    SystemContext ctx{s};
    ctx.dt = 0.1f;
    game_x_2d::RunCamera2DShake(ctx);
    CHECK(Near(api->shaking(&w, id), 0.45f));
    const space2d::Camera2D shaken = game_x_2d::ViewOf(c, world, 900);
    CHECK(std::fabs(shaken.center.x - still.center.x) + std::fabs(shaken.center.y - still.center.y) > 0);
    CHECK(std::fabs(shaken.center.x - still.center.x) <= 0.45f + 1e-4f);
    CHECK(Part<space2d::Transform2D>(s, cam)->position.x == 3);
    CHECK(api->worldToScreen(&w, id, center, out) == 1 && Near(out[0], 800));
    api->stopShake(&w, id);
    CHECK(api->shaking(&w, id) == 0);
    // 背景。
    const float green[4] = {0, 1, 0, 1};
    float bg[4];
    CHECK(api->background(&w, id, bg) == 0);
    api->setBackground(&w, id, green);
    CHECK(api->background(&w, id, bg) == 1 && bg[1] == 1 && c.ownBackground);
    api->useGameBackground(&w, id);
    CHECK(!c.ownBackground);
}
