// ジャンルの見本「STG」(plugins/rm_engine/genre_stg。ROADMAP 作る順 35) のテスト: 純粋な計算 (sdk/RMStg.h: 当たり・
// 狙い・扇と輪・ショット・画面の外・波の時刻・ボスの段・点滅)、テンプレートの本物のシーンと Prefab をテンプレートの
// スクリプト (Scripts.dll なし) で動かす: 波が出る・撃って倒すと得点・アイテム・ボム・やられる・ボスが出て倒すとクリア。

#include "GenrePlay.h"

#include "platform/Win.h"
#include "rm_engine/easy_controls_x_2d/runtime/Id.h"
#include "rm_engine/easy_controls_x_2d/runtime/Register.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/Figure2D.h"
#include "rm_engine/game_x_2d/runtime/Id.h"
#include "rm_engine/game_x_2d/runtime/Register.h"
#include "rm_engine/game_x_2d/runtime/Spin2D.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_x_particles/runtime/ParticleSystem.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/genre_stg/runtime/Id.h"
#include "rm_engine/genre_stg/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
// (エンジンのヘッダーの後に: TestScriptMath.cpp と同じ)
#include "rm_engine/game_production/runtime/sdk/RMMath.h"
#include "rm_engine/genre_stg/runtime/sdk/RMStg.h"

#include <cmath>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }

// テンプレートの見本を Play のように動かす: ゲーム制作 × 2D・簡易操作 × 2D・ジャンル: STG の口、テンプレートの
// スクリプト、テンプレートの入力 (Bomb を足したもの)、Assets/Prefabs の Prefab。物理は使わない (当たりは円)。
struct StgPlay : rmtest::GenrePlay {
    explicit StgPlay(const EditScene& edit = {}, const EditPrefab& editPrefab = {})
        : GenrePlay(rmtest::GenreFolder("genre_stg", "stg_2d"), "Stage.rmscene",
                    {{game_x_2d::kPluginId.Id(), &game_x_2d::RegisterRuntime},
                     {easy_controls_x_2d::kPluginId.Id(), &easy_controls_x_2d::RegisterRuntime},
                     {genre_stg::kPluginId.Id(), &genre_stg::RegisterRuntime}},
                    {&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_2d::Camera2D>(), &reflect::TypeOf<game_x_2d::Sprite>(),
                     &reflect::TypeOf<game_x_2d::Figure2D>(), &reflect::TypeOf<game_x_2d::Spin2D>(),
                     &reflect::TypeOf<game_x_particles::ParticleSystem>(), &reflect::TypeOf<game_ui::UiCanvas>(),
                     &reflect::TypeOf<game_ui::UiRect>(), &reflect::TypeOf<game_ui::UiText>(), &reflect::TypeOf<game_ui::UiBar>(),
                     &reflect::TypeOf<physics::Rigidbody>()},
                    edit, editPrefab) {
        world.camera = 1;
    }
};

// シーンの「ゲーム」の STG のゲームの欄を変える。
void EditGame(json::Value& doc, const char* key, json::Value v) { rmtest::EditScript(doc, "rm::stg::StgGame", key, v); }
void EditPrefabScript(json::Value& prefab, const char* type, const char* key, json::Value v) { rmtest::EditScript(prefab, type, key, v); }

}  // namespace

// --- 純粋な計算 ---------------------------------------------------------------------------------------------------
RM_TEST(Stg_HitAimFanRing) {
    CHECK(stg::CircleHit({0, 0}, 0.5f, {1, 0}, 0.5f));    // 縁が触れる
    CHECK(!stg::CircleHit({0, 0}, 0.5f, {1.01f, 0}, 0.5f));
    CHECK(stg::CircleHit({0, 0}, 0.07f, {0.05f, 0.05f}, 0.06f));
    CHECK(Near(stg::AimDegrees({0, 0}, {0, -3}), -90));
    CHECK(Near(stg::AimDegrees({0, 0}, {2, 2}), 45));
    CHECK(Near(stg::AimDegrees({1, 1}, {1, 1}), -90));    // 同じ所: 下
    const Vec2 v = stg::FromDegrees(90, 3);
    CHECK(Near(v.x, 0) && Near(v.y, 3));
    const Vec2 t = stg::Turn({1, 0}, 90);
    CHECK(Near(t.x, 0) && Near(t.y, 1));
    CHECK(stg::FanAngles(-90, 0, 40).empty());
    CHECK(stg::FanAngles(-90, 1, 40) == std::vector<float>{-90});
    const auto fan = stg::FanAngles(-90, 5, 40);
    CHECK(fan.size() == 5 && Near(fan.front(), -110) && Near(fan.back(), -70) && Near(fan[2], -90));
    const auto ring = stg::RingAngles(4, 10);
    CHECK(ring.size() == 4 && Near(ring[0], 10) && Near(ring[1], 100) && Near(ring[3], 280));
}

