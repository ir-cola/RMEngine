#include "core/paint/Raster.h"

#include "core/paint/PaintTransform.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rm::paint {

namespace {

uint8_t ToByte(float v) { return static_cast<uint8_t>(std::clamp(v, 0.f, 255.f) + 0.5f); }

// タイル (tx, ty) が絵の中で占める四角。
IRect TileRect(int tx, int ty, int w, int h) {
    return {tx * kTile, ty * kTile, std::min(w, (tx + 1) * kTile), std::min(h, (ty + 1) * kTile)};
}

// 描く前 `b` に、濃さ `m` (0..1。マスク x 不透明度) で描いた色。
Rgba8 PaintPixel(Rgba8 b, float m, const MaskedPaint::Paint& p) {
    if (m <= 0) return b;
    if (p.erase) {
        Rgba8 out = b;
        out.a = ToByte(b.a * (1.f - m));
        return out;
    }
    const float s = m * (p.color.a / 255.f);
    Rgba8 c = p.color;
    if (p.underMix > 0.f && b.a > 0) {
        // 下の色を混ぜる (水彩): 描く色を下の色へ寄せる (下が透けているほど弱く)。
        const float k = std::clamp(p.underMix, 0.f, 1.f) * (b.a / 255.f);
        c = {ToByte(c.r + (b.r - c.r) * k), ToByte(c.g + (b.g - c.g) * k), ToByte(c.b + (b.b - c.b) * k), c.a};
    }
    if (p.lockAlpha) {
        return {ToByte(b.r + (c.r - b.r) * s), ToByte(b.g + (c.g - b.g) * s), ToByte(b.b + (c.b - b.b) * s), b.a};
    }
    return Over(b, {c.r, c.g, c.b, 255}, s);
}

}  // namespace

IRect IRect::Union(const IRect& o) const {
    if (Empty()) return o;
    if (o.Empty()) return *this;
    return {std::min(x0, o.x0), std::min(y0, o.y0), std::max(x1, o.x1), std::max(y1, o.y1)};
}

IRect IRect::Intersect(const IRect& o) const {
    IRect r{std::max(x0, o.x0), std::max(y0, o.y0), std::min(x1, o.x1), std::min(y1, o.y1)};
    return r.Empty() ? IRect{} : r;
}

Raster::Raster(int width, int height, Rgba8 fill)
    : w_(std::clamp(width, 1, kMaxSide)), h_(std::clamp(height, 1, kMaxSide)), px_(static_cast<size_t>(w_) * h_ * 4) {
    Fill(fill);
}

Rgba8 Raster::At(int x, int y) const {
    if (x < 0 || y < 0 || x >= w_ || y >= h_) return {};
    const uint8_t* p = Row(y) + static_cast<size_t>(x) * 4;
    return {p[0], p[1], p[2], p[3]};
}

void Raster::Set(int x, int y, Rgba8 c) {
    if (x < 0 || y < 0 || x >= w_ || y >= h_) return;
    uint8_t* p = Row(y) + static_cast<size_t>(x) * 4;
    p[0] = c.r, p[1] = c.g, p[2] = c.b, p[3] = c.a;
}

void Raster::Fill(Rgba8 c) {
    for (size_t i = 0; i + 3 < px_.size(); i += 4) {
        px_[i] = c.r, px_[i + 1] = c.g, px_[i + 2] = c.b, px_[i + 3] = c.a;
    }
}

Rgba8 Over(Rgba8 dst, Rgba8 src, float opacity) {
    const float sa = src.a / 255.f * std::clamp(opacity, 0.f, 1.f);
    if (sa <= 0) return dst;
    const float da = dst.a / 255.f;
    const float oa = sa + da * (1.f - sa);
    if (oa <= 0) return {};
    const float k = da * (1.f - sa);
    return {ToByte((src.r * sa + dst.r * k) / oa), ToByte((src.g * sa + dst.g * k) / oa), ToByte((src.b * sa + dst.b * k) / oa), ToByte(oa * 255.f)};
}

void CompositeOver(Raster& dst, const Raster& src, float opacity, IRect r) {
    if (dst.Width() != src.Width() || dst.Height() != src.Height()) return;
    r = r.Intersect(dst.Bounds());
    const bool full = opacity >= 1.f;
    for (int y = r.y0; y < r.y1; ++y) {
        uint8_t* d = dst.Row(y) + static_cast<size_t>(r.x0) * 4;
        const uint8_t* s = src.Row(y) + static_cast<size_t>(r.x0) * 4;
        for (int x = r.x0; x < r.x1; ++x, d += 4, s += 4) {
            if (s[3] == 0) continue;
            if (full && s[3] == 255) {
                std::memcpy(d, s, 4);
                continue;
            }
            const Rgba8 o = Over({d[0], d[1], d[2], d[3]}, {s[0], s[1], s[2], s[3]}, opacity);
            d[0] = o.r, d[1] = o.g, d[2] = o.b, d[3] = o.a;
        }
    }
}

void ToPremultipliedBgra(const Raster& src, IRect r, uint8_t* out, size_t stride) {
    r = r.Intersect(src.Bounds());
    for (int y = r.y0; y < r.y1; ++y) {
        const uint8_t* s = src.Row(y) + static_cast<size_t>(r.x0) * 4;
        uint8_t* d = out + static_cast<size_t>(y - r.y0) * stride;
        for (int x = r.x0; x < r.x1; ++x, s += 4, d += 4) {
            const unsigned a = s[3];
            d[0] = static_cast<uint8_t>((s[2] * a + 127) / 255);
            d[1] = static_cast<uint8_t>((s[1] * a + 127) / 255);
            d[2] = static_cast<uint8_t>((s[0] * a + 127) / 255);
            d[3] = static_cast<uint8_t>(a);
        }
    }
}

