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

// マスの中身。片側だけの形は受け止める側の向き (kLeft: 左 (-X) から来た物を止める)。
enum : char { kEmpty = 0, kSolid = 1, kUp = 2, kDown = 3, kLeft = 4, kRight = 5 };

char KindOf(Vec2 up) {
    if (!std::isfinite(up.x) || !std::isfinite(up.y) || (up.x == 0 && up.y == 0)) return kSolid;
    if (std::fabs(up.y) >= std::fabs(up.x)) return up.y > 0 ? kUp : kDown;
    return up.x < 0 ? kLeft : kRight;
}

// 片側だけのマス `c` は、`motion` の向きに入ってくる物を止めるか (受け止める側から入ってくる)。
bool Against(char c, Vec2 motion) {
    constexpr float e = 1e-5f;
    switch (c) {
        case kUp: return motion.y < -e;
        case kDown: return motion.y > e;
        case kLeft: return motion.x > e;
        case kRight: return motion.x < -e;
        default: return false;
    }
}

bool InPolygon(const std::vector<Vec2>& poly, float x, float y) {
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const Vec2 a = poly[i], b = poly[j];
        if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

// マスの範囲 (両端を含む)。
struct Box {
    int i0 = 0, j0 = 0, i1 = -1, j1 = -1;
    bool Has(int i, int j) const { return i >= i0 && i <= i1 && j >= j0 && j <= j1; }
};

struct Grid {
    Vec2 min;
    float s = 0.25f;
    int w = 0, h = 0;
    std::vector<char> cells;
    char At(int i, int j) const {
        if (i < 0 || i >= w) return kSolid;  // 左右の外は壁
        if (j < 0 || j >= h) return kEmpty;  // 上下の外は空 (落ちる)
        return cells[static_cast<size_t>(j) * static_cast<size_t>(w) + static_cast<size_t>(i)];
    }
    bool Solid(int i, int j) const { return At(i, j) == kSolid; }
    // 上に立てる (固いか、上向きのすり抜け床)。
    bool Supports(int i, int j) const {
        const char c = At(i, j);
        return c == kSolid || c == kUp;
    }
    Box Cells(float x0, float y0, float x1, float y1) const {
        return {static_cast<int>(std::floor((x0 - min.x) / s + 1e-3f)), static_cast<int>(std::floor((y0 - min.y) / s + 1e-3f)),
                static_cast<int>(std::floor((x1 - min.x) / s - 1e-3f)), static_cast<int>(std::floor((y1 - min.y) / s - 1e-3f))};
    }
    // 長方形 [x0, x1] x [y0, y1] が固いものに当たらない (片側だけの形は見ない: 止まっている体は抜ける)。
    bool Free(float x0, float y0, float x1, float y1) const {
        const Box b = Cells(x0, y0, x1, y1);
        for (int j = b.j0; j <= b.j1; ++j) {
            for (int i = b.i0; i <= b.i1; ++i) {
                if (Solid(i, j)) return false;
            }
        }
        return true;
    }
    // 体が `motion` の向きに動いて長方形に入れるか。片側だけの形は、受け止める側から入ってくるときだけ止める
    // (`from` = 動く前の体のマス: もう重なっている形は止めない)。
    bool Enters(float x0, float y0, float x1, float y1, Vec2 motion, const Box& from) const {
        const Box b = Cells(x0, y0, x1, y1);
        for (int j = b.j0; j <= b.j1; ++j) {
            for (int i = b.i0; i <= b.i1; ++i) {
                const char c = At(i, j);
                if (c == kSolid) return false;
                if (c != kEmpty && !from.Has(i, j) && Against(c, motion)) return false;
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

void SideStepPoints(Vec2 from, const SideStep& s, std::vector<Vec2>& out, int arc) {
    switch (s.move) {
        case SideMove::Jump:
            for (int k = 1; k <= std::max(arc, 1); ++k) out.push_back(SideArc(from, s.to, s.apex, static_cast<float>(k) / static_cast<float>(std::max(arc, 1))));
            return;
        case SideMove::Fall: out.push_back({s.to.x, from.y}); break;
        case SideMove::Climb: out.push_back({s.ladderX, from.y}), out.push_back({s.ladderX, s.to.y}); break;
        default: break;  // (歩く・滑る・乗る: まっすぐ)
    }
    out.push_back(s.to);
}

SideGraph SideGraph::Build(const std::vector<std::vector<Vec2>>& solids, Vec2 min, Vec2 max, const SideParams& params) {
    SideInput in;
    in.solids.reserve(solids.size());
    for (const std::vector<Vec2>& poly : solids) in.solids.push_back({poly, {0, 0}});
    return Build(in, min, max, params);
}

SideGraph SideGraph::Build(const SideInput& input, Vec2 min, Vec2 max, const SideParams& p) {
    SideGraph g;
    g.params_ = p;
    g.platforms_ = input.platforms;
    Grid grid;
    grid.min = min;
    grid.s = std::clamp(p.cell, 0.05f, 2.f);
    const float s = grid.s;
    grid.w = static_cast<int>(std::ceil((max.x - min.x) / s - 1e-3f));
    grid.h = static_cast<int>(std::ceil((max.y - min.y) / s - 1e-3f));
    if (grid.w <= 0 || grid.h <= 0 || static_cast<long long>(grid.w) * grid.h > kMaxCells) return g;
    grid.cells.assign(static_cast<size_t>(grid.w) * static_cast<size_t>(grid.h), kEmpty);
    // 固いものを先に、片側だけの形は空いたマスにだけ (重なったら固いほうが勝つ)。
    for (const bool firm : {true, false}) {
        for (const SideSolid& solid : input.solids) {
            const std::vector<Vec2>& poly = solid.outline;
            const char kind = KindOf(solid.oneWayUp);
            if (poly.size() < 3 || (kind == kSolid) != firm) continue;
            float x0 = poly[0].x, x1 = x0, y0 = poly[0].y, y1 = y0;
            for (const Vec2& v : poly) x0 = std::min(x0, v.x), x1 = std::max(x1, v.x), y0 = std::min(y0, v.y), y1 = std::max(y1, v.y);
            const int i0 = std::max(0, static_cast<int>(std::floor((x0 - min.x) / s))), i1 = std::min(grid.w - 1, static_cast<int>(std::floor((x1 - min.x) / s)));
            const int j0 = std::max(0, static_cast<int>(std::floor((y0 - min.y) / s))), j1 = std::min(grid.h - 1, static_cast<int>(std::floor((y1 - min.y) / s)));
            for (int j = j0; j <= j1; ++j) {
                for (int i = i0; i <= i1; ++i) {
                    char& c = grid.cells[static_cast<size_t>(j) * static_cast<size_t>(grid.w) + static_cast<size_t>(i)];
                    if ((firm || c == kEmpty) && InPolygon(poly, min.x + (static_cast<float>(i) + 0.5f) * s, min.y + (static_cast<float>(j) + 0.5f) * s)) c = kind;
                }
            }
        }
    }
    const float r = std::max(p.radius, 0.05f), tall = std::max(p.height, 0.1f);
    // 立てる形 (固いものと上向きのすり抜け床) を列ごとに引けるように (坂の本当の高さ)。
    std::vector<const std::vector<Vec2>*> ground;
    for (const SideSolid& solid : input.solids) {
        const char kind = KindOf(solid.oneWayUp);
        if (solid.outline.size() >= 3 && (kind == kSolid || kind == kUp)) ground.push_back(&solid.outline);
    }
    std::vector<std::vector<int>> byColumn(static_cast<size_t>(grid.w));
    for (size_t k = 0; k < ground.size(); ++k) {
        float x0 = (*ground[k])[0].x, x1 = x0;
        for (const Vec2& v : *ground[k]) x0 = std::min(x0, v.x), x1 = std::max(x1, v.x);
        const int i0 = std::max(0, static_cast<int>(std::floor((x0 - min.x) / s))), i1 = std::min(grid.w - 1, static_cast<int>(std::floor((x1 - min.x) / s)));
        for (int i = i0; i <= i1; ++i) byColumn[static_cast<size_t>(i)].push_back(static_cast<int>(k));
    }
    // x の縦の線が立てる形の上の縁と交わる、一番高い所 (y0 .. y1 の間。すぐ上が形の中の縁 = 下の縁・埋まった縁は見ない)。無い: NaN。
    auto surfaceAt = [&](float x, float y0, float y1) {
        float best = NAN;
        const int i = static_cast<int>(std::floor((x - min.x) / s));
        if (i < 0 || i >= grid.w) return best;
        const std::vector<int>& near = byColumn[static_cast<size_t>(i)];
        auto buried = [&](float y) {
            for (const int k : near) {
                if (InPolygon(*ground[static_cast<size_t>(k)], x, y + 2e-3f)) return true;
            }
            return false;
        };
        for (const int k : near) {
            const std::vector<Vec2>& poly = *ground[static_cast<size_t>(k)];
            for (size_t e = 0, f = poly.size() - 1; e < poly.size(); f = e++) {
                const Vec2 a = poly[e], b = poly[f];
                if (a.x == b.x || x < std::min(a.x, b.x) || x > std::max(a.x, b.x)) continue;
                const float y = a.y + (x - a.x) * (b.y - a.y) / (b.x - a.x);
                if (y >= y0 - 1e-4f && y <= y1 + 1e-4f && !(y <= best) && !buried(y)) best = y;
            }
        }
        return best;
    };
    // a と b (足元) の間は坂か (真ん中の高さが 2 つの間に近い)。段差なら false。
    auto slopeBetween = [&](Vec2 a, Vec2 b) {
        const float lo = std::min(a.y, b.y), hi = std::max(a.y, b.y);
        const float mid = surfaceAt((a.x + b.x) * 0.5f, lo - s * 0.25f, hi + s * 0.25f);
        return std::isfinite(mid) && std::fabs(mid - (a.y + b.y) * 0.5f) <= (hi - lo) * 0.25f + 1e-3f;
    };
    // 足元 (マスの境) を、形の本当の高さに。
    auto exact = [&](Vec2 at) {
        const float y = surfaceAt(at.x, at.y - s * 0.5f, at.y + s * 0.5f);
        return std::isfinite(y) ? Vec2{at.x, y} : at;
    };
    // 地面を xa (高さ ya) から xb へたどった高さ (細かく見て、63 度より急な所 = 段差・壁や、穴で切れたら NaN)。
    auto follow = [&](float xa, float ya, float xb) {
        constexpr int kSub = 4;
        const float d = std::fabs(xb - xa) / kSub;
        float y = ya;
        for (int k = 1; k <= kSub && std::isfinite(y); ++k) y = surfaceAt(xa + (xb - xa) * static_cast<float>(k) / kSub, y - d * 2.f - 1e-3f, y + d * 2.f + 1e-3f);
        return y;
    };
    // 体の箱の下を、どれだけ上げて見るか: 1 段 (1 マス) と、体の幅の中で坂としてつながった地面の一番高い所
    // (マスは真ん中が形の中なら固いので、上の端は列の真ん中の高さ + 半マスまで)。
    const float stepUp = s + 0.02f;
    auto lift = [&](Vec2 at) {
        const Box b = grid.Cells(at.x - r, at.y, at.x + r, at.y + s);
        const int ic = static_cast<int>(std::floor((at.x - min.x) / s));
        float top = at.y;
        for (const int dir : {-1, 1}) {
            float x = at.x, y = at.y;
            for (int col = ic + dir; col >= b.i0 && col <= b.i1; col += dir) {
                const float cx = min.x + (static_cast<float>(col) + 0.5f) * s;
                y = follow(x, y, cx), x = cx;
                if (!std::isfinite(y)) break;
                top = std::max(top, y);
            }
        }
        return std::clamp(top - at.y + s * 0.5f + 0.02f, stepUp, tall);
    };
    auto feet = [&](int i, int j) { return exact({min.x + (static_cast<float>(i) + 0.5f) * s, min.y + static_cast<float>(j) * s}); };
    auto body = [&](Vec2 at) { return grid.Free(at.x - r, at.y + 0.02f, at.x + r, at.y + tall); };
    auto bodyCells = [&](Vec2 at) { return grid.Cells(at.x - r, at.y + 0.02f, at.x + r, at.y + tall); };
    // 立てるか。体の箱は足元から 1 段 (1 マス) 上から見る (歩いて 1 段は上れるので、段差の手前でも立てる)。坂の横は坂の高さから。
    // すり抜け床の中には立たない (上の面にだけ)。
    auto stands = [&](int i, int j) {
        if (i < 0 || i >= grid.w || j <= 0 || j >= grid.h || !grid.Supports(i, j - 1)) return false;
        if (const char here = grid.At(i, j); here == kSolid || here == kUp) return false;
        const Vec2 at = feet(i, j);
        return grid.Free(at.x - r, at.y + lift(at), at.x + r, at.y + tall);
    };
    std::map<std::pair<int, int>, int> at;
    std::vector<std::pair<int, int>> cells;
    for (int j = 1; j < grid.h; ++j) {
        for (int i = 0; i < grid.w; ++i) {
            if (!stands(i, j)) continue;
            if (g.nodes_.size() >= kMaxNodes) break;
            at[{i, j}] = static_cast<int>(g.nodes_.size());
            g.nodes_.push_back(feet(i, j));
            g.oneWay_.push_back(grid.At(i, j - 1) == kUp ? 1 : 0);
            cells.push_back({i, j});
        }
    }
    g.links_.assign(g.nodes_.size(), {});
    auto node = [&](int i, int j) {
        const auto it = at.find({i, j});
        return it != at.end() ? it->second : -1;
    };
    // 歩く: 近い列から順に、同じ高さか 1 段違い (坂なら 2 段違いも) の点。段差・坂の手前は体が次の段に当たって立てない列が
    // あるので、体の幅 + 1 列まで先を見る。間の列は地面 (穴でも壁でもない) で、体が通れること
    // (横向きの一方通行の壁は、受け止める側からは入れない)。坂: 登れる坂までは両向き、それより急なら下りだけ滑る。
    const int reach = static_cast<int>(std::ceil(r / s)) + 1;
    const float steep = std::tan(std::clamp(p.maxSlope, 0.f, 89.f) * 3.14159265f / 180.f);
    std::vector<float> lifts(g.nodes_.size());
    for (size_t n = 0; n < lifts.size(); ++n) lifts[n] = lift(g.nodes_[n]);
    auto passes = [&](size_t n, size_t m) {
        const auto [i, j] = cells[n];
        const auto [i2, j2] = cells[m];
        const int lo = std::min(j, j2), hi = std::max(j, j2);
        for (int c = std::min(i, i2) + 1; c < std::max(i, i2); ++c) {
            bool ground = false;
            for (int k = lo - 1; k <= hi && !ground; ++k) ground = grid.Supports(c, k);
            if (!ground || grid.Solid(c, hi + 1)) return false;
        }
        const Vec2 a = g.nodes_[n], b = g.nodes_[m];
        const float x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x);
        const Box from = grid.Cells(a.x - r, a.y + lifts[n], a.x + r, a.y + tall);
        return grid.Enters(x0 - r, std::max(a.y + lifts[n], b.y + lifts[m]), x1 + r, std::min(a.y, b.y) + tall, {static_cast<float>(i2 - i), 0}, from);
    };
    for (size_t n = 0; n < cells.size(); ++n) {
        const auto [i, j] = cells[n];
        const Vec2 a = g.nodes_[n];
        for (const int dx : {-1, 1}) {
            int m = -1;
            for (int k = 1; k <= reach && m < 0; ++k) {
                for (const int dy : {0, 1, -1, 2, -2}) {
                    m = node(i + dx * k, j + dy);
                    if (m < 0) continue;
                    const Vec2 b = g.nodes_[static_cast<size_t>(m)];
                    const float rise = b.y - a.y, run = std::fabs(b.x - a.x), length = std::hypot(run, rise);
                    const bool slope = std::fabs(rise) > 1e-3f && slopeBetween(a, b);
                    if ((std::abs(dy) > 1 && !slope) || !passes(n, static_cast<size_t>(m))) break;  // (2 段の段差は歩かない)
                    if (!slope || std::fabs(rise) <= run * steep + 1e-3f) {
                        g.links_[n].push_back({m, SideMove::Walk, length, 0});
                    } else if (rise < 0) {
                        g.links_[n].push_back({m, SideMove::Slide, length * 0.5f, 0});  // (急な坂: 下りだけ)
                    }
                    break;
                }
            }
        }
    }
    // 歩いてつながる足場の組 (同じ組へは跳ばない)。
    std::vector<int>& group = g.groups_;
    group.assign(g.nodes_.size(), -1);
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
            if ((l.move == SideMove::Walk || l.move == SideMove::Slide) && (g.nodes_[static_cast<size_t>(l.to)].x - x) * static_cast<float>(dx) > 0) return true;
        }
        return false;
    };
    // 真下へ落ちていって最初に立てる点 (落ちてよい高さまで。体が固いものに当たったらやめる)。無い: -1。
    auto landing = [&](int i, int j, int from) {
        for (int j2 = from; j2 >= 0; --j2) {
            if (static_cast<float>(j - j2) * s > p.dropHeight + 1e-3f) break;
            if (stands(i, j2)) return node(i, j2);
            if (!body(feet(i, j2))) break;
        }
        return -1;
    };
    // 落ちる: 端から 1 体分出て、下へ。
    const int out = static_cast<int>(std::ceil(r / s)) + 1;
    std::vector<char> target(g.nodes_.size(), 0);  // 跳ぶ先になる点 (足場の端と、すり抜け床の上)
    for (size_t n = 0; n < cells.size(); ++n) {
        const auto [i, j] = cells[n];
        if (g.oneWay_[n]) target[n] = 1;
        for (const int dx : {-1, 1}) {
            if (walks(n, dx)) continue;
            target[n] = 1;
            const int i2 = i + dx * out;
            if (i2 < 0 || i2 >= grid.w) continue;
            const Vec2 a = feet(i, j), o = feet(i2, j);
            if (!grid.Enters(std::min(a.x, o.x) - r, a.y + 0.02f, std::max(a.x, o.x) + r, a.y + tall, {static_cast<float>(dx), 0}, bodyCells(a))) {
                continue;  // (横に出られない)
            }
            const int m = landing(i2, j, j - 1);
            if (m >= 0 && group[static_cast<size_t>(m)] != group[n]) {
                const int j2 = cells[static_cast<size_t>(m)].second;
                const float drop = static_cast<float>(j - j2) * s;
                g.links_[n].push_back({m, SideMove::Fall, std::fabs(static_cast<float>(dx * out)) * s + drop * 0.5f + 0.1f, 0});
            }
        }
    }
    // 降りる: すり抜け床の上から、その床を抜けて真下の足場へ (体の幅の下に固いマスがあれば降りられない)。
    for (size_t n = 0; n < cells.size(); ++n) {
        if (!g.oneWay_[n]) continue;
        const auto [i, j] = cells[n];
        const Box under = grid.Cells(g.nodes_[n].x - r, feet(i, j - 1).y, g.nodes_[n].x + r, feet(i, j).y);
        bool firm = false;
        for (int c = under.i0; c <= under.i1 && !firm; ++c) firm = grid.Solid(c, j - 1);
        if (firm) continue;
        const int m = landing(i, j, j - 1);
        if (m < 0) continue;
        const float drop = static_cast<float>(j - cells[static_cast<size_t>(m)].second) * s;
        g.links_[n].push_back({m, SideMove::Drop, drop * 0.5f + 0.3f, 0});
    }
    // 登る: はしごごとに、体がはしごに触れる点 (はしごの高さの範囲。高さごとに、はしごの真ん中に一番近い 1 つ) の組の全部を
    // 両向きに (途中の足場で降りずに、行きたい高さまで一気に)。はしごの上は固いマスだけ見る (すり抜け床は抜ける)。
    for (const std::vector<Vec2>& ladder : input.ladders) {
        if (ladder.size() < 2) continue;
        float x0 = ladder[0].x, x1 = x0, y0 = ladder[0].y, y1 = y0;
        for (const Vec2& v : ladder) x0 = std::min(x0, v.x), x1 = std::max(x1, v.x), y0 = std::min(y0, v.y), y1 = std::max(y1, v.y);
        if (!std::isfinite(x0 + x1 + y0 + y1) || y1 - y0 < s * 0.5f) continue;
        const float lx = (x0 + x1) * 0.5f, touch = (x1 - x0) * 0.5f + r, reachY = tall * kLadderReach;
        std::map<int, int> levels;  // 高さ (マス) -> 点
        for (size_t n = 0; n < g.nodes_.size(); ++n) {
            const Vec2 a = g.nodes_[n];
            if (std::fabs(a.x - lx) > touch + 1e-3f || a.y < y0 - reachY - 1e-3f || a.y > y1 + reachY + 1e-3f) continue;
            const auto [it, fresh] = levels.try_emplace(cells[n].second, static_cast<int>(n));
            if (!fresh && std::fabs(a.x - lx) < std::fabs(g.nodes_[static_cast<size_t>(it->second)].x - lx)) it->second = static_cast<int>(n);
        }
        // 足場の高さで、はしごの X と点の間を横に歩けるか。
        auto steps = [&](Vec2 a, bool off) {
            const float dx = off ? a.x - lx : lx - a.x;
            const Box from = bodyCells(off ? Vec2{lx, a.y} : a);
            return grid.Enters(std::min(a.x, lx) - r, a.y + 0.02f, std::max(a.x, lx) + r, a.y + tall, {dx, 0}, from);
        };
        for (const auto& [ja, na] : levels) {
            const Vec2 a = g.nodes_[static_cast<size_t>(na)];
            if (!steps(a, false)) continue;
            for (const auto& [jb, nb] : levels) {
                if (jb == ja) continue;
                const Vec2 b = g.nodes_[static_cast<size_t>(nb)];
                if (!steps(b, true) || !grid.Free(lx - r, std::min(a.y, b.y) + 0.02f, lx + r, std::max(a.y, b.y) + tall)) continue;
                const float cost = std::fabs(a.x - lx) + std::fabs(b.x - lx) + std::fabs(b.y - a.y) * 1.5f + 0.3f;
                g.links_[static_cast<size_t>(na)].push_back({nb, SideMove::Climb, cost, 0, lx});
            }
        }
    }
    // 乗る: 動く床ごとに、上の面が通る所の横の点 (乗り場: 上の面と高さがそろい、体が床の端に届く) を、歩いてつながる組ごとに
    // 1 つ (床に一番近い) 選び、別の組の乗り場へ両向きに。費用は床が運ぶ道のり + 待つ分。
    for (const SidePlatform& pf : input.platforms) {
        const size_t count = pf.track.size();
        if (count == 0) continue;
        std::vector<float> along(count, 0.f);  // 道の始めからの道のり
        for (size_t k = 1; k < count; ++k) along[k] = along[k - 1] + std::hypot(pf.track[k].x - pf.track[k - 1].x, pf.track[k].y - pf.track[k - 1].y);
        const float loop = pf.closed ? along.back() + std::hypot(pf.track[0].x - pf.track.back().x, pf.track[0].y - pf.track.back().y) : 0.f;
        const float reachX = SideRideReach(p, pf), level = SideRideLevel(p);
        struct Station {
            int node = -1;
            size_t k = 0;
            float score = 0;
        };
        std::map<int, Station> stations;  // 組 -> 乗り場
        for (size_t k = 0; k < count; ++k) {
            const Vec2 q = pf.track[k];
            const int i0 = static_cast<int>(std::floor((q.x - reachX - min.x) / s)), i1 = static_cast<int>(std::floor((q.x + reachX - min.x) / s));
            const int jc = static_cast<int>(std::lround((q.y - min.y) / s));
            for (int j = jc - 1; j <= jc + 1; ++j) {
                for (int i = i0; i <= i1; ++i) {
                    const int n = node(i, j);
                    if (n < 0) continue;
                    const Vec2 a = g.nodes_[static_cast<size_t>(n)];
                    const float dx = std::fabs(q.x - a.x), dy = std::fabs(q.y - a.y);
                    if (dx > reachX || dy > level) continue;
                    const auto [it, fresh] = stations.try_emplace(group[static_cast<size_t>(n)], Station{n, k, dx + dy * 4.f});
                    if (!fresh && dx + dy * 4.f < it->second.score) it->second = {n, k, dx + dy * 4.f};
                }
            }
        }
        for (const auto& [ga, a] : stations) {
            for (const auto& [gb, b] : stations) {
                if (ga == gb) continue;
                float ride = std::fabs(along[b.k] - along[a.k]);
                if (pf.closed) ride = std::min(ride, loop - ride);
                const float cost = ride * 1.2f + a.score + b.score + 2.f;  // (+ 待つ分)
                g.links_[static_cast<size_t>(a.node)].push_back({b.node, SideMove::Ride, cost, 0, 0, pf.id});
            }
        }
    }
    // 跳ぶ: どの点からも、別の組の端かすり抜け床の上へ (組ごとに一番安い 1 本)。体は動く向きで当たりを見る
    // (すり抜け床は下から抜け、上から乗る)。
    auto clear = [&](Vec2 a, Vec2 b, float apex) {
        const float length = std::fabs(b.x - a.x) + std::fabs(apex - a.y) + std::fabs(apex - b.y);
        const int steps = std::max(8, static_cast<int>(length / (s * 0.5f)));
        Vec2 prev = a;
        Box was = bodyCells(a);
        for (int k = 1; k < steps; ++k) {
            const Vec2 q = SideArc(a, b, apex, static_cast<float>(k) / static_cast<float>(steps));
            if (!grid.Enters(q.x - r, q.y + 0.05f, q.x + r, q.y + tall, {q.x - prev.x, q.y - prev.y}, was)) return false;
            was = grid.Cells(q.x - r, q.y + 0.05f, q.x + r, q.y + tall);
            prev = q;
        }
        return true;
    };
    std::vector<int> targets;
    for (size_t n = 0; n < target.size(); ++n) {
        if (target[n]) targets.push_back(static_cast<int>(n));
    }
    std::sort(targets.begin(), targets.end(), [&](int a, int b) { return g.nodes_[static_cast<size_t>(a)].x < g.nodes_[static_cast<size_t>(b)].x; });
    struct Try {
        int group, to;
        float cost, apex;
    };
    std::vector<Try> tries;
    // 足元が両側とも登れる坂より急か (坂の途中。坂の上の角・下の角は違う)。
    auto onSteep = [&](Vec2 at) {
        const float d = s * 0.25f, hl = follow(at.x, at.y, at.x - d), hr = follow(at.x, at.y, at.x + d);
        return std::isfinite(hl) && std::isfinite(hr) && std::min(std::fabs(hl - at.y), std::fabs(hr - at.y)) > d * steep + 1e-4f;
    };
    for (size_t n = 0; n < g.nodes_.size(); ++n) {
        const Vec2 a = g.nodes_[n];
        tries.clear();
        if (onSteep(a)) continue;  // (急な坂の上からは跳ばない: 足場にならず滑るだけ)
        const auto first = std::lower_bound(targets.begin(), targets.end(), a.x - p.jumpDistance,
                                            [&](int e, float x) { return g.nodes_[static_cast<size_t>(e)].x < x; });
        for (auto it = first; it != targets.end(); ++it) {
            const int m = *it;
            const Vec2 b = g.nodes_[static_cast<size_t>(m)];
            if (b.x > a.x + p.jumpDistance) break;
            if (group[static_cast<size_t>(m)] == group[n]) continue;
            const float up = b.y - a.y;
            if (up > p.jumpHeight + 1e-3f || -up > p.dropHeight + 1e-3f) continue;
            const float dx = std::fabs(b.x - a.x);
            if (dx < s * 0.5f && !g.oneWay_[static_cast<size_t>(m)]) continue;  // (真上へ跳ぶのは、すり抜け床へだけ)
            const float apex = std::min(std::max(a.y, b.y) + kClearance, a.y + p.jumpHeight);
            if (apex < b.y - 1e-3f) continue;
            tries.push_back({group[static_cast<size_t>(m)], m, (dx + std::fabs(up)) * 1.2f + 0.5f, apex});
        }
        // 組ごとに安い順に試して、最初に通れた 1 本。
        std::sort(tries.begin(), tries.end(), [](const Try& x, const Try& y) { return x.group != y.group ? x.group < y.group : x.cost < y.cost; });
        for (size_t k = 0; k < tries.size();) {
            const int gr = tries[k].group;
            for (; k < tries.size() && tries[k].group == gr; ++k) {
                const Try& t = tries[k];
                const Vec2 b = g.nodes_[static_cast<size_t>(t.to)];
                float top = t.apex;
                if (!clear(a, b, top)) {
                    top = a.y + p.jumpHeight;  // (もっと高く跳べば越えられる)
                    if (top < b.y || !clear(a, b, top)) continue;
                }
                g.links_[n].push_back({t.to, SideMove::Jump, t.cost, top});
                break;
            }
            while (k < tries.size() && tries[k].group == gr) ++k;
        }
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

float SideRideLevel(const SideParams& p) { return std::clamp(p.cell, 0.05f, 2.f) + 0.06f; }
float SideRideReach(const SideParams& p, const SidePlatform& platform) { return std::max(platform.half, 0.f) + std::max(p.radius, 0.05f) + std::clamp(p.cell, 0.05f, 2.f); }

const SidePlatform* SideGraph::Platform(int id) const {
    for (const SidePlatform& p : platforms_) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

std::vector<SideStep> SideGraph::FindPath(int from, int to, bool* ok, std::span<const int> avoid) const {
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
            if (l.move == SideMove::Ride && std::find(avoid.begin(), avoid.end(), l.platform) != avoid.end()) continue;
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
        steps.push_back({nodes_[static_cast<size_t>(i)], l.move, l.apex, l.ladderX, l.platform});
    }
    std::reverse(steps.begin(), steps.end());
    return steps;
}

}  // namespace rm::navigation
