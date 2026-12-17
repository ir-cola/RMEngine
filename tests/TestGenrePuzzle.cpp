// ジャンルの見本「パズル (箱押し)」(plugins/rm_engine/genre_puzzle。ROADMAP 作る順 35) のテスト: 純粋な計算
// (sdk/RMPuzzle.h: 面を読む・動く・押す・戻す・解けた・床・繰り返し)、テンプレートの本物のシーンと Prefab を
// テンプレートのスクリプト (Scripts.dll なし) で動かす: 3 面を解く・一手戻す・やり直す・次の面へ。

#include "GenrePlay.h"

#include "platform/Win.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/Id.h"
#include "rm_engine/game_x_2d/runtime/Register.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/genre_puzzle/runtime/Id.h"
#include "rm_engine/genre_puzzle/runtime/Register.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
// (エンジンのヘッダーの後に: TestScriptMath.cpp と同じ)
#include "rm_engine/game_production/runtime/sdk/RMMath.h"
#include "rm_engine/genre_puzzle/runtime/sdk/RMPuzzle.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }

struct PuzzlePlay : rmtest::GenrePlay {
    explicit PuzzlePlay(const EditScene& edit = {})
        : GenrePlay(rmtest::GenreFolder("genre_puzzle", "puzzle_2d"), "Puzzle.rmscene",
                    {{game_x_2d::kPluginId.Id(), &game_x_2d::RegisterRuntime}, {genre_puzzle::kPluginId.Id(), &genre_puzzle::RegisterRuntime}},
                    {&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_2d::Camera2D>(), &reflect::TypeOf<game_x_2d::Sprite>(),
                     &reflect::TypeOf<game_ui::UiCanvas>(), &reflect::TypeOf<game_ui::UiRect>(), &reflect::TypeOf<game_ui::UiText>()},
                    edit) {
        world.camera = 1;
    }
    // 手 (R L U D の文字) を 1 つずつ押す。
    void Play(std::string_view moves) {
        for (const char m : moves) {
            Tap(m == 'R' ? VK_RIGHT : m == 'L' ? VK_LEFT : m == 'U' ? VK_UP : VK_DOWN);
        }
    }
};

// 見本の 3 面の解き方 (scratchpad の幅優先の探索で見つけた最短の手。面を変えたら直す)。
constexpr const char* kSolutions[] = {"RR", "LUULDLULLDDRDRRURULULLDDLDRUUURRDL", "RRLLUUURDDRRLDLDLUURULL"};

}  // namespace

// --- 純粋な計算 ---------------------------------------------------------------------------------------------------
RM_TEST(Puzzle_ParseMoveUndo) {
    puzzle::Board b;
    std::string error;
    CHECK(puzzle::Parse({"#######", "#@$ . #", "#######"}, b, &error));
    CHECK(b.width == 7 && b.height == 3 && b.boxes.size() == 1 && b.goals.size() == 1);
    CHECK(b.player == (puzzle::Cell{1, 1}) && b.Wall({0, 0}) && !b.Wall({2, 1}) && b.Wall({-1, 1}) && b.Wall({7, 1}));
    CHECK(!puzzle::Solved(b));
    puzzle::Step s;
    CHECK(!puzzle::TryMove(b, 0, -1, &s));   // 壁
    CHECK(!puzzle::TryMove(b, 1, 1, &s));    // 斜めは動かない
    CHECK(puzzle::TryMove(b, 1, 0, &s));     // 押す
    CHECK(s.box == 0 && s.boxFrom == (puzzle::Cell{2, 1}) && b.boxes[0] == (puzzle::Cell{3, 1}) && b.player == (puzzle::Cell{2, 1}));
    std::vector<puzzle::Step> history{s};
    CHECK(puzzle::TryMove(b, 1, 0, &s));
    history.push_back(s);
    CHECK(puzzle::Solved(b) && puzzle::BoxesOnGoal(b) == 1);
    // 戻す (逆の順)。
    puzzle::Undo(b, history[1]);
    puzzle::Undo(b, history[0]);
    CHECK(b.player == (puzzle::Cell{1, 1}) && b.boxes[0] == (puzzle::Cell{2, 1}));
    // 箱が 2 つ並ぶと押せない。
    CHECK(puzzle::Parse({"######", "#@$$.#", "#   .#", "######"}, b));
    CHECK(!puzzle::TryMove(b, 1, 0));
    // 読めない面。
    CHECK(!puzzle::Parse({"#@@$.#"}, b, &error) && !error.empty());
    CHECK(!puzzle::Parse({"#@$..#"}, b, &error));
    CHECK(!puzzle::Parse({"#@ .#"}, b, &error));
    CHECK(!puzzle::Parse({"#@$.x#"}, b, &error));
    CHECK(puzzle::Parse({"#*@#"}, b) && puzzle::Solved(b));         // ゴールの上の箱
    CHECK(puzzle::Parse({"#+$ #"}, b) && !puzzle::Solved(b) && b.Goal(b.player));  // ゴールの上の自分
}

