#include "rm_engine/game_x_navigation/editor/NavLines.h"

#include "editor/widgets/Theme.h"
#include "rm_engine/game_x_navigation/runtime/NavWorld.h"
#include "rm_engine/navigation/runtime/AutoLinks.h"

#include <algorithm>
#include <map>
#include <tuple>
#include <cmath>
#include <numbers>

namespace rm::game_x_navigation {

namespace {

namespace theme = editor::theme;
using game_production::DebugDraw;
using game_production::DebugSpace;

constexpr float kLift = 0.04f;  // 床に重ならないように、縁の線を少し上げる (m)

bool Chosen(std::span<const int> selection, bool all, int id) { return all || std::find(selection.begin(), selection.end(), id) != selection.end(); }

template <class T>
const T* Find(const game_production::SceneEntity& e) {
    const game_production::Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

}  // namespace

void BoundsLines(const navigation::NavBounds& b, Color color, DebugDraw& out) {
    if (!b.Valid()) return;
    auto at = [&](int i) { return Vec3{(i & 1) ? b.max.x : b.min.x, (i & 2) ? b.max.y : b.min.y, (i & 4) ? b.max.z : b.min.z}; };
    for (int i = 0; i < 8; ++i) {
        for (const int bit : {1, 2, 4}) {
            if (!(i & bit)) out.Add(DebugSpace::Space3D, at(i), at(i | bit), color, 0);
        }
    }
}

// 自動のつなぎの線 (焼いた物の中): 弧。両方向でなければ下りの向きの矢印。
void AutoLinkLines(const NavPreview& p, DebugDraw& out) {
    for (const navigation::NavLinkInput& l : p.info.links) {
        if (!(l.id & navigation::kAutoLinkBit)) continue;
        const float lift = (l.id & navigation::kAutoDropBit) ? 0.3f : 0.6f;
        auto at = [&](float t) {
            return Vec3{l.a.x + (l.b.x - l.a.x) * t, l.a.y + (l.b.y - l.a.y) * t + JumpLift(lift, t) + kLift, l.a.z + (l.b.z - l.a.z) * t};
        };
        for (int i = 0; i < 8; ++i) out.Add(DebugSpace::Space3D, at(i / 8.f), at((i + 1) / 8.f), theme::NavLink().Alpha(0.7f), 0);
        if (!l.both) out.Add(DebugSpace::Space3D, l.b, {l.b.x, l.b.y + 0.25f, l.b.z}, theme::NavLink(), 0);
    }
}

void MeshLines(const NavPreview& p, DebugDraw& out) {
    if (!p.ok) return;
    AutoLinkLines(p, out);
    const Color edge = theme::SceneNavEdge(), inner = theme::SceneNavInner();
    for (const navigation::NavEdge& e : p.edges) {
        out.Add(DebugSpace::Space3D, {e.a.x, e.a.y + kLift, e.a.z}, {e.b.x, e.b.y + kLift, e.b.z}, e.border ? edge : inner, 0);
    }
}

void AreaLines(const game_production::Scene& scene, const Worlds& worlds, std::span<const int> selection, bool all, DebugDraw& out, bool flat) {
    if (!all && selection.empty()) return;
    const NavSettings* settings = scene.Setting<NavSettings>();
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const NavArea* a = Find<NavArea>(*t.entity);
        if (!a || IsFlat(*t.entity) != flat || !Chosen(selection, all, t.entity->data.id)) continue;
        const NavAreaKind* kind = settings ? FindAreaKind(*settings, AreaIdOfCode(AreaCodeOf(a->area))) : nullptr;
        Color color = a->closed ? theme::SceneNavClosed() : flat && a->wall ? theme::SceneNavObstacle() : kind ? kind->color : theme::SceneArea();
        if (!t.activeInHierarchy) color = color.Alpha(0.35f);
        const auto w = worlds.find(t.entity->data.id);
        const space3d::Mat4 world = w != worlds.end() ? w->second : space3d::Mat4{};
        if (flat || a->shape == NavAreaShape::Polygon) {  // 平らな形 (長方形・円・多角形) の縁
            const std::vector<Vec2> pts = AreaPoints(*a, flat);
            const float half = flat ? 0.f : std::fabs(a->size.y) * 0.5f;
            for (size_t i = 0; i < pts.size(); ++i) {
                const Vec2 p = pts[i], q = pts[(i + 1) % pts.size()];
                for (const float y : {-half, half}) {
                    out.Add(DebugSpace::Space3D, space3d::TransformPoint(world, {p.x, y, p.y}), space3d::TransformPoint(world, {q.x, y, q.y}), color, 0);
                    if (flat) break;
                }
                if (!flat) out.Add(DebugSpace::Space3D, space3d::TransformPoint(world, {p.x, -half, p.y}), space3d::TransformPoint(world, {p.x, half, p.y}), color, 0);
            }
            continue;
        }
        const Vec3 h{std::fabs(a->size.x) * 0.5f, std::fabs(a->size.y) * 0.5f, std::fabs(a->size.z) * 0.5f};
        auto line = [&](Vec3 p, Vec3 q) { out.Add(DebugSpace::Space3D, space3d::TransformPoint(world, p), space3d::TransformPoint(world, q), color, 0); };
        if (a->shape == NavAreaShape::Cylinder) {
            constexpr int kSides = 32;
            constexpr float kTurn = 2 * std::numbers::pi_v<float> / kSides;
            for (const float y : {-h.y, h.y}) {
                for (int i = 0; i < kSides; ++i) {
                    const float a0 = kTurn * static_cast<float>(i), a1 = kTurn * static_cast<float>(i + 1);
                    line({std::cos(a0) * h.x, y, std::sin(a0) * h.x}, {std::cos(a1) * h.x, y, std::sin(a1) * h.x});
                }
            }
            for (int i = 0; i < 4; ++i) {
                const float an = kTurn * static_cast<float>(i * kSides / 4);
                line({std::cos(an) * h.x, -h.y, std::sin(an) * h.x}, {std::cos(an) * h.x, h.y, std::sin(an) * h.x});
            }
            continue;
        }
        auto corner = [&](int i) { return Vec3{(i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z}; };
        for (int i = 0; i < 8; ++i) {
            for (const int bit : {1, 2, 4}) {
                if (!(i & bit)) line(corner(i), corner(i | bit));
            }
        }
    }
}

void LinkLines(const game_production::Scene& scene, const Worlds& worlds, std::span<const int> selection, bool all, DebugDraw& out, bool flat) {
    if (!all && selection.empty()) return;
    for (const navigation::NavLinkInput& l : LinksOf(scene, worlds)) {
        if (!Chosen(selection, all, static_cast<int>(l.id))) continue;
        const game_production::SceneEntity* e = scene.Find(static_cast<int>(l.id));
        const NavLink* link = e ? Find<NavLink>(*e) : nullptr;
        if (!link || IsFlat(*e) != flat) continue;
        Color color = theme::NavLink();
        if (!link->enabled) color = color.Alpha(0.35f);
        // 弧 (跳ぶ線は跳ぶ高さ。ほかは距離に合わせた低い弧)。
        const float dx = l.b.x - l.a.x, dz = l.b.z - l.a.z;
        const float span = std::sqrt(dx * dx + dz * dz);
        const float lift = link->move == NavLinkMove::Jump ? std::max(0.f, link->jumpHeight) : std::min(1.f, span * 0.15f + 0.1f);
        constexpr int kSteps = 16;
        // (2D の弧は平面の上へ)
        auto at = [&](float t) {
            return flat ? Vec3{l.a.x + dx * t, kLift, l.a.z + dz * t + JumpLift(lift, t)}
                        : Vec3{l.a.x + dx * t, l.a.y + (l.b.y - l.a.y) * t + JumpLift(lift, t) + kLift, l.a.z + dz * t};
        };
        for (int i = 0; i < kSteps; ++i) {
            out.Add(DebugSpace::Space3D, at(static_cast<float>(i) / kSteps), at(static_cast<float>(i + 1) / kSteps), color, 0);
        }
        // 向きの矢印 (終わり。両方向なら始めにも) と、始めと終わりの丸 (つながる所)。
        auto arrow = [&](float t0, float t1) {
            const Vec3 p = at(t1), q = at(t0);
            const float ax = p.x - q.x, az = p.z - q.z;
            const float n = std::max(1e-4f, std::sqrt(ax * ax + az * az));
            const float s = 0.3f;
            out.Add(DebugSpace::Space3D, p, {p.x - ax / n * s - az / n * s * 0.6f, p.y + 0.05f, p.z - az / n * s + ax / n * s * 0.6f}, color, 0);
            out.Add(DebugSpace::Space3D, p, {p.x - ax / n * s + az / n * s * 0.6f, p.y + 0.05f, p.z - az / n * s - ax / n * s * 0.6f}, color, 0);
        };
        arrow(0.9f, 1.f);
        if (l.both) arrow(0.1f, 0.f);
        for (const Vec3 c : {l.a, l.b}) {
            constexpr int kSides = 16;
            constexpr float kTurn = 2 * std::numbers::pi_v<float> / kSides;
            for (int i = 0; i < kSides; ++i) {
                const float a0 = kTurn * static_cast<float>(i), a1 = kTurn * static_cast<float>(i + 1);
                out.Add(DebugSpace::Space3D, {c.x + std::cos(a0) * l.radius, c.y + kLift, c.z + std::sin(a0) * l.radius},
                        {c.x + std::cos(a1) * l.radius, c.y + kLift, c.z + std::sin(a1) * l.radius}, color, 0);
            }
        }
    }
}

void ObstacleLines(const game_production::Scene& scene, const Worlds& worlds, std::span<const int> selection, bool all, DebugDraw& out, bool flat) {
    if (!all && selection.empty()) return;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const NavObstacle* o = Find<NavObstacle>(*t.entity);
        if (!o || IsFlat(*t.entity) != flat || !Chosen(selection, all, t.entity->data.id)) continue;
        const auto w = worlds.find(t.entity->data.id);
        const space3d::Mat4 world = w != worlds.end() ? w->second : space3d::Mat4{};
        Color color = theme::SceneNavObstacle();
        if (!t.activeInHierarchy) color = color.Alpha(0.35f);
        const Vec3 h{std::fabs(o->size.x) * 0.5f, std::fabs(o->size.y) * 0.5f, std::fabs(o->size.z) * 0.5f};
        auto line = [&](Vec3 p, Vec3 q) { out.Add(DebugSpace::Space3D, space3d::TransformPoint(world, p), space3d::TransformPoint(world, q), color, 0); };
        if (flat) {  // 平面の形: 円か長方形 (X と Y)
            const float hz = std::fabs(o->size.y) * 0.5f;
            if (o->shape == NavObstacleShape::Cylinder) {
                constexpr int kSides = 24;
                constexpr float kTurn = 2 * std::numbers::pi_v<float> / kSides;
                for (int i = 0; i < kSides; ++i) {
                    const float a0 = kTurn * static_cast<float>(i), a1 = kTurn * static_cast<float>(i + 1);
                    line({std::cos(a0) * h.x, 0, std::sin(a0) * h.x}, {std::cos(a1) * h.x, 0, std::sin(a1) * h.x});
                }
            } else {
                const Vec3 k[4] = {{-h.x, 0, -hz}, {h.x, 0, -hz}, {h.x, 0, hz}, {-h.x, 0, hz}};
                for (int i = 0; i < 4; ++i) line(k[i], k[(i + 1) % 4]);
            }
            continue;
        }
        if (o->shape == NavObstacleShape::Cylinder) {
            constexpr int kSides = 24;
            constexpr float kTurn = 2 * std::numbers::pi_v<float> / kSides;
            for (const float y : {-h.y, h.y}) {
                for (int i = 0; i < kSides; ++i) {
                    const float a0 = kTurn * static_cast<float>(i), a1 = kTurn * static_cast<float>(i + 1);
                    line({std::cos(a0) * h.x, y, std::sin(a0) * h.x}, {std::cos(a1) * h.x, y, std::sin(a1) * h.x});
                }
            }
            for (int i = 0; i < 4; ++i) {
                const float an = kTurn * static_cast<float>(i * kSides / 4);
                line({std::cos(an) * h.x, -h.y, std::sin(an) * h.x}, {std::cos(an) * h.x, h.y, std::sin(an) * h.x});
            }
            continue;
        }
        auto corner = [&](int i) { return Vec3{(i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z}; };
        for (int i = 0; i < 8; ++i) {
            for (const int bit : {1, 2, 4}) {
                if (!(i & bit)) line(corner(i), corner(i | bit));
            }
        }
    }
}

void AgentLines(const game_production::Scene& scene, const Worlds& worlds, std::span<const int> selection, bool all, DebugDraw& out, bool flat) {
    if (!all && selection.empty()) return;
    const NavSettings* settings = scene.Setting<NavSettings>();
    // (Play 中だけ、動いているコピーがナビの世界を持つ。読むだけ)
    const NavWorld* world = FindNavWorld(const_cast<game_production::Scene&>(scene));
    const Color ring = theme::SceneNavAgent(), desired = theme::SceneNavDesired(), route = theme::NavRoute();
    std::vector<Vec3> path;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const NavAgent* a = Find<NavAgent>(*t.entity);
        const int id = t.entity->data.id;
        if (flat && Find<NavGridAgent>(*t.entity) && Chosen(selection, all, id)) {
            // マス目の動く者: 今いる所の四角と、Play 中は残りの道。
            const auto w = worlds.find(id);
            const Vec3 c = w != worlds.end() ? Vec3{w->second.m[3][0], kLift, w->second.m[3][2]} : Vec3{};
            constexpr float s = 0.35f;
            const Vec3 k[4] = {{c.x - s, c.y, c.z - s}, {c.x + s, c.y, c.z - s}, {c.x + s, c.y, c.z + s}, {c.x - s, c.y, c.z + s}};
            const Color col = t.activeInHierarchy ? ring : ring.Alpha(0.35f);
            for (int i = 0; i < 4; ++i) out.Add(DebugSpace::Space3D, k[i], k[(i + 1) % 4], col, 0);
            if (const NavWorld::GridAgent* g = world ? world->FindGridAgent(id) : nullptr) {
                Vec3 prev = c;
                for (const navigation::GridCell cell : g->path) {
                    for (const NavGridData& grid : world->Grids()) {
                        if (grid.key != g->grid) continue;
                        const Vec3 next = ToNav(GridCellCenter(grid, cell));
                        out.Add(DebugSpace::Space3D, {prev.x, kLift * 2, prev.z}, {next.x, kLift * 2, next.z}, route, 0);
                        prev = next;
                    }
                }
            }
        }
        if (!a || IsFlat(*t.entity) != flat || !Chosen(selection, all, id)) continue;
        const NavAgentType* type = settings ? FindAgentType(*settings, a->agentType) : nullptr;
        const float r = type ? std::max(type->radius, 0.05f) : 0.3f;
        const auto w = worlds.find(id);
        const Vec3 c = w != worlds.end() ? Vec3{w->second.m[3][0], w->second.m[3][1] + kLift, w->second.m[3][2]} : Vec3{};
        const Color col = t.activeInHierarchy ? ring : ring.Alpha(0.35f);
        constexpr int kSides = 24;
        constexpr float kTurn = 2 * std::numbers::pi_v<float> / kSides;
        for (int i = 0; i < kSides; ++i) {
            const float a0 = kTurn * static_cast<float>(i), a1 = kTurn * static_cast<float>(i + 1);
            out.Add(DebugSpace::Space3D, {c.x + std::cos(a0) * r, c.y, c.z + std::sin(a0) * r}, {c.x + std::cos(a1) * r, c.y, c.z + std::sin(a1) * r}, col, 0);
        }
        const NavWorld::Agent* ag = world ? world->FindAgent(id) : nullptr;
        if (!ag || ag->index < 0) continue;
        const NavWorld::Mesh& m = world->Meshes()[static_cast<size_t>(ag->mesh)];
        if (m.crowd && ag->hasTarget) {
            m.crowd->Path(ag->index, path);
            for (size_t i = 1; i < path.size(); ++i) {
                out.Add(DebugSpace::Space3D, {path[i - 1].x, path[i - 1].y + kLift * 2, path[i - 1].z}, {path[i].x, path[i].y + kLift * 2, path[i].z}, route, 0);
            }
        }
        const Vec3 v = ag->view.velocity, d = ag->view.desired;
        out.Add(DebugSpace::Space3D, c, {c.x + v.x * 0.5f, c.y, c.z + v.z * 0.5f}, ring, 0);
        out.Add(DebugSpace::Space3D, {c.x, c.y + 0.05f, c.z}, {c.x + d.x * 0.5f, c.y + 0.05f, c.z + d.z * 0.5f}, desired, 0);
    }
}

void NavSceneLines(editor::SoftwareHost& host, const game_production::Scene& scene, std::span<const int> selection, bool all, DebugDraw& out) {
    if (!all && selection.empty()) return;
    const Worlds worlds = WorldsOf(scene);
    DebugDraw flat;  // 2D の物の線 (ナビの空間で作って、平面の線にする)
    for (const NavVolume& v : Volumes(scene, worlds)) {
        if (!Chosen(selection, all, v.entity)) continue;
        DebugDraw& to = v.flat ? flat : out;
        BoundsLines(v.bounds, v.active ? theme::SceneNavVolume() : theme::SceneNavVolume().Alpha(0.35f), to);
        if (const NavPreview* p = FindPreview(host, v.volume.baked)) MeshLines(*p, to);
    }
    for (const SideVolume& v : SideVolumes(scene, worlds)) {
        if (!Chosen(selection, all, v.entity)) continue;
        navigation::NavBounds b{{v.min.x, 0, v.min.y}, {v.max.x, 0, v.max.y}};
        BoundsLines(b, v.active ? theme::SceneNavVolume() : theme::SceneNavVolume().Alpha(0.35f), flat);
        if (const navigation::SideGraph* g = FindSidePreview(host, scene, worlds, v)) SideLines(*g, flat);
    }
    // はしご (ナビ): 長方形と、登る真ん中の線。
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const NavLadder* ladder = Find<NavLadder>(*t.entity);
        if (!ladder || !Chosen(selection, all, t.entity->data.id)) continue;
        const auto w = worlds.find(t.entity->data.id);
        const std::vector<Vec2> box = LadderOutline(*ladder, w != worlds.end() ? w->second : space3d::Mat4{});
        const Color color = t.activeInHierarchy ? theme::NavLink() : theme::NavLink().Alpha(0.35f);
        for (size_t i = 0; i < box.size(); ++i) flat.Add(DebugSpace::Space3D, ToNav(box[i]), ToNav(box[(i + 1) % box.size()]), color, 0);
        const Vec2 lo{(box[0].x + box[1].x) * 0.5f, (box[0].y + box[1].y) * 0.5f}, hi{(box[2].x + box[3].x) * 0.5f, (box[2].y + box[3].y) * 0.5f};
        flat.Add(DebugSpace::Space3D, ToNav(lo), ToNav(hi), color, 0);
    }
    // 横の動く者: Play 中は残りの道。
    if (const NavWorld* world = FindNavWorld(const_cast<game_production::Scene&>(scene))) {
        for (const game_production::TreeEntry& t : scene.TreeOrder()) {
            if (!Chosen(selection, all, t.entity->data.id)) continue;
            const NavWorld::SideAgent* a = world->FindSideAgent(t.entity->data.id);
            if (!a) continue;
            Vec2 prev = a->at;
            std::vector<Vec2> line;
            for (const navigation::SideStep& s : a->path) {
                line.clear();
                navigation::SideStepPoints(prev, s, line);
                for (const Vec2& q : line) flat.Add(DebugSpace::Space3D, ToNav(prev), ToNav(q), theme::NavRoute(), 0), prev = q;
            }
        }
    }
    AreaLines(scene, worlds, selection, all, out);
    AreaLines(scene, worlds, selection, all, flat, true);
    AgentLines(scene, worlds, selection, all, out);
    AgentLines(scene, worlds, selection, all, flat, true);
    LinkLines(scene, worlds, selection, all, out);
    ObstacleLines(scene, worlds, selection, all, out);
    LinkLines(scene, worlds, selection, all, flat, true);
    ObstacleLines(scene, worlds, selection, all, flat, true);
    AddFlatLines(flat, out);
}

