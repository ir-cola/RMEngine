#include "core/paint/Stroke.h"

#include "core/paint/Hsv.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rm::paint {

float DabRadius(const StrokeShape& s, float pressure, float taper) {
    const float p = std::clamp(pressure, 0.f, 1.f);
    const float k = s.pressureSize ? s.minSize + (1.f - s.minSize) * p : 1.f;
    return std::max(0.5f, s.size * 0.5f * k * std::clamp(taper, 0.f, 1.f));
}

float DabFlow(float density, float spacing) {
    density = std::clamp(density, 0.f, 1.f);
    if (density >= 1.f) return 1.f;
    return 1.f - std::pow(1.f - density, std::clamp(spacing, 0.01f, 1.f));
}

float DabStrength(const StrokeShape& s, float pressure) { return s.pressureOpacity ? std::clamp(pressure, 0.f, 1.f) : 1.f; }

void CurveSmoother::Begin() { count_ = 0; }

void CurveSmoother::Add(const StrokePoint& p, std::vector<StrokePoint>& out) {
    if (count_ > 0) {
        StrokePoint& last = pts_[count_ - 1];
        const float dx = p.x - last.x, dy = p.y - last.y;
        if (dx * dx + dy * dy < kMinMove * kMinMove) {
            last.pressure = p.pressure;
            last.taper = p.taper;
            last.speed = p.speed;
            return;
        }
    }
    switch (count_) {
        case 0:
            out.push_back(p);  // 最初の点はすぐ (押しただけでも点が付く)
            pts_[0] = p;
            count_ = 1;
            break;
        case 1:
            pts_[1] = p;
            count_ = 2;
            break;
        case 2:
            Segment(pts_[0], pts_[0], pts_[1], p, out);  // (最初の区間: その前の点は無い)
            pts_[2] = p;
            count_ = 3;
            break;
        default:
            Segment(pts_[0], pts_[1], pts_[2], p, out);
            pts_[0] = pts_[1];
            pts_[1] = pts_[2];
            pts_[2] = p;
            break;
    }
}

void CurveSmoother::Finish(std::vector<StrokePoint>& out) {
    if (count_ == 2) Segment(pts_[0], pts_[0], pts_[1], pts_[1], out);
    if (count_ == 3) Segment(pts_[0], pts_[1], pts_[2], pts_[2], out);
    count_ = 0;
}

void CurveSmoother::Segment(StrokePoint p0, const StrokePoint& p1, const StrokePoint& p2, StrokePoint p3, std::vector<StrokePoint>& out) {
    auto dist = [](const StrokePoint& a, const StrokePoint& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); };
    const float d12 = dist(p1, p2);
    // 端 (前後の点が無い・同じ): 向こう側へ同じだけ伸ばした点にする (端でまっすぐ出ていく)
    if (dist(p0, p1) < 1e-4f) p0 = {2 * p1.x - p2.x, 2 * p1.y - p2.y, p1.pressure, p1.taper, p1.speed};
    if (dist(p2, p3) < 1e-4f) p3 = {2 * p2.x - p1.x, 2 * p2.y - p1.y, p2.pressure, p2.taper, p2.speed};
    // 向心: 点の間の「時間」を距離の平方根に (Barry-Goldman の式)
    const float t0 = 0, t1 = t0 + std::sqrt(dist(p0, p1)), t2 = t1 + std::sqrt(d12), t3 = t2 + std::sqrt(dist(p2, p3));
    const int n = std::clamp(static_cast<int>(std::ceil(d12 / kStep)), 1, 512);
    auto lerp = [](float a, float b, float ta, float tb, float t) { return tb - ta < 1e-6f ? a : (a * (tb - t) + b * (t - ta)) / (tb - ta); };
    for (int i = 1; i <= n; ++i) {
        const float u = static_cast<float>(i) / n;
        if (i == n) {
            out.push_back(p2);  // (曲線は点を必ず通る: 端は丸めずにその点)
            break;
        }
        const float t = t1 + (t2 - t1) * u;
        auto at = [&](float StrokePoint::*c) {
            const float a1 = lerp(p0.*c, p1.*c, t0, t1, t), a2 = lerp(p1.*c, p2.*c, t1, t2, t), a3 = lerp(p2.*c, p3.*c, t2, t3, t);
            const float b1 = lerp(a1, a2, t0, t2, t), b2 = lerp(a2, a3, t1, t3, t);
            return lerp(b1, b2, t1, t2, t);
        };
        out.push_back({at(&StrokePoint::x), at(&StrokePoint::y), p1.pressure + (p2.pressure - p1.pressure) * u, p1.taper + (p2.taper - p1.taper) * u,
                       p1.speed + (p2.speed - p1.speed) * u});
    }
}

