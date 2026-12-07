#pragma once
// Play の間の Tween の全部 (docs/TWEEN.md 2・3): 物 × つまみ (位置・回転・大きさ・色) ごとに今の 1 つ。シーンが持つ
// (Scene::PlayState: ■ でシーンのコピーごと消える。切り替えた先のシーンは新しいものを持つ)。
//
//   スクリプト (rm::Tween::MoveTo …) / 部品「動き」   Start     同じ物の同じつまみの前のものは、そこで止めて替える
//   システム「Tween」(毎フレーム)                      Advance   新しい部品「動き」を始め、全部を進め、終わったものを
//                                                               その物のスクリプトの OnEvent へ「TweenDone」
//                                                               (text: "move" / "rotate" / "scale" / "color"。number: 頼んだときの番号)
//
// 値を読む・書くのは口 rm_engine.tween.target のつなぎ (TweenTarget.h)。待つ が終わったときに始めの値を読む
// (今から足す はそこからの差)。位置・回転を動かす間は、口 rm_engine.tween.mover に知らせる (物理: キネマティック)。

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/tween/runtime/Motion.h"
#include "rm_engine/tween/runtime/TweenMath.h"
#include "rm_engine/tween/runtime/TweenTarget.h"

#include <cstddef>
#include <set>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace rm::tween {

inline constexpr char kTweenDoneEvent[] = "TweenDone";

// TweenDone の text ("move" …) と、コンソールに出す名前 ("位置" …)。
const char* ChannelName(TweenChannel channel);
const char* ChannelLabel(TweenChannel channel);

// 1 つの頼み。
struct TweenRequest {
    int entity = 0;
    TweenChannel channel = TweenChannel::Position;
    TweenValue value;           // 行く先 (relative: 足す差)
    unsigned mask = kAllParts;  // 変える成分 (透明度だけ: 1 << 3)
    bool relative = false;
    TweenTiming timing;
    double id = 0;  // TweenDone の number
};

// 部品「動き」を頼みにする (純粋)。
TweenRequest RequestOf(const Motion& m, int entity);

class TweenWorld {
public:
    // 頼む。false: 動かせない (*why に理由。物が無い・そのつまみを読める空間が無い・物理のキャラクター …)。
    bool Start(game_production::Scene& scene, const RuntimeRegistry* registry, const TweenRequest& request, std::string* why = nullptr);
    // その物の全部を止める (値はその場のまま。TweenDone は送らない)。止めた数。
    size_t Stop(int entity);
    bool Playing(int entity) const;
    size_t Count() const { return tracks_.size(); }
    // その物の部品「動き」を全部 (Play で始めない物も、もう終わった物も) 始める。始めた数。
    size_t PlayMotions(game_production::Scene& scene, const RuntimeRegistry* registry, int entity);
    // 1 フレーム (システム「Tween」)。`events`: TweenDone の行き先 (null: 送らない)。
    void Advance(game_production::Scene& scene, const RuntimeRegistry* registry, float dt, std::vector<game_production::SystemEvent>* events);

private:
    struct Track {
        TweenRequest request;
        const TweenTargetInfo* target = nullptr;  // 読めた口
        double time = 0;                          // 頼んでからの秒 (待つ を含む)
        bool begun = false;                       // 待つ が終わって始めの値を読んだ
        TweenValue from, to;
    };
    static bool Moves(TweenChannel c) { return c == TweenChannel::Position || c == TweenChannel::Rotation; }
    void StartMotions(game_production::Scene& scene, const RuntimeRegistry* registry);
    void Tell(const std::string& key, const std::string& text);

    std::vector<Track> tracks_;
    std::set<std::pair<int, size_t>> motionsSeen_;  // 始めるかを決めた部品「動き」(物, その型の中の番号)
    std::unordered_set<int> moving_;                // mover の begin を呼んだ物
    std::unordered_set<std::string> told_;
    bool toldFinish_ = false;
};

// 再生中のシーンの Tween (最初に使うときに作る)。
TweenWorld& TweenWorldOf(game_production::Scene& scene);

// システム「Tween」(SystemPhase::Frame)。
void RunTween(game_production::SystemContext& ctx);

}  // namespace rm::tween
