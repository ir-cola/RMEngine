// フォトモードのテスト (game_production/runtime/PhotoMode・PhotoCapture、game_x_3d/runtime/PhotoLook3D、game_x_2d/runtime/PhotoLook2D。
// docs/NEXT_DESIGN.md 19-3): 向きと動かす計算・離れてよい距離・操作の読み取り・見た目の値・入る / 動かす / 出る (3D と 2D。サービスを
// 通る)・スクリプトの API・入力をゲームに渡さない・写真の名前・3D の仕上げ。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/Id.h"
#include "rm_engine/game_production/runtime/PhotoCapture.h"
#include "rm_engine/game_production/runtime/PhotoMode.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Register.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/Id.h"
#include "rm_engine/game_x_2d/runtime/Register.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/Id.h"
#include "rm_engine/game_x_3d/runtime/PhotoLook3D.h"
#include "rm_engine/game_x_3d/runtime/Register.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cmath>
#include <limits>
#include <string>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

template <class T>
T* Part(Scene& s, int id) {
    SceneEntity* e = s.Find(id);
    Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

struct Plugins {
    RuntimeRegistry registry;
    Plugins() {
        registry.BeginPlugin(game_production::kPluginId.Id());
        game_production::RegisterRuntime(registry);
        registry.EndPlugin();
        registry.BeginPlugin(game_x_3d::kPluginId.Id());
        game_x_3d::RegisterRuntime(registry);
        registry.EndPlugin();
        registry.BeginPlugin(game_x_2d::kPluginId.Id());
        game_x_2d::RegisterRuntime(registry);
        registry.EndPlugin();
    }
};

void Types(Scene& s) {
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_3d::Camera>(),
                         &reflect::TypeOf<game_x_2d::Camera2D>()},
                        {});
}

void Key(InputFrame& f, InputControl c, bool down = true) { f.keys[static_cast<size_t>(c)] = down ? 1 : 0; }

bool HasEvent(const ScriptWorld& w, const char* name) {
    for (const QueuedEvent& e : w.events) {
        if (e.name == name) return true;
    }
    return false;
}

// 遊んでいる間の 1 組 (サービスを通す)。
struct Play {
    Plugins plugins;
    GameSettings settings;
    PlayServices services;
    ScriptWorld w;
    Play() {
        settings.photoMode.enabled = true;
        settings.photoMode.maxDistance = 2;
        settings.photoMode.moveSpeed = 1;
    }
    void Start(Scene& s) {
        services.Start(PlayHost{.registry = &plugins.registry, .settings = &settings, .silent = true});
        w.registry = &plugins.registry;
        w.services = &services;
        w.scene = &s;
    }
    // 1 フレーム: now を押していて、前のフレームは before。
    void Frame(Scene& s, int camera, const InputFrame& now, const InputFrame& before, float dt) {
        w.rawNow = now;
        w.rawBefore = before;
        PlayFrame f{s, static_cast<uint64_t>(camera), dt};
        f.world = &w;
        services.Frame(f);
    }
    ~Play() { services.Stop(); }
};

}  // namespace

RM_TEST(PhotoMode_MoveMath) {
    // 向き: yaw は右へ (+X)、pitch は上へ。前の向きから角度に戻る。
    CHECK(Near(PhotoForward(0, 0).z, 1) && Near(PhotoForward(90, 0).x, 1) && Near(PhotoForward(0, 90).y, 1));
    const Vec2 a = PhotoAngles(PhotoForward(-40, 25));
    CHECK(Near(a.x, -40) && Near(a.y, 25));
    CHECK(Near(PhotoAngles({0, 0, 0}).x, 0) && Near(PhotoAngles({std::numeric_limits<float>::quiet_NaN(), 0, 1}).y, 0));
    // 離れてよい距離 (0: どこまでも)。
    CHECK(Near(KeepNear({10, 0, 0}, {0, 0, 0}, 2).x, 2) && Near(KeepNear({10, 0, 0}, {0, 0, 0}, 0).x, 10) && Near(KeepNear({1, 1, 0}, {0, 0, 0}, 5).y, 1));
    // 3D: 前 (向きのまま)・右・上 (世界の Y)。Shift で 3 倍。
    PhotoControls c;
    c.move = {0, 0, 1};
    CHECK(Near(MovePhotoCamera({0, 0, 0}, c, 90, 0, false, 2, 0.5f).x, 1));
    c.move = {1, 0, 0};
    const Vec3 r = MovePhotoCamera({0, 0, 0}, c, 90, 0, false, 1, 1);
    CHECK(Near(r.z, -1) && Near(r.x, 0));
    c.move = {0, 1, 0};
    c.fast = true;
    CHECK(Near(MovePhotoCamera({0, 0, 0}, c, 30, 40, false, 1, 1).y, 3));
    // 2D: 右は x、前 (W) と上 (E) は y。z は変えない。
    c = {};
    c.move = {1, 0, 1};
    const Vec3 flat = MovePhotoCamera({0, 0, -10}, c, 0, 0, true, 1, 1);
    CHECK(Near(flat.x, 1) && Near(flat.y, 1) && Near(flat.z, -10));
    CHECK(Near(MovePhotoCamera({1, 2, 3}, c, 0, 0, false, std::numeric_limits<float>::quiet_NaN(), 1).x, 1));
}

