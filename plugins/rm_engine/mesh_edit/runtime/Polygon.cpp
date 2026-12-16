#include "rm_engine/mesh_edit/runtime/Polygon.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rm::mesh_edit {

namespace {

// (b - a) x (c - a): 左に曲がる (反時計回り) なら +。
float Cross(Vec2 a, Vec2 b, Vec2 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }
bool Same(Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; }
float Dist2(Vec2 a, Vec2 b) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y); }

// 三角形 abc (反時計回り) の中か辺の上。
bool InTriangle(Vec2 p, Vec2 a, Vec2 b, Vec2 c) { return Cross(a, b, p) >= 0 && Cross(b, c, p) >= 0 && Cross(c, a, p) >= 0; }

// 線分 ab と cd が、端どうしでなく交わる。
bool Crosses(Vec2 a, Vec2 b, Vec2 c, Vec2 d) {
    const float d1 = Cross(a, b, c), d2 = Cross(a, b, d), d3 = Cross(c, d, a), d4 = Cross(c, d, b);
    return ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0));
}

// 点が輪の中か (偶奇)。
bool InLoop(Vec2 p, const std::vector<uint32_t>& loop, const std::vector<Vec2>& pts) {
    bool in = false;
    for (size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
        const Vec2 a = pts[loop[i]], b = pts[loop[j]];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

float AreaOf(const std::vector<uint32_t>& loop, const std::vector<Vec2>& pts) {
    double a = 0;
    for (size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
        a += static_cast<double>(pts[loop[j]].x) * pts[loop[i]].y - static_cast<double>(pts[loop[i]].x) * pts[loop[j]].y;
    }
    return static_cast<float>(a * 0.5);
}

// `ring` の点 p (prev a・next b) から見て、m の向きが輪の内側か (反時計回りの輪: 内側は左)。
bool InCone(Vec2 a, Vec2 p, Vec2 b, Vec2 m) {
    if (Cross(a, p, b) >= 0) return Cross(a, p, m) > 0 && Cross(p, b, m) > 0;
    return Cross(a, p, m) > 0 || Cross(p, b, m) > 0;
}

// 穴 `hole` (時計回り) を外の輪 `ring` に橋でつなぐ。`others`: まだつないでいない同じ外の輪の穴 (橋が横切らないように)。
void Bridge(std::vector<uint32_t>& ring, const std::vector<uint32_t>& hole, const std::vector<const std::vector<uint32_t>*>& others,
            const std::vector<Vec2>& pts) {
    size_t mi = 0;
    for (size_t i = 1; i < hole.size(); ++i) {
        const Vec2 a = pts[hole[i]], b = pts[hole[mi]];
        if (a.x > b.x || (a.x == b.x && a.y < b.y)) mi = i;
    }
    const Vec2 m = pts[hole[mi]];
    std::vector<size_t> order(ring.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t x, size_t y) { return Dist2(pts[ring[x]], m) < Dist2(pts[ring[y]], m); });
    auto blocked = [&](Vec2 a, Vec2 b, const std::vector<uint32_t>& loop) {
        for (size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
            if (Crosses(a, b, pts[loop[j]], pts[loop[i]])) return true;
        }
        return false;
    };
    size_t at = order.empty() ? 0 : order.front();  // (見える点が無い: 一番近い点へ)
    for (size_t k : order) {
        const size_t n = ring.size();
        const Vec2 p = pts[ring[k]];
        if (!Same(p, m) && !InCone(pts[ring[(k + n - 1) % n]], p, pts[ring[(k + 1) % n]], m)) continue;
        if (blocked(p, m, ring) || blocked(p, m, hole)) continue;
        bool hit = false;
        for (const auto* o : others) {
            if (blocked(p, m, *o)) {
                hit = true;
                break;
            }
        }
        if (hit) continue;
        at = k;
        break;
    }
    // ... p, m, 穴の残り (m の次から一周), m, p, ...
    std::vector<uint32_t> merged;
    merged.reserve(ring.size() + hole.size() + 2);
    merged.insert(merged.end(), ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>(at) + 1);
    for (size_t i = 0; i <= hole.size(); ++i) merged.push_back(hole[(mi + i) % hole.size()]);
    merged.push_back(ring[at]);
    merged.insert(merged.end(), ring.begin() + static_cast<std::ptrdiff_t>(at) + 1, ring.end());
    ring = std::move(merged);
}

// 1 つの輪 (反時計回り) の耳を切る。
void EarClip(const std::vector<uint32_t>& ring, const std::vector<Vec2>& pts, std::vector<uint32_t>& out) {
    const size_t n = ring.size();
    if (n < 3) return;
    std::vector<size_t> prev(n), next(n);
    for (size_t i = 0; i < n; ++i) {
        prev[i] = (i + n - 1) % n;
        next[i] = (i + 1) % n;
    }
    auto at = [&](size_t i) { return pts[ring[i]]; };
    auto isEar = [&](size_t i) {
        const size_t a = prev[i], c = next[i];
        const Vec2 pa = at(a), pb = at(i), pc = at(c);
        if (Cross(pa, pb, pc) <= 0) return false;
        for (size_t j = next[c]; j != a; j = next[j]) {
            const Vec2 q = at(j);
            if (Same(q, pa) || Same(q, pb) || Same(q, pc)) continue;
            if (Cross(at(prev[j]), q, at(next[j])) > 0) continue;  // (凸の点は耳の中に入らない)
            if (InTriangle(q, pa, pb, pc)) return false;
        }
        return true;
    };
    auto emit = [&](size_t i) {
        out.push_back(ring[prev[i]]);
        out.push_back(ring[i]);
        out.push_back(ring[next[i]]);
        next[prev[i]] = next[i];
        prev[next[i]] = prev[i];
    };
    size_t count = n, i = 0, misses = 0;
    while (count > 3) {
        if (isEar(i)) {
            const size_t after = next[i];
            emit(i);
            --count;
            i = after;
            misses = 0;
            continue;
        }
        i = next[i];
        if (++misses < count) continue;
        // 一周しても耳が無い: 面積 0 (一直線・行き止まり) の点を切る。それも無ければ一番凸な点 (壊れた輪でも止まる)。
        size_t pick = i, flat = n;
        float best = -std::numeric_limits<float>::infinity(), flatest = std::numeric_limits<float>::infinity();
        size_t j = i;
        do {
            const float c = Cross(at(prev[j]), at(j), at(next[j]));
            if (std::fabs(c) < flatest) {
                flatest = std::fabs(c);
                flat = j;
            }
            if (c > best) {
                best = c;
                pick = j;
            }
            j = next[j];
        } while (j != i);
        const Vec2 lo = at(flat);
        const float scale = std::max({std::fabs(lo.x), std::fabs(lo.y), 1e-6f});
        if (flatest <= 1e-6f * scale * scale) pick = flat;
        const size_t after = next[pick];
        emit(pick);
        --count;
        i = after;
        misses = 0;
    }
    out.push_back(ring[prev[i]]);
    out.push_back(ring[i]);
    out.push_back(ring[next[i]]);
}

}  // namespace

