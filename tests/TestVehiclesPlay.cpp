// 乗り物 (plugins/rm_engine/vehicles) を Play と同じ道で動かすテスト (docs/FIX_LIST.md 2 章の検証)。見本のテンプレート
// (vehicle_3d) のシーンファイルとゲームの設定 (入力のアクション・物理の刻み) を読み、テンプレートのスクリプト (乗り物の操作・
// 乗り降り・乗り物のカメラ・簡易移動) を一緒にコンパイルしたもので走らせ、キーやパッドを押して、位置・速さ・向き・傾きを数で見る。
// 1 フレームは書き出したゲーム (GamePlayer::Update) とエディターの Play (AdvanceGame) と同じ順: スクリプト (入力を読む) →
// カメラ → システム (固定の刻みごとにスクリプトの OnFixedUpdate → 乗り物 → 物理 → 乗り物 (後)、そのあと Frame のシステム) →
// システムのイベントとフック。

#include "Test.h"

#include "base/Json.h"
#include "base/Log.h"
#include "core/RuntimeRegistry.h"
#include "core/reflect/Data.h"
#include "platform/Win.h"
#include "rm_engine/easy_controls_x_3d/runtime/Id.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/Id.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_production/runtime/Transition.h"
#include "rm_engine/game_x_3d/runtime/Id.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/game_x_audio/runtime/Id.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/vehicles/runtime/Id.h"
#include "rm_engine/vehicles/runtime/Ride.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"
#include "rm_engine/vehicles/runtime/VehicleWorld.h"
#include "rm_engine/vehicles_x_audio/runtime/Id.h"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <numbers>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;
using rm::vehicles::Vehicle;

namespace {

constexpr float kDeg = 180.0f / std::numbers::pi_v<float>;

std::filesystem::path TemplateFolder() { return rmtest::RepoRoot() / "plugins" / "rm_engine" / "vehicles" / "templates" / "vehicle_3d"; }

std::optional<json::Value> ReadJson(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return json::Parse(text);
}

// 見本のテンプレートのシーン (Main / Bike / Plane) をファイルから。
json::Value TemplateScene(const char* name) {
    std::optional<json::Value> doc = ReadJson(TemplateFolder() / "Assets" / "Scenes" / (std::string(name) + ".rmscene"));
    CHECK(doc.has_value());
    return doc ? *doc : json::Value::MakeObject();
}

// 見本のテンプレートのゲームの設定 (入力のアクション・最初のカメラ・物理の刻み)。
GameSettings TemplateSettings() {
    GameSettings s;
    const std::optional<json::Value> doc = ReadJson(TemplateFolder() / "template.json");
    CHECK(doc.has_value());
    if (!doc) return s;
    const json::Value data = doc->Get("project").Get("softwareData").Items()[0].Get("data").Get("settings");
    reflect::Load(s, data);
    return s;
}

// 1 回の Play。見本のテンプレートのプラグイン (とそのつなぎ) のランタイムの部分を、プラグインの一覧 (RuntimePlugins) の順に。
struct VehiclePlay {
    RuntimeRegistry registry;
    GameSettings settings = TemplateSettings();
    ScriptModule module;
    ScriptWorld world;
    RmApi api{};
    Scene scene;
    ScriptRunner scripts;
    SystemRunner systems;
    InputFrame input;
    std::vector<std::string> logs;  // スクリプトのログと、エンジンのログ (乗り物のシステムの「作りました」など)
    std::mutex logLock;
    int sink = 0;
    double frameDt = 1.0 / 60.0;  // 画面の 1 コマ (60 Hz。144 Hz の画面も試す)

    explicit VehiclePlay(const json::Value& sceneDoc) {
        const PluginId want[] = {game_production::kPluginId.Id(), game_x_3d::kPluginId.Id(),      physics::kPluginId.Id(),
                                 game_x_audio::kPluginId.Id(),    easy_controls_x_3d::kPluginId.Id(), vehicles::kPluginId.Id(),
                                 vehicles_x_audio::kPluginId.Id()};
        std::vector<PluginId> ids;
        for (const RuntimePlugin& p : RuntimePlugins()) {
            if (std::find(std::begin(want), std::end(want), p.id.Id()) != std::end(want)) ids.push_back(p.id.Id());
        }
        RegisterRuntimeParts(registry, ids);
        std::vector<const reflect::TypeDesc*> types, multiple;
        for (const auto& c : registry.Contributions<ComponentInfo>(kComponentPoint)) {
            const reflect::TypeDesc* t = &c.item->type();
            if (std::find(types.begin(), types.end(), t) != types.end()) continue;
            types.push_back(t);
            if (c.item->multiple) multiple.push_back(t);
        }
        world.parts = ScriptApiParts(registry);
        world.registry = &registry;
        world.actions = &settings.input;
        world.screen = {1280, 720};
        world.readInput = [this] { return input; };
        world.log = [this](int, std::string_view text) {
            const std::lock_guard lock(logLock);
            logs.emplace_back(text);
        };
        sink = log::AddSink([this](const log::Entry& e) {
            const std::lock_guard lock(logLock);
            logs.push_back(e.text);
        });
        api = MakeScriptApi(world);
        CHECK(module.SetBuiltins(BuiltinScriptsOf(registry), api).empty());
        for (const reflect::TypeDesc* t : module.Types()) {
            types.push_back(t);
            multiple.push_back(t);
        }
        scene.SetComponentTypes(std::move(types), std::move(multiple));
        scene.SetSettingTypes(SettingTypes(registry));
        reflect::Warnings warnings;
        scene.Load(sceneDoc, &warnings);
        for (const std::string& w : warnings) std::printf("    (シーンの読み込み: %s)\n", w.c_str());
        CHECK(warnings.empty());
        world.scene = &scene;
        systems.SetSystems(RegisteredSystems(registry));
        systems.SetRegistry(&registry);
        systems.SetCamera(SceneCamera(scene, CameraTypes(registry), settings.startCamera.id));
    }
    VehiclePlay(const VehiclePlay&) = delete;
    ~VehiclePlay() { log::RemoveSink(sink); }

    // GamePlayer::Update / GameSoftware::AdvanceGame と同じ順の 1 コマ。
    void Frame() {
        const float dt = static_cast<float>(frameDt);
        world.scene = &scene;
        world.dt = dt;
        world.unscaledDt = dt;
        world.time = systems.Time();
        world.camera = systems.Camera();
        scripts.Frame(scene, world, module, settings.scriptOrder, dt);
        systems.SetCamera(world.camera);
        systems.Advance(scene, frameDt, settings.fixedTimestep, [&](float step) { scripts.FixedStep(scene, world, module, settings.scriptOrder, step); });
        QueueSystemEvents(world, systems.Events());
        scripts.Deliver(scene, world, module, settings.scriptOrder, systems.Hooks());
    }
    // `seconds` 秒ぶんのコマ。each: コマごとに (前に)。
    void Run(double seconds, const std::function<void()>& each = {}) {
        const int n = static_cast<int>(std::lround(seconds / frameDt));
        for (int i = 0; i < n; ++i) {
            if (each) each();
            Frame();
        }
    }
    void Key(int vk, bool down) { input.keys[static_cast<size_t>(vk)] = down ? 1 : 0; }
    void Tap(int vk) {
        Key(vk, true);
        Frame();
        Key(vk, false);
        Frame();
    }
    void Pad(InputControl c, float value) {
        const size_t i = static_cast<size_t>(static_cast<int>(c) - kPadControlBase);
        input.pad[i] = value;
        input.pads[0][i] = value;
        input.padConnected[0] = 1;
    }
    void ReleaseAll() { input = InputFrame{}; }

