// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: パズル)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "PuzzleBoard.h"

#include "RMUI.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace rm::puzzle {

namespace {

rm::Entity SpawnAt(const rm::PrefabRef& prefab, rm::Entity parent, rm::Vec2 at) {
    const rm::Entity e = rm::Spawn(prefab, parent);
    if (e.Valid()) rm::Transform2D(e).SetWorldPosition(at);
    return e;
}

// from から to へ、最大 step だけ寄せる。
rm::Vec2 Toward(rm::Vec2 from, rm::Vec2 to, float step) {
    const float dx = to.x - from.x, dy = to.y - from.y;
    const float d = std::sqrt(dx * dx + dy * dy);
    if (d <= step || d < 1e-6f) return to;
    return {from.x + dx / d * step, from.y + dy / d * step};
}

}  // namespace

void PuzzleBoard::BeginPlay(rm::Entity self) {
    loaded = false;
    if (levels.empty()) {
        rm::Log::Info("箱押し: 面がありません (「箱押しの盤」の「面」に足します)");
        return;
    }
    Load(self, std::clamp(startLevel, 0, static_cast<int>(levels.size()) - 1));
}

void PuzzleBoard::Load(rm::Entity self, int i) {
    for (const rm::Entity e : tiles) e.Destroy();
    for (const rm::Entity e : boxes) e.Destroy();
    if (me.Valid()) me.Destroy();
    tiles.clear();
    boxes.clear();
    me = rm::Entity();
    history.clear();
    repeat = {};
    cleared = false;
    loaded = false;
    index = i;

    const PuzzleLevel& level = levels[static_cast<size_t>(i)];
    std::string error;
    if (!Parse(level.rows, start, &error)) {
        rm::Log::Info(std::format("箱押し: 面 {}「{}」が読めません: {}", i + 1, level.name, error));
        if (messageText.id != 0) rm::UI::SetText(rm::Entity(messageText), "面が読めません: " + error);
        return;
    }
    board = start;
    loaded = true;

    for (int y = 0; y < board.height; ++y)
        for (int x = 0; x < board.width; ++x)
            if (board.Wall({x, y}) && !wall.Empty()) tiles.push_back(SpawnAt(wall, self, CellCenter(board, {x, y}, cellSize)));
    if (!floor.Empty())
        for (Cell c : Floor(board)) tiles.push_back(SpawnAt(floor, self, CellCenter(board, c, cellSize)));
    if (!goal.Empty())
        for (Cell c : board.goals) tiles.push_back(SpawnAt(goal, self, CellCenter(board, c, cellSize)));
    for (Cell c : board.boxes) boxes.push_back(SpawnAt(box, self, CellCenter(board, c, cellSize)));
    me = SpawnAt(player, self, CellCenter(board, board.player, cellSize));

    if (fitCamera) {
        const rm::Camera2D camera = rm::Camera2D::Main();
        if (camera.Valid()) {
            const rm::Vec2 half = camera.HalfExtent();
            const float aspect = half.y > 0 ? half.x / half.y : 16.0f / 9.0f;
            camera.SetSize(FitSize(board, cellSize, aspect, cameraMargin));
            rm::Transform2D(camera.GetEntity()).SetWorldPosition(rm::Transform2D(self).WorldPosition());
        }
    }
    Place(true, 0);
    ShowStatus();
    if (messageText.id != 0) rm::UI::SetText(rm::Entity(messageText), "");
    rm::Log::Info(std::format("箱押し: 面 {}「{}」を始めました (箱 {} 個)", i + 1, level.name, board.boxes.size()));
}

void PuzzleBoard::Place(bool snap, float dt) {
    const float step = moveTime > 0 && !snap ? cellSize / moveTime * dt : 1e9f;
    for (size_t i = 0; i < boxes.size() && i < board.boxes.size(); ++i) {
        rm::Transform2D t(boxes[i]);
        t.SetWorldPosition(Toward(t.WorldPosition(), CellCenter(board, board.boxes[i], cellSize), step));
        rm::Object::SetColor(boxes[i], board.Goal(board.boxes[i]) ? doneColor : boxColor);
    }
    if (me.Valid()) {
        rm::Transform2D t(me);
        t.SetWorldPosition(Toward(t.WorldPosition(), CellCenter(board, board.player, cellSize), step));
    }
}

void PuzzleBoard::ShowStatus() {
    if (levelText.id != 0)
        rm::UI::SetText(rm::Entity(levelText), std::format("面 {} / {}  {}", index + 1, levels.size(), levels[static_cast<size_t>(index)].name));
    if (movesText.id != 0)
        rm::UI::SetText(rm::Entity(movesText),
                        std::format("手数 {}   箱 {} / {}", history.size(), BoxesOnGoal(board), board.boxes.size()));
}

void PuzzleBoard::Tick(rm::Entity self, float dt) {
    if (!loaded) return;
    Place(false, dt);

    if (cleared) {
        if (!nextAction.empty() && rm::Input::Pressed(nextAction.c_str())) {
            const int next = index + 1 < static_cast<int>(levels.size()) ? index + 1 : 0;
            Load(self, next);
        }
        return;
    }

    if (!restartAction.empty() && rm::Input::Pressed(restartAction.c_str())) {
        board = start;
        history.clear();
        repeat = {};
        Place(true, 0);
        ShowStatus();
        rm::Log::Info(std::format("箱押し: 面 {} をやり直します", index + 1));
        return;
    }
    if (!undoAction.empty() && rm::Input::Pressed(undoAction.c_str())) {
        if (!history.empty()) {
            Undo(board, history.back());
            history.pop_back();
            ShowStatus();
            rm::Log::Info(std::format("箱押し: 一手戻しました (手数 {})", history.size()));
        }
        return;
    }

    int dx = 0, dy = 0;
    StepDirection(moveXAction.empty() ? 0.0f : rm::Input::Axis(moveXAction.c_str()),
                  moveYAction.empty() ? 0.0f : rm::Input::Axis(moveYAction.c_str()), dx, dy);
    if (!UpdateRepeat(repeat, dx, dy, dt)) return;
    Step step;
    if (!TryMove(board, dx, dy, &step)) return;
    history.push_back(step);
    ShowStatus();
    if (Solved(board)) {
        cleared = true;
        const bool last = index + 1 >= static_cast<int>(levels.size());
        if (messageText.id != 0)
            rm::UI::SetText(rm::Entity(messageText),
                            last ? std::format("全部クリア！\n{} 手\nEnter で最初の面へ", history.size())
                                 : std::format("クリア！\n{} 手\nEnter で次の面へ", history.size()));
        rm::Log::Info(std::format("箱押し: 面 {} をクリアしました ({} 手)", index + 1, history.size()));
        if (last) rm::Log::Info("箱押し: 全部の面をクリアしました");
    }
}

}  // namespace rm::puzzle
