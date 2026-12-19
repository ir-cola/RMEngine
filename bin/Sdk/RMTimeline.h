// RMTimeline.h - スクリプト用のタイムライン (カットシーン。プラグイン タイムライン が提供する。docs/TIMELINE.md)。
// タイムラインはタブ「タイムライン」で作り、物に部品「タイムラインを流す」を付けて流す。
//
//   #include "RMTimeline.h"
//   rm::Timeline::Play(director);                 // 流す (止めた所から。終わっていれば始めから)
//   rm::Timeline::Pause(director);                // 止める (その場で)
//   rm::Timeline::Stop(director);                 // やめて始めに戻す (動かした物の値はそのまま)
//   rm::Timeline::Seek(director, 2.5f);           // その時刻へ (イベントは送らない)
//   rm::Timeline::Skip(director);                 // 最後へ (飛ばした分のイベントを順に送る)
//   float t = rm::Timeline::Time(director);
//   float len = rm::Timeline::Length(director);   // 読んだ後 (流し始めたフレームの後)。まだ: 0
//   bool on = rm::Timeline::Playing(director);
//   RM_PROPERTY(Edit, Label="エンディング") rm::TimelineRef ending;   // アセットのパネルから .rmtimeline をドラッグ
//   rm::Timeline::Play(director, ending);         // 別のタイムラインに差し替えて始めから
//
// 終わったら、部品を持つ物のスクリプトの OnEvent に届く (繰り返すもの・Stop したものは届かない):
//   void OnEvent(rm::Entity self, const rm::Event& e) {
//       if (e.Is(rm::Timeline::kDone)) { ... }    // e.text: タイムラインのファイルの名前 ("Opening")
//   }
// イベントのトラック: 役の物 (役が空: 部品を持つ物) の OnEvent に、キーの名前・数 (e.number)・文字 (e.text)。e.entity は部品を持つ物。
// 頼みが当たるのは、このフレームのシステムの番 (スクリプトの Tick の後)。プラグイン タイムライン がない・部品が無いと何も起きず false。
#pragma once

#include "RM.h"
#include "RMTimelineAbi.h"

namespace rm {
namespace Timeline {

inline constexpr const char* kDone = "TimelineDone";

namespace detail {
inline const RmTimelineApi* Get() {
    static const RmTimelineApi* api = Part<RmTimelineApi>(RM_PART_TIMELINE, RM_PART_TIMELINE_VERSION);  // エンジンのもの、ずっと
    return api;
}
inline bool Command(Entity e, int command, const char* guid = nullptr, float seconds = 0) {
    const RmTimelineApi* t = Get();
    return t && t->command(Api()->ctx, e.id, command, guid, seconds) != 0;
}
inline float Query(Entity e, int what) {
    const RmTimelineApi* t = Get();
    return t ? t->query(Api()->ctx, e.id, what) : 0.f;
}
}  // namespace detail

inline bool Play(Entity e) { return detail::Command(e, RM_TIMELINE_PLAY); }
inline bool Play(Entity e, const TimelineRef& other) { return detail::Command(e, RM_TIMELINE_PLAY, other.guid); }
inline bool Pause(Entity e) { return detail::Command(e, RM_TIMELINE_PAUSE); }
inline bool Stop(Entity e) { return detail::Command(e, RM_TIMELINE_STOP); }
inline bool Seek(Entity e, float seconds) { return detail::Command(e, RM_TIMELINE_SEEK, nullptr, seconds); }
inline bool Skip(Entity e) { return detail::Command(e, RM_TIMELINE_SKIP); }
inline float Time(Entity e) { return detail::Query(e, RM_TIMELINE_TIME); }
inline float Length(Entity e) { return detail::Query(e, RM_TIMELINE_LENGTH); }
inline bool Playing(Entity e) { return detail::Query(e, RM_TIMELINE_PLAYING) != 0.f; }

}  // namespace Timeline
}  // namespace rm