void FlipHorizontal(Raster& r) {
    for (int y = 0; y < r.Height(); ++y) {
        uint32_t* row = reinterpret_cast<uint32_t*>(r.Row(y));
        std::reverse(row, row + r.Width());
    }
}

void FlipVertical(Raster& r) {
    const size_t bytes = static_cast<size_t>(r.Width()) * 4;
    std::vector<uint8_t> tmp(bytes);
    for (int y = 0, z = r.Height() - 1; y < z; ++y, --z) {
        std::memcpy(tmp.data(), r.Row(y), bytes);
        std::memcpy(r.Row(y), r.Row(z), bytes);
        std::memcpy(r.Row(z), tmp.data(), bytes);
    }
}

std::vector<uint8_t> FloodMask(const Raster& ref, int x, int y, int tolerance, int expand, IRect* bounds) {
    if (bounds) *bounds = {};
    const int w = ref.Width(), h = ref.Height();
    if (x < 0 || y < 0 || x >= w || y >= h) return {};
    std::vector<uint8_t> mask(static_cast<size_t>(w) * h, 0);
    const Rgba8 seed = ref.At(x, y);
    auto same = [&](int px, int py) {
        const Rgba8 c = ref.At(px, py);
        if (c.a == 0 && seed.a == 0) return true;
        const int d = std::max({std::abs(c.r - seed.r), std::abs(c.g - seed.g), std::abs(c.b - seed.b), std::abs(c.a - seed.a)});
        return d <= tolerance;
    };
    IRect box;
    // 横の 1 行ずつ広げる (スキャンライン)。
    std::vector<std::pair<int, int>> stack{{x, y}};
    while (!stack.empty()) {
        auto [sx, sy] = stack.back();
        stack.pop_back();
        uint8_t* row = mask.data() + static_cast<size_t>(sy) * w;
        if (row[sx] || !same(sx, sy)) continue;
        int l = sx, r = sx;
        while (l > 0 && !row[l - 1] && same(l - 1, sy)) --l;
        while (r < w - 1 && !row[r + 1] && same(r + 1, sy)) ++r;
        std::fill(row + l, row + r + 1, uint8_t{255});
        box = box.Union({l, sy, r + 1, sy + 1});
        for (int ny : {sy - 1, sy + 1}) {
            if (ny < 0 || ny >= h) continue;
            const uint8_t* nrow = mask.data() + static_cast<size_t>(ny) * w;
            bool inRun = false;
            for (int i = l; i <= r; ++i) {
                const bool open = !nrow[i] && same(i, ny);
                if (open && !inRun) stack.push_back({i, ny});
                inRun = open;
            }
        }
    }
    // 外へ広げる (8 方向に 1 ピクセルずつ)。
    for (int step = 0; step < expand && !box.Empty(); ++step) {
        const IRect grown = IRect{box.x0 - 1, box.y0 - 1, box.x1 + 1, box.y1 + 1}.Intersect(ref.Bounds());
        std::vector<uint8_t> next = mask;
        for (int py = grown.y0; py < grown.y1; ++py) {
            for (int px = grown.x0; px < grown.x1; ++px) {
                if (mask[static_cast<size_t>(py) * w + px]) continue;
                bool near = false;
                for (int dy = -1; dy <= 1 && !near; ++dy) {
                    for (int dx = -1; dx <= 1 && !near; ++dx) {
                        const int qx = px + dx, qy = py + dy;
                        near = qx >= 0 && qy >= 0 && qx < w && qy < h && mask[static_cast<size_t>(qy) * w + qx];
                    }
                }
                if (near) next[static_cast<size_t>(py) * w + px] = 255;
            }
        }
        mask = std::move(next);
        box = grown;
    }
    if (bounds) *bounds = box;
    return mask;
}

// --- タイル ---

size_t TileEdit::Bytes() const {
    size_t n = 0;
    for (const auto& t : tiles) n += t.before.size() + t.after.size();
    return n;
}

void TileEdit::Apply(Raster& r, bool after) const {
    for (const auto& t : tiles) {
        const IRect tr = TileRect(t.tx, t.ty, r.Width(), r.Height());
        const std::vector<uint8_t>& src = after ? t.after : t.before;
        const size_t rowBytes = static_cast<size_t>(tr.Width()) * 4;
        if (src.size() != rowBytes * tr.Height()) continue;  // (大きさの違う絵: 当てない)
        for (int y = tr.y0; y < tr.y1; ++y) {
            std::memcpy(r.Row(y) + static_cast<size_t>(tr.x0) * 4, src.data() + (y - tr.y0) * rowBytes, rowBytes);
        }
    }
}

IRect TileEdit::Bounds() const {
    IRect b;
    for (const auto& t : tiles) b = b.Union({t.tx * kTile, t.ty * kTile, (t.tx + 1) * kTile, (t.ty + 1) * kTile});
    return b;
}

namespace {
std::vector<uint8_t> CopyTile(const Raster& raster, const IRect& tr) {
    const size_t rowBytes = static_cast<size_t>(tr.Width()) * 4;
    std::vector<uint8_t> out(rowBytes * tr.Height());
    for (int y = tr.y0; y < tr.y1; ++y) std::memcpy(out.data() + (y - tr.y0) * rowBytes, raster.Row(y) + static_cast<size_t>(tr.x0) * 4, rowBytes);
    return out;
}
}  // namespace

