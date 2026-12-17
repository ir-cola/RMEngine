// RMScreen.h - スクリプト用の画面のフラッシュ (docs/ACCESSIBILITY.md 2-b)。
//
//   #include "RMScreen.h"
//   rm::Screen::Flash(rm::Color{1, 1, 1, 1}, 0.8f, 0.3f);   // 白く光って 0.3 秒で消える (爆発・被弾)
//   rm::Screen::Flash(rm::Color{1, 0, 0, 1}, 0.4f, 0.5f);   // 赤く
//   rm::Screen::StopFlash();
//
// 画面全体 (3D・2D・ゲーム UI の上) に重なる。遊ぶ人が「点滅・フラッシュを弱める」(プラグイン「アクセシビリティ」) を
// 下げると、その割合で薄くなる (0%: 光らない)。時間の倍率 (rm::SetTimeScale) は掛からない。
#pragma once

#include "RM.h"
#include "RMScreenAbi.h"

namespace rm {
namespace Screen {
namespace detail {
inline const RmScreenApi* Get() {
    static const RmScreenApi* api = Part<RmScreenApi>(RM_PART_SCREEN, RM_PART_SCREEN_VERSION);  // エンジンのもの、ずっと
    return api;
}
}  // namespace detail

// 色 `color` を強さ `strength` (0..1) で重ね、`seconds` 秒でだんだん消す。
inline void Flash(Color color, float strength = 1, float seconds = 0.25f) {
    if (const RmScreenApi* s = detail::Get()) s->flash(Api()->ctx, color.r, color.g, color.b, color.a, strength, seconds);
}
inline void StopFlash() {
    if (const RmScreenApi* s = detail::Get()) s->flash(Api()->ctx, 0, 0, 0, 0, 0, 0);
}
}  // namespace Screen
}  // namespace rm