void StrokeSpacer::Begin(const StrokeShape& shape) {
    shape_ = shape;
    started_ = false;
    traveled_ = 0;
    count_ = 0;
}

void StrokeSpacer::Add(const StrokePoint& p, std::vector<Dab>& out) {
    float dirX = 1, dirY = 0;
    auto dabAt = [&](float x, float y, float pressure, float taper, float speed) {
        out.push_back({x, y, DabRadius(shape_, pressure, taper), DabStrength(shape_, pressure), dirX, dirY, speed, count_++});
    };
    if (!started_) {
        started_ = true;
        last_ = p;
        traveled_ = 0;
        dabAt(p.x, p.y, p.pressure, p.taper, p.speed);
        return;
    }
    const float dx = p.x - last_.x, dy = p.y - last_.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-4f) {
        last_.pressure = p.pressure;
        last_.taper = p.taper;
        last_.speed = p.speed;
        return;
    }
    dirX = dx / len;
    dirY = dy / len;
    float pos = 0;  // この区間の中で進んだ距離
    for (int guard = 0; guard < 1'000'000; ++guard) {
        const float t = pos / len;
        const float pressure = last_.pressure + (p.pressure - last_.pressure) * t;
        const float taper = last_.taper + (p.taper - last_.taper) * t;
        const float step = std::max(0.5f, DabRadius(shape_, pressure, taper) * 2.f * std::max(shape_.spacing, 0.01f));
        if (traveled_ + (len - pos) < step) {
            traveled_ += len - pos;
            break;
        }
        pos += step - traveled_;
        traveled_ = 0;
        const float u = pos / len;
        dabAt(last_.x + dx * u, last_.y + dy * u, last_.pressure + (p.pressure - last_.pressure) * u, last_.taper + (p.taper - last_.taper) * u,
              last_.speed + (p.speed - last_.speed) * u);
    }
    last_ = p;
}

float DryAmount(float dry, float speed) {
    const float t = std::clamp((speed - kDrySlow) / (kDryFast - kDrySlow), 0.f, 1.f);
    return std::clamp(dry, 0.f, 1.f) * t * t * (3.f - 2.f * t);
}

DabForm DabFormOf(const TipStyle& style, const Dab& dab) {
    DabForm f;
    f.x = dab.x;
    f.y = dab.y;
    f.radius = dab.radius;
    f.hardness = style.hardness;
    f.strength = dab.strength;
    f.roundness = style.roundness;
    f.angle = style.angle;
    f.dry = DryAmount(style.dry, dab.speed);
    f.dirX = dab.dirX;
    f.dirY = dab.dirY;
    f.seed = style.seed;
    f.grain = style.grain;
    f.grainAmount = style.grainAmount;
    f.grainScale = style.grainScale;
    return f;
}

namespace {
// 0..1 の決まった数 (粒の位置・大きさ)。
float SprayHash(uint32_t seed, int index, int i, uint32_t salt) {
    uint32_t h = seed * 0x9E3779B1u ^ static_cast<uint32_t>(index) * 0x85EBCA77u ^ static_cast<uint32_t>(i) * 0xC2B2AE3Du ^ salt * 0x27D4EB2Fu;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return static_cast<float>(h >> 8) / static_cast<float>(1u << 24);
}
}  // namespace