std::vector<TileEdit::Tile> SnapshotTiles(const Raster& raster, IRect r) {
    r = r.Intersect(raster.Bounds());
    std::vector<TileEdit::Tile> out;
    if (r.Empty()) return out;
    for (int ty = r.y0 / kTile; ty <= (r.y1 - 1) / kTile; ++ty) {
        for (int tx = r.x0 / kTile; tx <= (r.x1 - 1) / kTile; ++tx) {
            out.push_back({tx, ty, CopyTile(raster, TileRect(tx, ty, raster.Width(), raster.Height())), {}});
        }
    }
    return out;
}

TileEdit FinishTiles(const Raster& raster, std::vector<TileEdit::Tile> before) {
    TileEdit edit;
    for (auto& t : before) {
        t.after = CopyTile(raster, TileRect(t.tx, t.ty, raster.Width(), raster.Height()));
        if (t.after != t.before) edit.tiles.push_back(std::move(t));
    }
    std::sort(edit.tiles.begin(), edit.tiles.end(), [](const auto& a, const auto& b) { return a.ty != b.ty ? a.ty < b.ty : a.tx < b.tx; });
    return edit;
}

// --- マスクを通して描く ---

void MaskedPaint::Begin(Raster* target, Paint paint) {
    target_ = target;
    paint_ = paint;
    paint_.opacity = std::clamp(paint_.opacity, 0.f, 1.f);
    paint_.flow = std::clamp(paint_.flow, 0.f, 1.f);
    tiles_.clear();
    dirty_ = {};
    tilesX_ = target ? (target->Width() + kTile - 1) / kTile : 0;
}

MaskedPaint::Tile& MaskedPaint::TileAt(int tx, int ty) {
    auto [it, made] = tiles_.try_emplace(ty * tilesX_ + tx);
    if (made) {
        const IRect tr = TileRect(tx, ty, target_->Width(), target_->Height());
        it->second.before = CopyTile(*target_, tr);
        it->second.mask.assign(static_cast<size_t>(tr.Width()) * tr.Height(), 0);
    }
    return it->second;
}

template <class F>
void MaskedPaint::CoverRect(IRect r, F coverage, float flow) {
    if (!target_) return;
    r = r.Intersect(target_->Bounds());
    if (r.Empty()) return;
    for (int ty = r.y0 / kTile; ty <= (r.y1 - 1) / kTile; ++ty) {
        for (int tx = r.x0 / kTile; tx <= (r.x1 - 1) / kTile; ++tx) {
            const IRect tr = TileRect(tx, ty, target_->Width(), target_->Height());
            const IRect part = tr.Intersect(r);
            if (part.Empty()) continue;
            Tile* tile = nullptr;
            for (int y = part.y0; y < part.y1; ++y) {
                for (int x = part.x0; x < part.x1; ++x) {
                    const float c = coverage(x, y);
                    if (c <= 0) continue;
                    if (!tile) tile = &TileAt(tx, ty);
                    uint8_t& m = tile->mask[static_cast<size_t>(y - tr.y0) * tr.Width() + (x - tr.x0)];
                    const uint8_t to = ToByte(std::min(c, 1.f) * 255.f);
                    if (flow >= 1.f) {
                        m = std::max(m, to);
                    } else if (to > m) {
                        // 近づける。8 ビットの丸めで止まらないように、少なくとも 1 は進める。
                        const int step = std::max(1, static_cast<int>(std::lround((to - m) * flow)));
                        m = static_cast<uint8_t>(std::min<int>(to, m + step));
                    }
                }
            }
        }
    }
    // 縁を濃く: マスクが変わると、wetEdgeWidth 離れた所の濃さも変わる。
    if (paint_.wetEdge > 0.f) {
        const int k = std::max(paint_.wetEdgeWidth, 1);
        r = {r.x0 - k, r.y0 - k, r.x1 + k, r.y1 + k};
    }
    Recomposite(r);
}

float WetEdgeFactor(float m, float nearMin, float wet) {
    if (m <= 0.f || wet <= 0.f) return 1.f;
    const float edge = std::clamp(1.f - nearMin / m, 0.f, 1.f);  // 1: 縁 (近くでマスクが下がる)・0: 線の中
    return 1.f - 0.7f * std::clamp(wet, 0.f, 1.f) * (1.f - edge);
}

