// ジャンルの見本「RPG」(plugins/rm_engine/genre_rpg。ROADMAP 作る順 35) のテスト: 純粋な計算 (sdk/RMRpg.h: 経験値と
// レベル・ダメージ・逃げる・出会う・買う・回復・選び)、テンプレートの本物のシーンをテンプレートのスクリプト (Scripts.dll
// なし) と物理で動かす: 歩く・町の人と話す・宿屋・道具屋・草原で戦って勝つ・負けて町に戻る・メニューのセーブ。

#include "GenrePlay.h"

#include "platform/Win.h"
#include "rm_engine/easy_controls_x_2d/runtime/Id.h"
#include "rm_engine/easy_controls_x_2d/runtime/Register.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_production/runtime/WorldSave.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/Id.h"
#include "rm_engine/game_x_2d/runtime/Register.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/genre_rpg/runtime/Id.h"
#include "rm_engine/genre_rpg/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
// (エンジンのヘッダーの後に: TestScriptMath.cpp と同じ)
#include "rm_engine/game_production/runtime/sdk/RMMath.h"
#include "rm_engine/genre_rpg/runtime/sdk/RMRpg.h"

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

// 見本を Play のように動かす: フレームごとに スクリプト → システム (物理)。
struct RpgPlay : rmtest::GenrePlay {
    SystemRunner systems;

    explicit RpgPlay(const EditScene& edit = {})
        : GenrePlay(rmtest::GenreFolder("genre_rpg", "rpg_2d"), "World.rmscene",
                    {{physics::kPluginId.Id(), &physics::RegisterRuntime},
                     {game_x_2d::kPluginId.Id(), &game_x_2d::RegisterRuntime},
                     {easy_controls_x_2d::kPluginId.Id(), &easy_controls_x_2d::RegisterRuntime},
                     {genre_rpg::kPluginId.Id(), &genre_rpg::RegisterRuntime}},
                    {&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_2d::Camera2D>(), &reflect::TypeOf<game_x_2d::Sprite>(),
                     &reflect::TypeOf<physics::Collider2D>(), &reflect::TypeOf<physics::Rigidbody>(), &reflect::TypeOf<Saveable>(),
                     &reflect::TypeOf<game_ui::UiCanvas>(), &reflect::TypeOf<game_ui::UiRect>(), &reflect::TypeOf<game_ui::UiText>(),
                     &reflect::TypeOf<game_ui::UiImage>(), &reflect::TypeOf<game_ui::UiBar>()},
                    edit) {
        world.camera = 1;
        systems.SetSystems(RegisteredSystems(registry));
        systems.SetRegistry(&registry);
        afterFrame = [this](float dt) { systems.Advance(scene, dt, dt); };
    }
    space2d::Transform2D& T(int id) {
        return *static_cast<space2d::Transform2D*>(scene.Find(id)->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get());
    }
    // 決定 (Enter) を n 回。
    void Enter(int n = 1) {
        for (int i = 0; i < n; ++i) Tap(VK_RETURN);
    }
};

// シーンの「主人公」を (x, y) に置く。
rmtest::GenrePlay::EditScene HeroAt(float x, float y) {
    return [x, y](json::Value& doc) {
        for (json::Value& e : doc.Find("entities")->Items()) {
            if (e.Get("name").AsString() != "主人公") continue;
            json::Value at = json::Value::MakeArray();
            at.Push(json::Value(static_cast<double>(x)));
            at.Push(json::Value(static_cast<double>(y)));
            for (json::Value& c : e.Find("components")->Items()) {
                if (c.Get("type").AsString() == "rm::space2d::Transform2D") c.Find("data")->Set("position", at);
            }
        }
    };
}
void EditGame(json::Value& doc, const char* key, json::Value v) { rmtest::EditScript(doc, "rm::rpg::RpgGame", key, v); }

}  // namespace