DabForm SprayDot(const TipStyle& style, const Dab& dab, int i) {
    DabForm f = DabFormOf(style, dab);
    // 丸の中に一様: 半径は一様な数の平方根。
    const float a = 2.f * std::numbers::pi_v<float> * SprayHash(style.seed, dab.index, i, 1u);
    const float d = std::sqrt(SprayHash(style.seed, dab.index, i, 2u)) * std::max(dab.radius, 0.5f);
    f.x = dab.x + std::cos(a) * d;
    f.y = dab.y + std::sin(a) * d;
    f.radius = std::max(0.5f, dab.radius * std::clamp(style.spraySize, 0.01f, 1.f) * (0.6f + 0.8f * SprayHash(style.seed, dab.index, i, 3u)));
    f.roundness = 1.f;
    f.dry = 0.f;
    f.strength = dab.strength * (0.7f + 0.3f * SprayHash(style.seed, dab.index, i, 4u));
    return f;
}

void FormTip::Stamp(MaskedPaint& paint, const Dab& dab) const {
    if (style_.sprayCount > 0) {
        for (int i = 0; i < style_.sprayCount; ++i) paint.ShapedDab(SprayDot(style_, dab, i));
        return;
    }
    paint.ShapedDab(DabFormOf(style_, dab));
}

namespace {
// 形の外形 (-1..1 の四角の中。上が -y)。
std::vector<float> StampOutline(StampShape shape) {
    const float pi = std::numbers::pi_v<float>;
    std::vector<float> xy;
    auto add = [&](float x, float y) { xy.insert(xy.end(), {x, y}); };
    auto quad = [&](float x0, float y0, float cx, float cy, float x1, float y1, int n) {  // (始めの点は足さない)
        for (int i = 1; i <= n; ++i) {
            const float t = static_cast<float>(i) / n, u = 1 - t;
            add(u * u * x0 + 2 * u * t * cx + t * t * x1, u * u * y0 + 2 * u * t * cy + t * t * y1);
        }
    };
    auto cubic = [&](float x0, float y0, float ax, float ay, float bx, float by, float x1, float y1, int n) {
        for (int i = 1; i <= n; ++i) {
            const float t = static_cast<float>(i) / n, u = 1 - t;
            add(u * u * u * x0 + 3 * u * u * t * ax + 3 * u * t * t * bx + t * t * t * x1, u * u * u * y0 + 3 * u * u * t * ay + 3 * u * t * t * by + t * t * t * y1);
        }
    };
    switch (shape) {
        case StampShape::Leaf:  // 縦長の葉 (先が上)
            add(0, 0.98f);
            quad(0, 0.98f, 0.95f, 0.1f, 0, -0.98f, 24);
            quad(0, -0.98f, -0.95f, 0.1f, 0, 0.98f, 24);
            xy.resize(xy.size() - 2);
            break;
        case StampShape::Star:  // 五つの角 (角が上)
            for (int i = 0; i < 10; ++i) {
                const float r = i % 2 ? 0.42f : 0.98f, a = -pi / 2 + static_cast<float>(i) * pi / 5;
                add(r * std::cos(a), r * std::sin(a) + 0.06f);
            }
            break;
        case StampShape::Petal:  // 花びら (根元が下・先が上で少しくぼむ)
            add(0, 0.98f);
            cubic(0, 0.98f, 0.95f, 0.25f, 0.7f, -0.98f, 0.1f, -0.85f, 20);
            quad(0.1f, -0.85f, 0, -0.7f, -0.1f, -0.85f, 4);
            cubic(-0.1f, -0.85f, -0.7f, -0.98f, -0.95f, 0.25f, 0, 0.98f, 20);
            xy.resize(xy.size() - 2);
            break;
        case StampShape::Grass:  // 細い葉 (根元が下・先が上で少し右へ曲がる)
            add(-0.16f, 0.98f);
            quad(-0.16f, 0.98f, -0.05f, -0.1f, 0.3f, -0.98f, 20);
            quad(0.3f, -0.98f, 0.08f, -0.05f, 0.14f, 0.98f, 20);
            break;
        case StampShape::Circle:
            for (int i = 0; i < 64; ++i) {
                const float a = 2 * pi * static_cast<float>(i) / 64;
                add(0.98f * std::cos(a), 0.98f * std::sin(a));
            }
            break;
        case StampShape::Heart:  // (よく知られたハートの曲線を -1..1 へ)
            for (int i = 0; i < 64; ++i) {
                const float t = 2 * pi * static_cast<float>(i) / 64;
                const float x = 16 * std::pow(std::sin(t), 3.f);
                const float y = 13 * std::cos(t) - 5 * std::cos(2 * t) - 2 * std::cos(3 * t) - std::cos(4 * t);
                add(x / 17.f, -(y + 2.5f) / 15.f);
            }
            break;
    }
    return xy;
}

float StampHash(uint32_t seed, int index, int i, uint32_t salt) {
    uint32_t h = seed * 0x9E3779B1u ^ static_cast<uint32_t>(index) * 0x85EBCA77u ^ static_cast<uint32_t>(i + 1) * 0xC2B2AE3Du ^ (salt + 11u) * 0x27D4EB2Fu;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return static_cast<float>(h >> 8) / static_cast<float>(1u << 24);
}
}  // namespace