void MaskedPaint::Recomposite(IRect r) {
    r = r.Intersect(target_->Bounds());
    if (r.Empty()) return;
    const int clipW = target_->Width();
    const std::vector<uint8_t>* clip =
        paint_.clip && paint_.clip->size() == static_cast<size_t>(clipW) * target_->Height() ? paint_.clip : nullptr;
    // 縁を濃く: まわり (wetEdgeWidth と その半分の所の 8 方向) のマスクの一番小さい値。タイルをまたぐので引き直す
    // (前に引いたタイルを覚えて、たいていは同じタイル)。
    const bool wet = paint_.wetEdge > 0.f;
    const int wk = std::max(paint_.wetEdgeWidth, 1);
    int cachedKey = -1;
    const Tile* cached = nullptr;
    auto maskAt = [&](int x, int y) -> float {
        if (x < 0 || y < 0 || x >= target_->Width() || y >= target_->Height()) return 0.f;
        const int tx = x / kTile, ty = y / kTile, key = ty * tilesX_ + tx;
        if (key != cachedKey) {
            cachedKey = key;
            auto f = tiles_.find(key);
            cached = f == tiles_.end() ? nullptr : &f->second;
        }
        if (!cached) return 0.f;
        const IRect tr = TileRect(tx, ty, target_->Width(), target_->Height());
        return cached->mask[static_cast<size_t>(y - tr.y0) * tr.Width() + (x - tr.x0)] / 255.f;
    };
    auto nearMin = [&](int x, int y) {
        float lo = 1.f;
        for (const int d : {wk, std::max(wk / 2, 1)}) {
            const int e = std::max(1, static_cast<int>(std::lround(d * 0.7071f)));
            const int off[8][2] = {{d, 0}, {-d, 0}, {0, d}, {0, -d}, {e, e}, {-e, e}, {e, -e}, {-e, -e}};
            for (const auto& o : off) lo = std::min(lo, maskAt(x + o[0], y + o[1]));
        }
        return lo;
    };
    for (int ty = r.y0 / kTile; ty <= (r.y1 - 1) / kTile; ++ty) {
        for (int tx = r.x0 / kTile; tx <= (r.x1 - 1) / kTile; ++tx) {
            auto it = tiles_.find(ty * tilesX_ + tx);
            if (it == tiles_.end()) continue;
            const IRect tr = TileRect(tx, ty, target_->Width(), target_->Height());
            const IRect part = tr.Intersect(r);
            const Tile& tile = it->second;
            for (int y = part.y0; y < part.y1; ++y) {
                uint8_t* d = target_->Row(y) + static_cast<size_t>(part.x0) * 4;
                const size_t base = static_cast<size_t>(y - tr.y0) * tr.Width();
                for (int x = part.x0; x < part.x1; ++x, d += 4) {
                    const size_t i = base + (x - tr.x0);
                    const uint8_t* b = tile.before.data() + i * 4;
                    float m = tile.mask[i] / 255.f;
                    if (wet && m > 0.f) m *= WetEdgeFactor(m, nearMin(x, y), paint_.wetEdge);
                    m *= paint_.opacity;
                    if (clip) m *= (*clip)[static_cast<size_t>(y) * clipW + x] / 255.f;
                    const Rgba8 o = PaintPixel({b[0], b[1], b[2], b[3]}, m, paint_);
                    d[0] = o.r, d[1] = o.g, d[2] = o.b, d[3] = o.a;
                }
            }
        }
    }
    dirty_ = dirty_.Union(r);
}

void MaskedPaint::Dab(float cx, float cy, float radius, float hardness, float strength) {
    radius = std::max(radius, 0.5f);
    strength = std::clamp(strength, 0.f, 1.f);
    if (strength <= 0) return;
    const float soft = std::max(1.f, radius * (1.f - std::clamp(hardness, 0.f, 1.f)));
    const float reach = radius + 0.5f;
    const IRect r{static_cast<int>(std::floor(cx - reach)), static_cast<int>(std::floor(cy - reach)),
                  static_cast<int>(std::ceil(cx + reach)) + 1, static_cast<int>(std::ceil(cy + reach)) + 1};
    CoverRect(r, [&](int x, int y) {
        const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
        const float d = std::sqrt(dx * dx + dy * dy);
        return std::clamp((reach - d) / soft, 0.f, 1.f) * strength;
    }, paint_.flow);
}

int BristleCount(float radius) { return std::clamp(static_cast<int>(radius * 0.8f), 4, 48); }

namespace {
// 筋 1 本が抜けるか (0..1 の数。同じ筋・同じ seed は同じ数)。
float BristleHash(int index, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(index) * 0x9E3779B1u ^ (seed * 0x85EBCA77u + 0x165667B1u);
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return static_cast<float>(h >> 8) / static_cast<float>(1u << 24);
}
}  // namespace

DabShape::DabShape(const DabForm& f) : f_(f) {
    const float roundness = std::clamp(f.roundness, 0.05f, 1.f);
    a_ = std::max(f.radius, 0.5f);         // 長い方
    b_ = std::max(a_ * roundness, 0.5f);   // 短い方
    strength_ = std::clamp(f.strength, 0.f, 1.f);
    soft_ = std::max(1.f, b_ * (1.f - std::clamp(f.hardness, 0.f, 1.f)));
    ca_ = std::cos(f.angle), sa_ = std::sin(f.angle);
    dry_ = std::clamp(f.dry, 0.f, 1.f);
    bristles_ = BristleCount(a_);
    plain_ = roundness >= 0.999f && dry_ <= 0.f && (f.grain == GrainKind::None || f.grainAmount <= 0.f);
}

IRect DabShape::Bounds() const {
    const float reach = a_ + 0.5f;
    return {static_cast<int>(std::floor(f_.x - reach)), static_cast<int>(std::floor(f_.y - reach)), static_cast<int>(std::ceil(f_.x + reach)) + 1,
            static_cast<int>(std::ceil(f_.y + reach)) + 1};
}