// --- 純粋な計算 ---------------------------------------------------------------------------------------------------
RM_TEST(Rpg_LevelDamageEscape) {
    CHECK(rpg::ExpForLevel(1) == 10 && rpg::ExpForLevel(2) == 30 && rpg::ExpForLevel(3) == 60 && rpg::ExpForLevel(0) == 10);
    rpg::Stats s;
    s.exp = 9;
    CHECK(!rpg::LevelUp(s) && s.level == 1);
    s.exp = 35;  // 10 と 30 を越えた: 2 つ上がる
    s.hp = 3;
    int ups = 0;
    while (rpg::LevelUp(s)) ++ups;
    CHECK(ups == 2 && s.level == 3 && s.maxHp == 46 && s.hp == 46 && s.attack == 14 && s.defense == 7);
    CHECK(rpg::Damage(10, 4, 0.5f) == 8 && rpg::Damage(10, 4, 0) == 6 && rpg::Damage(10, 4, 1) == 10);  // 10 - 2 = 8 の ±20%
    CHECK(rpg::Damage(1, 50, 0.5f) == 1);  // 最低 1
    CHECK(rpg::Escape(1, 1, 0.49f) && !rpg::Escape(1, 1, 0.5f) && rpg::Escape(5, 1, 0.85f) && !rpg::Escape(1, 9, 0.11f));
    CHECK(!rpg::Encounter(3, 0.1f, 4, 0.5f, 0) && rpg::Encounter(5, 0.1f, 4, 0.5f, 0.04f) && !rpg::Encounter(5, 0.1f, 4, 0.5f, 0.06f));
    CHECK(!rpg::Encounter(5, 0, 4, 0.5f, 0));  // 歩いていない
    int gold = 20;
    CHECK(rpg::Buy(gold, 8) && gold == 12 && !rpg::Buy(gold, 8, 2) && gold == 12 && rpg::Buy(gold, 6, 2) && gold == 0);
    rpg::Stats h;
    h.hp = 25;
    CHECK(rpg::Heal(h, 30) == 5 && h.hp == 30);
    CHECK(rpg::MoveCursor(0, -1, 3) == 2 && rpg::MoveCursor(2, 1, 3) == 0 && rpg::MoveCursor(1, 1, 3) == 2 && rpg::MoveCursor(0, 1, 0) == 0);
}

// --- 見本を動かす ---------------------------------------------------------------------------------------------------
RM_TEST(Rpg_SampleWalk) {
    RpgPlay p;
    p.Frames(2);
    CHECK(p.Logged("RPG: 始めました (ゆうしゃ レベル 1・体力 30/30・20 G・薬 1)"));
    const int hero = p.Find("主人公");
    CHECK(hero != 0);
    // 上へ歩く (重力 0 の剛体)。
    const float y0 = p.T(hero).position.y;
    p.input.keys[VK_UP] = 1;
    p.Seconds(0.5f);
    p.input.keys[VK_UP] = 0;
    p.Frames(2);
    CHECK(p.T(hero).position.y > y0 + 1);
    CHECK(std::fabs(p.T(hero).position.x - 16.5f) < 0.1f);
}

RM_TEST(Rpg_SampleInnShopTalk) {
    // 宿屋の前 (宿屋の人の 1 つ下) から話す: 泊まる → 体力が戻り 10 G 減る。
    RpgPlay p([](json::Value& doc) {
        HeroAt(6.5f, 7.5f)(doc);
        EditGame(doc, "hp", json::Value(5));
    });
    p.Frames(2);
    p.Enter();
    CHECK(p.Logged("RPG: 「宿屋」と話しました"));
    p.Enter();  // 泊まる
    CHECK(p.Logged("RPG: 宿屋に泊まりました (体力 30・残り 10 G)"));
    p.Enter();  // 閉じる
    // 道具屋の前へ (道具屋の人の 1 つ下): 買う → 薬 2・残り 2 G。もう一度は買えない。
    p.T(p.Find("主人公")).position = {27.5f, 7.5f};
    p.Frames(2);
    p.Enter();
    CHECK(p.Logged("RPG: 「道具屋」と話しました"));
    p.Enter();
    CHECK(p.Logged("RPG: 薬を買いました (薬 2・残り 2 G)"));
    p.Enter();
    p.Enter();
    p.Enter();
    CHECK(!p.Logged("RPG: 薬を買いました (薬 3"));
}

