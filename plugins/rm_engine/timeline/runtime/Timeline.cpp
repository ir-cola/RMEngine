#include "rm_engine/timeline/runtime/Timeline.h"

#include "base/Json.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numeric>

namespace rm::timeline {

std::optional<TimelineFile> ReadTimeline(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kTimelineKind) {
        if (error) *error = "タイムラインのファイルではありません";
        return std::nullopt;
    }
    TimelineFile file;
    reflect::Unknowns u;
    reflect::Load(file, *v, &u);
    if (unknowns) *unknowns = std::move(u);
    return file;
}

std::string WriteTimeline(const TimelineFile& file, const reflect::Unknowns* unknowns) {
    TimelineFile f = file;
    f.kind = kTimelineKind;
    return json::Write(reflect::Save(f, unknowns));
}

TimelineFile FreshTimeline() {
    TimelineFile f;
    f.kind = kTimelineKind;
    return f;
}

namespace {

float Finite(float v, float fallback = 0) { return std::isfinite(v) ? v : fallback; }

Vec3 Lerp(const Vec3& a, const Vec3& b, float k) { return {a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.z + (b.z - a.z) * k}; }

// キーの時刻の順 (同じ時刻はファイルの順)。
std::vector<size_t> Order(const std::vector<TimelineKey>& keys) {
    std::vector<size_t> order(keys.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return Finite(keys[a].time) < Finite(keys[b].time); });
    return order;
}

}  // namespace

MotionValue ValueOf(const TimelineKey& key) { return {key.position, key.rotation, key.scale}; }

float EaseKey(KeyEase ease, float k) {
    if (ease == KeyEase::Hold) return k >= 1 ? 1.f : 0.f;
    return Eased(EaseCurveOf(static_cast<int>(ease)), k);
}

std::optional<MotionValue> SampleMotion(const std::vector<TimelineKey>& keys, float t) {
    if (keys.empty()) return std::nullopt;
    t = Finite(t);
    const std::vector<size_t> order = Order(keys);
    const TimelineKey& first = keys[order.front()];
    if (t <= Finite(first.time)) return ValueOf(first);
    for (size_t i = 0; i + 1 < order.size(); ++i) {
        const TimelineKey& a = keys[order[i]];
        const TimelineKey& b = keys[order[i + 1]];
        const float ta = Finite(a.time), tb = Finite(b.time);
        if (t >= tb) continue;
        const float span = tb - ta;
        const float k = span > 1e-6f ? EaseKey(a.ease, (t - ta) / span) : 1.f;
        return MotionValue{Lerp(a.position, b.position, k), Lerp(a.rotation, b.rotation, k), Lerp(a.scale, b.scale, k)};
    }
    return ValueOf(keys[order.back()]);
}

MotionValue ApplySpace(MotionSpace space, const MotionValue& sampled, const MotionValue& start) {
    if (space == MotionSpace::Absolute) return sampled;
    const Vec3& p = start.position;
    const Vec3& r = start.rotation;
    const Vec3& s = start.scale;
    return {{p.x + sampled.position.x, p.y + sampled.position.y, p.z + sampled.position.z},
            {r.x + sampled.rotation.x, r.y + sampled.rotation.y, r.z + sampled.rotation.z},
            {s.x * sampled.scale.x, s.y * sampled.scale.y, s.z * sampled.scale.z}};
}

MotionValue KeyFromValue(MotionSpace space, const MotionValue& value, const MotionValue& start) {
    if (space == MotionSpace::Absolute) return value;
    auto ratio = [](float v, float base) { return std::abs(base) > 1e-6f ? v / base : 1.f; };
    const Vec3& p = start.position;
    const Vec3& r = start.rotation;
    const Vec3& s = start.scale;
    return {{value.position.x - p.x, value.position.y - p.y, value.position.z - p.z},
            {value.rotation.x - r.x, value.rotation.y - r.y, value.rotation.z - r.z},
            {ratio(value.scale.x, s.x), ratio(value.scale.y, s.y), ratio(value.scale.z, s.z)}};
}

bool ActiveAt(const std::vector<TimelineSpan>& spans, float t) {
    t = Finite(t);
    for (const TimelineSpan& s : spans) {
        float a = Finite(s.start), b = Finite(s.end);
        if (b < a) std::swap(a, b);
        if (t >= a && t < b) return true;
    }
    return false;
}

std::vector<size_t> EventsCrossed(const std::vector<TimelineEvent>& events, float from, float to, bool includeStart) {
    std::vector<size_t> out;
    from = Finite(from);
    to = Finite(to);
    if (to < from) return out;
    for (size_t i = 0; i < events.size(); ++i) {
        const float t = Finite(events[i].time);
        if ((t > from || (includeStart && t == from)) && t <= to) out.push_back(i);
    }
    std::stable_sort(out.begin(), out.end(), [&](size_t a, size_t b) { return Finite(events[a].time) < Finite(events[b].time); });
    return out;
}

TimeStep StepTime(float t, float dt, float length, bool loop) {
    TimeStep s;
    t = std::max(0.f, Finite(t));
    dt = std::isfinite(dt) && dt > 0 ? dt : 0;
    if (!(length > 0) || !std::isfinite(length)) {
        s.time = 0;
        s.finished = true;
        return s;
    }
    float next = t + dt;
    if (next < length) {
        s.time = next;
        return s;
    }
    if (!loop) {
        s.time = length;
        s.finished = true;
        return s;
    }
    // 繰り返す: 何周しても折り返す (とても長いフレームでも 1 回で)。
    const float over = next - length;
    s.wraps = 1 + static_cast<int>(over / length);
    s.time = std::fmod(over, length);
    return s;
}

float LengthOf(const TimelineFile& file) {
    const float l = file.length;
    if (!std::isfinite(l) || l <= 0) return 0.1f;
    return std::min(l, kMaxLength);
}

}  // namespace rm::timeline