float DabShape::operator()(int x, int y) const {
    if (strength_ <= 0.f) return 0.f;
    const float dx = x + 0.5f - f_.x, dy = y + 0.5f - f_.y;
    float edge;  // 縁までの距離 (ピクセル。中が負)
    if (b_ >= a_ - 1e-4f) {
        edge = std::sqrt(dx * dx + dy * dy) - a_;
    } else {
        // 楕円: k = 1 が縁。距離は k の勾配で割った近い値 (縁の近くでほぼ正しい: 縁のにじみに使う)。
        const float u = dx * ca_ + dy * sa_, v = -dx * sa_ + dy * ca_;
        const float k = std::sqrt((u / a_) * (u / a_) + (v / b_) * (v / b_));
        if (k < 1e-6f) {
            edge = -b_;
        } else {
            const float g = std::sqrt((u / (a_ * a_)) * (u / (a_ * a_)) + (v / (b_ * b_)) * (v / (b_ * b_))) / k;
            edge = (k - 1.f) / std::max(g, 1e-6f);
        }
    }
    float c = std::clamp((0.5f - edge) / soft_, 0.f, 1.f) * strength_;
    if (dry_ > 0.f && c > 0.f) {
        const float across = (-dx * f_.dirY + dy * f_.dirX) / a_;  // 線の真ん中からの横の位置 (-1..1)
        const int index = static_cast<int>(std::floor((std::clamp(across, -1.f, 0.9999f) + 1.f) * 0.5f * bristles_));
        if (BristleHash(index, f_.seed) < dry_) c = 0.f;
    }
    if (c > 0.f && f_.grain != GrainKind::None && f_.grainAmount > 0.f) {
        c = GrainCoverage(c, GrainAt(f_.grain, x + 0.5f, y + 0.5f, f_.grainScale), f_.grainAmount);
    }
    return c;
}

void MaskedPaint::ShapedDab(const DabForm& f) {
    const DabShape shape(f);
    if (shape.Plain()) {
        Dab(f.x, f.y, f.radius, f.hardness, f.strength);
        return;
    }
    if (f.strength <= 0.f) return;
    CoverRect(shape.Bounds(), shape, paint_.flow);
}

Rgba8 MixColor(Rgba8 a, Rgba8 b, float t) {
    t = std::clamp(t, 0.f, 1.f);
    if (t <= 0.f) return a;
    if (t >= 1.f) return b;
    const float aa = a.a / 255.f, ba = b.a / 255.f;
    const float oa = aa + (ba - aa) * t;
    if (oa <= 1e-6f) return {};
    auto ch = [&](uint8_t x, uint8_t y) { return ToByte((x * aa + (y * ba - x * aa) * t) / oa); };
    return {ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), ToByte(oa * 255.f)};
}

