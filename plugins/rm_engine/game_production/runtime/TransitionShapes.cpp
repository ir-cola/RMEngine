#include "rm_engine/game_production/runtime/TransitionShapes.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rm::game_production {

namespace {

constexpr float kPi = std::numbers::pi_v<float>;

float Clamp01(float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 1.f; }
float Dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
float Dist(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

Polygon Screen(float w, float h) { return {{0, 0}, {w, 0}, {w, h}, {0, h}}; }

// 決まった種の乱数 (splitmix64): 同じ種なら同じ割れ方。
struct Rng {
    uint64_t s;
    explicit Rng(uint32_t seed) : s(0x9E3779B97F4A7C15ull ^ (static_cast<uint64_t>(seed) * 0xBF58476D1CE4E5B9ull)) {}
    uint64_t Next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    float Unit() { return static_cast<float>(Next() >> 40) / static_cast<float>(1ull << 24); }  // [0, 1)
    float Range(float a, float b) { return a + (b - a) * Unit(); }
};

// 角度を [0, 2π) に。
float Wrap(float a) {
    a = std::fmod(a, 2 * kPi);
    return a < 0 ? a + 2 * kPi : a;
}

}  // namespace

Polygon ClipHalfPlane(const Polygon& poly, Vec2 n, float d) {
    Polygon out;
    const size_t count = poly.size();
    for (size_t i = 0; i < count; ++i) {
        const Vec2 a = poly[i], b = poly[(i + 1) % count];
        const float da = Dot(a, n) - d, db = Dot(b, n) - d;
        if (da <= 0) out.push_back(a);
        if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
            const float t = da / (da - db);
            out.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
        }
    }
    return out.size() >= 3 ? out : Polygon{};
}

Polygon ClipToScreen(const Polygon& poly, float w, float h) {
    Polygon p = ClipHalfPlane(poly, {-1, 0}, 0);
    p = ClipHalfPlane(p, {1, 0}, w);
    p = ClipHalfPlane(p, {0, -1}, 0);
    return ClipHalfPlane(p, {0, 1}, h);
}

float PolygonArea(const Polygon& poly) {
    double sum = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const Vec2 a = poly[i], b = poly[(i + 1) % poly.size()];
        sum += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
    }
    return static_cast<float>(std::abs(sum) * 0.5);
}

Polygon WipeBand(float w, float h, float angleDeg, float lo, float hi) {
    lo = Clamp01(lo);
    hi = Clamp01(hi);
    if (w <= 0 || h <= 0 || hi <= lo) return {};
    const float a = (std::isfinite(angleDeg) ? angleDeg : 0.f) * kPi / 180.f;
    const Vec2 n{std::cos(a), std::sin(a)};
    float m0 = 0, m1 = 0;
    bool first = true;
    for (const Vec2 c : Screen(w, h)) {
        const float m = Dot(c, n);
        m0 = first ? m : std::min(m0, m);
        m1 = first ? m : std::max(m1, m);
        first = false;
    }
    const float from = m0 + (m1 - m0) * lo, to = m0 + (m1 - m0) * hi;
    Polygon p = Screen(w, h);
    if (hi < 1) p = ClipHalfPlane(p, n, to);
    if (lo > 0) p = ClipHalfPlane(p, {-n.x, -n.y}, -from);
    return p;
}

Polygon IrisHole(float w, float h, IrisShape shape, float scale) {
    scale = std::isfinite(scale) ? std::max(scale, 0.f) : 1.f;
    const Vec2 c{w * 0.5f, h * 0.5f};
    const float reach = std::hypot(w * 0.5f, h * 0.5f) * 1.001f;  // 真ん中から一番遠い角まで
    Polygon p;
    if (scale <= 0) return p;
    if (shape == IrisShape::Star) {
        // 星: 5 つの先と 5 つの谷。辺は直線 (角度で半径を補間すると丸っこい花になる)。谷までで画面を含むように、
        // 先は谷の 2 倍 (内径ぶん大きく作る。そうしないと開ききっても谷の間から角が覗く)。
        constexpr float kInner = 0.5f;
        const float outer = reach * scale / kInner;
        for (int i = 0; i < 10; ++i) {
            const float r = (i % 2 == 0) ? outer : outer * kInner;
            const float a = -kPi * 0.5f + static_cast<float>(i) * kPi / 5.f;
            p.push_back({c.x + r * std::cos(a), c.y + r * std::sin(a)});
        }
        return p;
    }
    constexpr int kSides = 96;
    const float r = reach * scale / std::cos(kPi / kSides);  // 辺の真ん中でも角に届く
    for (int i = 0; i < kSides; ++i) {
        const float a = static_cast<float>(i) * 2 * kPi / kSides;
        p.push_back({c.x + r * std::cos(a), c.y + r * std::sin(a)});
    }
    return p;
}

