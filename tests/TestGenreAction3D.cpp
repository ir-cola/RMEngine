// ジャンルの見本「3D アクション」(plugins/rm_engine/genre_action3d。ROADMAP 作る順 35) のテスト: 純粋な計算
// (sdk/RMAction3D.h: 前の扇・追いかける・向き・弾き飛ばす・体力・ボスの段階)、テンプレートの本物のシーンをテンプレートの
// スクリプト (Scripts.dll なし) と物理・簡易移動で動かす: 斬って倒す・攻撃を受ける・回復・落ちて戻る・門・ボス・ゲームオーバー。

#include "GenrePlay.h"

#include "rm_engine/easy_controls_x_3d/runtime/Id.h"
#include "rm_engine/easy_controls_x_3d/runtime/Register.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/Id.h"
#include "rm_engine/game_x_3d/runtime/Light.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_3d/runtime/Register.h"
#include "rm_engine/genre_action3d/runtime/Id.h"
#include "rm_engine/genre_action3d/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/space3d/runtime/Transform.h"
// (エンジンのヘッダーの後に: TestScriptMath.cpp と同じ)
#include "rm_engine/game_production/runtime/sdk/RMMath.h"
#include "rm_engine/genre_action3d/runtime/sdk/RMAction3D.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

// 見本を Play のように動かす: フレームごとに スクリプト → システム (物理)。
struct A3Play : rmtest::GenrePlay {
    SystemRunner systems;

    explicit A3Play(const EditScene& edit = {})
        : GenrePlay(rmtest::GenreFolder("genre_action3d", "action_3d"), "Field.rmscene",
                    {{physics::kPluginId.Id(), &physics::RegisterRuntime},
                     {game_x_3d::kPluginId.Id(), &game_x_3d::RegisterRuntime},
                     {easy_controls_x_3d::kPluginId.Id(), &easy_controls_x_3d::RegisterRuntime},
                     {genre_action3d::kPluginId.Id(), &genre_action3d::RegisterRuntime}},
                    {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Camera>(), &reflect::TypeOf<game_x_3d::Light>(),
                     &reflect::TypeOf<game_x_3d::MeshRenderer>(), &reflect::TypeOf<physics::Collider>(), &reflect::TypeOf<physics::Character>(),
                     &reflect::TypeOf<game_ui::UiCanvas>(), &reflect::TypeOf<game_ui::UiRect>(), &reflect::TypeOf<game_ui::UiText>(),
                     &reflect::TypeOf<game_ui::UiBar>()},
                    edit) {
        step = 1.0f / 60.0f;
        world.camera = 1;
        systems.SetSystems(RegisteredSystems(registry));
        systems.SetRegistry(&registry);
        afterFrame = [this](float dt) { systems.Advance(scene, dt, dt); };
    }
    Vec3 At(int id) { return static_cast<space3d::Transform*>(scene.Find(id)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get())->position; }
    void Attack() {
        Tap('Z');
        Seconds(0.45f);
    }
};

// 名前の物を (x, y, z) に置く (最初の 1 つ)。
void Place(json::Value& doc, const char* name, float x, float y, float z) {
    for (json::Value& e : doc.Find("entities")->Items()) {
        if (e.Get("name").AsString() != name) continue;
        json::Value at = json::Value::MakeArray();
        at.Push(json::Value(static_cast<double>(x)));
        at.Push(json::Value(static_cast<double>(y)));
        at.Push(json::Value(static_cast<double>(z)));
        for (json::Value& c : e.Find("components")->Items()) {
            if (c.Get("type").AsString() == "rm::space3d::Transform") c.Find("data")->Set("position", at);
        }
        return;
    }
}
// 名前の物 (とその子) を全部消す。
void Remove(json::Value& doc, const char* name) {
    json::Value& list = *doc.Find("entities");
    std::vector<double> gone;
    json::Value kept = json::Value::MakeArray();
    for (json::Value& e : list.Items()) {
        const double parent = e.Get("parent").AsDouble();
        const bool child = std::find(gone.begin(), gone.end(), parent) != gone.end();
        if (e.Get("name").AsString() == name || child) {
            gone.push_back(e.Get("id").AsDouble());
            continue;
        }
        kept.Push(e);
    }
    list = kept;
}
void EditGame(json::Value& doc, const char* key, json::Value v) { rmtest::EditScript(doc, "rm::action3d::A3Game", key, v); }

}  // namespace

