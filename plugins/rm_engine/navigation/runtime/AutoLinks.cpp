#include "rm_engine/navigation/runtime/AutoLinks.h"

#include <algorithm>
#include <cmath>

namespace rm::navigation {

namespace {

constexpr size_t kMaxAutoLinks = 2000;

float Flat(Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.z - b.z); }

}  // namespace

std::vector<NavLinkInput> FindAutoLinks(const NavMesh& mesh, const NavAgent& agent, float maxDrop, float maxGap) {
    std::vector<NavLinkInput> out;
    maxDrop = std::max(0.f, maxDrop);
    maxGap = std::max(0.f, maxGap);
    if (mesh.Empty() || (maxDrop <= 0 && maxGap <= 0)) return out;
    std::vector<NavEdge> edges;
    mesh.Edges(edges);
    const float r = std::max(agent.radius, 0.05f), climb = std::max(agent.maxClimb, 0.05f), cell = std::max(agent.cellSize, 0.02f);
    const float spacing = std::max(r * 4.f, 1.f);
    const float reach = std::max(maxGap, 2.f * r + 2.f * cell);  // 外へ探す長さ
    for (const NavEdge& e : edges) {
        if (!e.border) continue;
        const float dx = e.b.x - e.a.x, dz = e.b.z - e.a.z;
        const float length = std::hypot(dx, dz);
        if (length < r) continue;
        const int samples = std::max(1, static_cast<int>(length / spacing));
        for (int i = 0; i < samples; ++i) {
            if (out.size() >= kMaxAutoLinks) return out;
            const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(samples);
            const Vec3 p{e.a.x + dx * u, e.a.y + (e.b.y - e.a.y) * u, e.a.z + dz * u};
            // 外の向き: 少し出た所がナビメッシュに乗らない方。
            Vec3 n{-dz / length, 0, dx / length};
            auto on = [&](float s) {
                const Vec3 q{p.x + n.x * s, p.y, p.z + n.z * s};
                const auto c = mesh.ClosestPoint(q, {cell, climb, cell});
                return c && Flat(*c, q) < cell * 0.5f;
            };
            if (on(cell * 1.5f)) {
                n = {-n.x, 0, -n.z};
                if (on(cell * 1.5f)) continue;  // (両側が面: 区画の切れ目など)
            }
            const Vec3 start{p.x - n.x * cell, p.y, p.z - n.z * cell};
            for (float d = 2.f * cell; d <= reach + 2.f * r; d += std::max(cell * 2.f, 0.1f)) {
                const Vec3 q{p.x + n.x * d, p.y - maxDrop * 0.5f, p.z + n.z * d};
                const auto s = mesh.ClosestPoint(q, {cell, maxDrop * 0.5f + climb, cell});
                if (!s || Flat(*s, {q.x, 0, q.z}) > cell) continue;
                NavLinkInput l;
                l.a = start;
                l.b = *s;
                l.radius = std::max(r, 0.2f);
                l.area = kAreaNormal;
                const float down = p.y - s->y;
                if (down > climb && down <= maxDrop && d <= std::max(maxGap, 2.f * r + 2.f * cell)) {
                    l.both = false;
                    l.id = kAutoLinkBit | kAutoDropBit;
                } else if (std::fabs(down) <= climb && maxGap > 0 && d <= maxGap + 2.f * r && !mesh.Raycast(start, *s)) {
                    l.both = true;
                    l.id = kAutoLinkBit;
                } else {
                    continue;
                }
                // 同じような線は 1 本だけ (向こう側の縁から逆向きに見つけた物も)。
                const float near = spacing * 0.75f;
                const bool same = std::any_of(out.begin(), out.end(), [&](const NavLinkInput& o) {
                    const bool forward = Flat(o.a, l.a) < near && Flat(o.b, l.b) < near;
                    const bool backward = o.both && l.both && Flat(o.a, l.b) < near && Flat(o.b, l.a) < near;
                    return forward || backward;
                });
                if (!same) {
                    l.id |= static_cast<uint32_t>(out.size()) & 0x3fffffffu;
                    out.push_back(l);
                }
                break;
            }
        }
    }
    return out;
}

}  // namespace rm::navigation
