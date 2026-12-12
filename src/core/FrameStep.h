#pragma once
// Play の 1 コマでゲームを進める秒数 (エディターの Play と、書き出したゲームの両方。docs/DEBUGGING.md 1-3)。

#include <algorithm>

namespace rm {

// 前のコマからの秒数 `gap` から。長くかかったコマ (ウィンドウを動かした、PC が忙しい) は 0.25 秒まで。
// デバッガーがつながっていて 0.5 秒より空いた時は、ブレークポイントで止まっていたとみなして 1 コマ分
// (1 / targetFps) だけ進める。
inline double PlayStep(double gap, bool debugger, double targetFps) {
    if (!(gap > 0)) return 0;
    if (debugger && gap > 0.5) return 1.0 / std::max(1.0, targetFps);
    return std::min(gap, 0.25);
}

// vsync なしで 1 秒のフレーム数を守るとき、次のフレームを始める時刻 (秒)。前に決めた時刻 `due` から刻む: 今の時刻から
// 刻むと、待ちが少し長い分だけ毎フレーム遅れて、60 のつもりが 59 になる (画面の更新とずれて、動きが時々引っかかる)。
// 1 コマより多く遅れた時は、追いつこうとせず今から刻み直す。
inline double NextFrameDue(double due, double now, double period) {
    due += period;
    return due < now - period ? now : due;
}

}  // namespace rm