void SideLines(const navigation::SideGraph& g, DebugDraw& out) {
    const int n = static_cast<int>(g.Nodes());
    const std::vector<int>& group = g.Groups();  // 歩いてつながる組
    const Color walk = theme::SceneNavEdge(), jump = theme::NavLink(), fall = theme::SceneNavDesired();
    auto at = [](Vec2 p) { return ToNav({p.x, p.y + kLift}); };
    struct Best {
        int a, b;
        navigation::SideLink link;
        float cost;
    };
    std::map<std::tuple<int, int, int>, Best> links;
    for (int i = 0; i < n; ++i) {
        for (const navigation::SideLink& l : g.Links(i)) {
            if (l.move == navigation::SideMove::Walk) {
                if (l.to > i) out.Add(DebugSpace::Space3D, at(g.Node(i)), at(g.Node(l.to)), walk, 0);
                continue;
            }
            const auto key = std::tuple{group[static_cast<size_t>(i)], group[static_cast<size_t>(l.to)], static_cast<int>(l.move)};
            const auto found = links.find(key);
            if (found == links.end() || l.cost < found->second.cost) links[key] = {i, l.to, l, l.cost};
        }
    }
    std::vector<Vec2> line;
    for (const auto& [key, best] : links) {
        // 跳ぶ・登る・乗る: 跳ぶ線の色 / 落ちる・降りる・滑る: 落ちる線の色。
        const navigation::SideMove move = best.link.move;
        const Color color = move == navigation::SideMove::Jump || move == navigation::SideMove::Climb || move == navigation::SideMove::Ride ? jump : fall;
        Vec2 prev = g.Node(best.a);
        line.clear();
        navigation::SideStepPoints(prev, {g.Node(best.b), move, best.link.apex, best.link.ladderX, best.link.platform}, line);
        for (const Vec2& q : line) out.Add(DebugSpace::Space3D, at(prev), at(q), color, 0), prev = q;
    }
    // 動く床の上の面の真ん中が通る所 (乗り場を作るのに使った道)。
    for (const navigation::SidePlatform& pf : g.Platforms()) {
        const size_t count = pf.track.size(), every = std::max<size_t>(1, count / 200);
        for (size_t k = every; k < count; k += every) out.Add(DebugSpace::Space3D, at(pf.track[k - every]), at(pf.track[k]), jump, 0);
        if (pf.closed && count > 1) out.Add(DebugSpace::Space3D, at(pf.track[(count - 1) / every * every]), at(pf.track[0]), jump, 0);
    }
}

void AddFlatLines(const DebugDraw& nav, DebugDraw& out) {
    for (const game_production::DebugLine& l : nav.Lines()) {
        // (真上から見ると点になる縦の線は描かない)
        if (std::fabs(l.a.x - l.b.x) + std::fabs(l.a.z - l.b.z) < 1e-4f) continue;
        out.Add(DebugSpace::Space2D, {l.a.x, l.a.z, 0}, {l.b.x, l.b.z, 0}, l.color, 0);
    }
}

}  // namespace rm::game_x_navigation