void MaskedPaint::MixDab(const DabForm& f, MixState& s) {
    if (!target_) return;
    const DabShape shape(f);
    const IRect r = shape.Bounds().Intersect(target_->Bounds());
    const float dx = s.started ? f.x - s.lastX : 0.f, dy = s.started ? f.y - s.lastY : 0.f;
    const bool first = !s.started;
    s.started = true;
    s.lastX = f.x, s.lastY = f.y;
    if (r.Empty() || f.strength <= 0.f) return;
    // 読む所 (書く前の絵を写して読む: 書いた色をすぐ読まないように)。指先は前の所、ぼかしはまわりも。
    const int blurK = s.mode == MixMode::Blur ? std::max(1, static_cast<int>(std::lround(std::max(f.radius, 0.5f) * 0.25f))) : 0;
    IRect read = r;
    if (s.mode == MixMode::Smudge) {
        const IRect from{static_cast<int>(std::floor(r.x0 - dx)) - 1, static_cast<int>(std::floor(r.y0 - dy)) - 1, static_cast<int>(std::ceil(r.x1 - dx)) + 1,
                         static_cast<int>(std::ceil(r.y1 - dy)) + 1};
        read = read.Union(from);
    }
    read = IRect{read.x0 - blurK, read.y0 - blurK, read.x1 + blurK, read.y1 + blurK}.Intersect(target_->Bounds());
    const int rw = read.Width(), rh = read.Height();
    std::vector<float> src(static_cast<size_t>(rw) * rh * 4);  // 乗算済み (0..255)
    for (int y = read.y0; y < read.y1; ++y) {
        const uint8_t* p = target_->Row(y) + static_cast<size_t>(read.x0) * 4;
        float* q = src.data() + static_cast<size_t>(y - read.y0) * rw * 4;
        for (int x = 0; x < rw; ++x, p += 4, q += 4) {
            const float a = p[3] / 255.f;
            q[0] = p[0] * a, q[1] = p[1] * a, q[2] = p[2] * a, q[3] = static_cast<float>(p[3]);
        }
    }
    auto px = [&](int x, int y) -> const float* {  // 読む所の中だけ (外は透明)
        static constexpr float kZero[4] = {};
        if (x < read.x0 || y < read.y0 || x >= read.x1 || y >= read.y1) return kZero;
        return src.data() + (static_cast<size_t>(y - read.y0) * rw + (x - read.x0)) * 4;
    };
    // 筆の下の色の平均 (濃さで重みをつける。乗算済み)・下の色の濃さ (透明が多いほど小さい)。
    float avg[4] = {}, wsum = 0.f;
    if (s.mode == MixMode::Blend || s.mode == MixMode::Pickup) {
        for (int y = r.y0; y < r.y1; ++y) {
            for (int x = r.x0; x < r.x1; ++x) {
                const float c = shape(x, y);
                if (c <= 0.f) continue;
                const float* p = px(x, y);
                for (int i = 0; i < 4; ++i) avg[i] += p[i] * c;
                wsum += c;
            }
        }
        if (wsum > 0.f) {
            for (float& v : avg) v /= wsum;
        }
    }
    if (s.mode == MixMode::Pickup) {
        if (first) {
            const float a = paint_.color.a / 255.f;
            s.load[0] = paint_.color.r * a, s.load[1] = paint_.color.g * a, s.load[2] = paint_.color.b * a, s.load[3] = paint_.color.a;
        }
    } else if (s.mode == MixMode::Blend) {
        for (int i = 0; i < 4; ++i) s.load[i] = first ? avg[i] : s.load[i] + (avg[i] - s.load[i]) * 0.5f;
    }
    // ぼかし: まわり (2k+1 の四角) の平均を、和の表 (summed-area table) で。
    std::vector<double> sat;
    if (blurK > 0) {
        sat.assign(static_cast<size_t>(rw + 1) * (rh + 1) * 4, 0.0);
        for (int y = 0; y < rh; ++y) {
            for (int x = 0; x < rw; ++x) {
                for (int i = 0; i < 4; ++i) {
                    const size_t at = (static_cast<size_t>(y + 1) * (rw + 1) + (x + 1)) * 4 + i;
                    sat[at] = src[(static_cast<size_t>(y) * rw + x) * 4 + i] + sat[at - 4] + sat[at - static_cast<size_t>(rw + 1) * 4] -
                              sat[at - static_cast<size_t>(rw + 1) * 4 - 4];
                }
            }
        }
    }
    // 書く前に、触るタイルの「描く前」を持っておく (Undo・Reset)。
    for (int ty = r.y0 / kTile; ty <= (r.y1 - 1) / kTile; ++ty) {
        for (int tx = r.x0 / kTile; tx <= (r.x1 - 1) / kTile; ++tx) (void)TileAt(tx, ty);
    }
    const int clipW = target_->Width();
    const std::vector<uint8_t>* clip =
        paint_.clip && paint_.clip->size() == static_cast<size_t>(clipW) * target_->Height() ? paint_.clip : nullptr;
    const float amount = std::clamp(s.amount, 0.f, 1.f);
    for (int y = r.y0; y < r.y1; ++y) {
        uint8_t* d = target_->Row(y) + static_cast<size_t>(r.x0) * 4;
        for (int x = r.x0; x < r.x1; ++x, d += 4) {
            float w = shape(x, y) * amount;
            if (clip) w *= (*clip)[static_cast<size_t>(y) * clipW + x] / 255.f;
            if (w <= 0.f) continue;
            const float* cur = px(x, y);
            float to[4];
            switch (s.mode) {
                case MixMode::Smudge: {
                    // 前の 1 押しの所 (動いた分だけ戻った所) の色を、なめらかに (双線形で) 読む。
                    const float sx = x + 0.5f - dx - 0.5f, sy = y + 0.5f - dy - 0.5f;
                    const int x0 = static_cast<int>(std::floor(sx)), y0 = static_cast<int>(std::floor(sy));
                    const float fx = sx - x0, fy = sy - y0;
                    const float *p00 = px(x0, y0), *p10 = px(x0 + 1, y0), *p01 = px(x0, y0 + 1), *p11 = px(x0 + 1, y0 + 1);
                    for (int i = 0; i < 4; ++i) {
                        to[i] = (p00[i] * (1 - fx) + p10[i] * fx) * (1 - fy) + (p01[i] * (1 - fx) + p11[i] * fx) * fy;
                    }
                    break;
                }
                case MixMode::Blur: {
                    const int lx = std::max(x - blurK, read.x0) - read.x0, hx = std::min(x + blurK + 1, read.x1) - read.x0;
                    const int ly = std::max(y - blurK, read.y0) - read.y0, hy = std::min(y + blurK + 1, read.y1) - read.y0;
                    const double n = static_cast<double>(hx - lx) * (hy - ly);
                    auto at = [&](int ax, int ay, int i) { return sat[(static_cast<size_t>(ay) * (rw + 1) + ax) * 4 + i]; };
                    for (int i = 0; i < 4; ++i) to[i] = static_cast<float>((at(hx, hy, i) - at(lx, hy, i) - at(hx, ly, i) + at(lx, ly, i)) / n);
                    break;
                }
                case MixMode::Blend:
                case MixMode::Pickup:
                    for (int i = 0; i < 4; ++i) to[i] = s.load[i];
                    break;
            }
            float o[4];
            for (int i = 0; i < 4; ++i) o[i] = cur[i] + (to[i] - cur[i]) * std::min(w, 1.f);
            if (paint_.lockAlpha) {
                // 透明度はそのまま、色だけ。
                if (o[3] > 0.5f && cur[3] > 0.f) {
                    d[0] = ToByte(o[0] * 255.f / o[3]), d[1] = ToByte(o[1] * 255.f / o[3]), d[2] = ToByte(o[2] * 255.f / o[3]);
                }
                continue;
            }
            d[3] = ToByte(o[3]);
            if (o[3] > 0.5f) d[0] = ToByte(o[0] * 255.f / o[3]), d[1] = ToByte(o[1] * 255.f / o[3]), d[2] = ToByte(o[2] * 255.f / o[3]);
        }
    }
    // 厚塗り: 塗ったあと、筆の絵の具を下の色へ寄せる (下が透明な所からは拾わない: 色の付いた所の割合で)。
    if (s.mode == MixMode::Pickup && s.pickup > 0.f && avg[3] > 0.5f) {
        const float cover = std::clamp(avg[3] / 255.f, 0.f, 1.f);
        const float k = std::clamp(s.pickup, 0.f, 1.f) * cover;
        const float la = std::max(s.load[3], 1.f);
        for (int i = 0; i < 3; ++i) {
            const float fromStraight = s.load[i] / la * 255.f, underStraight = avg[i] / avg[3] * 255.f;
            s.load[i] = (fromStraight + (underStraight - fromStraight) * k) * la / 255.f;
        }
    }
    dirty_ = dirty_.Union(r);
}