    int Named(std::string_view name) const {
        for (const SceneEntity& e : scene.Entities()) {
            if (e.data.name == name) return e.data.id;
        }
        CHECK(false);
        return 0;
    }
    template <class T>
    T* Find(int id) {
        SceneEntity* e = scene.Find(id);
        Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
        return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
    }
    Vehicle& V(int id) { return *Find<Vehicle>(id); }
    space3d::Mat4 M(int id) { return game_x_3d::WorldMatrixOf(scene, id); }
    Vec3 At(int id) { return space3d::TransformPoint(M(id), {0, 0, 0}); }
    Vec3 Dir(int id, Vec3 local) {
        const Vec3 o = At(id), p = space3d::TransformPoint(M(id), local);
        const Vec3 d{p.x - o.x, p.y - o.y, p.z - o.z};
        const float l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        return l > 0 ? Vec3{d.x / l, d.y / l, d.z / l} : Vec3{0, 0, 0};
    }
    Vec3 Up(int id) { return Dir(id, {0, 1, 0}); }
    Vec3 Ahead(int id) { return Dir(id, {0, 0, 1}); }
    // 向き (度): 上から見て +Z が 0・+X (右) が 90。
    float Heading(int id) {
        const Vec3 f = Ahead(id);
        return std::atan2(f.x, f.z) * kDeg;
    }
    // 左右の傾き (度。+: 右へ倒れている)。
    float Lean(int id) {
        const Vec3 u = Up(id), f = Ahead(id);
        const Vec3 r{f.z, 0, -f.x};  // (水平の右)
        const float l = std::sqrt(r.x * r.x + r.z * r.z);
        return l > 0 ? std::asin(std::clamp((u.x * r.x + u.z * r.z) / l, -1.0f, 1.0f)) * kDeg : 0;
    }
    // 機首の上げ下げ (度。+: 上)。
    float Pitch(int id) { return std::asin(std::clamp(Ahead(id).y, -1.0f, 1.0f)) * kDeg; }
    Vec3 Velocity(int id) { return physics::WorldOf(scene).Velocity(scene, id).value_or(Vec3{}); }
    bool Logged(std::string_view part) {
        const std::lock_guard lock(logLock);
        return std::any_of(logs.begin(), logs.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
    }
};

float Dist(Vec3 a, Vec3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }
float Flat(Vec3 a, Vec3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)); }

// 見本のシーンから、名前の物 (塔・壁・坂 ...) を外し、床を 6 km 四方に広げる: 広い所で測る。(20 km にすると、物理の精度のせいで
// 飛行機の前の脚が床に触れなくなる。見本の 2 km の地面では触れる)
void OpenField(VehiclePlay& p, const char* floor, std::initializer_list<const char*> remove) {
    for (const char* n : remove) {
        const int ids[] = {p.Named(n)};
        p.scene.Delete(ids);
    }
    p.Find<space3d::Transform>(p.Named(floor))->scale = {6000, 0.2f, 6000};
}

void OpenMain(VehiclePlay& p) { OpenField(p, "床", {"坂", "台", "壁 北", "壁 南", "壁 東", "壁 西", "箱 1", "箱 2", "箱 3", "箱 4", "箱 5", "箱 6"}); }

// テンプレートのスクリプトの欄 (型はプラグインの中なので、欄の名前で)。
template <class T>
T* ScriptField(VehiclePlay& p, int id, std::string_view type, std::string_view field) {
    SceneEntity* e = p.scene.Find(id);
    Component* c = e ? e->FindComponent(std::string(type)) : nullptr;
    const reflect::TypeDesc* t = c && c->Known() ? c->value.Type() : nullptr;
    if (!t) return nullptr;
    for (const reflect::FieldDesc& f : t->fields) {
        if (std::string_view(f.name) == field) return static_cast<T*>(f.Get(c->value.Get()));
    }
    return nullptr;
}

// 車が `target` m/s になるまで W (最大 seconds 秒)。
void SpeedUp(VehiclePlay& p, int car, float target, double seconds = 30) {
    p.Key('W', true);
    const double until = p.systems.Time() + seconds;
    while (p.V(car).speed < target && p.systems.Time() < until) p.Frame();
    p.Key('W', false);
}

// 飛行機: 推力いっぱいで走り、浮く速さを超えたら機首を 10 度まで上げて飛び立つ。y が `height` を超えるまで上る。
void TakeOffTo(VehiclePlay& p, int plane, float height) {
    p.Key(VK_SHIFT, true);
    const double until = p.systems.Time() + 60;
    while (p.At(plane).y < height && p.systems.Time() < until) {
        p.Key('S', p.V(plane).speed > 32 && p.Pitch(plane) < 10);
        p.Frame();
    }
    p.Key('S', false);
}

// 機首を `want` 度に保つように W / S を押す (1 コマ)。
void HoldPitch(VehiclePlay& p, int plane, float want) {
    const float now = p.Pitch(plane);
    p.Key('W', now > want + 1);
    p.Key('S', now < want - 1);
}

}  // namespace