// --- 純粋な計算 ---------------------------------------------------------------------------------------------------
RM_TEST(Action3D_FrontChaseTurnHurt) {
    CHECK(action3d::InFront({0, 0, 0}, {0, 0, 1}, {0, 0, 2}, 2.4f, 0.3f));
    CHECK(action3d::InFront({0, 0, 0}, {0, 0, 1}, {1, 0, 1}, 2.4f, 0.3f));    // 斜め前 45 度
    CHECK(!action3d::InFront({0, 0, 0}, {0, 0, 1}, {2, 0, 0}, 2.4f, 0.3f));   // 真横
    CHECK(!action3d::InFront({0, 0, 0}, {0, 0, 1}, {0, 0, -1}, 2.4f, 0.3f));  // 後ろ
    CHECK(!action3d::InFront({0, 0, 0}, {0, 0, 1}, {0, 0, 3}, 2.4f, 0.3f));   // 遠い
    CHECK(!action3d::InFront({0, 0, 0}, {0, 0, 1}, {0, 3, 1}, 2.4f, 0.3f));   // 上すぎる
    const Vec3 v = action3d::Chase({0, 0, 0}, {3, 5, 4}, 2, 1);
    CHECK(std::fabs(v.x - 1.2f) < 1e-4f && v.y == 0 && std::fabs(v.z - 1.6f) < 1e-4f);
    CHECK(action3d::Chase({0, 0, 0}, {0, 0, 0.9f}, 2, 1).z == 0);
    CHECK(std::fabs(action3d::YawTo({0, 0, 0}, {1, 0, 0}) - 90) < 1e-3f && std::fabs(action3d::YawTo({0, 0, 0}, {0, 0, -1}) - 180) < 1e-3f);
    CHECK(action3d::TurnToward(170, -170, 30) == 190 && action3d::TurnToward(0, 90, 30) == 30 && action3d::TurnToward(0, 20, 30) == 20);
    const Vec3 k = action3d::Knockback({0, 0, 0}, {0, 0, 2}, 6, 3);
    CHECK(k.x == 0 && k.y == 3 && k.z == 6);
    int hp = 3;
    CHECK(!action3d::Hurt(hp, 2) && hp == 1 && action3d::Hurt(hp, 5) && hp == 0);
    CHECK(action3d::Heal(hp, 5, 2) == 2 && action3d::Heal(hp, 5, 9) == 3 && hp == 5);
    CHECK(action3d::BossPhase(24, 24) == 1 && action3d::BossPhase(13, 24) == 1 && action3d::BossPhase(12, 24) == 2 && action3d::BossPhase(1, 24) == 2);
    CHECK(action3d::BlinkVisible(0) && !action3d::BlinkVisible(0.1f, 10) && action3d::BlinkVisible(0.25f, 10));
}

// --- 見本を動かす ---------------------------------------------------------------------------------------------------
RM_TEST(Action3D_SampleSlashSlimeAndGetHit) {
    // 1 体目のスライムの手前に立つ: 斬るとはじかれて下がり、また寄ってくるのを斬る。2 回で倒れる。
    // (その間に体当たりで体力が減ることもある)
    A3Play p([](json::Value& doc) { Place(doc, "遊ぶ人", -5, 0, -17); });
    p.Frames(2);
    CHECK(p.Logged("3D アクション: 始めました (体力 5・雑魚 6 体)"));
    CHECK(p.Tagged("A3Enemy") == 7);
    p.Attack();
    CHECK(!p.Logged("3D アクション: 「スライム」を倒しました"));  // 1 回では倒れない
    for (int i = 0; i < 10 && !p.Logged("3D アクション: 「スライム」を倒しました"); ++i) p.Attack();
    CHECK(p.Logged("3D アクション: 「スライム」を倒しました"));
    p.Frames(2);
    CHECK(p.Tagged("A3Enemy") == 6);
}

RM_TEST(Action3D_SampleEnemyHitsHealAndFall) {
    // スライムの前で何もしない: ためてから攻撃され、体力が減る。台の上のハートで戻り、谷に落ちると戻されて減る。
    A3Play p([](json::Value& doc) { Place(doc, "遊ぶ人", -5, 0, -16.6f); });
    p.Frames(2);
    for (int i = 0; i < 6 && !p.Logged("3D アクション: やられました (体力 4)"); ++i) p.Seconds(0.5f);
    CHECK(p.Logged("3D アクション: やられました (体力 4)"));
    const int me = p.Find("遊ぶ人");
    static_cast<space3d::Transform*>(p.scene.Find(me)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get())->position = {8, 1.1f, -12};
    p.Seconds(0.5f);
    CHECK(p.Logged("3D アクション: 回復しました (体力 5)"));
    p.Seconds(1.0f);  // 台の上で立つ (戻る所になる)
    static_cast<space3d::Transform*>(p.scene.Find(me)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get())->position = {6, 0.5f, 3};
    for (int i = 0; i < 8 && !p.Logged("3D アクション: 落ちました"); ++i) p.Seconds(0.5f);
    CHECK(p.Logged("3D アクション: 落ちました"));
    CHECK(p.At(me).y > -2);
    CHECK(p.Logged("3D アクション: やられました (体力 4)"));
}

RM_TEST(Action3D_SampleGateBossClear) {
    // 雑魚がいない: すぐ門が開く。ボスの前で強い剣で斬るとクリア。
    A3Play p([](json::Value& doc) {
        Remove(doc, "スライム");
        Remove(doc, "騎士");
        Place(doc, "遊ぶ人", 0, 0, 32);
        EditGame(doc, "attackDamage", json::Value(30));
    });
    p.Frames(3);
    CHECK(p.Logged("3D アクション: 門が開きました"));
    p.Seconds(0.3f);
    CHECK(p.Logged("3D アクション: ボス「ゴーレム」との戦いが始まりました (体力 24)"));
    p.Attack();
    CHECK(p.Logged("3D アクション: ボス「ゴーレム」を倒しました"));
    CHECK(p.Logged("3D アクション: クリアしました (得点 2000・"));
}

RM_TEST(Action3D_SampleGameOver) {
    A3Play p([](json::Value& doc) {
        Place(doc, "遊ぶ人", -5, 0, -16.6f);
        EditGame(doc, "maxHp", json::Value(1));
    });
    p.Frames(2);
    for (int i = 0; i < 8 && !p.Logged("ゲームオーバー"); ++i) p.Seconds(0.5f);
    CHECK(p.Logged("3D アクション: ゲームオーバー (得点 0)"));
}
