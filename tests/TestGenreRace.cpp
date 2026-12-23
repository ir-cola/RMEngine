// ジャンルの見本「レース」(plugins/rm_engine/genre_race。ROADMAP 作る順 35) のテスト: 純粋な計算 (sdk/RMRace.h:
// チェックポイントと周・順位・CPU のハンドル・時間の文字・スタートの数え)、テンプレートの本物のシーンをテンプレートの
// スクリプト (Scripts.dll なし) と物理・乗り物で動かす: 数えの間は止まる・CPU が走る・1 周でゴールしてゴーストが残る。

#include "GenrePlay.h"

#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/Id.h"
#include "rm_engine/game_x_3d/runtime/Light.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_3d/runtime/Register.h"
#include "rm_engine/genre_race/runtime/Id.h"
#include "rm_engine/genre_race/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/vehicles/runtime/Id.h"
#include "rm_engine/vehicles/runtime/Register.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"
#include "rm_engine/vehicles_x_audio/runtime/EngineSound.h"
// (エンジンのヘッダーの後に: TestScriptMath.cpp と同じ)
#include "rm_engine/game_production/runtime/sdk/RMMath.h"
#include "rm_engine/genre_race/runtime/sdk/RMRace.h"

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

// 見本を Play のように動かす: フレームごとに スクリプト → システム (物理・乗り物・ゴースト)。
struct RacePlay : rmtest::GenrePlay {
    SystemRunner systems;
    std::filesystem::path saves;

    explicit RacePlay(const EditScene& edit = {})
        : GenrePlay(rmtest::GenreFolder("genre_race", "race_3d"), "Race.rmscene",
                    {{physics::kPluginId.Id(), &physics::RegisterRuntime},
                     {game_x_3d::kPluginId.Id(), &game_x_3d::RegisterRuntime},
                     {vehicles::kPluginId.Id(), &vehicles::RegisterRuntime},
                     {genre_race::kPluginId.Id(), &genre_race::RegisterRuntime}},
                    {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Camera>(), &reflect::TypeOf<game_x_3d::Light>(),
                     &reflect::TypeOf<game_x_3d::MeshRenderer>(), &reflect::TypeOf<physics::Collider>(), &reflect::TypeOf<physics::Rigidbody>(),
                     &reflect::TypeOf<vehicles::Vehicle>(), &reflect::TypeOf<game_ui::UiCanvas>(), &reflect::TypeOf<game_ui::UiRect>(),
                     &reflect::TypeOf<game_ui::UiText>(), &reflect::TypeOf<game_x_audio::AudioSource>(),
                     &reflect::TypeOf<vehicles_x_audio::EngineSound>()},
                    edit) {
        step = 1.0f / 60.0f;
        world.camera = 1;
        saves = std::filesystem::temp_directory_path() / "rm_test_race_saves";
        std::error_code ec;
        std::filesystem::remove_all(saves, ec);
        world.saveFolder = saves;
        systems.SetSystems(RegisteredSystems(registry));
        systems.SetRegistry(&registry);
        afterFrame = [this](float dt) { systems.Advance(scene, dt, dt); };
    }
    ~RacePlay() {
        std::error_code ec;
        std::filesystem::remove_all(saves, ec);
    }
    Vec3 At(int id) { return static_cast<space3d::Transform*>(scene.Find(id)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get())->position; }
};

void EditCar(json::Value& doc, const char* name, const char* key, json::Value v) {
    for (json::Value& e : doc.Find("entities")->Items()) {
        if (e.Get("name").AsString() != name) continue;
        for (json::Value& c : e.Find("components")->Items()) {
            if (c.Get("type").AsString() == "rm::race::RaceCar") c.Find("data")->Set(key, v);
        }
    }
}

}  // namespace