// ---- 車 (見本 Main): 歩いて乗り、走り、止まり、降りる ------------------------------------------------------------------
// 乗る前は W で車が動かない (乗っている時だけ)・F で乗るとカメラが乗り物のカメラに替わり、後ろ上から追う・止めて F で降りると
// 右側に立ち、カメラが戻り、歩ける。
RM_TEST(VehiclesPlay_CarBoardDriveBrakeAndLeave) {
    VehiclePlay p(TemplateScene("Main"));
    const int car = p.Named("車"), player = p.Named("プレイヤー"), cam = p.Named("乗り物のカメラ"), startCam = p.Named("カメラ");
    p.Run(0.5);
    CHECK(p.V(car).running && p.V(car).wheelsOnGround == 4);
    CHECK(p.systems.Camera() == static_cast<uint64_t>(startCam));
    const Vec3 rest = p.At(car);
    CHECK(rest.y > 0.4f && rest.y < 0.6f);
    // 乗る前: W はプレイヤーを歩かせ、車は動かない。
    const Vec3 walkFrom = p.At(player);
    p.Key('W', true);
    p.Run(0.25);
    p.Key('W', false);
    p.Run(0.25);
    CHECK(p.At(player).z > walkFrom.z + 0.3f);
    CHECK(Dist(p.At(car), rest) < 0.05f && p.V(car).forward == 0);
    // F で乗る。
    p.Tap('F');
    CHECK(p.V(car).driver == player);
    CHECK(p.scene.Find(player)->data.parent == car);
    CHECK(p.Find<physics::Character>(player) == nullptr);
    CHECK(p.systems.Camera() == static_cast<uint64_t>(cam));
    CHECK(!*ScriptField<bool>(p, player, "rm::easy_controls::EasyMove", "enabled"));
    // W で 3 秒: 前 (+Z) へ走る。カメラは後ろ上。
    p.Key('W', true);
    p.Run(3.0);
    p.Key('W', false);
    CHECK(p.V(car).speed > 8 && p.V(car).gear >= 1);
    CHECK(p.At(car).z > rest.z + 10 && std::fabs(p.At(car).x - rest.x) < 0.5f);
    const Vec3 c = p.At(cam), at = p.At(car);
    CHECK(c.z < at.z - 4 && c.z > at.z - 9 && c.y > at.y + 1.5f && std::fabs(c.x - at.x) < 0.5f);
    CHECK(p.Ahead(cam).z > 0.8f);  // (車の方を向く)
    // S: 止まるまではブレーキ (バックに入らない)。止まったら離す。
    p.Key('S', true);
    float lowest = 100;
    for (int i = 0; i < 600 && p.V(car).speed > 0.2f; ++i) {
        p.Frame();
        lowest = std::min(lowest, p.V(car).speed);
        CHECK(p.V(car).gear >= 0);
    }
    p.Key('S', false);
    CHECK(std::fabs(p.V(car).speed) < 0.3f && lowest > -0.5f);
    p.Run(0.5);
    // F で降りる: 右側 (降りる位置) に、車の前を向いて立つ。カメラはプレイヤーのものに戻る。
    const Vec3 exitAt = space3d::TransformPoint(p.M(car), p.V(car).exitAt);
    p.Tap('F');
    CHECK(p.V(car).driver == 0 && p.scene.Find(player)->data.parent == 0);
    CHECK(p.Find<physics::Character>(player) != nullptr);
    CHECK(*ScriptField<bool>(p, player, "rm::easy_controls::EasyMove", "enabled"));
    CHECK(p.systems.Camera() == static_cast<uint64_t>(startCam));
    CHECK(Flat(p.At(player), exitAt) < 0.3f && p.At(player).x > p.At(car).x + 1);
    // 歩ける・車は止まったまま。
    const Vec3 left = p.At(player), parked = p.At(car);
    p.Key('W', true);
    p.Run(0.5);
    p.Key('W', false);
    CHECK(Flat(p.At(player), left) > 0.5f);
    CHECK(Dist(p.At(car), parked) < 0.1f);
    CHECK(p.Logged("乗り物の操作: 「車」を運転します") && p.Logged("乗り物の操作: 「車」が走り出しました"));
}

// 加速・ギア・最高速・ブレーキの距離・バック・ハンドブレーキ (広い床)。
RM_TEST(VehiclesPlay_CarAcceleratesShiftsBrakesAndReverses) {
    VehiclePlay p(TemplateScene("Main"));
    OpenMain(p);
    const int car = p.Named("車");
    p.Run(0.5);
    p.Tap('F');
    // 0 → 20 m/s (72 km/h) は 6 秒以内 (測った値: 3.8 秒)。
    const double t0 = p.systems.Time();
    SpeedUp(p, car, 20, 15);
    CHECK(p.V(car).speed >= 20 && p.systems.Time() - t0 < 6);
    // 押し続けると、ギアが上がり、回転数は上限を超えず、速さは 30〜45 m/s で頭打ち (測った値: 約 37)。
    p.Key('W', true);
    int topGear = 0;
    float topRpm = 0;
    p.Run(25.0, [&] {
        topGear = std::max(topGear, p.V(car).gear);
        topRpm = std::max(topRpm, p.V(car).rpm);
    });
    const float top = p.V(car).speed;
    p.Run(2.0);
    p.Key('W', false);
    CHECK(topGear >= 4);
    CHECK(topRpm <= p.V(car).maxRpm + 1);
    CHECK(top > 30 && top < 45 && std::fabs(p.V(car).speed - top) < 1.5f);
    // ブレーキ (S): 8 秒・120 m 以内に止まる (測った値: 37 m/s から 5.8 秒・92 m)。
    const Vec3 from = p.At(car);
    const double b0 = p.systems.Time();
    p.Key('S', true);
    while (p.V(car).speed > 0.2f && p.systems.Time() < b0 + 20) {
        p.Frame();
        CHECK(p.V(car).gear >= 0);
    }
    CHECK(p.systems.Time() - b0 < 8 && Flat(from, p.At(car)) < 120);
    CHECK(std::fabs(p.Heading(car)) < 5);  // (まっすぐ止まる)
    // 押し続けるとバック。
    p.Run(3.0);
    p.Key('S', false);
    CHECK(p.V(car).speed < -3 && p.V(car).gear == -1);
    p.Key('W', true);  // (バックしている時の W はブレーキ)
    p.Run(3.0);
    p.Key('W', false);
    CHECK(p.V(car).speed > -0.5f);
    // ハンドブレーキ (Space): 15 m/s から 6 秒で止まる。
    SpeedUp(p, car, 15);
    p.Key(VK_SPACE, true);
    p.Run(6.0);
    p.Key(VK_SPACE, false);
    CHECK(std::fabs(p.V(car).speed) < 0.5f);
}

// 急ハンドル: 右へ曲がり、横転しない (傾き数度)。重心を上げて横転しにくさを 0 にすると横転し、傾きの上限でそれを止める。
RM_TEST(VehiclesPlay_CarHardTurnRollsOnlyWithAHighCenter) {
    for (const int variant : {0, 1, 2}) {
        VehiclePlay p(TemplateScene("Main"));
        OpenMain(p);
        const int car = p.Named("車");
        if (variant >= 1) {
            p.V(car).antiRoll = 0;
            p.V(car).centerOfMassDrop = -1.2f;  // (重心を 1.2 m 上げる)
            *ScriptField<float>(p, car, "rm::vehicles::VehicleDrive", "uprightAfter") = 0;
        }
        if (variant == 2) p.V(car).maxTilt = 30;
        p.Run(0.5);
        p.Tap('F');
        SpeedUp(p, car, 25);
        const float h0 = p.Heading(car);
        p.Key('D', true);
        float minUp = 1, maxLean = 0, maxHeading = 0;
        p.Run(2.0, [&] {
            minUp = std::min(minUp, p.Up(car).y);
            maxLean = std::max(maxLean, p.Lean(car));
            maxHeading = std::max(maxHeading, p.Heading(car) - h0);
        });
        p.Key('D', false);
        CHECK(maxHeading > 20);  // (右へ)
        if (variant == 0) CHECK(minUp > 0.98f && std::fabs(maxLean) < 5);
        if (variant == 1) CHECK(minUp < 0.3f);  // 横転した
        if (variant == 2) CHECK(minUp > 0.8f);  // 傾きの上限 30 度で止まる
    }
}

// 坂を上って台に乗る (見本 Main: 坂の上の端と台の高さを合わせた 0.0.200)・坂の途中でハンドブレーキを引くと止まり、離すと下がる。
RM_TEST(VehiclesPlay_CarClimbsTheSlopeOntoThePlatformAndHoldsOnIt) {
    {
        VehiclePlay p(TemplateScene("Main"));
        const int car = p.Named("車");
        p.Run(0.5);
        p.Tap('F');
        p.Key('W', true);
        while (p.At(car).z < 40 && p.systems.Time() < 15) p.Frame();
        p.Key('W', false);
        CHECK(p.At(car).z >= 40);  // (台の横に突き当たらない)
        CHECK(p.At(car).y > 2.2f && p.V(car).wheelsOnGround == 4);
        p.Key('S', true);
        p.Run(3.0);
        p.Key('S', false);
    }
    {
        VehiclePlay p(TemplateScene("Main"));
        const int car = p.Named("車");
        p.Run(0.5);
        p.Tap('F');
        // ゆっくり (4 m/s) 上り、坂の真ん中でハンドブレーキ。
        while (p.At(car).z < 24 && p.systems.Time() < 15) {
            p.Key('W', p.V(car).speed < 4);
            p.Frame();
        }
        p.Key('W', false);
        p.Key(VK_SPACE, true);
        p.Run(3.0);
        const float z1 = p.At(car).z;
        CHECK(p.Pitch(car) > 5);  // (坂の上)
        p.Run(3.0);
        CHECK(std::fabs(p.At(car).z - z1) < 0.1f);
        p.Key(VK_SPACE, false);
        p.Run(2.0);
        CHECK(p.At(car).z < z1 - 1 && p.V(car).speed < 0);
    }
}