RM_TEST(Puzzle_FloorCellsRepeat) {
    puzzle::Board b;
    CHECK(puzzle::Parse({"  #####", "###   #", "#@$ . #", "#######"}, b));
    CHECK(puzzle::Floor(b).size() == 8);  // 壁の内側だけ (外の空白は数えない)
    const Vec2 c = puzzle::CellCenter(b, {0, 0}, 2);
    CHECK(Near(c.x, -6) && Near(c.y, 3));
    CHECK(Near(puzzle::FitSize(b, 1, 16.0f / 9.0f, 1), 3));  // 縦 (4 + 2) / 2 = 3、横 (7 + 2) / 2 / 1.78 = 2.53
    CHECK(Near(puzzle::FitSize(b, 1, 1, 0), 3.5f));         // 正方形の画面: 横が決める
    int dx = 0, dy = 0;
    CHECK(!puzzle::StepDirection(0.2f, -0.3f, dx, dy));
    CHECK(puzzle::StepDirection(0, 1, dx, dy) && dx == 0 && dy == -1);  // 上 = 上の行
    CHECK(puzzle::StepDirection(-0.9f, 0.6f, dx, dy) && dx == -1 && dy == 0);
    puzzle::Repeat r;
    CHECK(puzzle::UpdateRepeat(r, 1, 0, 0.016f, 0.3f, 0.1f));      // 押した時
    CHECK(!puzzle::UpdateRepeat(r, 1, 0, 0.2f, 0.3f, 0.1f));
    CHECK(puzzle::UpdateRepeat(r, 1, 0, 0.15f, 0.3f, 0.1f));       // 0.35 秒: 繰り返し
    CHECK(!puzzle::UpdateRepeat(r, 1, 0, 0.03f, 0.3f, 0.1f));
    CHECK(puzzle::UpdateRepeat(r, 1, 0, 0.06f, 0.3f, 0.1f));
    CHECK(puzzle::UpdateRepeat(r, 0, 1, 0.01f, 0.3f, 0.1f));       // 向きが変わる: すぐ
    CHECK(!puzzle::UpdateRepeat(r, 0, 0, 0.01f) && r.dx == 0 && r.dy == 0);
}

// --- 見本を動かす ---------------------------------------------------------------------------------------------------
RM_TEST(Puzzle_SampleSolveAllLevels) {
    PuzzlePlay p;
    p.Frames(2);
    CHECK(p.Logged("箱押し: 面 1「はじめの一歩」を始めました (箱 1 個)"));
    CHECK(p.Named("箱") == 1 && p.Named("自分") == 1 && p.Named("ゴール") == 1 && p.Named("壁") > 0 && p.Named("床") > 0);
    for (int i = 0; i < 3; ++i) {
        p.Play(kSolutions[i]);
        CHECK(p.Logged(std::format("箱押し: 面 {} をクリアしました ({} 手)", i + 1, std::string_view(kSolutions[i]).size())));
        p.Tap(VK_RETURN);
    }
    CHECK(p.Logged("箱押し: 全部の面をクリアしました"));
    CHECK(p.Logged("箱押し: 面 2「ふたつの箱」を始めました (箱 2 個)"));
    CHECK(p.Logged("箱押し: 面 3「倉庫の角」を始めました (箱 3 個)"));
    // 3 面の後は 1 面に戻る (前の面の物は消えている)。
    p.Frames(2);
    CHECK(p.Named("箱") == 1 && p.Named("自分") == 1);
}

RM_TEST(Puzzle_SampleUndoRestart) {
    PuzzlePlay p([](json::Value& doc) { rmtest::EditScript(doc, "rm::puzzle::PuzzleBoard", "startLevel", json::Value(1)); });
    p.Frames(2);
    CHECK(p.Logged("箱押し: 面 2「ふたつの箱」を始めました"));
    p.Play("LUUL");
    p.Tap('Z');
    CHECK(p.Logged("箱押し: 一手戻しました (手数 3)"));
    p.Tap(VK_BACK);
    CHECK(p.Logged("箱押し: 一手戻しました (手数 2)"));
    p.Tap('R');
    CHECK(p.Logged("箱押し: 面 2 をやり直します"));
    p.Tap('Z');  // 手が無い: 何もしない
    CHECK(std::count_if(p.logs.begin(), p.logs.end(), [](const std::string& l) { return l.find("一手戻しました") != std::string::npos; }) == 2);
    // 壁に向かって押しても手数は増えない (面 2 の自分の右は壁)。
    p.Play("R");
    p.Play(kSolutions[1]);
    CHECK(p.Logged(std::format("箱押し: 面 2 をクリアしました ({} 手)", std::string_view(kSolutions[1]).size())));
}
