#pragma once
// アニメーション - ゲームが動いている間の、状態とルールの今 (docs/ANIMATION.md 7-4: 3D と 2D で 1 本。憲法 2)。
// クリップの中身 (骨・コマ) は知らない: 今の再生の時刻と長さは、呼ぶ側 (3D の AnimatorRun・2D のスプライトの
// アニメーター) が渡す。純粋。tests/TestAnimationRules.cpp でテストする。
//
//   BindRun      ルールをつなぐ (パラメーターは始めの値。読む前にスクリプトが入れた値を入れる)
//   MarkEntered  状態に入った (呼ぶ側がその状態のクリップを流した後に)
//   StepStateRules  今の再生を見てルールを 1 回進める (当たった行・移る先を返す。入るのは呼ぶ側)

#include "rm_engine/animation/runtime/Rules.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rm::animation {

// 1 つの状態の列 (体、または重ねるレイヤー 1 つ) の今。
struct StateRun {
    int state = -1;                 // 今の状態 (rules の states の番号。-1: 無し)
    float stateClock = 0;           // 今の状態に入ってからの秒
    float lastTime = 0;             // 前のフレームのクリップの時刻 (ループが 1 周したかを見る)
    bool looped = false;            // 今の状態のループのクリップが 1 周した
    int rule = -1;                  // 最後に当たった行 (-1: 無し)
    std::vector<RuleCheck> checks;  // 最後に調べた行ごとの結果 (「アニメーション」タブが光らせる)
    // 混ぜる状態の、今のクリップごとの重み (状態の motions の並び。「アニメーション」タブが出す)。
    std::vector<float> blend;
};

// アニメーター 1 つ: 体の状態の列と、読んだルール・パラメーターの値。
struct RulesRun : StateRun {
    // 状態とルール (.rmanim): そのアセット id、読めなかったか、読んだもの (null: 無い・読めない)。
    std::string rulesId;
    bool rulesFailed = false;
    std::shared_ptr<const CompiledController> rules;
    ParamValues params;  // パラメーターの今の値 (スクリプトが入れる)
    // スクリプトがルールを読む前に入れた値 (読んだときに入れる)。
    std::vector<std::pair<std::string, float>> pendingParams;
};

// ルールをつなぐ (null: 外す)。状態の列は始めから、パラメーターは始めの値 + 読む前に入れた値。
void BindRun(RulesRun& run, std::shared_ptr<const CompiledController> rules);
// パラメーターを入れる (trigger: トリガー)。ルールがまだ無ければ覚えておく (true)。無い名前: false。
bool SetRunParam(RulesRun& run, std::string_view name, float value, bool trigger);
float RunParam(const RulesRun& run, std::string_view name);
// 今の状態の名前 (無し: 空)。
std::string_view RunStateName(const RulesRun& run);
// 状態の主のクリップ: クリップの状態はそのクリップ、混ぜる状態は 1 つ目のクリップ。
const std::string& MainClip(const AnimState& s);

// 状態 `index` に入った: 秒・1 周の印を始めに戻し、再生の時刻 `time` を覚える。
void MarkEntered(StateRun& s, int index, float time);

// 今の状態のクリップの再生 (呼ぶ側が知っていること)。
struct PlayNow {
    float time = 0;        // クリップの中の今の時刻 (秒。ループは [0, duration))
    float duration = 0;    // クリップの長さ (秒。0: クリップが無い)
    bool loop = true;
    bool forward = true;   // 速さが 0 以上
    bool playing = true;   // 流している (まだ流し始めていない・一時停止: false - 1 周を数えない)
    bool ended = false;    // ループでないクリップが終わった
};
// 状態の列のルールを 1 回: 秒と 1 周を進め、ルールを調べる (checks・rule を書く)。移る先があれば返り値の to (状態に
// 入るのは呼ぶ側: クリップを流して MarkEntered)。dt はトリガーの保持の時間 (重ねるレイヤーは 0: 体で数える)。
RuleStep StepStateRules(const CompiledController& c, ParamValues& v, StateRun& s, const PlayNow& now, float dt);

}  // namespace rm::animation
