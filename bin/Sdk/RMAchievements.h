// RMAchievements.h - スクリプト用の実績 (プラグイン 実績 が提供する。docs/ACHIEVEMENTS.md)。形は Steamworks の実績に合わせてある
// (ID = Steam の API 名。進み具合 = 整数の統計)。どこに出しても (Steam に出しても) スクリプトはこのまま。
//
//   #include "RMAchievements.h"
//   rm::Achievements::Unlock("first_boss");          // 取る (もう取っていれば何もしない)
//   rm::Achievements::IsUnlocked("first_boss");
//   rm::Achievements::AddProgress("kill_100");       // 進み具合に 1 足す (目標に届くと取る)
//   rm::Achievements::SetProgress("kill_100", 37);   // 進み具合を書く
//   rm::Achievements::GetProgress("kill_100");       // 今の進み具合
//   rm::Achievements::Goal("kill_100");              // 目標 (解除だけの実績: 0)
//   rm::Achievements::Clear("first_boss");           // 取り消す (テスト用)
//   void OnEvent(rm::Entity self, const rm::Event& e) {
//       if (e.Is("AchievementUnlocked")) { … }        // 取った (e.text = ID)
//   }
//
// 実績の一覧はパネル「実績」で作る (ゲームの設定の「実績の一覧」)。取った記録はセーブと同じフォルダの achievements.json。
#pragma once

#include "RM.h"
#include "RMAchievementsAbi.h"

namespace rm {
namespace Achievements {
namespace detail {
inline const RmAchievementsApi* Get() {
    static const RmAchievementsApi* api = Part<RmAchievementsApi>(RM_PART_ACHIEVEMENTS, RM_PART_ACHIEVEMENTS_VERSION);  // エンジンのもの、ずっと
    return api;
}
}  // namespace detail

inline bool Unlock(const char* id) {
    const RmAchievementsApi* a = detail::Get();
    return a && a->unlock(Api()->ctx, id) != 0;
}
inline bool IsUnlocked(const char* id) {
    const RmAchievementsApi* a = detail::Get();
    return a && a->isUnlocked(Api()->ctx, id) != 0;
}
inline int SetProgress(const char* id, int value) {
    const RmAchievementsApi* a = detail::Get();
    return a ? a->setProgress(Api()->ctx, id, value) : 0;
}
inline int AddProgress(const char* id, int delta = 1) {
    const RmAchievementsApi* a = detail::Get();
    return a ? a->addProgress(Api()->ctx, id, delta) : 0;
}
inline int GetProgress(const char* id) {
    const RmAchievementsApi* a = detail::Get();
    return a ? a->getProgress(Api()->ctx, id) : 0;
}
inline int Goal(const char* id) {
    const RmAchievementsApi* a = detail::Get();
    return a ? a->goal(Api()->ctx, id) : 0;
}
inline bool Clear(const char* id) {
    const RmAchievementsApi* a = detail::Get();
    return a && a->clear(Api()->ctx, id) != 0;
}
inline void ClearAll() {
    if (const RmAchievementsApi* a = detail::Get()) a->clearAll(Api()->ctx);
}

}  // namespace Achievements
}  // namespace rm