RM_TEST(PhotoMode_ReadControlsAndLook) {
    InputFrame now, before;
    Key(now, InputControl::W);
    Key(now, InputControl::D);
    Key(now, InputControl::Shift);
    Key(now, InputControl::Space);
    Key(now, InputControl::MouseRight);
    now.wheel = 2;
    PhotoControls c = ReadPhotoControls(now, before, {10, -20}, 1.0f / 60);
    CHECK(Near(c.move.z, 1) && Near(c.move.x, 1) && Near(c.move.y, 0) && c.fast && c.take && !c.leave && !c.toggleUi);
    CHECK(Near(c.yaw, 1.5f) && Near(c.pitch, 3.0f) && Near(c.zoom, 1.21f));
    // 押し続け: 撮るは押した時だけ。右ボタンを離すと見回さない。
    before = now;
    Key(now, InputControl::MouseRight, false);
    c = ReadPhotoControls(now, before, {10, -20}, 1.0f / 60);
    CHECK(!c.take && Near(c.yaw, 0) && Near(c.pitch, 0));
    // パッド: 左スティック (遊びの中は 0)・B で戻る。
    InputFrame pad;
    pad.pad[static_cast<size_t>(InputControl::PadLeftStickX) - kPadControlBase] = 0.1f;
    pad.pad[static_cast<size_t>(InputControl::PadLeftStickY) - kPadControlBase] = -1;
    pad.pad[static_cast<size_t>(InputControl::PadB) - kPadControlBase] = 1;
    c = ReadPhotoControls(pad, InputFrame{}, {0, 0}, 0.1f);
    CHECK(Near(c.move.x, 0) && Near(c.move.z, -1) && c.leave);
    // 見た目の値: 範囲に収める・数でない値は捨てる。
    PhotoLook look;
    SetPhotoLookValue(look, RM_PHOTO_ZOOM, 100);
    SetPhotoLookValue(look, RM_PHOTO_EXPOSURE, std::numeric_limits<float>::quiet_NaN());
    SetPhotoLookValue(look, RM_PHOTO_FILTER, 1.6f);
    SetPhotoLookValue(look, 99, 5);
    CHECK(Near(PhotoLookValue(look, RM_PHOTO_ZOOM), 8) && Near(PhotoLookValue(look, RM_PHOTO_EXPOSURE), 0) && look.filter == 2);
    CHECK(Near(PhotoLookValue(look, 99), 0));
}

