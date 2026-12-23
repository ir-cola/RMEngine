#include "core/paint/StrokeFilters.h"

#include <algorithm>
#include <cmath>

namespace rm::paint {

namespace {
float Dist(const StrokePoint& a, const StrokePoint& b) { return std::hypot(b.x - a.x, b.y - a.y); }
StrokePoint Lerp(const StrokePoint& a, const StrokePoint& b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.pressure + (b.pressure - a.pressure) * t, a.taper + (b.taper - a.taper) * t,
            a.speed + (b.speed - a.speed) * t};
}
}  // namespace

// --- 手ぶれ補正 --------------------------------------------------------------------------------

float StabilizerFilter::Weight(int strength) { return 1.f / (1.f + 0.3f * static_cast<float>(std::clamp(strength, 0, 100))); }

void StabilizerFilter::Add(const StrokePoint& p, std::vector<StrokePoint>& out) {
    last_ = p;
    if (!started_) {
        started_ = true;
        cur_ = p;
        out.push_back(p);
        return;
    }
    const float k = Weight(strength_);
    cur_.x += (p.x - cur_.x) * k;
    cur_.y += (p.y - cur_.y) * k;
    cur_.pressure = p.pressure;  // (筆圧は遅らせない)
    cur_.taper = p.taper;
    cur_.speed = p.speed;
    out.push_back(cur_);
}

void StabilizerFilter::Finish(std::vector<StrokePoint>& out) {
    if (!started_) return;
    const float d = Dist(cur_, last_);
    if (d < 1e-3f) return;
    const int n = std::max(1, static_cast<int>(std::ceil(d / 2.f)));
    for (int i = 1; i <= n; ++i) out.push_back(Lerp(cur_, last_, static_cast<float>(i) / n));
    cur_ = last_;
}

// --- 紐で引く ----------------------------------------------------------------------------------

void StringFilter::Add(const StrokePoint& p, std::vector<StrokePoint>& out) {
    pointer_ = p;
    if (!started_) {
        started_ = true;
        brush_ = p;
        out.push_back(p);
        return;
    }
    const float d = Dist(brush_, p);
    brush_.pressure = p.pressure;
    brush_.taper = p.taper;
    brush_.speed = p.speed;
    if (d <= length_) return;  // (紐がたるんでいる: 筆は動かない)
    const float move = (d - length_) / d;
    brush_.x += (p.x - brush_.x) * move;
    brush_.y += (p.y - brush_.y) * move;
    out.push_back(brush_);
}

// --- 入り抜き ----------------------------------------------------------------------------------

float TaperFilter::Amount(float distance, float length) {
    if (length <= 0) return 1.f;
    const float t = std::clamp(distance / length, 0.f, 1.f);
    return 1.f - (1.f - t) * (1.f - t);
}

void TaperFilter::Begin() {
    started_ = false;
    traveled_ = 0;
    held_.clear();
}

void TaperFilter::Add(const StrokePoint& p, std::vector<StrokePoint>& out) {
    if (started_) traveled_ += Dist(last_, p);
    started_ = true;
    last_ = p;
    held_.push_back({p, traveled_});
    // 今の先から長さより後ろの点は、終わりの細い所に入らない: 入りの細さだけ掛けて出す。
    while (!held_.empty() && held_.front().at <= traveled_ - length_) {
        StrokePoint q = held_.front().p;
        q.taper *= Amount(held_.front().at, length_);
        out.push_back(q);
        held_.pop_front();
    }
}

void TaperFilter::Finish(std::vector<StrokePoint>& out) {
    for (const Held& h : held_) {
        StrokePoint q = h.p;
        q.taper *= Amount(h.at, length_) * Amount(traveled_ - h.at, length_);
        out.push_back(q);
    }
    held_.clear();
}

// --- 順に通す ----------------------------------------------------------------------------------

void FilterChain::Begin() {
    for (auto& f : filters_) f->Begin();
}

void FilterChain::Run(size_t from, std::vector<StrokePoint> in, std::vector<StrokePoint>& out) {
    for (size_t i = from; i < filters_.size(); ++i) {
        std::vector<StrokePoint> next;
        for (const StrokePoint& p : in) filters_[i]->Add(p, next);
        in = std::move(next);
    }
    out.insert(out.end(), in.begin(), in.end());
}

void FilterChain::Add(const StrokePoint& p, std::vector<StrokePoint>& out) { Run(0, {p}, out); }

void FilterChain::Finish(std::vector<StrokePoint>& out) {
    // 前の補正の残りは、後ろの補正に通してから、その補正の残りを出す。
    for (size_t i = 0; i < filters_.size(); ++i) {
        std::vector<StrokePoint> rest;
        filters_[i]->Finish(rest);
        Run(i + 1, std::move(rest), out);
    }
}

// --- 後補正 ------------------------------------------------------------------------------------

std::vector<StrokePoint> SmoothStroke(const std::vector<StrokePoint>& points, int strength) {
    strength = std::clamp(strength, 0, 100);
    if (strength == 0 || points.size() < 3) return points;
    // 2 ピクセルごとに並べ直す (点の込み具合で効き方が変わらないように)。
    constexpr float kStep = 2.f;
    std::vector<StrokePoint> pts{points.front()};
    float carry = 0;
    for (size_t i = 1; i < points.size(); ++i) {
        const StrokePoint& a = points[i - 1];
        const StrokePoint& b = points[i];
        const float len = Dist(a, b);
        if (len < 1e-4f) continue;
        float pos = kStep - carry;
        while (pos <= len) {
            pts.push_back(Lerp(a, b, pos / len));
            pos += kStep;
        }
        carry = len - (pos - kStep);
    }
    if (Dist(pts.back(), points.back()) > 1e-3f) pts.push_back(points.back());
    if (pts.size() < 3) return pts;
    std::vector<StrokePoint> next = pts;
    for (int it = 0; it < strength; ++it) {
        for (size_t i = 1; i + 1 < pts.size(); ++i) {
            next[i].x = pts[i].x + 0.5f * ((pts[i - 1].x + pts[i + 1].x) * 0.5f - pts[i].x);
            next[i].y = pts[i].y + 0.5f * ((pts[i - 1].y + pts[i + 1].y) * 0.5f - pts[i].y);
        }
        std::swap(pts, next);
    }
    return pts;
}

}  // namespace rm::paint