RM_TEST(Rpg_SampleBattleWinLevelUp) {
    // 草原の中で、出会う割合 1・安全な距離 0: 歩くとすぐ敵に出会う。強くしておいて勝ち、レベルが上がる。
    RpgPlay p([](json::Value& doc) {
        HeroAt(8.5f, 20.5f)(doc);
        EditGame(doc, "encounterRate", json::Value(100.0));
        EditGame(doc, "safeDistance", json::Value(0.0));
        EditGame(doc, "attack", json::Value(200));
        EditGame(doc, "exp", json::Value(9));
    });
    p.Frames(2);
    p.input.keys[VK_RIGHT] = 1;
    for (int i = 0; i < 60 && !p.Logged("が現れました"); ++i) p.Frames(1);
    p.input.keys[VK_RIGHT] = 0;
    CHECK(p.Logged("が現れました"));
    const int hero = p.Find("主人公");
    const Vec2 at = p.T(hero).position;
    p.Enter();  // 「… が現れた！」→ コマンド
    p.Enter();  // たたかう
    CHECK(p.Logged("に勝ちました"));
    CHECK(p.Logged("RPG: レベルが 2 に上がりました"));
    p.Enter(4);  // 攻撃・勝った・レベル → 閉じる
    // 戦いの間は歩かない (コマンドを選ぶ上下で動かない)。
    CHECK(std::fabs(p.T(hero).position.x - at.x) < 0.2f);
}

RM_TEST(Rpg_SampleLoseGoesHome) {
    // とても弱い主人公: 敵の攻撃で力尽きて、町 (宿屋の前) に戻り、お金が半分になる。
    RpgPlay p([](json::Value& doc) {
        HeroAt(8.5f, 20.5f)(doc);
        EditGame(doc, "encounterRate", json::Value(100.0));
        EditGame(doc, "safeDistance", json::Value(0.0));
        EditGame(doc, "hp", json::Value(1));
        EditGame(doc, "defense", json::Value(0));
        EditGame(doc, "potions", json::Value(0));
    });
    p.Frames(2);
    p.input.keys[VK_RIGHT] = 1;
    for (int i = 0; i < 60 && !p.Logged("が現れました"); ++i) p.Frames(1);
    p.input.keys[VK_RIGHT] = 0;
    p.Enter();       // コマンドへ
    p.Tap(VK_DOWN);  // くすり (持っていない)
    p.Enter();
    p.Enter();       // 「薬を持っていない！」→ コマンド (敵の番は来ない)
    CHECK(!p.Logged("に負けました"));
    p.Enter();       // たたかう (コマンドはまた一番上から)
    for (int i = 0; i < 10 && !p.Logged("RPG: 町に戻りました"); ++i) p.Enter();
    CHECK(p.Logged("に負けました"));
    CHECK(p.Logged("RPG: 町に戻りました (お金 10 G)"));
    const Vec2 home = p.T(p.Find("主人公")).position;
    CHECK(std::fabs(home.x - 6.5f) < 0.3f && std::fabs(home.y - 6.5f) < 0.3f);
}

RM_TEST(Rpg_SampleMenuSave) {
    // メニュー (Esc) → セーブ: 世界のセーブをスロット 1 に書く。
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "rm_test_rpg_save";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    RpgPlay p;
    p.world.saveFolder = dir;
    p.Frames(2);
    p.Tap(VK_ESCAPE);
    p.Tap(VK_DOWN);
    p.Enter();
    CHECK(p.Logged("RPG: セーブしました (スロット 1)"));
    CHECK(std::filesystem::exists(dir, ec) && !std::filesystem::is_empty(dir, ec));
    std::filesystem::remove_all(dir, ec);
}
