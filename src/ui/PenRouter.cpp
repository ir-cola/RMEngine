#include "ui/PenRouter.h"

#include <algorithm>

namespace rm::ui {

namespace {
constexpr size_t kMaxSamples = 8192;  // 1 フレームの点の上限 (描かないまま溜まったとき)

void Push(Input& in, const PenSample& s) {
    if (in.pen.size() < kMaxSamples) in.pen.push_back(s);
}
}  // namespace

float PenRouter::Pressure(const PenPoint& p, std::optional<float> wintab) {
    std::optional<float> v;
    switch (api_) {
        case PenApiChoice::WindowsInk:
            v = p.inkPressure;
            from_ = v ? PressureFrom::WindowsInk : PressureFrom::None;
            break;
        case PenApiChoice::WinTab:
            // WinTab に決めた: その筆圧。届いていなければ Windows Ink のもの (何も無いより良い)
            v = wintab ? wintab : p.inkPressure;
            from_ = wintab ? PressureFrom::WinTab : p.inkPressure ? PressureFrom::WindowsInk : PressureFrom::None;
            break;
        case PenApiChoice::Auto:
            v = p.inkPressure ? p.inkPressure : wintab;
            from_ = p.inkPressure ? PressureFrom::WindowsInk : wintab ? PressureFrom::WinTab : PressureFrom::None;
            break;
    }
    return std::clamp(v.value_or(1.f), 0.f, 1.f);
}

PenRouter::ButtonChange PenRouter::Pen(Input& in, uint64_t ms, const PenPoint& p, std::optional<float> wintab) {
    near_ = true;
    seen_ = true;
    lastPenMs_ = ms;
    if (in.mouseInside) {
        in.mouseDX += p.x - in.mouseX;
        in.mouseDY += p.y - in.mouseY;
    }
    in.mouseX = p.x;
    in.mouseY = p.y;
    in.mouseInside = true;

    ButtonChange change;
    if (p.contact && penButton_ < 0) {
        penButton_ = p.barrel ? 1 : 0;
        in.Press(penButton_);
        change = {penButton_, true};
    } else if (!p.contact && penButton_ >= 0) {
        in.Release(penButton_);
        change = {penButton_, false};
        penButton_ = -1;
    }
    if (p.contact) {
        PenSample s;
        s.x = p.x;
        s.y = p.y;
        s.pressure = Pressure(p, wintab);
        s.source = PenSource::Pen;
        s.eraser = p.eraser;
        s.down = penButton_ == 0;
        Push(in, s);
    }
    return change;
}

PenRouter::ButtonChange PenRouter::PenGone(Input& in, uint64_t ms) {
    near_ = false;
    lastPenMs_ = ms;
    ButtonChange change;
    if (penButton_ >= 0) {
        in.Release(penButton_);
        change = {penButton_, false};
        penButton_ = -1;
    }
    return change;
}

bool PenRouter::PenNear(uint64_t ms) const {
    if (!seen_) return false;
    if (penButton_ >= 0) return true;
    const uint64_t since = ms >= lastPenMs_ ? ms - lastPenMs_ : 0;
    if (since < kQuietMs) return true;
    return near_ && since < kForgetMs;
}

void PenRouter::MouseSample(Input& in, uint64_t ms, std::optional<float> wintab) const {
    if (PenNear(ms)) return;
    PenSample s;
    s.x = in.mouseX;
    s.y = in.mouseY;
    // ペンがマウスとして届く (ドライバーの Windows Ink がオフ): 筆圧は WinTab から
    if (api_ != PenApiChoice::WindowsInk && wintab) {
        s.pressure = std::clamp(*wintab, 0.f, 1.f);
        s.source = PenSource::Pen;
    }
    s.down = in.down[0];
    Push(in, s);
}

}  // namespace rm::ui
