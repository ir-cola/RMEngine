#pragma once
// ゲームのスクリプトが、自分のしていることを見るために描く線 (RM3D.h の rm::Debug::Line / Box /
// Sphere / Ray、RM2D.h の Line / Rect / Circle - 設計 RME_PLATFORM 4-b)。見せるのはエディターだけ
// (Play 中の、ゲームビューとシーンビュー): 書き出したゲームはスクリプトにバッファーを渡さない
// (ScriptWorld::debug は null のまま) ので、そこでは呼んでも何も起きない - 保持も描画もしない。
//
// どの形も線として保持する (箱・球・長方形・円は、コネクターの部分が線にする)。描かれた空間のまま。
// 0 秒で与えた線は描かれたフレームの間だけ見える。N 秒なら、Play の時間で N 秒たつまで。
// 純粋 (I/O も描画もしない)。tests/TestScripts.cpp でテストする。
//
//   毎フレーム (Play):   debug.BeginFrame(dt)   -> 時間の切れたものが消える。その後スクリプトが動く
//   スクリプト:          debug.Add(...)          -> 保持する (false: いっぱい - kMaxLines)
//   ビュー:              debug.Lines()           -> 描く (3D: 隠れた部分は薄く、2D: 一番上に)
//   Stop:                debug.Clear()
//
// 文字 (rm::Debug::Text / ScreenText) も同じ決まりで持つ (AddText / Texts)。描くのは DebugTextDraw.h の 1 本。

#include "base/Math.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace rm::game_production {

class Scene;

// Screen: ゲームの画面の DIP (左上が 0、y は下向き。文字だけ)。
enum class DebugSpace : uint8_t { Space3D, Space2D, Screen };

struct DebugLine {
    Vec3 a, b;  // 2D: z = 0
    Color color;
    DebugSpace space = DebugSpace::Space3D;
    bool oneFrame = true;  // 0 秒で与えた: 次のフレームで消える
    double until = 0;      // そうでなければ: 時計がこの値以下の間は保持する
};

struct DebugText {
    Vec3 at;  // 3D: 世界、2D: 平面 (z = 0)、Screen: ゲームの画面の DIP (z = 0)
    std::string text;  // UTF-8
    Color color;
    float size = 14;  // 文字の大きさ (DIP)
    DebugSpace space = DebugSpace::Space3D;
    bool oneFrame = true;
    double until = 0;
};

class DebugDraw {
public:
    // これより多いものは捨てる (最初の 1 回だけ知らせる: TakeOverflowNotice)。線は描くのが安い
    // (全部を 1 回の描画で描く) ので、この上限は、暴走したスクリプト (追加し続けるループ) が
    // メモリをいっぱいにするのを止めるためだけのもの。
    static constexpr size_t kMaxLines = 50'000;
    // 文字はこれより多いものを捨てる (線より描くのが重い。数千も出すと読めないので、それだけあれば足りる)。
    static constexpr size_t kMaxTexts = 2'000;
    static constexpr float kDefaultTextSize = 14.f;

    // Play の新しいフレーム、前から `dt` 秒後: 前のフレームで 0 秒で与えられた線と、秒数が
    // 過ぎた線を捨てる。
    void BeginFrame(double dt);
    // `seconds` 秒間見せる線 (0 以下: このフレームだけ)。捨てたとき (いっぱい) は false。
    bool Add(DebugSpace space, Vec3 a, Vec3 b, Color color, double seconds);
    // `seconds` 秒間見せる文字 (size: 1..200 に収める。0 以下・数でない: kDefaultTextSize)。捨てたとき (いっぱい・空の文字) は false。
    bool AddText(DebugSpace space, Vec3 at, std::string text, Color color, float size, double seconds);
    // 線が初めて捨てられた後で 1 回だけ true (コンソールに 1 回だけ知らせるため)。もう一度は、Clear の後だけ。
    bool TakeOverflowNotice();
    // Stop: すべて消える (次のときに、また知らせてよい)。
    void Clear();

    std::span<const DebugLine> Lines() const { return lines_; }
    std::span<const DebugText> Texts() const { return texts_; }
    bool Empty() const { return lines_.empty() && texts_.empty(); }
    size_t Dropped() const { return dropped_; }
    double Clock() const { return clock_; }

private:
    std::vector<DebugLine> lines_;
    std::vector<DebugText> texts_;
    double clock_ = 0;
    size_t dropped_ = 0;
    bool noticeDue_ = false, noticeTold_ = false;
};

// --- プラグインが見せられる線 (デバッグコンソールの lines コマンド) ------------------------------------------
// RuntimeRegistry の口: 項目は PlayLinesInfo (static)。デバッグコンソールが、オンにされた物を毎フレーム (スクリプトと
// システムの後) ホストの線の置き場 (ScriptWorld::hostLines) に描かせる: エディターの Play はゲームビューとシーンビューに、
// 書き出したゲームは空間の描き手が描く。線は 0 秒 (そのフレームだけ) で足す。
inline constexpr char kPlayLinesPoint[] = "rm_engine.game_production.play_lines";
struct PlayLinesInfo {
    const char* name = "";   // コマンドで使う名前 (英字: "physics" → lines physics on・physics.lines on)
    const char* label = "";  // 日本語の名前 ("物理" → 別名「物理の線」)。コンソールの一覧に出す
    void (*lines)(const Scene& scene, DebugDraw& out) = nullptr;
};

}  // namespace rm::game_production