// 段差とでこぼこ: 5 cm・8 cm・10 cm の板を 5 枚越えて走る (車体の箱の底は地面から 10 cm: それより高い段には車体が当たる)。
RM_TEST(VehiclesPlay_CarDrivesOverLowBumps) {
    for (const float h : {0.05f, 0.08f, 0.1f}) {
        VehiclePlay p(TemplateScene("Main"));
        const int car = p.Named("車");
        for (int k = 0; k < 5; ++k) {
            const int b = p.scene.Create("段");
            p.scene.AddComponent(b, reflect::TypeOf<space3d::Transform>());
            p.scene.AddComponent(b, reflect::TypeOf<physics::Collider>());
            space3d::Transform& t = *p.Find<space3d::Transform>(b);
            t.position = {0, h / 2, 6.0f + 2.5f * k};
            t.scale = {6, h, 0.4f};
        }
        p.Run(0.5);
        p.Tap('F');
        p.Key('W', true);
        float minUp = 1;
        p.Run(4.0, [&] { minUp = std::min(minUp, p.Up(car).y); });
        CHECK(p.At(car).z > 20 && p.V(car).speed > 7);
        CHECK(minUp > 0.97f && std::fabs(p.At(car).x) < 0.5f);
    }
}

// ひっくり返った車: 3 秒で起こす (向きはそのまま) → 4 つのタイヤで立って走れる。「起こす」を 0 にすると逆さまのまま。
RM_TEST(VehiclesPlay_FlippedCarIsStoodUp) {
    for (const bool on : {true, false}) {
        VehiclePlay p(TemplateScene("Main"));
        const int car = p.Named("車");
        if (!on) *ScriptField<float>(p, car, "rm::vehicles::VehicleDrive", "uprightAfter") = 0;
        p.Find<space3d::Transform>(car)->rotation = {0, 30, 180};
        p.Find<space3d::Transform>(car)->position = {0, 2, 0};
        p.Run(2.0);
        CHECK(p.Up(car).y < -0.9f && p.V(car).wheelsOnGround == 0);
        const float heading = p.Heading(car);
        p.Run(3.0);
        if (!on) {
            CHECK(p.Up(car).y < -0.9f && !p.Logged("起こしました"));
            continue;
        }
        CHECK(p.Logged("乗り物の操作: 「車」がひっくり返ったので起こしました"));
        CHECK(p.Up(car).y > 0.99f && p.V(car).wheelsOnGround == 4);
        CHECK(std::fabs(p.Heading(car) - heading) < 2);
        p.Tap('F');
        p.Run(0.1);
        const float z0 = p.At(car).z;
        p.Key('W', true);
        p.Run(2.0);
        CHECK(Flat(p.At(car), {0, 0, z0}) > 3);
    }
}

// 速い車が薄い壁 (20 cm) を抜けない。
RM_TEST(VehiclesPlay_FastCarDoesNotPassAThinWall) {
    VehiclePlay p(TemplateScene("Main"));
    OpenMain(p);
    const int car = p.Named("車");
    const int w = p.scene.Create("薄い壁");
    p.scene.AddComponent(w, reflect::TypeOf<space3d::Transform>());
    p.scene.AddComponent(w, reflect::TypeOf<physics::Collider>());
    p.Find<space3d::Transform>(w)->position = {0, 1, 400};
    p.Find<space3d::Transform>(w)->scale = {20, 2, 0.2f};
    p.Run(0.5);
    p.V(car).engineTorque = 3000;
    p.Tap('F');
    p.Key('W', true);
    float fastest = 0, farthest = 0;
    p.Run(30.0, [&] {
        fastest = std::max(fastest, p.V(car).speed);
        farthest = std::max(farthest, p.At(car).z);
    });
    CHECK(fastest > 45);
    CHECK(farthest < 399.9f - 1.9f);  // (車の前は中心から 2 m)
}

// 画面の速さ (30 / 60 / 144 Hz) が違っても、同じ入力で同じように走る (物理は固定の刻み。書き出したゲームも同じ道)。
RM_TEST(VehiclesPlay_SameDriveAtAnyFrameRate) {
    std::vector<Vec3> ends;
    std::vector<float> headings;
    for (const double hz : {60.0, 144.0, 30.0}) {
        VehiclePlay p(TemplateScene("Main"));
        p.frameDt = 1.0 / hz;
        const int car = p.Named("車");
        p.Run(0.5);
        p.Tap('F');
        p.Key('W', true);
        p.Run(3.0);
        p.Key('D', true);
        p.Run(1.0);
        p.Key('D', false);
        p.Key('W', false);
        ends.push_back(p.At(car));
        headings.push_back(p.Heading(car));
    }
    for (size_t i = 1; i < ends.size(); ++i) {
        CHECK(Flat(ends[i], ends[0]) < 0.6f);
        CHECK(std::fabs(headings[i] - headings[0]) < 2);
    }
}

// パッド: Y で乗り、左スティックで走って曲がる。
RM_TEST(VehiclesPlay_PadDrivesToo) {
    VehiclePlay p(TemplateScene("Main"));
    const int car = p.Named("車"), player = p.Named("プレイヤー");
    p.Run(0.5);
    p.Pad(InputControl::PadY, 1);
    p.Frame();
    p.Pad(InputControl::PadY, 0);
    p.Frame();
    CHECK(p.V(car).driver == player);
    p.Pad(InputControl::PadLeftStickY, 1);
    p.Run(2.0);
    const float x = p.At(car).x;
    p.Pad(InputControl::PadLeftStickX, 0.5f);
    p.Run(1.0);
    CHECK(p.V(car).speed > 8 && p.At(car).x > x + 1);
    p.Pad(InputControl::PadLeftStickY, 0);
    p.Pad(InputControl::PadLeftStickX, 0);
}

// 乗り物のカメラは壁の手前に寄る (版 0.0.200 の「壁に埋まらない」)。オフなら壁の向こう。
RM_TEST(VehiclesPlay_VehicleCameraStaysOutOfWalls) {
    for (const bool avoid : {true, false}) {
        VehiclePlay p(TemplateScene("Main"));
        const int car = p.Named("車"), cam = p.Named("乗り物のカメラ");
        *ScriptField<bool>(p, cam, "rm::vehicles::VehicleCamera", "avoidWalls") = avoid;
        p.Run(0.5);
        p.Tap('F');
        // 南の壁 (z -60・厚さ 1) に後ろを向けて近づく。
        p.Key('S', true);
        while (p.At(car).z > -54 && p.systems.Time() < 20) p.Frame();
        p.Key('S', false);
        p.Key(VK_SPACE, true);
        p.Run(2.0);
        p.Key(VK_SPACE, false);
        const Vec3 c = p.At(cam);
        if (avoid) {
            CHECK(c.z > -59.5f && c.z < p.At(car).z);  // (壁の手前・車の後ろ)
        } else {
            CHECK(c.z < -60.5f);
        }
        CHECK(p.Ahead(cam).z > 0.5f);
    }
}

