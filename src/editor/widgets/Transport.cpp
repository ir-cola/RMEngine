#include "editor/widgets/Transport.h"

#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace rm::editor::w {

using ui::Rect;

std::wstring ClockText(double seconds) {
    const int s = static_cast<int>(std::floor(std::clamp(seconds, 0.0, 359999.0)));
    if (s >= 3600) return std::format(L"{}:{:02}:{:02}", s / 3600, s / 60 % 60, s % 60);
    return std::format(L"{}:{:02}", s / 60, s % 60);
}

TransportResult TransportBar(ui::Context& c, std::string_view id, const Rect& r, const Transport& t) {
    TransportResult out;
    c.PushId(id);
    Rect in = r.Inset(6, 3, 8, 3);
    out.toggle = IconToggle(c, "play", ui::TakeLeft(in, 26), t.playing ? Icon::Pause : Icon::Play, false, true, t.playing ? Tr(L"一時停止") : Tr(L"再生"));
    ui::TakeLeft(in, 6);
    if (t.volume && in.w > 250) {
        Rect v = ui::TakeRight(in, 92);
        DrawIcon(c, ui::TakeLeft(v, 20), Icon::Audio, theme::TextDim);
        if (Slider(c, "volume", v, *t.volume, 0.f, 1.f)) c.RequestRedraw();
        if (c.IsHovered(v)) Tooltip(c, Tr(L"プレビューの音量"));
        ui::TakeRight(in, 6);
    }
    // つまみを動かしている間は、離すまでその位置を見せる。
    const ui::Id seekId = c.MakeId("seek");
    float& drag = c.FloatState(seekId ^ 0x5EE4ull, -1.f);
    const auto length = static_cast<float>(std::max(t.length, 0.001));
    float shown = drag >= 0 ? drag : std::clamp(static_cast<float>(t.position), 0.f, length);
    ui::TextStyle s;
    s.size = 11;
    s.color = theme::TextDim;
    s.h = ui::HAlign::Right;
    const std::wstring clock = ClockText(shown) + L" / " + ClockText(t.length);
    const float clockW = c.P().TextWidth(clock, 11) + 8;
    c.P().Text(ui::TakeRight(in, clockW), clock, s);
    const bool moved = Slider(c, "seek", in, shown, 0.f, length);
    if (c.Active() == seekId) {
        if (moved || drag >= 0) drag = shown;
    } else if (drag >= 0) {
        out.seek = drag;
        drag = -1;
        c.RequestRedraw();
    }
    c.PopId();
    return out;
}

std::optional<float> Waveform(ui::Context& c, std::string_view id, const Rect& r, std::span<const float> peaks, float at) {
    const auto b = c.ButtonBehavior(c.MakeId(id), r);
    DrawCanvasBack(c, r);
    if (!peaks.empty() && r.w > 4 && r.h > 4) {
        constexpr float kStep = 3, kBar = 2;
        const float cy = r.y + r.h * 0.5f, half = r.h * 0.5f - 4;
        const int bars = static_cast<int>(r.w / kStep);
        for (int i = 0; i < bars; ++i) {
            const size_t from = peaks.size() * static_cast<size_t>(i) / static_cast<size_t>(bars);
            const size_t to = std::max(from + 1, peaks.size() * (static_cast<size_t>(i) + 1) / static_cast<size_t>(bars));
            const float peak = *std::max_element(peaks.begin() + static_cast<ptrdiff_t>(from), peaks.begin() + static_cast<ptrdiff_t>(std::min(to, peaks.size())));
            const float h = std::max(1.f, std::min(peak, 1.f) * half);
            const bool done = static_cast<float>(i) / static_cast<float>(bars) < at;
            c.P().FillRect({r.x + static_cast<float>(i) * kStep, cy - h, kBar, h * 2}, done ? theme::Accent : theme::TextFaint);
        }
    }
    if (b.held && c.MousePressed()) return std::clamp((c.In().mouseX - r.x) / std::max(1.f, r.w), 0.f, 1.f);
    return std::nullopt;
}

}  // namespace rm::editor::w