RM_TEST(PhotoMode_EnterMoveExit3D) {
    Play p;
    Scene s;
    Types(s);
    const int cam = s.Create("Camera");
    s.AddComponent(cam, reflect::TypeOf<space3d::Transform>());
    s.AddComponent(cam, reflect::TypeOf<game_x_3d::Camera>());
    Part<space3d::Transform>(s, cam)->position = {0, 1, 0};
    Part<game_x_3d::Camera>(s, cam)->shake.left = 1;
    p.Start(s);
    p.w.timeScale = 0.5f;
    const InputFrame none;
    InputFrame open;
    Key(open, InputControl::P);
    p.Frame(s, cam, none, none, 1.0f / 60);
    const PhotoState* state = PhotoStateOf(p.w);
    CHECK(state && !state->Active());
    if (!state) return;
    p.Frame(s, cam, open, none, 1.0f / 60);
    CHECK(state->Active() && p.w.timeScale == 0 && p.w.photoTaken && HasEvent(p.w, "PhotoModeEntered"));
    CHECK(Part<game_x_3d::Camera>(s, cam)->shake.left == 0);  // (揺れは止める)
    // W を 1 秒: 前 (+Z) へ 1。さらに 5 秒: 離れてよい距離 2 で止まる。
    InputFrame w;
    Key(w, InputControl::W);
    p.Frame(s, cam, w, none, 1);
    CHECK(Near(Part<space3d::Transform>(s, cam)->position.z, 1) && Near(Part<space3d::Transform>(s, cam)->position.y, 1));
    p.Frame(s, cam, w, w, 5);
    CHECK(Near(Part<space3d::Transform>(s, cam)->position.z, 2));
    // スクリプトが時間の倍率を変えても止めたまま。寄る (画角)・仕上げ・UI を隠す・撮る。
    p.w.timeScale = 1;
    const auto* api = static_cast<const RmPhotoApi*>(FindScriptApiPart(ScriptApiParts(p.plugins.registry), RM_PART_PHOTO, RM_PART_PHOTO_VERSION));
    CHECK(api != nullptr);
    if (!api) return;
    CHECK(api->active(&p.w) == 1);
    api->setValue(&p.w, RM_PHOTO_ZOOM, 2);
    api->setValue(&p.w, RM_PHOTO_EXPOSURE, 1.5f);
    InputFrame keys;
    Key(keys, InputControl::H);
    Key(keys, InputControl::Space);
    p.w.photoFolder.clear();
    p.Frame(s, cam, keys, none, 1.0f / 60);
    CHECK(p.w.timeScale == 0 && p.w.uiHidden && p.w.photoAsked);
    CHECK(Near(Part<game_x_3d::Camera>(s, cam)->fieldOfView, game_x_3d::PhotoFieldOfView(60, 2)));
    CHECK(Part<game_x_3d::Camera>(s, cam)->ownFinish && Near(Part<game_x_3d::Camera>(s, cam)->finish.exposure, 1.5f));
    CHECK(api->take(&p.w) == 0);  // (置き場が無い)
    p.w.photoFolder = L"photos";
    CHECK(api->take(&p.w) == 1);
    // Esc で出る: カメラ・部品・時間の倍率・UI を戻す。Esc を離すまではゲームに渡さない。
    InputFrame esc;
    Key(esc, InputControl::Escape);
    p.w.events.clear();
    p.Frame(s, cam, esc, none, 1.0f / 60);
    CHECK(!state->Active() && Near(p.w.timeScale, 0.5f) && !p.w.uiHidden && HasEvent(p.w, "PhotoModeExited"));
    CHECK(Near(Part<space3d::Transform>(s, cam)->position.z, 0) && Near(Part<space3d::Transform>(s, cam)->position.y, 1));
    CHECK(Near(Part<game_x_3d::Camera>(s, cam)->fieldOfView, 60) && !Part<game_x_3d::Camera>(s, cam)->ownFinish);
    CHECK(p.w.photoTaken);
    p.Frame(s, cam, esc, esc, 1.0f / 60);
    CHECK(p.w.photoTaken);
    p.Frame(s, cam, none, esc, 1.0f / 60);
    CHECK(!p.w.photoTaken);
    // スクリプトから入る / 出る。「使う」がオフなら入れない。
    p.w.camera = static_cast<uint64_t>(cam);
    CHECK(api->enter(&p.w) == 1 && api->active(&p.w) == 1);
    api->exit(&p.w);
    CHECK(api->active(&p.w) == 0);
    p.settings.photoMode.enabled = false;
    CHECK(api->enter(&p.w) == 0);
    p.Frame(s, cam, open, none, 1.0f / 60);
    CHECK(!state->Active());
}