// 乗ったまま走っている間にシーンを切り替える・Play を止める: 落ちない。切り替えた先の乗り物は動く。
RM_TEST(VehiclesPlay_SwitchSceneAndStopWhileRiding) {
    auto p = std::make_unique<VehiclePlay>(TemplateScene("Main"));
    const int car = p->Named("車");
    p->Run(0.5);
    p->Tap('F');
    p->Key('W', true);
    p->Run(2.0);
    CHECK(p->V(car).driver != 0 && p->V(car).speed > 3);
    p->world.sceneNames = {"Main", "Bike"};
    p->world.sceneIds = {"", ""};
    p->world.sceneIndex = 0;
    CHECK(AskScene(p->world, 1, nullptr));
    std::string err;
    const SceneSwitch sw = SwitchAskedScene(p->scene, p->world, p->scripts, p->module, p->settings.scriptOrder,
                                            [](size_t, Scene& into, std::string*) {
                                                reflect::Warnings w;
                                                into.Load(TemplateScene("Bike"), &w);
                                                return w.empty();
                                            },
                                            &err);
    CHECK(sw == SceneSwitch::Switched);
    p->systems.SetCamera(SceneCamera(p->scene, CameraTypes(p->registry), p->settings.startCamera.id));
    p->Key('W', false);
    p->Run(1.0);
    const int bike = p->Named("バイク");
    CHECK(p->V(bike).running && p->V(bike).wheelsOnGround == 2 && p->V(bike).driver == 0);
    CHECK(vehicles::VehicleWorldOf(p->scene).Count() == 1);
    p->Key('W', true);
    p->Run(2.0);
    CHECK(p->V(bike).speed > 3);
    p.reset();  // (■: 乗り物の世界と物理の世界が一緒に消える)
}

// 部品「乗り物」の欄は保存して読み戻せる (運転と今の様子は保存しない)。
RM_TEST(VehiclesPlay_VehicleFieldsSaveAndLoad) {
    VehiclePlay p(TemplateScene("Bike"));
    const int bike = p.Named("バイク");
    Vehicle& v = p.V(bike);
    v.maxLean = 33;
    v.wheels[0].radius = 0.4f;
    v.forward = 1;
    v.speed = 12;
    const Component* c = p.scene.Find(bike)->FindComponent(reflect::TypeOf<Vehicle>().name);
    const json::Value saved = Scene::SaveComponent(*c);
    reflect::Warnings w;
    Component back = p.scene.LoadComponent(saved, true, "バイク", &w);
    CHECK(w.empty() && back.Known());
    const Vehicle& b = *static_cast<const Vehicle*>(back.value.Get());
    CHECK(b.kind == vehicles::VehicleKind::Motorcycle && b.maxLean == 33 && b.wheels.size() == 2 && b.wheels[0].radius == 0.4f);
    CHECK(b.wheels[0].look.id == v.wheels[0].look.id);
    CHECK(b.forward == 0 && b.speed == 0);
}

// ---- バイク (見本 Bike) ---------------------------------------------------------------------------------------------
// 止まっていても立つ・2 m/s でも倒れない・急ブレーキで前に倒れない・止まった後も立つ。
RM_TEST(VehiclesPlay_BikeStandsRidesSlowlyAndBrakes) {
    VehiclePlay p(TemplateScene("Bike"));
    OpenField(p, "床", {"坂", "コーン 1", "コーン 2", "コーン 3", "コーン 4", "コーン 5", "コーン 6", "コーン 7", "コーン 8", "壁 北", "壁 南", "壁 東", "壁 西"});
    const int bike = p.Named("バイク");
    p.Run(3.0);
    CHECK(p.V(bike).running && p.V(bike).wheelsOnGround == 2);
    CHECK(p.Up(bike).y > 0.99f);
    // 2 m/s で 3 秒、手を離して進む。
    SpeedUp(p, bike, 2, 10);
    float minUp = 1;
    p.Run(3.0, [&] { minUp = std::min(minUp, p.Up(bike).y); });
    CHECK(minUp > 0.98f && p.V(bike).speed > 1);
    // 15 m/s から急ブレーキ: 前に倒れず、まっすぐ止まる。
    SpeedUp(p, bike, 15);
    CHECK(p.V(bike).speed >= 15);
    const Vec3 from = p.At(bike);
    const double b0 = p.systems.Time();
    minUp = 1;
    float lowestPitch = 0;
    p.Key('S', true);
    while (p.V(bike).speed > 0.2f && p.systems.Time() < b0 + 15) {
        p.Frame();
        minUp = std::min(minUp, p.Up(bike).y);
        lowestPitch = std::min(lowestPitch, p.Pitch(bike));
    }
    p.Key('S', false);
    CHECK(p.systems.Time() - b0 < 8 && Flat(from, p.At(bike)) < 60);
    CHECK(minUp > 0.85f && lowestPitch > -15);
    p.Run(3.0);
    CHECK(p.Up(bike).y > 0.99f && p.V(bike).wheelsOnGround == 2);
}

// 曲がると内へ倒れる (速いほど同じか深く。倒れる角度の上限まで)・まっすぐに戻すと起きる。
RM_TEST(VehiclesPlay_BikeLeansIntoTheTurnWithSpeed) {
    float leanAt[3] = {};
    int n = 0;
    for (const float target : {5.0f, 10.0f, 15.0f}) {
        VehiclePlay p(TemplateScene("Bike"));
        OpenField(p, "床", {"坂", "コーン 1", "コーン 2", "コーン 3", "コーン 4", "コーン 5", "コーン 6", "コーン 7", "コーン 8", "壁 北", "壁 南", "壁 東", "壁 西"});
        const int bike = p.Named("バイク");
        p.Run(1.0);
        SpeedUp(p, bike, target);
        const float h0 = p.Heading(bike);
        p.Key('D', true);
        float maxLean = 0, minLean = 0, turned = 0, last = h0;
        p.Run(2.0, [&] {
            p.Key('W', p.V(bike).speed < target);
            maxLean = std::max(maxLean, p.Lean(bike));
            minLean = std::min(minLean, p.Lean(bike));
            const float h = p.Heading(bike);
            float d = h - last;
            if (d > 180) d -= 360;
            if (d < -180) d += 360;
            turned += d;
            last = h;
        });
        p.Key('D', false);
        CHECK(turned > 45);  // 右へ
        CHECK(maxLean > 15 && maxLean <= p.V(bike).maxLean + 2 && minLean > -3);  // 右 (内) へ倒れる
        CHECK(p.V(bike).wheelsOnGround == 2);
        leanAt[n++] = maxLean;
        p.Run(2.0, [&] { p.Key('W', p.V(bike).speed < target); });
        p.Key('W', false);
        CHECK(std::fabs(p.Lean(bike)) < 4 && p.Up(bike).y > 0.99f);
    }
    CHECK(leanAt[1] >= leanAt[0] - 1 && leanAt[2] >= leanAt[1] - 1);
}

