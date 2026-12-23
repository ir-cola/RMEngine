#pragma once
// 実績の知らせの札の置き場所と動き (docs/ACHIEVEMENTS.md 1 章)。純粋 (描かない): 描き手 (NoticeDraw) とテストが同じ物を読む。
//
//   札は画面の隅 (AchievementNotice::corner) に、画面の外からすべって出て、少し止まり、また外へすべって消える。
//   大きさは画面の高さに合わせる (窓の大きさが変わっても同じ割合)。続けて取った物は、前の札が消えてから出る (列: サービス)。

#include "base/Math.h"
#include "rm_engine/achievements/runtime/Achievements.h"

namespace rm::achievements {

inline constexpr float kNoticeSlide = 0.35f;        // すべって出る・消える秒数
inline constexpr float kNoticeHeightRatio = 0.12f;  // 札の高さ (画面の高さに対して)
inline constexpr float kNoticeWidthRatio = 4.2f;    // 札の幅 (札の高さに対して)
inline constexpr float kNoticeMarginRatio = 0.03f;  // 画面の端からの間 (画面の高さに対して)

struct NoticePlace {
    float x = 0, y = 0, w = 0, h = 0;  // 札 (ゲームの画面の DIP)
    float alpha = 0;                   // 0..1 (すべる間は薄く)
    bool visible = false;              // false: 出し終えた・まだ (描かない)
};

// 札を出し始めてから `age` 秒の置き場所。`seconds`: 1 枚を出す長さ (すべるのを含む)。`screen`: ゲームの画面の大きさ。
NoticePlace PlaceNotice(NoticeCorner corner, Vec2 screen, float age, float seconds);

}  // namespace rm::achievements