Raster ShrinkToFit(const Raster& src, int maxSide) {
    maxSide = std::max(maxSide, 1);
    const int sw = src.Width(), sh = src.Height();
    if (src.Empty() || std::max(sw, sh) <= maxSide) return src;
    const float k = static_cast<float>(maxSide) / static_cast<float>(std::max(sw, sh));
    const int dw = std::max(1, static_cast<int>(std::lround(sw * k))), dh = std::max(1, static_cast<int>(std::lround(sh * k)));
    Raster out(dw, dh);
    const float fx = static_cast<float>(sw) / dw, fy = static_cast<float>(sh) / dh;
    for (int y = 0; y < dh; ++y) {
        const float y0 = y * fy, y1 = (y + 1) * fy;
        for (int x = 0; x < dw; ++x) {
            const float x0 = x * fx, x1 = (x + 1) * fx;
            // 元のピクセルのうち、この四角にかかる面積で重みをつけた平均 (乗算済み)。
            float acc[4] = {}, area = 0;
            for (int sy = static_cast<int>(y0); sy < std::min(sh, static_cast<int>(std::ceil(y1))); ++sy) {
                const float wy = std::min(y1, sy + 1.f) - std::max(y0, static_cast<float>(sy));
                if (wy <= 0) continue;
                for (int sx = static_cast<int>(x0); sx < std::min(sw, static_cast<int>(std::ceil(x1))); ++sx) {
                    const float wx = std::min(x1, sx + 1.f) - std::max(x0, static_cast<float>(sx));
                    if (wx <= 0) continue;
                    const Rgba8 p = src.At(sx, sy);
                    const float w = wx * wy, a = p.a / 255.f * w;
                    acc[0] += p.r * a, acc[1] += p.g * a, acc[2] += p.b * a, acc[3] += a;
                    area += w;
                }
            }
            if (acc[3] <= 1e-6f || area <= 0) continue;
            out.Set(x, y, {ToByte(acc[0] / acc[3]), ToByte(acc[1] / acc[3]), ToByte(acc[2] / acc[3]), ToByte(acc[3] / area * 255.f)});
        }
    }
    return out;
}

void MaskedPaint::StampImage(const Raster& image, const StampForm& f, bool imageColor) {
    if (!target_ || image.Empty() || f.strength <= 0.f || f.size <= 0.f) return;
    const float scale = f.size / static_cast<float>(std::max(image.Width(), image.Height()));  // 絵の 1 ピクセル = scale ピクセル
    const float reach = 0.5f * f.size * 1.4143f + 1.f;  // (回しても入る)
    const IRect r = IRect{static_cast<int>(std::floor(f.x - reach)), static_cast<int>(std::floor(f.y - reach)), static_cast<int>(std::ceil(f.x + reach)) + 1,
                          static_cast<int>(std::ceil(f.y + reach)) + 1}
                        .Intersect(target_->Bounds());
    if (r.Empty()) return;
    for (int ty = r.y0 / kTile; ty <= (r.y1 - 1) / kTile; ++ty) {
        for (int tx = r.x0 / kTile; tx <= (r.x1 - 1) / kTile; ++tx) (void)TileAt(tx, ty);
    }
    const int clipW = target_->Width();
    const std::vector<uint8_t>* clip =
        paint_.clip && paint_.clip->size() == static_cast<size_t>(clipW) * target_->Height() ? paint_.clip : nullptr;
    const float ca = std::cos(f.angle), sa = std::sin(f.angle);
    const float cx = image.Width() * 0.5f, cy = image.Height() * 0.5f;
    const float k = std::clamp(f.strength, 0.f, 1.f) * paint_.opacity;
    const float light = std::max(f.light, 0.f);
    for (int y = r.y0; y < r.y1; ++y) {
        uint8_t* d = target_->Row(y) + static_cast<size_t>(r.x0) * 4;
        for (int x = r.x0; x < r.x1; ++x, d += 4) {
            // 絵の中の点 (回す前に戻して、縮めた分を割る)。
            const float dx = x + 0.5f - f.x, dy = y + 0.5f - f.y;
            const float u = (dx * ca + dy * sa) / scale + cx, v = (-dx * sa + dy * ca) / scale + cy;
            if (u < -1.f || v < -1.f || u > image.Width() + 1.f || v > image.Height() + 1.f) continue;
            const Rgba8 s = SampleBilinear(image, u, v);
            float a = s.a / 255.f * k;
            if (clip) a *= (*clip)[static_cast<size_t>(y) * clipW + x] / 255.f;
            if (a <= 0.f) continue;
            const Rgba8 b{d[0], d[1], d[2], d[3]};
            Rgba8 o;
            if (paint_.erase) {
                o = b;
                o.a = ToByte(b.a * (1.f - a));
            } else {
                Rgba8 c = imageColor ? Rgba8{ToByte(s.r * light), ToByte(s.g * light), ToByte(s.b * light), 255} : Rgba8{f.tint.r, f.tint.g, f.tint.b, 255};
                if (!imageColor) a *= f.tint.a / 255.f;
                o = paint_.lockAlpha ? Rgba8{ToByte(b.r + (c.r - b.r) * a), ToByte(b.g + (c.g - b.g) * a), ToByte(b.b + (c.b - b.b) * a), b.a} : Over(b, c, a);
            }
            d[0] = o.r, d[1] = o.g, d[2] = o.b, d[3] = o.a;
        }
    }
    dirty_ = dirty_.Union(r);
}

