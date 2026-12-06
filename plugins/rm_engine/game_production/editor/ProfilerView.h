#pragma once
// デバッグの窓の「パフォーマンス」のプロファイラ (docs/DEBUGGING.md 2): 直近のフレームの積み上げ棒と、
// 木の表かタイムライン。記録は base/Profiler、GPU は platform/GpuProfiler。

#include "base/Profiler.h"

#include <cstdint>
#include <map>
#include <string>

namespace rm::ui {
class Context;
}

namespace rm::game_production {

class ProfilerView {
public:
    // (x, y) から幅 `width` に描き、使った下の端を返す。描いている間は記録する (止めていなければ)。
    float Draw(ui::Context& c, float x, float y, float width, bool playing);
    // 窓が閉じた・ほかのタブ: 記録をやめる。
    static void StopRecording() { profile::SetRecording(false); }

private:
    float DrawTable(ui::Context& c, float x, float y, float width, std::span<const profile::Frame* const> frames);
    float DrawTimeline(ui::Context& c, float x, float y, float width, const profile::Frame& frame);

    bool paused_ = false;
    uint64_t picked_ = 0;  // 棒で選んだフレーム (0: 最新を追う)
    int view_ = 0;         // 0 表、1 タイムライン
    std::map<std::string, bool> open_;  // 表の開閉 (名前の道ごと。無ければ浅い所は開く)
};

}  // namespace rm::game_production
