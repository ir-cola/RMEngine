#pragma once
// 音と動画を流す操作の帯 (▶ / ⏸・位置・時間・音量) と、音の波形。アセットのプレビュー (AssetView.h) の音と動画が使う。

#include "ui/Context.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace rm::editor::w {

struct Transport {
    bool playing = false;
    double position = 0, length = 0;  // 秒
    float* volume = nullptr;          // 0..1 (null: 出さない)
};
struct TransportResult {
    bool toggle = false;          // ▶ / ⏸ を押した
    std::optional<double> seek;   // 位置を変えた (つまみを離したとき。秒)
};
inline constexpr float kTransportH = 30;
TransportResult TransportBar(ui::Context& c, std::string_view id, const ui::Rect& r, const Transport& t);

// `peaks`: 同じ長さに区切った所ごとの大きさ (0..1)。`at` (0..1): 今の位置 (そこまでを濃く)。押すとその位置 (0..1) を返す。
std::optional<float> Waveform(ui::Context& c, std::string_view id, const ui::Rect& r, std::span<const float> peaks, float at);

// "3:05"、1 時間から "1:02:03"。
std::wstring ClockText(double seconds);

}  // namespace rm::editor::w
