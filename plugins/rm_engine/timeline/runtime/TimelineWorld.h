#pragma once
// Play の間のタイムラインの全部 (docs/TIMELINE.md 2): 部品「タイムラインを流す」ごとの時刻・読んだファイル・始めの値。
// シーンが持つ (Scene::PlayState: ■ でシーンのコピーごと消える)。
//
//   システム「タイムライン」(毎フレーム、スクリプトの Tick の後)   Advance   新しい部品を見つけ (Play で始める物は始め)、
//                                                                          流れている物の時刻を進め、トラックを当て、通り過ぎた
//                                                                          イベントと TimelineDone をスクリプトの OnEvent へ
//   スクリプト (rm::Timeline::Play …)                              Play / Pause / Stop / Seek / Skip   頼みを覚え、次の Advance で当てる
//
// 物の位置・回転・大きさを読む・書くのは Tween の口 rm_engine.tween.target のつなぎ (3D・2D)。位置・回転を動かす間は
// rm_engine.tween.mover に知らせる (物理: 剛体をキネマティックに)。

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/timeline/runtime/Director.h"
#include "rm_engine/timeline/runtime/Timeline.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace rm::timeline {

inline constexpr char kTimelineDoneEvent[] = "TimelineDone";

// 物 1 つの、流し始めた時の値 (「差」の基準・「流す前に戻す」)。
struct RestValue {
    std::optional<MotionValue> motion;  // 読めた物だけ (Transform が無い: なし)
    bool active = true;
};

// 物に値を書く口 (Tween の口を包む。テストは自分のものを渡せる)。
struct MotionAccess {
    // 物の今の値 (位置・回転・大きさ)。読めない: nullopt。
    std::optional<MotionValue> (*read)(game_production::Scene& scene, const RuntimeRegistry* registry, int entity) = nullptr;
    // 値を書く (`which`: 1 位置・2 回転・4 大きさ)。
    void (*write)(game_production::Scene& scene, const RuntimeRegistry* registry, int entity, const MotionValue& value, unsigned which) = nullptr;
};
// Tween の口 (rm_engine.tween.target) を使うもの。
const MotionAccess& TweenMotionAccess();

// 時刻 t のトラックを、役の物に当てる (Play・エディターの見るだけで同じ: 憲法 3)。`entityOf`: トラックの物 (0: 無い)。
// `rest`: 物ごとの流し始めた時の値 (「差」の基準。無い物は今の値を基準にしない: 当てない)。
// `touched`: 当てた物 (null: 要らない)。イベントは送らない。
void ApplyAt(game_production::Scene& scene, const RuntimeRegistry* registry, const MotionAccess& access, const TimelineFile& file, float t,
             const std::vector<int>& entityOf, const std::map<int, RestValue>& rest, std::unordered_set<int>* touched = nullptr);

// トラックごとの物 (役の割り当て → 無ければ同じ名前の物。イベントの役が空: 部品を持つ物)。0: 見つからない。
std::vector<int> ResolveRoles(const game_production::Scene& scene, const TimelineFile& file, const Director& director, int directorEntity);

// 物ごとの、今の値 (流し始めた時に読む)。
std::map<int, RestValue> ReadRest(game_production::Scene& scene, const RuntimeRegistry* registry, const MotionAccess& access,
                                  const TimelineFile& file, const std::vector<int>& entityOf);

class TimelineWorld {
public:
    explicit TimelineWorld(const MotionAccess* access = nullptr) : access_(access ? access : &TweenMotionAccess()) {}

    // --- スクリプト (次の Advance で当てる。部品が無い物: false) ---
    bool Play(game_production::Scene& scene, int entity, const AssetRef* other = nullptr);
    bool Pause(game_production::Scene& scene, int entity);
    bool Stop(game_production::Scene& scene, int entity);
    bool Seek(game_production::Scene& scene, int entity, float seconds);
    bool Skip(game_production::Scene& scene, int entity);
    float Time(int entity) const;
    float Length(int entity) const;  // 読んだ後 (まだ: 0)
    bool Playing(int entity) const;

    // 1 フレーム (システム「タイムライン」)。
    void Advance(game_production::SystemContext& ctx);

private:
    struct Playback {
        int entity = 0;
        AssetRef ref;              // 流しているファイル (部品の物・スクリプトが差し替えた物)
        bool overridden = false;   // スクリプトが差し替えた (部品の欄が変わっても追わない)
        std::shared_ptr<const TimelineFile> file;
        std::string name;          // ファイルの名前 (TimelineDone の e.text)
        float time = 0;
        bool playing = false;
        bool fresh = false;        // 始めから流した最初のフレーム (時刻 0 のイベントを送る)
        bool begun = false;        // 始めの値を読んだ
        std::optional<float> seek;
        bool skip = false;
        std::vector<int> entityOf;
        std::map<int, RestValue> rest;
        std::unordered_set<int> moving;  // mover の begin を呼んだ物
        bool release = false;      // Stop: 剛体を元に戻す
        bool failed = false;       // 読めなかった (部品の欄が変わるまで試さない)
    };

    Playback* Find(int entity);
    const Playback* Find(int entity) const;
    Playback* Ensure(game_production::Scene& scene, int entity);
    bool Load(game_production::SystemContext& ctx, Playback& p);
    void Begin(game_production::SystemContext& ctx, Playback& p, const Director& d);
    void Release(game_production::SystemContext& ctx, Playback& p);  // 剛体を元に戻す
    void Restore(game_production::SystemContext& ctx, Playback& p);
    void Send(game_production::SystemContext& ctx, Playback& p, float from, float to, bool includeStart);
    void Tell(const std::string& key, const std::string& text);

    const MotionAccess* access_;
    std::vector<Playback> playbacks_;
    std::unordered_set<std::string> told_;
};

// 再生中のシーンのタイムライン (最初に使うときに作る)。
TimelineWorld& TimelineWorldOf(game_production::Scene& scene);
// あれば (まだ流していない: null。作らない: スクリプトの問い合わせ・タブの時刻の線)。
const TimelineWorld* FindTimelineWorld(const game_production::Scene& scene);

// システム「タイムライン」(SystemPhase::Frame)。
void RunTimeline(game_production::SystemContext& ctx);

}  // namespace rm::timeline