float IrisCover(float w, float h, IrisShape shape, float scale) {
    if (w <= 0 || h <= 0) return 0;
    return Clamp01(1 - PolygonArea(ClipToScreen(IrisHole(w, h, shape, scale), w, h)) / (w * h));
}

Vec2 SlideOldOffset(SlideDirection d, float w, float h, float amount) {
    const float a = Clamp01(amount);
    switch (d) {
        case SlideDirection::Left: return {-a * w, 0};
        case SlideDirection::Right: return {a * w, 0};
        case SlideDirection::Up: return {0, -a * h};
        case SlideDirection::Down: return {0, a * h};
    }
    return {};
}

Vec2 SlideNextOffset(SlideDirection d, float w, float h, float amount) {
    const Vec2 old = SlideOldOffset(d, w, h, amount);
    switch (d) {
        case SlideDirection::Left: return {old.x + w, 0};
        case SlideDirection::Right: return {old.x - w, 0};
        case SlideDirection::Up: return {0, old.y + h};
        case SlideDirection::Down: return {0, old.y - h};
    }
    return {};
}

float MosaicCell(float biggest, float cover) {
    const float most = std::isfinite(biggest) ? std::max(biggest, 1.f) : 1.f;
    return 1 + (most - 1) * Clamp01(cover);
}

RuleCut RuleThreshold(float amount, float softness) {
    const float a = Clamp01(amount);
    const float s = std::max(Clamp01(std::isfinite(softness) ? softness : 0.f), 1.f / 255.f);
    // 境目 e は -s から 1 へ動く: a = 0 で一番暗い所 (L = 0) も前の画面 (濃さ 1)、a = 1 で一番明るい所 (L = 1) も次のシーン (0)。
    const float e = a * (1 + s) - s;
    return {1 / s, -e / s};
}

float RuleAlpha(const RuleCut& cut, float luminance) { return Clamp01(luminance * cut.scale + cut.offset); }