RM_TEST(Stg_ShotsAreaWavesBoss) {
    CHECK(stg::PlayerShots(1).size() == 1 && stg::PlayerShots(2).size() == 2 && stg::PlayerShots(3).size() == 5 && stg::PlayerShots(4).size() == 6);
    CHECK(stg::PlayerShots(0).size() == 1 && stg::PlayerShots(9).size() == 6);  // 範囲の外は端に
    for (int p = 1; p <= 4; ++p) {
        for (const stg::Shot& s : stg::PlayerShots(p)) CHECK(s.angle > 60 && s.angle < 120);  // どれも上へ
    }
    CHECK(!stg::Outside({4, 4}, {-5, -5}, {5, 5}, 0) && stg::Outside({5.5f, 0}, {-5, -5}, {5, 5}, 0.4f) && !stg::Outside({5.3f, 0}, {-5, -5}, {5, 5}, 0.4f));
    const Vec2 c = stg::ClampInside({9, -9}, {-4, -4.6f}, {4, 4.6f});
    CHECK(Near(c.x, 4) && Near(c.y, -4.6f));
    // 波: 時刻 2 から 0.5 秒ごとに 4 体。
    CHECK(stg::DueCount(1.9f, 2, 0.5f, 4) == 0 && stg::DueCount(2, 2, 0.5f, 4) == 1 && stg::DueCount(2.6f, 2, 0.5f, 4) == 2 && stg::DueCount(99, 2, 0.5f, 4) == 4);
    CHECK(stg::DueCount(2, 2, 0, 4) == 4);  // 間 0: 一度に
    // ボスの段: 体力が減るほど先へ。
    CHECK(stg::BossPhase(100, 100, 3) == 0 && stg::BossPhase(60, 100, 3) == 1 && stg::BossPhase(20, 100, 3) == 2 && stg::BossPhase(0, 100, 3) == 2);
    CHECK(stg::BossPhase(5, 0, 3) == 0 && stg::BossPhase(5, 10, 1) == 0);
    CHECK(stg::BlinkVisible(0, 8) && !stg::BlinkVisible(0.07f, 8) && stg::BlinkVisible(0.13f, 8) && stg::BlinkVisible(0.07f, 0));
    CHECK(Near(stg::Sway(1, 2, 0.25f, 1), 3));
}

// --- 見本を動かす ---------------------------------------------------------------------------------------------------
RM_TEST(Stg_SampleWavesShootScore) {
    StgPlay p;
    p.Frames(2);
    CHECK(p.Logged("STG: 面を始めました (波 10 個"));
    CHECK(p.Logged("STG: 波 1 を出しました (敵 5 体)"));
    CHECK(p.Logged("STG の自機: 「自機」(パワー 1)"));
    CHECK(p.Tagged("StgEnemy") >= 1);
    // 撃ち続けると、ショットが出て敵を倒し、得点のアイテムなどが出る (自機の真上に青のザコの列が降りてくる)。
    p.input.keys['Z'] = 1;
    p.Seconds(1.5f);
    CHECK(p.Tagged("StgShot") > 0);
    CHECK(p.Named("爆発") > 0);  // 真ん中の青のザコを倒した
    p.Seconds(2.0f);
    p.input.keys['Z'] = 0;
    // 敵が撃った (狙う弾)。
    CHECK(p.Tagged("StgBullet") > 0 || p.Logged("STG: 自機がやられました"));
    // ボム: 敵の弾が消え、残りが 1 つ減る。
    p.Tap('X');
    CHECK(p.Logged("STG: ボムを使いました (残り 2"));
    CHECK(p.Tagged("StgBullet") == 0 || p.Named("敵の弾") == 0);
}

RM_TEST(Stg_SampleHitAndGameOver) {
    // 残機 0・無敵なし: 敵の弾に当たるとゲームオーバー。弾を自機の上に置いて確かめる。
    StgPlay p([](json::Value& doc) { EditGame(doc, "lives", json::Value(0)); },
              [](const std::string& name, json::Value& prefab) {
                  json::Value still = json::Value::MakeArray();
                  still.Push(json::Value(0));
                  still.Push(json::Value(0));
                  if (name == "Bullet.rmprefab") EditPrefabScript(prefab, "rm::stg::StgBullet", "velocity", still);  // (止まった弾)
              });
    p.Frames(2);
    const int player = p.Find("自機");
    CHECK(player != 0);
    // 敵の弾を自機の所に出す。
    for (const auto& [id, prefab] : p.prefabs) {
        if (prefab.Get("entities").Items()[0].Get("name").AsString() != "敵の弾") continue;
        reflect::Warnings w;
        AssetRef ref;
        ref.guid = id;
        const int b = SpawnPrefab(p.scene, ref, 0, p.world.prefab, w);
        CHECK(b != 0);
        auto* t = static_cast<space2d::Transform2D*>(p.scene.Find(b)->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get());
        t->position = {0, -3.6f};
    }
    p.Frames(3);
    CHECK(p.Logged("STG: 自機がやられました (残機なし)"));
    CHECK(p.Logged("STG: ゲームオーバー"));
    CHECK(!p.scene.Find(player)->data.active);
}

RM_TEST(Stg_SampleBossAndClear) {
    // ボスを 1 秒で出し、体力を 50 に: 入ってきた後のボム 2 回 (30 ずつ) で倒れてクリア。
    StgPlay p([](json::Value& doc) { EditGame(doc, "bossTime", json::Value(1.0)); EditGame(doc, "waves", json::Value::MakeArray()); },
              [](const std::string& name, json::Value& prefab) {
                  if (name == "Boss.rmprefab") EditPrefabScript(prefab, "rm::stg::StgEnemy", "hp", json::Value(50));
              });
    p.Seconds(1.2f);
    CHECK(p.Logged("STG のボス: 「ボス」が出ました"));
    p.Seconds(2.5f);  // 止まる所まで入ってくる
    CHECK(p.Logged("STG のボス: 1 段目"));
    p.Tap('X');
    CHECK(p.Logged("STG: ボムを使いました (残り 2・敵 1 体に当てました)"));
    p.Seconds(3.3f);  // ボムの無敵が切れる前に次のボム (無敵は重ならない)
    p.Tap('X');
    CHECK(p.Logged("STG: ボス「ボス」を倒しました (ボム)"));
    CHECK(p.Logged("STG: 面をクリアしました (得点 30000)"));
    CHECK(p.Named("大きな爆発") == 1);
}
