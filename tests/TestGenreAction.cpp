// ジャンルの見本「横アクション」(plugins/rm_engine/genre_action。ROADMAP 作る順 35) のテスト: 純粋な計算
// (sdk/RMAction.h: 箱の当たり・踏む・行ったり来たり・跳ねる・残機)、テンプレートの本物のシーンをテンプレートの
// スクリプト (Scripts.dll なし) と物理・Tween で動かす: 歩く・踏む・穴に落ちる・中間地点から出直す・ゲームオーバー・ゴール。

#include "GenrePlay.h"

#include "platform/Win.h"
#include "rm_engine/easy_controls_x_2d/runtime/Id.h"
#include "rm_engine/easy_controls_x_2d/runtime/Register.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/Figure2D.h"
#include "rm_engine/game_x_2d/runtime/Id.h"
#include "rm_engine/game_x_2d/runtime/Register.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/genre_action/runtime/Id.h"
#include "rm_engine/genre_action/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/tween/runtime/Id.h"
#include "rm_engine/tween/runtime/Motion.h"
#include "rm_engine/tween/runtime/Register.h"
#include "rm_engine/tween_x_2d/runtime/Id.h"
#include "rm_engine/tween_x_2d/runtime/Register.h"
#include "rm_engine/tween_x_physics/runtime/Id.h"
#include "rm_engine/tween_x_physics/runtime/Register.h"
// (エンジンのヘッダーの後に: TestScriptMath.cpp と同じ)
#include "rm_engine/game_production/runtime/sdk/RMMath.h"
#include "rm_engine/genre_action/runtime/sdk/RMAction.h"

#include <cmath>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }

// 見本を Play のように動かす: フレームごとに スクリプト → システム (物理・Tween)。
struct ActionPlay : rmtest::GenrePlay {
    SystemRunner systems;

    explicit ActionPlay(const EditScene& edit = {})
        : GenrePlay(rmtest::GenreFolder("genre_action", "action_2d"), "Course.rmscene",
                    {{physics::kPluginId.Id(), &physics::RegisterRuntime},
                     {tween::kPluginId.Id(), &tween::RegisterRuntime},
                     {tween_x_2d::kPluginId.Id(), &tween_x_2d::RegisterRuntime},
                     {tween_x_physics::kPluginId.Id(), &tween_x_physics::RegisterRuntime},
                     {game_x_2d::kPluginId.Id(), &game_x_2d::RegisterRuntime},
                     {easy_controls_x_2d::kPluginId.Id(), &easy_controls_x_2d::RegisterRuntime},
                     {genre_action::kPluginId.Id(), &genre_action::RegisterRuntime}},
                    {&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_2d::Camera2D>(), &reflect::TypeOf<game_x_2d::Sprite>(),
                     &reflect::TypeOf<game_x_2d::Figure2D>(), &reflect::TypeOf<physics::Collider2D>(), &reflect::TypeOf<physics::Rigidbody>(),
                     &reflect::TypeOf<physics::Character>(), &reflect::TypeOf<tween::Motion>(), &reflect::TypeOf<game_ui::UiCanvas>(),
                     &reflect::TypeOf<game_ui::UiRect>(), &reflect::TypeOf<game_ui::UiText>()},
                    edit) {
        world.camera = 1;
        systems.SetSystems(RegisteredSystems(registry));
        systems.SetRegistry(&registry);
        afterFrame = [this](float dt) { systems.Advance(scene, dt, dt); };
    }
    space2d::Transform2D& T(int id) {
        return *static_cast<space2d::Transform2D*>(scene.Find(id)->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get());
    }
};

// シーンの「自分」を (x, y) に置く (足元)。
rmtest::GenrePlay::EditScene PlayerAt(float x, float y) {
    return [x, y](json::Value& doc) {
        for (json::Value& e : doc.Find("entities")->Items()) {
            if (e.Get("name").AsString() != "自分") continue;
            json::Value at = json::Value::MakeArray();
            at.Push(json::Value(static_cast<double>(x)));
            at.Push(json::Value(static_cast<double>(y)));
            for (json::Value& c : e.Find("components")->Items()) {
                if (c.Get("type").AsString() == "rm::space2d::Transform2D") c.Find("data")->Set("position", at);
            }
        }
    };
}

}  // namespace

// --- 純粋な計算 ---------------------------------------------------------------------------------------------------
RM_TEST(Action_BoxStompPatrol) {
    CHECK(action::BoxHit({0, 0}, {0.5f, 0.5f}, {1, 0}, {0.5f, 0.5f}));       // 縁が触れる
    CHECK(!action::BoxHit({0, 0}, {0.5f, 0.5f}, {1.01f, 0}, {0.5f, 0.5f}));
    CHECK(!action::BoxHit({0, 0}, {0.5f, 0.5f}, {0, 1.2f}, {0.5f, 0.5f}));
    CHECK(action::Stomped(1.0f, -3, 0.8f));    // 落ちてきて、足が真ん中より上
    CHECK(!action::Stomped(0.5f, -3, 0.8f));   // 横から
    CHECK(!action::Stomped(1.0f, 5, 0.8f));    // 上っている途中
    int dir = 1;
    float x = action::Patrol(0, dir, -1, 1, 2, 0.25f);
    CHECK(Near(x, 0.5f) && dir == 1);
    x = action::Patrol(x, dir, -1, 1, 2, 0.5f);
    CHECK(Near(x, 1) && dir == -1);            // 端で向きを変える
    x = action::Patrol(x, dir, -1, 1, 2, 0.5f);
    CHECK(Near(x, 0) && dir == -1);
    CHECK(Near(action::Hop(0, 1, 2), 0) && Near(action::Hop(0.5f, 1, 2), 2) && Near(action::Hop(1.25f, 1, 2), 1.5f));
    CHECK(Near(action::Hop(1, 0, 2), 0));
    CHECK(Near(action::Bob(0.25f, 1, 0.5f), 0.5f));
    CHECK(action::Fell(-6.1f, -6) && !action::Fell(-5.9f, -6));
    CHECK(action::BetterCheckpoint(0, false, -5) && action::BetterCheckpoint(3, true, 4) && !action::BetterCheckpoint(3, true, 2));
    int lives = 1;
    CHECK(action::LoseLife(lives) && lives == 0 && !action::LoseLife(lives) && lives == 0);
    CHECK(action::ClampScore(-5) == 0 && action::ClampScore(1234) == 1234 && action::ClampScore(5000000000LL) == 999999999);
}