float LoopArea(std::span<const Vec2> loop) {
    double a = 0;
    for (size_t i = 0, j = loop.empty() ? 0 : loop.size() - 1; i < loop.size(); j = i++) {
        a += static_cast<double>(loop[j].x) * loop[i].y - static_cast<double>(loop[i].x) * loop[j].y;
    }
    return static_cast<float>(a * 0.5);
}

std::vector<uint32_t> TriangulateLoops(std::span<const std::vector<Vec2>> loops) {
    std::vector<Vec2> pts;
    std::vector<std::vector<uint32_t>> rings;
    for (const auto& loop : loops) {
        std::vector<uint32_t> r;
        for (const Vec2& p : loop) {
            r.push_back(static_cast<uint32_t>(pts.size()));
            pts.push_back(p);
        }
        rings.push_back(std::move(r));
    }
    std::vector<size_t> outers, holes;
    std::vector<float> area(rings.size(), 0);
    for (size_t i = 0; i < rings.size(); ++i) {
        if (rings[i].size() < 3) continue;
        area[i] = AreaOf(rings[i], pts);
        if (area[i] > 0) outers.push_back(i);
        else if (area[i] < 0) holes.push_back(i);
    }
    // 穴 -> それを含む一番小さい外の輪。
    std::vector<std::vector<size_t>> holesOf(rings.size());
    for (size_t h : holes) {
        size_t best = rings.size();
        for (size_t o : outers) {
            if (!InLoop(pts[rings[h][0]], rings[o], pts)) continue;
            if (best == rings.size() || area[o] < area[best]) best = o;
        }
        if (best < rings.size()) holesOf[best].push_back(h);
    }
    std::vector<uint32_t> out;
    for (size_t o : outers) {
        std::vector<uint32_t> ring = rings[o];
        std::vector<size_t>& hs = holesOf[o];
        auto maxX = [&](size_t h) {
            float x = -std::numeric_limits<float>::infinity();
            for (uint32_t i : rings[h]) x = std::max(x, pts[i].x);
            return x;
        };
        std::sort(hs.begin(), hs.end(), [&](size_t a, size_t b) { return maxX(a) > maxX(b); });
        for (size_t k = 0; k < hs.size(); ++k) {
            std::vector<const std::vector<uint32_t>*> others;
            for (size_t r = k + 1; r < hs.size(); ++r) others.push_back(&rings[hs[r]]);
            Bridge(ring, rings[hs[k]], others, pts);
        }
        EarClip(ring, pts, out);
    }
    return out;
}

}  // namespace rm::mesh_edit
