#include "rm_engine/navigation/runtime/SideNav.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <queue>

namespace rm::navigation {

namespace {

constexpr int kMaxCells = 4'000'000;
constexpr size_t kMaxNodes = 40'000;
constexpr float kClearance = 0.4f;  // 跳ぶときの、低い方の端より上に出る高さ

bool InPolygon(const std::vector<Vec2>& poly, float x, float y) {
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const Vec2 a = poly[i], b = poly[j];
        if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

struct Grid {
    Vec2 min;
    float s = 0.25f;
    int w = 0, h = 0;
    std::vector<char> solid;
    bool Solid(int i, int j) const {
        if (i < 0 || i >= w) return true;   // 左右の外は壁
        if (j < 0) return false;            // 下の外は空 (落ちる)
        if (j >= h) return false;
        return solid[static_cast<size_t>(j) * static_cast<size_t>(w) + static_cast<size_t>(i)] != 0;
    }
    // 長方形 [x0, x1] x [y0, y1] がどこにも当たらない。
    bool Free(float x0, float y0, float x1, float y1) const {
        const int i0 = static_cast<int>(std::floor((x0 - min.x) / s + 1e-3f)), i1 = static_cast<int>(std::floor((x1 - min.x) / s - 1e-3f));
        const int j0 = static_cast<int>(std::floor((y0 - min.y) / s + 1e-3f)), j1 = static_cast<int>(std::floor((y1 - min.y) / s - 1e-3f));
        for (int j = j0; j <= j1; ++j) {
            for (int i = i0; i <= i1; ++i) {
                if (Solid(i, j)) return false;
            }
        }
        return true;
    }
};

}  // namespace

Vec2 SideArc(Vec2 a, Vec2 b, float apex, float t) {
    t = std::clamp(t, 0.f, 1.f);
    const float lift = std::max(0.f, apex - (a.y + b.y) * 0.5f);
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t + 4.f * lift * t * (1.f - t)};
}

SideGraph SideGraph::Build(const std::vector<std::vector<Vec2>>& solids, Vec2 min, Vec2 max, const SideParams& p) {
    SideGraph g;
    Grid grid;
    grid.min = min;
    grid.s = std::clamp(p.cell, 0.05f, 2.f);
    const float s = grid.s;
    grid.w = static_cast<int>(std::ceil((max.x - min.x) / s - 1e-3f));
    grid.h = static_cast<int>(std::ceil((max.y - min.y) / s - 1e-3f));
    if (grid.w <= 0 || grid.h <= 0 || static_cast<long long>(grid.w) * grid.h > kMaxCells) return g;
    grid.solid.assign(static_cast<size_t>(grid.w) * static_cast<size_t>(grid.h), 0);
    for (const std::vector<Vec2>& poly : solids) {
        if (poly.size() < 3) continue;
        float x0 = poly[0].x, x1 = x0, y0 = poly[0].y, y1 = y0;
        for (const Vec2& v : poly) x0 = std::min(x0, v.x), x1 = std::max(x1, v.x), y0 = std::min(y0, v.y), y1 = std::max(y1, v.y);
        const int i0 = std::max(0, static_cast<int>(std::floor((x0 - min.x) / s))), i1 = std::min(grid.w - 1, static_cast<int>(std::floor((x1 - min.x) / s)));
        const int j0 = std::max(0, static_cast<int>(std::floor((y0 - min.y) / s))), j1 = std::min(grid.h - 1, static_cast<int>(std::floor((y1 - min.y) / s)));
        for (int j = j0; j <= j1; ++j) {
            for (int i = i0; i <= i1; ++i) {
                if (InPolygon(poly, min.x + (static_cast<float>(i) + 0.5f) * s, min.y + (static_cast<float>(j) + 0.5f) * s)) {
                    grid.solid[static_cast<size_t>(j) * static_cast<size_t>(grid.w) + static_cast<size_t>(i)] = 1;
                }
            }
        }
    }
    const float r = std::max(p.radius, 0.05f), tall = std::max(p.height, 0.1f);
    auto feet = [&](int i, int j) { return Vec2{min.x + (static_cast<float>(i) + 0.5f) * s, min.y + static_cast<float>(j) * s}; };
    auto body = [&](Vec2 at) { return grid.Free(at.x - r, at.y + 0.02f, at.x + r, at.y + tall); };
    // 立てるか。体の箱は足元から 1 段 (1 マス) 上から見る (歩いて 1 段は上れるので、段差の手前でも立てる)。
    const float stepUp = s + 0.02f;
    auto stands = [&](int i, int j) {
        if (i < 0 || i >= grid.w || j <= 0 || j >= grid.h || !grid.Solid(i, j - 1) || grid.Solid(i, j)) return false;
        const Vec2 at = feet(i, j);
        return grid.Free(at.x - r, at.y + stepUp, at.x + r, at.y + tall);
    };
    std::map<std::pair<int, int>, int> at;
    std::vector<std::pair<int, int>> cells;
    for (int j = 1; j < grid.h; ++j) {
        for (int i = 0; i < grid.w; ++i) {
            if (!stands(i, j)) continue;
            if (g.nodes_.size() >= kMaxNodes) break;
            at[{i, j}] = static_cast<int>(g.nodes_.size());
            g.nodes_.push_back(feet(i, j));
            cells.push_back({i, j});
        }
    }
    g.links_.assign(g.nodes_.size(), {});
    auto node = [&](int i, int j) {
        const auto it = at.find({i, j});
        return it != at.end() ? it->second : -1;
    };
    // 歩く: 近い列から順に、同じ高さか 1 段違いの点。段差・坂の手前は体が次の段に当たって立てない列があるので、
    // 体の幅 + 1 列まで先を見る。間の列は 1 段までの地面 (穴でも壁でもない) で、体が通れること。
    const int reach = static_cast<int>(std::ceil(r / s)) + 1;
    auto passes = [&](int i, int j, int i2, int j2) {
        const int lo = std::min(j, j2), hi = std::max(j, j2);
        for (int c = std::min(i, i2) + 1; c < std::max(i, i2); ++c) {
            if (!(grid.Solid(c, lo - 1) || grid.Solid(c, lo)) || grid.Solid(c, lo + 1)) return false;
        }
        const float x0 = std::min(feet(i, j).x, feet(i2, j2).x), x1 = std::max(feet(i, j).x, feet(i2, j2).x);
        return grid.Free(x0 - r, feet(i, hi).y + stepUp, x1 + r, feet(i, lo).y + tall);
    };
    for (size_t n = 0; n < cells.size(); ++n) {
        const auto [i, j] = cells[n];
        for (const int dx : {-1, 1}) {
            int m = -1;
            for (int k = 1; k <= reach && m < 0; ++k) {
                for (const int dy : {0, 1, -1}) {
                    m = node(i + dx * k, j + dy);
                    if (m < 0) continue;
                    if (passes(i, j, i + dx * k, j + dy)) {
                        g.links_[n].push_back({m, SideMove::Walk, std::hypot(static_cast<float>(k) * s, static_cast<float>(dy) * s), 0});
                    }
                    break;
                }
            }
        }
    }
    // 歩いてつながる足場の組 (同じ組へは跳ばない)。
    std::vector<int> group(g.nodes_.size(), -1);
    int groups = 0;
    for (size_t n = 0; n < g.nodes_.size(); ++n) {
        if (group[n] >= 0) continue;
        std::vector<int> stack{static_cast<int>(n)};
        group[n] = groups;
        while (!stack.empty()) {
            const int a = stack.back();
            stack.pop_back();
            for (const SideLink& l : g.links_[static_cast<size_t>(a)]) {
                if (l.move == SideMove::Walk && group[static_cast<size_t>(l.to)] < 0) group[static_cast<size_t>(l.to)] = groups, stack.push_back(l.to);
            }
        }
        ++groups;
    }
    auto walks = [&](size_t n, int dx) {
        const float x = g.nodes_[n].x;
        for (const SideLink& l : g.links_[n]) {
            if (l.move == SideMove::Walk && (g.nodes_[static_cast<size_t>(l.to)].x - x) * static_cast<float>(dx) > 0) return true;
        }
        return false;
    };
    // 落ちる: 端から 1 体分出て、下へ。
    const int out = static_cast<int>(std::ceil(r / s)) + 1;
    std::vector<int> edges;
    for (size_t n = 0; n < cells.size(); ++n) {
        const auto [i, j] = cells[n];
        bool edge = false;
        for (const int dx : {-1, 1}) {
            if (walks(n, dx)) continue;
            edge = true;
            const int i2 = i + dx * out;
            if (i2 < 0 || i2 >= grid.w) continue;
            if (!body(feet(i2, j))) continue;  // (横に出られない)
            for (int j2 = j - 1; j2 >= 0; --j2) {
                if (static_cast<float>(j - j2) * s > p.dropHeight + 1e-3f) break;
                if (stands(i2, j2)) {
                    const int m = node(i2, j2);
                    if (m >= 0 && group[static_cast<size_t>(m)] != group[n]) {
                        const float drop = static_cast<float>(j - j2) * s;
                        g.links_[n].push_back({m, SideMove::Fall, std::fabs(static_cast<float>(dx * out)) * s + drop * 0.5f + 0.1f, 0});
                    }
                    break;
                }
                if (!body(feet(i2, j2))) break;
            }
        }
        if (edge) edges.push_back(static_cast<int>(n));
    }
    // 跳ぶ: どの点からも、別の組の端へ (組ごとに一番安い 1 本)。
    auto clear = [&](Vec2 a, Vec2 b, float apex) {
        const float length = std::fabs(b.x - a.x) + std::fabs(apex - a.y) + std::fabs(apex - b.y);
        const int steps = std::max(8, static_cast<int>(length / (s * 0.5f)));
        for (int k = 1; k < steps; ++k) {
            const Vec2 q = SideArc(a, b, apex, static_cast<float>(k) / static_cast<float>(steps));
            if (!grid.Free(q.x - r, q.y + 0.05f, q.x + r, q.y + tall)) return false;
        }
        return true;
    };
    std::sort(edges.begin(), edges.end(), [&](int a, int b) { return g.nodes_[static_cast<size_t>(a)].x < g.nodes_[static_cast<size_t>(b)].x; });
    for (size_t n = 0; n < g.nodes_.size(); ++n) {
        const Vec2 a = g.nodes_[n];
        std::map<int, SideLink> best;  // 行き先の組ごと
        const auto first = std::lower_bound(edges.begin(), edges.end(), a.x - p.jumpDistance,
                                            [&](int e, float x) { return g.nodes_[static_cast<size_t>(e)].x < x; });
        for (auto it = first; it != edges.end(); ++it) {
            const int m = *it;
            const Vec2 b = g.nodes_[static_cast<size_t>(m)];
            if (b.x > a.x + p.jumpDistance) break;
            if (group[static_cast<size_t>(m)] == group[n]) continue;
            const float up = b.y - a.y;
            if (up > p.jumpHeight + 1e-3f || -up > p.dropHeight + 1e-3f) continue;
            const float dx = std::fabs(b.x - a.x);
            if (dx < s * 0.5f) continue;
            const float apex = std::min(std::max(a.y, b.y) + kClearance, a.y + p.jumpHeight);
            if (apex < b.y - 1e-3f) continue;
            const float cost = (dx + std::fabs(up)) * 1.2f + 0.5f;
            const auto found = best.find(group[static_cast<size_t>(m)]);
            if (found != best.end() && found->second.cost <= cost) continue;
            float top = apex;
            if (!clear(a, b, top)) {
                top = a.y + p.jumpHeight;  // (もっと高く跳べば越えられる)
                if (top < b.y || !clear(a, b, top)) continue;
            }
            best[group[static_cast<size_t>(m)]] = {m, SideMove::Jump, cost, top};
        }
        for (const auto& [to, link] : best) g.links_[n].push_back(link);
    }
    return g;
}

int SideGraph::Nearest(Vec2 point) const {
    int best = -1;
    float score = 1e30f;
    for (size_t i = 0; i < nodes_.size(); ++i) {
        const Vec2 n = nodes_[i];
        const float dx = std::fabs(n.x - point.x), dy = point.y - n.y;
        // 下の足場 (dy >= 0) を先に。上の足場は遠く数える。
        const float d = dx * 2.f + (dy >= -0.3f ? std::max(dy, 0.f) : -dy * 4.f);
        if (d < score) score = d, best = static_cast<int>(i);
    }
    return best;
}

std::vector<SideStep> SideGraph::FindPath(int from, int to, bool* ok) const {
    if (ok) *ok = false;
    const int n = static_cast<int>(nodes_.size());
    if (from < 0 || to < 0 || from >= n || to >= n) return {};
    std::vector<float> best(static_cast<size_t>(n), INFINITY);
    std::vector<int> parent(static_cast<size_t>(n), -1);
    std::vector<SideLink> by(static_cast<size_t>(n));
    using Open = std::pair<float, int>;
    std::priority_queue<Open, std::vector<Open>, std::greater<Open>> open;
    auto h = [&](int i) { return std::hypot(nodes_[static_cast<size_t>(i)].x - nodes_[static_cast<size_t>(to)].x, nodes_[static_cast<size_t>(i)].y - nodes_[static_cast<size_t>(to)].y) * 0.5f; };
    best[static_cast<size_t>(from)] = 0;
    open.push({h(from), from});
    std::vector<char> closed(static_cast<size_t>(n), 0);
    while (!open.empty()) {
        const int a = open.top().second;
        open.pop();
        if (closed[static_cast<size_t>(a)]) continue;
        closed[static_cast<size_t>(a)] = 1;
        if (a == to) break;
        for (const SideLink& l : links_[static_cast<size_t>(a)]) {
            const float g = best[static_cast<size_t>(a)] + l.cost;
            if (g >= best[static_cast<size_t>(l.to)] - 1e-5f) continue;
            best[static_cast<size_t>(l.to)] = g;
            parent[static_cast<size_t>(l.to)] = a;
            by[static_cast<size_t>(l.to)] = l;
            open.push({g + h(l.to), l.to});
        }
    }
    if (from != to && parent[static_cast<size_t>(to)] < 0) return {};
    if (ok) *ok = true;
    std::vector<SideStep> steps;
    for (int i = to; i != from; i = parent[static_cast<size_t>(i)]) {
        const SideLink& l = by[static_cast<size_t>(i)];
        steps.push_back({nodes_[static_cast<size_t>(i)], l.move, l.apex});
    }
    std::reverse(steps.begin(), steps.end());
    return steps;
}

}  // namespace rm::navigation