// --- 純粋な計算 ---------------------------------------------------------------------------------------------------
RM_TEST(Race_ProgressOrderSteerText) {
    race::Progress p;
    CHECK(p.lap == 1 && p.next == 1);
    CHECK(!race::Advance(p, 4) && p.next == 2);  // 1 → 2
    CHECK(!race::Advance(p, 4) && !race::Advance(p, 4) && p.next == 0);
    CHECK(race::Advance(p, 4) && p.lap == 2 && p.next == 1 && p.passed == 4);  // 0 を通って 1 周
    CHECK(!race::Finished(p, 2) && race::Finished(race::Progress{3, 1, 0}, 2));
    CHECK(race::Passed({0, 5, 0}, {3, 0, 4}, 5) && !race::Passed({0, 0, 0}, {3, 0, 4.1f}, 5));  // 高さは見ない
    // 順位: ゴールした車が前 (早い順)、まだの車は進みの順。
    std::vector<race::Runner> r{{false, 0, 5.5f}, {true, 70, 0}, {false, 0, 7.2f}, {true, 65, 0}};
    CHECK(race::Order(r) == std::vector<int>({3, 1, 2, 0}) && race::Place(r, 0) == 4 && race::Place(r, 3) == 1);
    CHECK(race::Score(p, 5, 10) == 4.5f && race::Score(p, 20, 10) == 4.0f);
    // ハンドル: 右 (+X) にある物は + (前は +Z)。
    CHECK(std::fabs(race::SteerDegrees({0, 0, 0}, {0, 0, 1}, {10, 0, 10}) - 45) < 0.01f);
    CHECK(std::fabs(race::SteerDegrees({0, 0, 0}, {0, 0, 1}, {-10, 0, 0}) + 90) < 0.01f);
    race::Drive d = race::CpuDrive(15, 10, 20);
    CHECK(std::fabs(d.steer - 0.5f) < 1e-4f && d.accel == 1 && d.brake == 0);
    d = race::CpuDrive(-60, 20, 25, 30, 35, 12);  // 大きく曲がる: 曲がる速さまで落とす
    CHECK(d.steer == -1 && d.accel == 0 && d.brake > 0);
    // CPU の目標: 近いとその次。横へずらす (進む向きの右)。
    const std::vector<Vec3> pts{{0, 0, 0}, {0, 0, 20}, {20, 0, 20}};
    CHECK(race::CpuTarget(pts, 1, {0, 0, 0}, 5, 0).z == 20);
    const Vec3 t = race::CpuTarget(pts, 1, {0, 0, 18}, 5, 2);  // 1 に近い → 2 を目指す。向き +X の右は -Z
    CHECK(std::fabs(t.x - 20) < 1e-4f && std::fabs(t.z - 18) < 1e-4f);
    CHECK(race::TimeText(83.254f) == "1:23.25" && race::TimeText(-3) == "0:00.00" && race::TimeText(5.999f) == "0:06.00");
    CHECK(race::Countdown(0.2f, 3) == 3 && race::Countdown(2.5f, 3) == 1 && race::Countdown(3.5f, 3) == 0 && race::Countdown(4.2f, 3) == -1);
    CHECK(race::PlaceText(1) == "1st" && race::PlaceText(2) == "2nd" && race::PlaceText(3) == "3rd" && race::PlaceText(4) == "4th" &&
          race::PlaceText(11) == "11th" && race::PlaceText(22) == "22nd");
}

// --- 見本を動かす ---------------------------------------------------------------------------------------------------
RM_TEST(Race_SampleCountdownThenCpusDrive) {
    RacePlay p;
    p.Frames(2);
    CHECK(p.Logged("レース: 始めました (車 4 台・3 周・チェックポイント 16 個)"));
    const int red = p.Find("CPU 赤");
    const int me = p.Find("自分の車");
    p.Seconds(2.5f);  // 数えの間はブレーキ: 動かない
    const Vec3 waiting = p.At(red);
    CHECK(!p.Logged("レース: スタート"));
    CHECK(std::fabs(waiting.z - (-8.0f)) < 0.5f);
    p.Seconds(1.0f);
    CHECK(p.Logged("レース: スタート"));
    p.Seconds(6.0f);  // CPU は前 (+Z) へ走る。遊ぶ人は入力が無いので止まったまま
    CHECK(p.At(red).z > waiting.z + 25);
    CHECK(std::fabs(p.At(me).z - (-23.0f)) < 1.5f);
}

RM_TEST(Race_SampleOneLapFinishAndGhost) {
    // 1 周だけ・遊ぶ人の車も自分で走る (CPU): 1 周でゴールし、ベストラップのゴーストが残る。
    RacePlay p([](json::Value& doc) {
        rmtest::EditScript(doc, "rm::race::RaceGame", "laps", json::Value(1));
        EditCar(doc, "自分の車", "cpu", json::Value(true));
        EditCar(doc, "自分の車", "maxSpeed", json::Value(22.0));
    });
    for (int i = 0; i < 90 && !p.Logged("レース: ゴールしました"); ++i) p.Seconds(1.0f);
    CHECK(p.Logged("レース: ベストラップ"));
    CHECK(p.Logged("レース: ゴールしました ("));
    CHECK(std::filesystem::exists(p.saves / "ghost_race_best.json"));
    // CPU もゴールしていく。
    for (int i = 0; i < 30 && !p.Logged("」がゴールしました"); ++i) p.Seconds(1.0f);
    CHECK(p.Logged("」がゴールしました"));
}