Raster MakeStampShape(StampShape shape, int side) {
    side = std::clamp(side, 2, 1024);
    Raster out(side, side);
    std::vector<float> xy = StampOutline(shape);
    const float half = side * 0.5f;
    for (size_t i = 0; i < xy.size(); ++i) xy[i] = xy[i] * half + half;
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const float c = PolygonPixelCoverage(xy, x, y);
            if (c > 0) out.Set(x, y, {255, 255, 255, static_cast<uint8_t>(std::lround(c * 255.f))});
        }
    }
    return out;
}

StampForm ScatterStamp(const ScatterStyle& s, const Dab& dab, Rgba8 color, int i) {
    const float pi = std::numbers::pi_v<float>;
    auto rnd = [&](uint32_t salt) { return StampHash(s.seed, dab.index, i, salt); };
    StampForm f;
    const float a = 2 * pi * rnd(1), d = std::sqrt(rnd(2)) * std::max(s.spread, 0.f) * dab.radius;
    f.x = dab.x + std::cos(a) * d;
    f.y = dab.y + std::sin(a) * d;
    f.size = std::max(1.f, 2.f * dab.radius * (1.f - std::clamp(s.sizeJitter, 0.f, 1.f) * rnd(3)));
    // 形の上 (0, -1) を角度 θ だけ回すと (sinθ, -cosθ)。線の向きに合わせる: θ = atan2(dirX, -dirY)。
    f.angle = (s.followLine ? std::atan2(dab.dirX, -dab.dirY) : 0.f) + (rnd(4) * 2 - 1) * std::max(s.angleJitter, 0.f);
    const float light = 1.f + (rnd(6) * 2 - 1) * std::clamp(s.lightJitter, 0.f, 1.f) * 0.5f;
    f.light = light;
    Hsv h = RgbToHsv(color.r / 255.f, color.g / 255.f, color.b / 255.f);
    h.h += (rnd(5) * 2 - 1) * std::clamp(s.hueJitter, 0.f, 1.f) * 0.5f;
    h.v = std::clamp(h.v * light + (h.v <= 0.f ? (light - 1.f) : 0.f), 0.f, 1.f);  // (黒は明るくする向きだけ灰色に)
    float r = 0, g = 0, b = 0;
    HsvToRgb(h, r, g, b);
    auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f); };
    f.tint = {byte(r), byte(g), byte(b), color.a};
    f.strength = dab.strength;
    return f;
}