std::vector<Shard> CrackShards(float w, float h, float shardSize, uint32_t seed) {
    std::vector<Shard> out;
    if (!(w > 0) || !(h > 0)) return out;
    Rng rng(seed);
    const float size = std::clamp(std::isfinite(shardSize) ? shardSize : 0.15f, 0.03f, 0.5f) * std::min(w, h);
    const Vec2 hit{w * rng.Range(0.35f, 0.65f), h * rng.Range(0.35f, 0.65f)};
    const Polygon corners = Screen(w, h);
    float far = 0;
    for (const Vec2 c : corners) far = std::max(far, Dist(hit, c));
    int rings = std::clamp(static_cast<int>(std::lround(far / size)), 1, 16);
    int spokes = std::clamp(static_cast<int>(std::lround(kPi * far / size)), 6, 64);
    while (rings * spokes > kMaxShards) {
        if (spokes > 8) {
            --spokes;
        } else {
            --rings;
        }
    }
    // スポークの向き: 画面の 4 隅 (必ず。入れないと隅が塗り残る) と、ほぼ等しく並べて少し揺らしたもの。
    struct Spoke {
        float angle;
        int corner;  // -1: 隅ではない
    };
    std::vector<Spoke> list;
    for (int i = 0; i < 4; ++i) list.push_back({Wrap(std::atan2(corners[static_cast<size_t>(i)].y - hit.y, corners[static_cast<size_t>(i)].x - hit.x)), i});
    const int extra = spokes - 4;
    const float step = 2 * kPi / static_cast<float>(extra);
    const float start = rng.Range(0, step);
    for (int i = 0; i < extra; ++i) list.push_back({Wrap(start + step * static_cast<float>(i) + rng.Range(-0.3f, 0.3f) * step), -1});
    std::sort(list.begin(), list.end(), [](const Spoke& a, const Spoke& b) { return a.angle < b.angle; });
    // 隅に近すぎる・前と近すぎる向きは捨てる (細すぎる破片を作らない。隅は残す)。
    std::vector<Spoke> spoke;
    constexpr float kTooClose = 0.04f;
    for (const Spoke& s : list) {
        if (s.corner < 0) {
            bool near = false;
            for (const Spoke& o : list) {
                if (&o != &s && (o.corner >= 0 || &o < &s) && std::abs(std::remainder(o.angle - s.angle, 2 * kPi)) < kTooClose) near = true;
            }
            if (near) continue;
        }
        spoke.push_back(s);
    }
    const size_t count = spoke.size();
    // 各スポークが画面の枠に当たる所 (隅のスポークは隅そのもの: 計算の誤差で枠から外れない)。
    std::vector<Vec2> edge(count);
    for (size_t j = 0; j < count; ++j) {
        if (spoke[j].corner >= 0) {
            edge[j] = corners[static_cast<size_t>(spoke[j].corner)];
            continue;
        }
        const Vec2 d{std::cos(spoke[j].angle), std::sin(spoke[j].angle)};
        float t = far * 4;
        if (d.x > 1e-6f) t = std::min(t, (w - hit.x) / d.x);
        if (d.x < -1e-6f) t = std::min(t, -hit.x / d.x);
        if (d.y > 1e-6f) t = std::min(t, (h - hit.y) / d.y);
        if (d.y < -1e-6f) t = std::min(t, -hit.y / d.y);
        edge[j] = {std::clamp(hit.x + d.x * t, 0.f, w), std::clamp(hit.y + d.y * t, 0.f, h)};
    }
    // 格子の点: リング k のスポーク j。隣の破片と同じ点を使う (それぞれで揺らすと割れ目に隙間が空く)。
    std::vector<std::vector<Vec2>> grid(static_cast<size_t>(rings) + 1, std::vector<Vec2>(count));
    for (size_t j = 0; j < count; ++j) {
        for (int k = 0; k <= rings; ++k) {
            float f = static_cast<float>(k) / static_cast<float>(rings);
            if (k > 0 && k < rings) f += rng.Range(-0.3f, 0.3f) / static_cast<float>(rings);  // (隣のリングと入れ替わらない)
            grid[static_cast<size_t>(k)][j] = {hit.x + (edge[j].x - hit.x) * f, hit.y + (edge[j].y - hit.y) * f};
        }
    }
    for (int k = 0; k < rings; ++k) {
        for (size_t j = 0; j < count; ++j) {
            const size_t n = (j + 1) % count;
            Shard s;
            if (k == 0) {
                s.points = {hit, grid[1][j], grid[1][n]};
            } else {
                s.points = {grid[static_cast<size_t>(k)][j], grid[static_cast<size_t>(k) + 1][j], grid[static_cast<size_t>(k) + 1][n], grid[static_cast<size_t>(k)][n]};
            }
            if (PolygonArea(s.points) < 1e-6f * w * h) continue;
            Vec2 sum{};
            for (const Vec2 p : s.points) sum = {sum.x + p.x, sum.y + p.y};
            s.centre = {sum.x / static_cast<float>(s.points.size()), sum.y / static_cast<float>(s.points.size())};
            for (const Vec2 p : s.points) s.extent = std::max(s.extent, Dist(p, s.centre));
            const float away = Dist(hit, s.centre);
            const float dir = away > 1e-3f ? (s.centre.x - hit.x) / away : 0.f;
            s.drift = {dir * w * rng.Range(0.04f, 0.18f), 0};
            s.spin = (rng.Unit() * 2 - 1) * rng.Range(0.6f, 2.0f);
            s.delay = std::clamp(0.3f * away / far + rng.Range(0.f, 0.05f), 0.f, 0.35f);
            out.push_back(std::move(s));
        }
    }
    return out;
}

ShardPose PoseOf(const Shard& shard, float t, float h) {
    const float u = Clamp01((Clamp01(t) - shard.delay) / std::max(1 - shard.delay, 1e-3f));
    ShardPose pose;
    // 重さで落ちる (u の 2 乗)。終わりで、どの点も画面の下 (回しても中心から extent より遠くはならない)。
    pose.offset = {shard.drift.x * u, u * u * (1.1f * h + shard.extent + 1)};
    pose.angle = shard.spin * u;
    return pose;
}

Polygon PosedPoints(const Shard& shard, const ShardPose& pose) {
    Polygon out;
    const float c = std::cos(pose.angle), s = std::sin(pose.angle);
    for (const Vec2 p : shard.points) {
        const float x = p.x - shard.centre.x, y = p.y - shard.centre.y;
        out.push_back({shard.centre.x + x * c - y * s + pose.offset.x, shard.centre.y + x * s + y * c + pose.offset.y});
    }
    return out;
}

}  // namespace rm::game_production