// 坂 (見本 Bike の 6 度の坂。上の端は切れていてジャンプ台になる) を上って跳び、着地して立て直す。
RM_TEST(VehiclesPlay_BikeRidesOverTheSlope) {
    VehiclePlay p(TemplateScene("Bike"));
    const int bike = p.Named("バイク");
    for (const char* n : {"コーン 1", "コーン 2", "コーン 3", "コーン 4", "コーン 5", "コーン 6", "コーン 7", "コーン 8"}) {
        const int ids[] = {p.Named(n)};
        p.scene.Delete(ids);
    }
    p.Run(1.0);
    float top = 0, minUp = 1;
    bool flew = false;
    while (p.At(bike).z < 42 && p.systems.Time() < 20) {
        p.Key('W', p.V(bike).speed < 8);
        p.Frame();
        top = std::max(top, p.At(bike).y);
        minUp = std::min(minUp, p.Up(bike).y);
        flew = flew || p.V(bike).wheelsOnGround == 0;
    }
    p.Key('W', false);
    CHECK(p.At(bike).z >= 42 && top > 1.5f && flew);
    CHECK(minUp > 0.6f);  // (着地で前のめり。測った値: 最大 46 度。倒れない)
    CHECK(p.Up(bike).y > 0.99f && p.V(bike).wheelsOnGround == 2 && std::fabs(p.At(bike).x) < 1);
}

// ---- 飛行機 (見本 Plane): 遊びやすい / 本物に近い -------------------------------------------------------------------
// 滑走して離陸 (浮く速さあたり・200 m 以内)・上昇・傾けて右へ旋回・手を離すと立て直す。
RM_TEST(VehiclesPlay_PlaneTakesOffClimbsAndTurns) {
    for (const vehicles::FlightMode mode : {vehicles::FlightMode::Arcade, vehicles::FlightMode::Realistic}) {
        VehiclePlay p(TemplateScene("Plane"));
        OpenField(p, "地面", {"塔 1", "塔 2", "塔 3", "塔 4", "塔 5"});
        const int plane = p.Named("飛行機");
        p.V(plane).flightMode = mode;
        p.Run(2.0);
        CHECK(p.V(plane).running && p.V(plane).wheelsOnGround == 3);
        const Vec3 start = p.At(plane);
        // 離陸。
        p.Key(VK_SHIFT, true);
        float offSpeed = 0, offDistance = 0;
        for (int i = 0; i < 60 * 30 && offSpeed == 0; ++i) {
            p.Key('S', p.V(plane).speed > 32 && p.Pitch(plane) < 10);
            p.Frame();
            if (p.V(plane).wheelsOnGround == 0 && p.At(plane).y > start.y + 1) {
                offSpeed = p.V(plane).speed;
                offDistance = Flat(start, p.At(plane));
            }
        }
        CHECK(offSpeed > 30 && offSpeed < 45);  // (測った値: 36 / 38 m/s)
        CHECK(offDistance > 30 && offDistance < 200);
        CHECK(std::fabs(p.At(plane).x) < 2);
        // 上る。
        TakeOffTo(p, plane, 80);
        CHECK(p.At(plane).y >= 80 && p.V(plane).speed > 35);
        // 水平にしてから、D を 0.3 秒だけ押して離し、機首を水平に保つ: 右へ曲がる。
        p.Run(3.0, [&] { HoldPitch(p, plane, 0); });
        const float h0 = p.Heading(plane), y0 = p.At(plane).y;
        p.Key('D', true);
        p.Run(0.3, [&] { HoldPitch(p, plane, 0); });
        p.Key('D', false);
        CHECK(p.Lean(plane) > 15);
        float turned = 0, last = h0;
        p.Run(5.0, [&] {
            HoldPitch(p, plane, 2);
            float d = p.Heading(plane) - last;
            if (d > 180) d -= 360;
            if (d < -180) d += 360;
            turned += d;
            last = p.Heading(plane);
        });
        // (遊びやすい: 離すと傾きが戻るまで曲がる。測った値 21 度。本物に近い: 傾きは残り、機首を引かないとゆっくり曲がる。14 度)
        CHECK(turned > 10);
        CHECK(p.At(plane).y > y0 - 40);
        // 本物に近い: 傾きは残る → A で戻す。遊びやすい: 離すと戻る。
        if (mode == vehicles::FlightMode::Realistic) {
            for (int i = 0; i < 60 * 3 && std::fabs(p.Lean(plane)) > 3; ++i) {
                p.Key('A', p.Lean(plane) > 3);
                p.Key('D', p.Lean(plane) < -3);
                HoldPitch(p, plane, 2);
                p.Frame();
            }
            p.Key('A', false);
            p.Key('D', false);
        }
        p.Run(3.0, [&] { HoldPitch(p, plane, 2); });
        CHECK(std::fabs(p.Lean(plane)) < 8);
        p.ReleaseAll();
    }
}

// 失速: 推力を 0 にして機首を上げ続けると、遅くなって落ちる。離して推力を上げると、また飛ぶ。
RM_TEST(VehiclesPlay_PlaneStallsAndRecovers) {
    for (const vehicles::FlightMode mode : {vehicles::FlightMode::Arcade, vehicles::FlightMode::Realistic}) {
        VehiclePlay p(TemplateScene("Plane"));
        OpenField(p, "地面", {"塔 1", "塔 2", "塔 3", "塔 4", "塔 5"});
        const int plane = p.Named("飛行機");
        p.V(plane).flightMode = mode;
        p.Run(1.0);
        TakeOffTo(p, plane, 250);
        p.Key(VK_SHIFT, false);
        p.Key(VK_SPACE, true);
        p.Run(2.5);
        p.Key(VK_SPACE, false);
        CHECK(p.V(plane).throttle < 0.01f);
        float slowest = 100, peak = 0, sink = 0;
        p.Run(8.0, [&] {
            p.Key('S', true);
            slowest = std::min(slowest, std::fabs(p.V(plane).speed));
            peak = std::max(peak, p.At(plane).y);
            sink = std::min(sink, p.Velocity(plane).y);
        });
        p.Key('S', false);
        CHECK(slowest < 15);         // 遅くなり
        CHECK(sink < -8);            // 落ちる
        CHECK(p.At(plane).y < peak - 20);
        // 離して推力: 10 秒でまた速く、落ちるのが止まる。
        p.Key(VK_SHIFT, true);
        p.Run(10.0, [&] { HoldPitch(p, plane, 0); });
        CHECK(p.V(plane).speed > 30 && p.Velocity(plane).y > -8);
        CHECK(p.At(plane).y > 20);
        p.ReleaseAll();
    }
}