void MaskedPaint::FillRect(float x0, float y0, float x1, float y1) {
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    const IRect r{static_cast<int>(std::floor(x0)), static_cast<int>(std::floor(y0)), static_cast<int>(std::ceil(x1)), static_cast<int>(std::ceil(y1))};
    CoverRect(r, [&](int x, int y) {
        const float ox = std::clamp(std::min(x + 1.f, x1) - std::max(static_cast<float>(x), x0), 0.f, 1.f);
        const float oy = std::clamp(std::min(y + 1.f, y1) - std::max(static_cast<float>(y), y0), 0.f, 1.f);
        return ox * oy;
    });
}

void MaskedPaint::FillEllipse(float cx, float cy, float rx, float ry) {
    rx = std::max(std::abs(rx), 0.5f);
    ry = std::max(std::abs(ry), 0.5f);
    const IRect r{static_cast<int>(std::floor(cx - rx)), static_cast<int>(std::floor(cy - ry)), static_cast<int>(std::ceil(cx + rx)) + 1,
                  static_cast<int>(std::ceil(cy + ry)) + 1};
    CoverRect(r, [&](int x, int y) {
        // 4 x 4 の点のうち楕円の中にある数。
        int in = 0;
        for (int sy = 0; sy < 4; ++sy) {
            for (int sx = 0; sx < 4; ++sx) {
                const float u = (x + (sx + 0.5f) / 4.f - cx) / rx, v = (y + (sy + 0.5f) / 4.f - cy) / ry;
                in += u * u + v * v <= 1.f;
            }
        }
        return in / 16.f;
    });
}

void MaskedPaint::FillPolygon(const std::vector<float>& xy) {
    const size_t n = xy.size() / 2;
    if (n < 3) return;
    float l = xy[0], r = xy[0], t = xy[1], b = xy[1];
    for (size_t i = 0; i < n; ++i) {
        l = std::min(l, xy[2 * i]), r = std::max(r, xy[2 * i]);
        t = std::min(t, xy[2 * i + 1]), b = std::max(b, xy[2 * i + 1]);
    }
    const IRect box{static_cast<int>(std::floor(l)), static_cast<int>(std::floor(t)), static_cast<int>(std::ceil(r)) + 1, static_cast<int>(std::ceil(b)) + 1};
    CoverRect(box, [&](int x, int y) { return PolygonPixelCoverage(xy, x, y); });
}

float PolygonPixelCoverage(std::span<const float> xy, int x, int y) {
    const size_t n = xy.size() / 2;
    if (n < 3) return 0;
    auto inside = [&](float px, float py) {
        bool in = false;
        for (size_t i = 0, j = n - 1; i < n; j = i++) {
            const float xi = xy[2 * i], yi = xy[2 * i + 1], xj = xy[2 * j], yj = xy[2 * j + 1];
            if ((yi > py) != (yj > py) && px < (xj - xi) * (py - yi) / (yj - yi) + xi) in = !in;
        }
        return in;
    };
    int in = 0;
    for (int sy = 0; sy < 4; ++sy) {
        for (int sx = 0; sx < 4; ++sx) in += inside(x + (sx + 0.5f) / 4.f, y + (sy + 0.5f) / 4.f);
    }
    return in / 16.f;
}

void MaskedPaint::CoverMask(const std::vector<uint8_t>& mask, IRect bounds) {
    if (!target_ || mask.size() != static_cast<size_t>(target_->Width()) * target_->Height()) return;
    const int w = target_->Width();
    CoverRect(bounds, [&](int x, int y) { return mask[static_cast<size_t>(y) * w + x] / 255.f; });
}

void MaskedPaint::Reset() {
    if (!target_) return;
    for (auto& [key, tile] : tiles_) {
        const int tx = key % tilesX_, ty = key / tilesX_;
        const IRect tr = TileRect(tx, ty, target_->Width(), target_->Height());
        const size_t rowBytes = static_cast<size_t>(tr.Width()) * 4;
        for (int y = tr.y0; y < tr.y1; ++y) std::memcpy(target_->Row(y) + static_cast<size_t>(tr.x0) * 4, tile.before.data() + (y - tr.y0) * rowBytes, rowBytes);
        std::fill(tile.mask.begin(), tile.mask.end(), uint8_t{0});
        dirty_ = dirty_.Union(tr);
    }
}

IRect MaskedPaint::TakeDirty() {
    const IRect d = dirty_;
    dirty_ = {};
    return d;
}

TileEdit MaskedPaint::End() {
    TileEdit edit;
    if (!target_) return edit;
    for (auto& [key, tile] : tiles_) {
        const int tx = key % tilesX_, ty = key / tilesX_;
        std::vector<uint8_t> after = CopyTile(*target_, TileRect(tx, ty, target_->Width(), target_->Height()));
        if (after != tile.before) edit.tiles.push_back({tx, ty, std::move(tile.before), std::move(after)});
    }
    std::sort(edit.tiles.begin(), edit.tiles.end(), [](const auto& a, const auto& b) { return a.ty != b.ty ? a.ty < b.ty : a.tx < b.tx; });
    target_ = nullptr;
    tiles_.clear();
    return edit;
}

void MaskedPaint::Cancel() {
    Reset();
    target_ = nullptr;
    tiles_.clear();
}

}  // namespace rm::paint