RM_TEST(PhotoMode_2DAndSceneSwitch) {
    Play p;
    p.settings.photoMode.maxDistance = 0;  // (どこまでも)
    Scene s;
    Types(s);
    const int cam = s.Create("Camera2D");
    s.AddComponent(cam, reflect::TypeOf<space2d::Transform2D>());
    s.AddComponent(cam, reflect::TypeOf<game_x_2d::Camera2D>());
    Part<space2d::Transform2D>(s, cam)->position = {1, 2};
    Part<game_x_2d::Camera2D>(s, cam)->size = 4;
    p.Start(s);
    const InputFrame none;
    InputFrame open;
    Key(open, InputControl::P);
    p.Frame(s, cam, open, none, 1.0f / 60);
    const PhotoState* state = PhotoStateOf(p.w);
    CHECK(state && state->Active());
    if (!state) return;
    // D を 1 秒: 速さ 1 × 見える大きさ 4 = 4 右へ。W で上へ。ホイールで寄る (見える大きさが小さく)。
    InputFrame keys;
    Key(keys, InputControl::D);
    Key(keys, InputControl::W);
    keys.wheel = 1;
    p.Frame(s, cam, keys, none, 1);
    CHECK(Near(Part<space2d::Transform2D>(s, cam)->position.x, 5) && Near(Part<space2d::Transform2D>(s, cam)->position.y, 6));
    CHECK(Near(Part<game_x_2d::Camera2D>(s, cam)->size, 4 / 1.1f));
    // シーンを切り替えた: 戻さずに出る (時間の倍率は戻す)。
    p.services.SceneSwitched({});
    p.Frame(s, cam, none, none, 1.0f / 60);
    CHECK(!state->Active() && Near(p.w.timeScale, 1));
    // 入れ直して P で出る: 大きさと位置が戻る。
    p.Frame(s, cam, open, none, 1.0f / 60);
    p.Frame(s, cam, keys, none, 1);
    p.Frame(s, cam, open, none, 1.0f / 60);
    CHECK(!state->Active() && Near(Part<space2d::Transform2D>(s, cam)->position.x, 5) && Near(Part<game_x_2d::Camera2D>(s, cam)->size, 4 / 1.1f));
}

RM_TEST(PhotoMode_InputAndFilesAndFinish) {
    // 入っている間、スクリプトとゲーム UI にはキーもパッドも届かない (rawNow はそのまま)。
    ScriptWorld w;
    w.readInput = [] {
        InputFrame f;
        Key(f, InputControl::W);
        return f;
    };
    w.photoTaken = true;
    w.ReadInput();
    CHECK(w.inputNow.keys[static_cast<size_t>(InputControl::W)] == 0 && w.rawNow.keys[static_cast<size_t>(InputControl::W)] == 1);
    w.photoTaken = false;
    w.ReadInput();
    CHECK(w.inputNow.keys[static_cast<size_t>(InputControl::W)] == 1);
    // 写真の名前 (同じ秒は _2 …)。
    std::tm t{};
    t.tm_year = 126, t.tm_mon = 11, t.tm_mday = 18, t.tm_hour = 9, t.tm_min = 5, t.tm_sec = 7;
    CHECK(PhotoFileName(t, 1) == "2026-12-18_09-05-07.png" && PhotoFileName(t, 3) == "2026-12-18_09-05-07_3.png");
    // 3D の仕上げ: 露出を足す・ピント・白黒 / セピア・動きのブレは切る。何も変えなければ「使う」もそのまま。
    game_x_3d::Finish base;
    base.enabled = false;
    base.motionBlur.enabled = true;
    CHECK(!game_x_3d::PhotoFinish(base, PhotoLook{}).enabled && !game_x_3d::PhotoFinish(base, PhotoLook{}).motionBlur.enabled);
    PhotoLook look;
    look.exposure = 1;
    look.focus = 4;
    look.blur = 2;
    look.filter = 2;
    const game_x_3d::Finish f = game_x_3d::PhotoFinish(base, look);
    CHECK(f.enabled && Near(f.exposure, base.exposure + 1) && f.depthOfField.enabled && Near(f.depthOfField.focusDistance, 4) &&
          Near(f.depthOfField.strength, 2));
    CHECK(Near(f.color.saturation, 0) && f.color.filter.b < 0.9f);
    CHECK(Near(game_x_3d::PhotoFieldOfView(90, 1), 90) && game_x_3d::PhotoFieldOfView(60, 2) < 35 && game_x_3d::PhotoFieldOfView(60, 2) > 30);
}