// 止まりかけで機首を引き続ける (推力 0・S を押したまま): 遊びやすい は、勢いだけで回り続けていた (0.0.260 まで)。
RM_TEST(VehiclesPlay_PlaneDoesNotKeepSpinningWhenSlow) {
    VehiclePlay p(TemplateScene("Plane"));
    OpenField(p, "地面", {"塔 1", "塔 2", "塔 3", "塔 4", "塔 5"});
    const int plane = p.Named("飛行機");
    p.V(plane).flightMode = vehicles::FlightMode::Arcade;
    p.Run(1.0);
    TakeOffTo(p, plane, 600);
    p.Key(VK_SHIFT, false);
    p.Key(VK_SPACE, true);
    p.Run(2.5);
    p.Key(VK_SPACE, false);
    // 勢いの宙返りは 1 回まで。その後は、引いたままでも機首が水平の近くで落ちていく。
    p.Key('S', true);
    p.Run(9.0);
    float lowestUp = 1, sink = 0;
    p.Run(6.0, [&] {
        lowestUp = std::min(lowestUp, p.Up(plane).y);
        sink = std::min(sink, p.Velocity(plane).y);
    });
    CHECK(lowestUp > 0.9f);
    CHECK(sink < -8);
    // 離して推力: また飛べる。
    p.Key('S', false);
    p.Key(VK_SHIFT, true);
    p.Run(10.0, [&] { HoldPitch(p, plane, 0); });
    CHECK(p.V(plane).speed > 30 && p.Velocity(plane).y > -8);
    p.ReleaseAll();
}

// 着陸: 32〜36 m/s を保ち、機首で降りる速さを (高い所で 2.5 m/s、地面の近くで 1 m/s に) 合わせて降り、地面に触れたら Space
// (推力を下げる + ブレーキ)。跳ねず、止まれる。遊びやすい は浮く速さ以上で重さを支えきるので、機首を下げないと降りず、
// 0.0.188 までは触れた後に脚の機首上げのまま浮き上がって 10 m 跳ねていた (地上で機首を上げていない間は浮かせないように直した)。
RM_TEST(VehiclesPlay_PlaneLandsAndStops) {
    for (const vehicles::FlightMode mode : {vehicles::FlightMode::Arcade, vehicles::FlightMode::Realistic}) {
        VehiclePlay p(TemplateScene("Plane"));
        OpenField(p, "地面", {"塔 1", "塔 2", "塔 3", "塔 4", "塔 5"});
        const int plane = p.Named("飛行機");
        p.V(plane).flightMode = mode;
        p.Run(1.0);
        TakeOffTo(p, plane, 30);
        bool touched = false;
        float touchSink = 0, touchY = 0, bounce = 0;
        Vec3 touchAt{};
        double touchTime = 0;
        for (int i = 0; i < 60 * 90; ++i) {
            const float y = p.At(plane).y, speed = p.V(plane).speed;
            if (!touched) {
                const float wantVy = y > 15 ? -2.5f : -1.0f, vy = p.Velocity(plane).y, pitch = p.Pitch(plane);
                p.Key('S', vy < wantVy - 0.3f && pitch < 12);
                p.Key('W', vy > wantVy + 0.3f && pitch > -10);
                p.Key(VK_SHIFT, speed < 32);
                p.Key(VK_SPACE, speed > 36);
            } else {
                p.Key('W', false);
                p.Key('S', false);
                p.Key(VK_SHIFT, false);
                p.Key(VK_SPACE, true);
            }
            p.Frame();
            if (!touched && p.V(plane).wheelsOnGround > 0) {
                touched = true;
                touchSink = p.Velocity(plane).y;
                touchY = p.At(plane).y;
                touchAt = p.At(plane);
                touchTime = p.systems.Time();
            }
            if (touched) bounce = std::max(bounce, p.At(plane).y - touchY);
            if (touched && std::fabs(p.V(plane).speed) < 0.3f) break;
        }
        p.ReleaseAll();
        CHECK(touched);
        CHECK(touchSink > -6);  // (キーの操縦は機首が揺れる。測った値: 遊びやすい -3.6・本物に近い -1.3 m/s)
        CHECK(bounce < 0.5f);   // 跳ねない
        CHECK(std::fabs(p.V(plane).speed) < 0.3f && p.systems.Time() - touchTime < 25 && Flat(touchAt, p.At(plane)) < 600);
        CHECK(p.V(plane).wheelsOnGround == 3 && std::fabs(p.Lean(plane)) < 3);
    }
}

// 墜落: 塔に突っ込んでも値が壊れない (NaN にならない)。横倒しで止まったら起こす。
RM_TEST(VehiclesPlay_PlaneCrashIsSafe) {
    VehiclePlay p(TemplateScene("Plane"));
    const int plane = p.Named("飛行機");
    p.V(plane).flightMode = vehicles::FlightMode::Realistic;
    p.Run(1.0);
    // 塔 5 (x 0・z 450・高さ 120) へまっすぐ。
    TakeOffTo(p, plane, 60);
    float deepest = -1e9f;  // 塔の幅 (x -6..6) の中で一番先 (塔の前の面は z 444)
    p.Run(15.0, [&] {
        HoldPitch(p, plane, 0);
        if (std::fabs(p.At(plane).x) < 6) deepest = std::max(deepest, p.At(plane).z);
    });
    p.ReleaseAll();
    p.Key(VK_SPACE, true);  // (推力を下げてブレーキ)
    p.Run(30.0);
    const Vec3 at = p.At(plane);
    CHECK(std::isfinite(at.x) && std::isfinite(at.y) && std::isfinite(at.z) && std::isfinite(p.V(plane).speed));
    CHECK(deepest > 430 && deepest < 444);  // 塔に当たり、抜けない
    CHECK(std::fabs(p.V(plane).speed) < 1);
    CHECK(p.Up(plane).y > 0.9f);  // (脚で立つか、起こした)
}

// ---- 自転車 (見本 Bicycle。2026-12-17、NEXT_DESIGN 18 章) -------------------------------------------------------------
namespace {

void OpenBicycle(VehiclePlay& p) { OpenField(p, "床", {"坂", "台", "壁 北", "壁 南", "壁 東", "壁 西"}); }

// 横に立っているプレイヤーが F で乗る。
void BoardBicycle(VehiclePlay& p, int bike) {
    p.Run(1.0);
    p.Tap('F');
    CHECK(p.V(bike).driver == p.Named("プレイヤー"));
}

}  // namespace

// 平らな所: こいで進む (人の力なので車より遅く、最高速度に近づいて超えない)・こぐ速さ・こぐのをやめると空回りでゆっくり
// 遅くなる・ブレーキで止まる・乗っている間は止まっても立つ (足をつく)。
RM_TEST(VehiclesPlay_BicyclePedalsOnTheFlat) {
    VehiclePlay p(TemplateScene("Bicycle"));
    OpenBicycle(p);
    const int bike = p.Named("自転車");
    p.Run(1.0);
    CHECK(p.V(bike).running && p.V(bike).wheelsOnGround == 2 && p.Up(bike).y > 0.99f);
    CHECK(p.Logged("乗り物: 「自転車」を作りました (自転車・タイヤ 2 個)"));
    BoardBicycle(p, bike);
    p.Key('W', true);
    p.Run(2.0);
    const float at2 = p.V(bike).speed, rpm2 = p.V(bike).rpm;
    p.Run(18.0);
    const float top = p.V(bike).speed;
    CHECK(at2 > 2.5f && at2 < 6.5f);
    CHECK(rpm2 > 20 && rpm2 < 150);
    CHECK(top > 7 && top < 8.3f);
    CHECK(p.Up(bike).y > 0.99f && std::fabs(p.At(bike).x) < 1);
    p.Key('W', false);
    p.Run(3.0);
    CHECK(p.V(bike).rpm == 0 && p.V(bike).speed < top - 0.3f && p.V(bike).speed > top - 4);
    p.Key('S', true);
    const double t0 = p.systems.Time();
    while (p.V(bike).speed > 0.2f && p.systems.Time() < t0 + 10) p.Frame();
    p.Key('S', false);
    CHECK(p.systems.Time() - t0 < 5);
    float minUp = 1;
    p.Run(4.0, [&] { minUp = std::min(minUp, p.Up(bike).y); });
    CHECK(minUp > 0.98f && std::fabs(p.V(bike).speed) < 0.3f);
}

