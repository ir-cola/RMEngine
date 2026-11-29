#include "rm_engine/space2d/runtime/FrameClip.h"

#include "base/Json.h"
#include "rm_engine/space2d/runtime/Atlas.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace rm::space2d {

std::optional<FrameClipSet> ReadFrameClips(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kFrameClipsKind) {
        if (error) *error = "コマのクリップ集 (.rmframes) のファイルではありません";
        return std::nullopt;
    }
    FrameClipSet set;
    reflect::Load(set, *v, unknowns);
    set.columns = std::clamp(set.columns, 1, 1024);
    set.rows = std::clamp(set.rows, 1, 1024);
    return set;
}

std::string WriteFrameClips(const FrameClipSet& set, const reflect::Unknowns* unknowns) {
    FrameClipSet out = set;
    out.kind = kFrameClipsKind;
    return json::Write(reflect::Save(out, unknowns));
}

int CellCount(const FrameClipSet& set) { return std::max(1, set.columns) * std::max(1, set.rows); }

int FindFrameClip(const FrameClipSet& set, std::string_view name) {
    if (set.clips.empty()) return -1;
    if (name.empty()) return 0;
    for (size_t i = 0; i < set.clips.size(); ++i) {
        if (set.clips[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

int StepCount(const FrameClip& clip, int cellCount) { return clip.frames.empty() ? std::max(cellCount, 1) : static_cast<int>(clip.frames.size()); }

float ClipSeconds(const FrameClip& clip, int cellCount) {
    if (!(clip.framesPerSecond > 0) || !std::isfinite(clip.framesPerSecond)) return 0.f;
    return static_cast<float>(StepCount(clip, cellCount)) / clip.framesPerSecond;
}

double ClipTimeIn(const FrameClip& clip, int cellCount, double time, bool loop) {
    const double length = ClipSeconds(clip, cellCount);
    if (!(length > 0) || !std::isfinite(time)) return 0;
    if (!loop) return std::clamp(time, 0.0, length);
    double t = std::fmod(time, length);
    if (t < 0) t += length;
    return t >= length ? 0 : t;
}

int StepAt(const FrameClip& clip, int cellCount, double time, bool loop) {
    // (長さ丁度のところで丸めの誤差が出ないよう、ほんの少し足す。ループでなければ AnimationStep が最後で止める)
    return AnimationStep(clip.frames, cellCount, clip.framesPerSecond, ClipTimeIn(clip, cellCount, time, loop) + 1e-6, loop, 0);
}

int CellAt(const FrameClip& clip, int cellCount, double time, bool loop) {
    const int at = StepAt(clip, cellCount, time, loop);
    if (clip.frames.empty()) return at;
    return clip.frames[static_cast<size_t>(std::clamp(at, 0, static_cast<int>(clip.frames.size()) - 1))];
}

void PassedFrameEvents(const FrameClip& clip, int cellCount, double prev, double now, bool includeStart, bool loop,
                       std::vector<const FrameEvent*>& out) {
    if (clip.events.empty() || !(clip.framesPerSecond > 0) || !std::isfinite(prev) || !std::isfinite(now)) return;
    const long long n = StepCount(clip, cellCount);
    const double fps = clip.framesPerSecond;
    constexpr double kEps = 1e-6;
    const bool forward = now >= prev;
    // コマの位置 (回していない): 前向きは k = floor(時刻 x 速さ) が今のコマ。後ろ向きの始め (終わりの時刻から逆に流す) は
    // その時刻の手前のコマ。そこから now のコマまで、順に入ったコマを数える。
    const long long from = forward ? static_cast<long long>(std::floor(prev * fps + kEps)) : static_cast<long long>(std::ceil(prev * fps - kEps)) - 1;
    const long long to = static_cast<long long>(std::floor(now * fps + kEps));
    size_t fired = 0;
    auto enter = [&](long long k) {
        long long step = k;
        if (loop) {
            step %= n;
            if (step < 0) step += n;
        } else if (k < 0 || k >= n) {
            return;
        }
        for (const FrameEvent& e : clip.events) {
            if (e.step == step && fired < kMaxFrameEventsPerStep) {
                out.push_back(&e);
                ++fired;
            }
        }
    };
    if (includeStart) enter(from);
    // (dt がとても大きいとき: 2 周分より先は見ない)
    const long long span = std::min<long long>(std::max<long long>(0, forward ? to - from : from - to), n * 2 + static_cast<long long>(kMaxFrameEventsPerStep));
    for (long long i = 1; i <= span && fired < kMaxFrameEventsPerStep; ++i) enter(forward ? from + i : from - i);
}

}  // namespace rm::space2d
