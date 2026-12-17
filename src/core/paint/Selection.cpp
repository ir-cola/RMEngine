#include "core/paint/Selection.h"

#include <algorithm>
#include <cmath>

namespace rm::paint {

namespace {

bool AllZero(const std::vector<uint8_t>& v) {
    return std::all_of(v.begin(), v.end(), [](uint8_t a) { return a == 0; });
}

}  // namespace

uint8_t SelectionMask::At(int x, int y) const {
    if (v.empty() || x < 0 || y < 0 || x >= w || y >= h) return 0;
    return v[static_cast<size_t>(y) * w + x];
}

SelectionMask RectMask(int w, int h, float x0, float y0, float x1, float y1) {
    SelectionMask m;
    if (w <= 0 || h <= 0) return m;
    const int l = std::clamp(static_cast<int>(std::lround(std::min(x0, x1))), 0, w);
    const int r = std::clamp(static_cast<int>(std::lround(std::max(x0, x1))), 0, w);
    const int t = std::clamp(static_cast<int>(std::lround(std::min(y0, y1))), 0, h);
    const int b = std::clamp(static_cast<int>(std::lround(std::max(y0, y1))), 0, h);
    if (l >= r || t >= b) return m;
    m.w = w, m.h = h;
    m.v.assign(static_cast<size_t>(w) * h, 0);
    for (int y = t; y < b; ++y) std::fill_n(m.v.begin() + static_cast<ptrdiff_t>(y) * w + l, r - l, uint8_t{255});
    return m;
}

SelectionMask PolygonMask(int w, int h, std::span<const float> xy) {
    SelectionMask m;
    const size_t n = xy.size() / 2;
    if (w <= 0 || h <= 0 || n < 3) return m;
    float l = xy[0], r = xy[0], t = xy[1], b = xy[1];
    for (size_t i = 0; i < n; ++i) {
        l = std::min(l, xy[2 * i]), r = std::max(r, xy[2 * i]);
        t = std::min(t, xy[2 * i + 1]), b = std::max(b, xy[2 * i + 1]);
    }
    const IRect box = IRect{static_cast<int>(std::floor(l)), static_cast<int>(std::floor(t)), static_cast<int>(std::ceil(r)) + 1,
                            static_cast<int>(std::ceil(b)) + 1}
                          .Intersect({0, 0, w, h});
    if (box.Empty()) return m;
    m.w = w, m.h = h;
    m.v.assign(static_cast<size_t>(w) * h, 0);
    for (int y = box.y0; y < box.y1; ++y) {
        for (int x = box.x0; x < box.x1; ++x) {
            m.v[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(std::lround(PolygonPixelCoverage(xy, x, y) * 255.f));
        }
    }
    if (AllZero(m.v)) return {};
    return m;
}

SelectionMask AllMask(int w, int h) {
    SelectionMask m;
    if (w <= 0 || h <= 0) return m;
    m.w = w, m.h = h;
    m.v.assign(static_cast<size_t>(w) * h, 255);
    return m;
}

void Combine(SelectionMask& sel, const SelectionMask& shape, SelectOp op) {
    if (op == SelectOp::Replace) {
        sel = shape;
        if (!sel.Empty() && AllZero(sel.v)) sel = {};
        return;
    }
    if (shape.Empty()) return;
    if (sel.Empty()) {
        if (op == SelectOp::Add) sel = shape;
        return;
    }
    if (sel.w != shape.w || sel.h != shape.h) return;
    for (size_t i = 0; i < sel.v.size(); ++i) {
        if (op == SelectOp::Add) {
            sel.v[i] = std::max(sel.v[i], shape.v[i]);
        } else {
            sel.v[i] = static_cast<uint8_t>((sel.v[i] * (255 - shape.v[i]) + 127) / 255);
        }
    }
    if (AllZero(sel.v)) sel = {};
}

void InvertMask(SelectionMask& sel, int w, int h) {
    if (sel.Empty()) {
        sel = AllMask(w, h);
        return;
    }
    for (uint8_t& a : sel.v) a = static_cast<uint8_t>(255 - a);
    if (AllZero(sel.v)) sel = {};
}

IRect MaskBounds(const SelectionMask& sel) {
    if (sel.Empty()) return {};
    int l = sel.w, t = sel.h, r = 0, b = 0;
    for (int y = 0; y < sel.h; ++y) {
        const uint8_t* row = sel.v.data() + static_cast<size_t>(y) * sel.w;
        for (int x = 0; x < sel.w; ++x) {
            if (!row[x]) continue;
            l = std::min(l, x), r = std::max(r, x + 1);
            t = std::min(t, y), b = std::max(b, y + 1);
        }
    }
    return l < r ? IRect{l, t, r, b} : IRect{};
}

std::vector<float> MaskOutline(const SelectionMask& sel) {
    std::vector<float> out;
    if (sel.Empty()) return out;
    auto in = [&](int x, int y) { return sel.At(x, y) >= 128; };
    // 横の境目: ピクセルの上の辺 (y) で、上と下が違う所。続く所は 1 本に。
    for (int y = 0; y <= sel.h; ++y) {
        int start = -1;
        for (int x = 0; x <= sel.w; ++x) {
            const bool edge = x < sel.w && in(x, y - 1) != in(x, y);
            if (edge && start < 0) start = x;
            if (!edge && start >= 0) {
                out.insert(out.end(), {static_cast<float>(start), static_cast<float>(y), static_cast<float>(x), static_cast<float>(y)});
                start = -1;
            }
        }
    }
    // 縦の境目: ピクセルの左の辺 (x) で、左と右が違う所。
    for (int x = 0; x <= sel.w; ++x) {
        int start = -1;
        for (int y = 0; y <= sel.h; ++y) {
            const bool edge = y < sel.h && in(x - 1, y) != in(x, y);
            if (edge && start < 0) start = y;
            if (!edge && start >= 0) {
                out.insert(out.end(), {static_cast<float>(x), static_cast<float>(start), static_cast<float>(x), static_cast<float>(y)});
                start = -1;
            }
        }
    }
    return out;
}

namespace {

constexpr float kFar = 1e20f;

// 1 次元の距離変換 (f: 各点のコスト。d: 結果)。下の放物線の包絡線。
void Edt1D(const float* f, int n, float* d, std::vector<int>& v, std::vector<float>& z) {
    v.resize(static_cast<size_t>(n));
    z.resize(static_cast<size_t>(n) + 1);
    int k = 0;
    v[0] = 0;
    z[0] = -kFar, z[1] = kFar;
    for (int q = 1; q < n; ++q) {
        float s;
        for (;;) {
            const int p = v[static_cast<size_t>(k)];
            s = ((f[q] + static_cast<float>(q) * q) - (f[p] + static_cast<float>(p) * p)) / (2.f * static_cast<float>(q - p));
            if (s > z[static_cast<size_t>(k)] || k == 0) break;
            --k;
        }
        if (s <= z[static_cast<size_t>(k)]) {  // (k == 0 で抜けたが、より左に来る: 置き換える)
            v[0] = q;
            z[0] = -kFar, z[1] = kFar;
            continue;
        }
        ++k;
        v[static_cast<size_t>(k)] = q;
        z[static_cast<size_t>(k)] = s;
        z[static_cast<size_t>(k) + 1] = kFar;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[static_cast<size_t>(k) + 1] < static_cast<float>(q)) ++k;
        const int p = v[static_cast<size_t>(k)];
        d[q] = static_cast<float>(q - p) * static_cast<float>(q - p) + f[p];
    }
}

}  // namespace

std::vector<float> SquaredDistanceTo(int w, int h, const std::vector<uint8_t>& seed) {
    std::vector<float> g(static_cast<size_t>(w) * h, kFar);
    if (w <= 0 || h <= 0 || seed.size() != g.size()) return g;
    bool any = false;
    for (size_t i = 0; i < g.size(); ++i) {
        if (seed[i]) g[i] = 0, any = true;
    }
    if (!any) return g;
    std::vector<int> v;
    std::vector<float> z, f(static_cast<size_t>(std::max(w, h))), d(f.size());
    for (int x = 0; x < w; ++x) {  // 縦
        for (int y = 0; y < h; ++y) f[static_cast<size_t>(y)] = g[static_cast<size_t>(y) * w + x];
        Edt1D(f.data(), h, d.data(), v, z);
        for (int y = 0; y < h; ++y) g[static_cast<size_t>(y) * w + x] = d[static_cast<size_t>(y)];
    }
    for (int y = 0; y < h; ++y) {  // 横
        float* row = g.data() + static_cast<size_t>(y) * w;
        std::copy(row, row + w, f.begin());
        Edt1D(f.data(), w, d.data(), v, z);
        std::copy(d.begin(), d.begin() + w, row);
    }
    return g;
}

void GrowMask(SelectionMask& sel, int pixels) {
    if (sel.Empty() || pixels == 0) return;
    const bool grow = pixels > 0;
    const float r = static_cast<float>(std::abs(pixels));
    std::vector<uint8_t> seed(sel.v.size());
    for (size_t i = 0; i < seed.size(); ++i) seed[i] = (sel.v[i] >= 128) == grow;  // 広げる: 中から / 狭める: 外から
    const std::vector<float> d2 = SquaredDistanceTo(sel.w, sel.h, seed);
    for (size_t i = 0; i < sel.v.size(); ++i) {
        if (seed[i]) {
            if (grow) sel.v[i] = 255;  // (中はそのまま全部)
            else sel.v[i] = 0;
            continue;
        }
        const float d = std::sqrt(d2[i]);
        // 元の縁は seed との真ん中 (d - 0.5)。広げる: 縁から r 外まで / 狭める: 縁から r 内まで。ピクセルにかかる割合で。
        const float cover = grow ? std::clamp(r + 1.f - d, 0.f, 1.f) : std::clamp(d - r, 0.f, 1.f);
        const uint8_t a = static_cast<uint8_t>(std::lround(cover * 255.f));
        sel.v[i] = grow ? std::max(sel.v[i], a) : std::min(sel.v[i], a);
    }
    if (AllZero(sel.v)) sel = {};
}

void ClearInside(Raster& raster, const SelectionMask& sel, IRect r) {
    if (sel.Empty() || sel.w != raster.Width() || sel.h != raster.Height()) return;
    r = r.Intersect(raster.Bounds());
    for (int y = r.y0; y < r.y1; ++y) {
        uint8_t* d = raster.Row(y) + static_cast<size_t>(r.x0) * 4;
        const uint8_t* m = sel.v.data() + static_cast<size_t>(y) * sel.w + r.x0;
        for (int x = r.x0; x < r.x1; ++x, d += 4, ++m) {
            if (*m) d[3] = static_cast<uint8_t>((d[3] * (255 - *m) + 127) / 255);
        }
    }
}

}  // namespace rm::paint
