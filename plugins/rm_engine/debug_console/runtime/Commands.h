#pragma once
// デバッグコンソールの、はじめからあるコマンド (docs/DEBUG_CONSOLE.md 3 章)。ゲーム (ScriptWorld) をさわるもの:
//
//   help    ヘルプ      一覧 / 1 つの説明           clear     消す       行を全部消す
//   timescale 時間      時間の倍率を見る / 決める   pause     一時停止   倍率 0 と、前の倍率を切り替え
//   scene   シーン      一覧 / 切り替え             global    変数       グローバル変数の一覧 / 見る / 決める
//   lines   線          線の一覧 / 出す・消す       fps       FPS        右上に FPS
//   filter  絞る        ログを絞る (all warn error と文字)
//   <名前>.lines  <日本語>の線   プラグインの線 (PlayLinesInfo: physics.lines = 物理の線) を出す・消す
//
// 純粋ではない (ScriptWorld を変える) が、描かない・ファイルを読まない: テストはワールドを手で作る (tests/TestDebugConsole.cpp)。

#include "rm_engine/debug_console/runtime/Console.h"
#include "rm_engine/game_production/runtime/DebugDraw.h"

#include <string>
#include <vector>

namespace rm::game_production {
class Scene;
struct ScriptWorld;
}  // namespace rm::game_production

namespace rm::debug_console {

// プラグインが出す線 (PlayLinesInfo) の 1 つと、出しているか。
struct LinesSwitch {
    std::string name;   // "physics"
    std::string label;  // "物理"
    void (*lines)(const game_production::Scene& scene, game_production::DebugDraw& out) = nullptr;
    bool on = false;
};

// コマンドが変えるもの (サービスが持つ)。
struct ConsoleState {
    game_production::ScriptWorld* world = nullptr;  // 動いているゲーム (最初のフレームまで null)
    std::vector<LinesSwitch> lines;
    bool scriptLines = false;  // 書き出したゲームで rm::Debug の線を出している (world->debug を hostLines に向けた)
    bool showFps = false;
    float scaleBeforePause = 1;  // pause で 0 にする前の時間の倍率
};

// はじめからあるコマンドと、`state.lines` のそれぞれの「<名前>.lines」を足す。
void AddBuiltins(Console& console, ConsoleState& state);
// 出している線を、ゲームの線の置き場 (world->hostLines) に足す (毎フレーム、スクリプトとシステムの後)。
void DrawSwitchedLines(const ConsoleState& state, const game_production::Scene& scene);

}  // namespace rm::debug_console