std::vector<Dab> PolylineDabs(const StrokeShape& shape, const std::vector<StrokePoint>& points, bool closed) {
    StrokeShape s = shape;
    s.pressureSize = s.pressureOpacity = false;
    StrokeSpacer spacer;
    spacer.Begin(s);
    std::vector<Dab> out;
    for (const auto& p : points) spacer.Add({p.x, p.y, 1.f}, out);
    if (closed && points.size() > 2) spacer.Add({points.front().x, points.front().y, 1.f}, out);
    if (!points.empty()) {
        const StrokePoint& end = closed ? points.front() : points.back();
        out.push_back({end.x, end.y, DabRadius(s, 1.f), 1.f});  // 終わりの点も必ず (間隔の端数で届かないことがある)
    }
    return out;
}

std::vector<StrokePoint> RectOutline(float x0, float y0, float x1, float y1) { return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}; }

std::vector<StrokePoint> EllipseOutline(float cx, float cy, float rx, float ry) {
    const float r = std::max(std::abs(rx), std::abs(ry));
    const int n = std::clamp(static_cast<int>(r * 2.f), 16, 2048);
    std::vector<StrokePoint> out;
    out.reserve(n);
    for (int i = 0; i < n; ++i) {
        const float a = 2.f * std::numbers::pi_v<float> * i / n;
        out.push_back({cx + rx * std::cos(a), cy + ry * std::sin(a)});
    }
    return out;
}

void SnapTo45(float x0, float y0, float& x1, float& y1) {
    const float dx = x1 - x0, dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len <= 0) return;
    const float step = std::numbers::pi_v<float> / 4.f;
    const float a = std::round(std::atan2(dy, dx) / step) * step;
    x1 = x0 + std::cos(a) * len;
    y1 = y0 + std::sin(a) * len;
}

void FitAspect(float x0, float y0, float& x1, float& y1, float aspect) {
    if (aspect <= 0) return;
    const float w = std::abs(x1 - x0), h = std::abs(y1 - y0);
    const float s = std::max(w / aspect, h);  // (縦の長さ)
    x1 = x0 + (x1 >= x0 ? s * aspect : -s * aspect);
    y1 = y0 + (y1 >= y0 ? s : -s);
}

std::vector<StrokePoint> TriangleOutline(float x0, float y0, float x1, float y1) {
    const float l = std::min(x0, x1), r = std::max(x0, x1), t = std::min(y0, y1), b = std::max(y0, y1);
    return {{(l + r) * 0.5f, t}, {r, b}, {l, b}};
}

std::vector<StrokePoint> PentagonOutline(float x0, float y0, float x1, float y1) {
    const float l = std::min(x0, x1), r = std::max(x0, x1), t = std::min(y0, y1), b = std::max(y0, y1);
    // 半径 1 の正五角形 (頂点が上): 横 -sin72..sin72、縦 -1..cos36。これを箱へ伸ばす。
    const float pi = std::numbers::pi_v<float>;
    const float sx = std::sin(72.f * pi / 180.f), cy = std::cos(36.f * pi / 180.f);
    std::vector<StrokePoint> out;
    for (int i = 0; i < 5; ++i) {
        const float a = -pi / 2.f + 2.f * pi * static_cast<float>(i) / 5.f;
        const float u = (std::cos(a) + sx) / (2.f * sx), v = (std::sin(a) + 1.f) / (1.f + cy);
        out.push_back({l + (r - l) * u, t + (b - t) * v});
    }
    return out;
}

void MakeSquare(float x0, float y0, float& x1, float& y1) {
    const float side = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
    x1 = x0 + (x1 >= x0 ? side : -side);
    y1 = y0 + (y1 >= y0 ? side : -side);
}

}  // namespace rm::paint