// --- 見本を動かす ---------------------------------------------------------------------------------------------------
RM_TEST(Action_SampleWalkStompCoins) {
    ActionPlay p;
    p.Frames(3);
    CHECK(p.Logged("横アクション: 面を始めました (残機 3"));
    const int me = p.Find("自分");
    CHECK(me != 0);
    const float x0 = p.T(me).position.x;
    // 右へ歩く: 地面の上を進む (物理のキャラクター + 簡易移動)。
    p.input.keys[VK_RIGHT] = 1;
    p.Seconds(1.0f);
    p.input.keys[VK_RIGHT] = 0;
    CHECK(p.T(me).position.x > x0 + 3);
    CHECK(std::fabs(p.T(me).position.y) < 0.2f);  // 地面に立っている
    // 跳んでコインを取る (コインは x 7..10 の上)。
    p.input.keys[VK_SPACE] = 1;
    p.Seconds(0.3f);
    p.input.keys[VK_SPACE] = 0;
    p.Seconds(1.0f);
    CHECK(p.Logged("横アクション: 面を始めました"));
}

RM_TEST(Action_SampleStompEnemy) {
    // 歩く敵 1 の真上から落ちる: 踏んで倒し、跳ね返る。
    ActionPlay p(PlayerAt(15, 3));
    p.Frames(2);
    // 敵は動くので、自分を敵の真上に合わせ続ける (足は落ちる)。
    const int me = p.Find("自分");
    const int walker = p.Find("歩く敵 1");
    CHECK(me != 0 && walker != 0);
    for (int i = 0; i < 60 && !p.Logged("を踏みました"); ++i) {
        if (p.scene.Find(walker)) p.T(me).position.x = p.T(walker).position.x;
        p.Frames(1);
    }
    CHECK(p.Logged("横アクション: 「歩く敵 1」を踏みました"));
    p.Frames(2);
    CHECK(p.Find("歩く敵 1") == 0);
    CHECK(p.Named("倒した敵") == 1);
    CHECK(!p.Logged("やられました"));
}

RM_TEST(Action_SampleFallCheckpointGameOver) {
    // 中間地点の前に置いて右へ歩く: 中間地点に着き、その先の広い穴に落ちると中間地点から出直す。残機 0 で落ちるとゲームオーバー。
    ActionPlay p([](json::Value& doc) {
        PlayerAt(54, 0.1f)(doc);
        rmtest::EditScript(doc, "rm::action::ActGame", "lives", json::Value(1));
    });
    p.Frames(2);
    // 右へ歩き続けて、やられるまで (中間地点を通り、広い穴に落ちる。動く床の下を歩く)。
    auto walkUntil = [&](std::string_view log, float seconds) {
        p.input.keys[VK_RIGHT] = 1;
        for (int i = 0; i < static_cast<int>(seconds * 30) && !p.Logged(log); ++i) p.Frames(1);
        p.input.keys[VK_RIGHT] = 0;
    };
    walkUntil("やられました", 5);
    CHECK(p.Logged("横アクション: 中間地点「中間地点」に着きました"));
    CHECK(p.Logged("横アクション: やられました (穴に落ちた・残機 0)"));
    p.Seconds(1.5f);
    CHECK(p.Logged("横アクション: 「中間地点」から出直します (残機 0)"));
    const int me = p.Find("自分");
    CHECK(std::fabs(p.T(me).position.x - 56.5f) < 1.0f);
    walkUntil("ゲームオーバー", 5);
    CHECK(p.Logged("横アクション: やられました (穴に落ちた・残機なし)"));
    CHECK(p.Logged("横アクション: ゲームオーバー"));
    p.Seconds(0.6f);
    p.Tap(VK_RETURN);
    CHECK(p.Logged("横アクション: やり直します"));
}

RM_TEST(Action_SampleSpikeAndGoal) {
    {
        // トゲの敵の上に落ちると、踏めずにやられる。
        ActionPlay p(PlayerAt(49.5f, 3));
        p.Frames(2);
        const int me = p.Find("自分");
        const int spiky = p.Find("トゲの敵 2");
        CHECK(spiky != 0);
        for (int i = 0; i < 60 && !p.Logged("やられました"); ++i) {
            p.T(me).position.x = p.T(spiky).position.x;
            p.Frames(1);
        }
        CHECK(p.Logged("横アクション: やられました (トゲに当たった・残機 2)"));
    }
    {
        // ゴールの手前から右へ: ゴールに触れてクリア。
        ActionPlay p(PlayerAt(107, 0.1f));
        p.Frames(2);
        p.input.keys[VK_RIGHT] = 1;
        p.Seconds(1.5f);
        CHECK(p.Logged("横アクション: ゴールしました (得点 0・コイン 0 枚)"));
    }
}