// 曲がる: ハンドルで右へ曲がり、内へ倒れる (倒れる角度の上限まで)。
RM_TEST(VehiclesPlay_BicycleTurnsAndLeans) {
    VehiclePlay p(TemplateScene("Bicycle"));
    OpenBicycle(p);
    const int bike = p.Named("自転車");
    BoardBicycle(p, bike);
    SpeedUp(p, bike, 6, 15);
    const float h0 = p.Heading(bike);
    float maxLean = 0, minLean = 0, turned = 0, last = h0;
    p.Key('D', true);
    p.Run(2.0, [&] {
        p.Key('W', p.V(bike).speed < 6);
        maxLean = std::max(maxLean, p.Lean(bike));
        minLean = std::min(minLean, p.Lean(bike));
        const float h = p.Heading(bike);
        float d = h - last;
        if (d > 180) d -= 360;
        if (d < -180) d += 360;
        turned += d;
        last = h;
    });
    p.Key('D', false);
    CHECK(turned > 30 && maxLean > 5 && maxLean <= p.V(bike).maxLean + 2 && minLean > -3);
    p.Run(2.0, [&] { p.Key('W', p.V(bike).speed < 6); });
    p.Key('W', false);
    CHECK(std::fabs(p.Lean(bike)) < 4 && p.Up(bike).y > 0.99f && p.V(bike).wheelsOnGround == 2);
}

// 坂 (見本の 8 度の坂) では遅くなる (重さに負ける)・それでも上って台に乗れる。
RM_TEST(VehiclesPlay_BicycleSlowsDownOnTheSlope) {
    VehiclePlay p(TemplateScene("Bicycle"));
    const int bike = p.Named("自転車");
    BoardBicycle(p, bike);
    p.Key('W', true);
    float flat = 0, slope = 100;
    while (p.At(bike).z < 40 && p.systems.Time() < 40) {
        p.Frame();
        const float z = p.At(bike).z;
        if (z > 14 && z < 17) flat = std::max(flat, p.V(bike).speed);
        if (z > 24 && z < 30) slope = std::min(slope, p.V(bike).speed);
    }
    p.Key('W', false);
    CHECK(flat > 4 && slope < flat * 0.7f && slope > 1);
    CHECK(p.At(bike).z >= 40 && p.At(bike).y > 2 && p.Up(bike).y > 0.98f);
}

// 止まってから S: 足でゆっくり下がる (下がる速さまで)。下がる速さ 0 なら下がらない。
RM_TEST(VehiclesPlay_BicycleBacksUpSlowly) {
    for (const float back : {1.5f, 0.0f}) {
        VehiclePlay p(TemplateScene("Bicycle"));
        OpenBicycle(p);
        const int bike = p.Named("自転車");
        p.V(bike).backSpeed = back;
        BoardBicycle(p, bike);
        const float z0 = p.At(bike).z;
        p.Key('S', true);
        float lowest = 0;
        p.Run(3.0, [&] { lowest = std::min(lowest, p.V(bike).speed); });
        p.Key('S', false);
        if (back > 0) {
            CHECK(p.V(bike).speed < -1.1f && lowest > -back - 0.3f && p.At(bike).z < z0 - 2);
        } else {
            CHECK(std::fabs(p.V(bike).speed) < 0.1f && std::fabs(p.At(bike).z - z0) < 0.2f);
        }
        CHECK(p.Up(bike).y > 0.98f);
    }
}

// 止まった時に支えるか (欄「支える」): 補助輪は降りても立つ / 足をつくは乗っている間は立ち、降りると倒れ、そのまま (起こさない)
// / 本物は乗っていても止まると倒れ、乗っている間は「乗り物の操作」が起こす。起きてすぐこげば立ったまま走れる。
RM_TEST(VehiclesPlay_BicycleFallsOverOnlyAsSupportSays) {
    using vehicles::BicycleSupport;
    for (const BicycleSupport support : {BicycleSupport::TrainingWheels, BicycleSupport::FootDown, BicycleSupport::Real}) {
        VehiclePlay p(TemplateScene("Bicycle"));
        OpenBicycle(p);
        const int bike = p.Named("自転車");
        p.V(bike).support = support;
        BoardBicycle(p, bike);
        float minUp = 1;
        p.Run(4.0, [&] { minUp = std::min(minUp, p.Up(bike).y); });
        if (support == BicycleSupport::Real) {
            CHECK(minUp < 0.6f);  // (乗っていても倒れる)
            // 倒れたままなら 3 秒で起こす。起きたらすぐこぐ。
            p.Key('W', true);
            const double t0 = p.systems.Time();
            while (!p.Logged("「自転車」がひっくり返ったので起こしました") && p.systems.Time() < t0 + 10) p.Frame();
            CHECK(p.Logged("「自転車」がひっくり返ったので起こしました"));
            p.Run(4.0);
            p.Key('W', false);
            CHECK(p.Up(bike).y > 0.95f && p.V(bike).speed > 3);
            continue;
        }
        CHECK(minUp > 0.98f);
        p.Tap('F');  // 降りる
        CHECK(p.V(bike).driver == 0);
        minUp = 1;
        p.Run(8.0, [&] { minUp = std::min(minUp, p.Up(bike).y); });
        if (support == BicycleSupport::TrainingWheels) {
            CHECK(minUp > 0.98f);
        } else {
            CHECK(p.Up(bike).y < 0.5f && !p.Logged("起こしました"));
            // もう一度乗ると、乗っている間なので「乗り物の操作」が起こす。
            p.Tap('F');
            CHECK(p.V(bike).driver == p.Named("プレイヤー"));
            p.Run(5.0);
            CHECK(p.Logged("「自転車」がひっくり返ったので起こしました") && p.Up(bike).y > 0.98f);
        }
    }
}

// 自転車の音: こいで走るとタイヤの音とチェーンの音 (音源) が鳴る (音量が上がる)。止まると 0。
RM_TEST(VehiclesPlay_BicycleSoundsWhileRiding) {
    VehiclePlay p(TemplateScene("Bicycle"));
    OpenBicycle(p);
    const int bike = p.Named("自転車");
    const int chain = p.Named("チェーンの音"), tire = p.Named("タイヤの音");
    BoardBicycle(p, bike);
    CHECK(p.Find<game_x_audio::AudioSource>(tire)->volume < 0.02f);  // (止まっている)
    p.Key('W', true);
    p.Run(4.0);
    const float tirePedal = p.Find<game_x_audio::AudioSource>(tire)->volume, chainPedal = p.Find<game_x_audio::AudioSource>(chain)->volume;
    p.Key('W', false);
    p.Run(0.5);
    const float chainCoast = p.Find<game_x_audio::AudioSource>(chain)->volume;
    CHECK(tirePedal > 0.2f && chainPedal > 0 && chainCoast > chainPedal);
    CHECK(p.Find<game_x_audio::AudioSource>(tire)->pitch > 0.5f);
    CHECK(!p.Logged("自転車の音:"));
}
