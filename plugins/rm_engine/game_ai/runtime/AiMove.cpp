#include "rm_engine/game_ai/runtime/AiMove.h"

#include "base/Log.h"
#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"
#include "rm_engine/game_x_navigation/runtime/NavWorld.h"
#include "rm_engine/paths/runtime/PathMath.h"
#include "rm_engine/paths/runtime/PathWorld.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

namespace rm::game_ai {

namespace {

using game_production::Scene;
using game_production::SceneEntity;
using game_x_navigation::NavWorld;

constexpr float kRegoal = 0.5f;      // 追う: 相手がこれだけ動いたら行き先を直す
constexpr float kGiveUp = 20.f;      // 着かないまま、この秒たったら次へ (行けない所)
constexpr float kRetry = 0.5f;       // 点を選べなかった (ナビをまだ読んでいない) ときに、また選ぶまで
constexpr int kCirclePoints = 8;     // 円の道を見回る点の数

float Distance(Vec3 a, Vec3 b) {
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return std::sqrt(x * x + y * y + z * z);
}

// 種から 0..1 の数 (k 番目)。
float Unit(uint32_t seed, uint32_t k) {
    uint32_t h = WanderSeed(static_cast<int>(seed), k);
    return static_cast<float>(h >> 8) / static_cast<float>(1u << 24);
}

bool Flat(const SceneEntity& e) { return game_x_navigation::IsFlat(e); }

// `center` のまわり `radius` の中の、歩ける (らしい) 点。ナビメッシュの者はメッシュのでたらめな点 (まだ読んでいない: 無し)。
std::optional<Vec3> RandomNear(Scene& scene, MoverKind kind, bool flat, Vec3 center, float radius, uint32_t seed) {
    if (kind == MoverKind::Agent) {
        NavWorld* nav = game_x_navigation::FindNavWorld(scene);
        const game_x_navigation::NavSettings* settings = scene.Setting<game_x_navigation::NavSettings>();
        if (!nav || !settings || !nav->Loaded()) return std::nullopt;
        const Vec3 at = flat ? game_x_navigation::ToNav({center.x, center.y}) : center;
        NavWorld::Mesh* m = nav->MeshAt(at, 0, flat);
        if (!m || !m->mesh) return std::nullopt;
        const auto q = m->mesh->RandomPoint(at, std::max(radius, 0.01f), seed, nav->Filter(*settings));
        if (!q) return std::nullopt;
        if (!flat) return *q;
        const Vec2 p = game_x_navigation::FromNav(*q);
        return Vec3{p.x, p.y, 0};
    }
    if (kind == MoverKind::Side) {
        // (横の者: 左右だけ。行けない所はナビが近くまで)
        return Vec3{center.x + (Unit(seed, 0) * 2 - 1) * radius, center.y, 0};
    }
    // マス目の者: 円の中。
    const float angle = Unit(seed, 1) * 2 * std::numbers::pi_v<float>, r = std::sqrt(Unit(seed, 2)) * radius;
    return Vec3{center.x + std::cos(angle) * r, center.y + std::sin(angle) * r, 0};
}

void GoTo(Scene& scene, MoverKind kind, int id, bool flat, Vec3 p, Motion& m) {
    NavWorld& nav = game_x_navigation::NavWorldOf(scene);
    if (m.halted) {
        nav.Resume(id);
        m.halted = false;
    }
    switch (kind) {
        case MoverKind::Agent: nav.SetDestination(id, flat ? game_x_navigation::ToNav({p.x, p.y}) : p); break;
        case MoverKind::Side: nav.SetSideDestination(id, {p.x, p.y}); break;
        case MoverKind::Grid: nav.SetGridDestination(id, {p.x, p.y}); break;
        case MoverKind::None: break;
    }
    m.going = true;
    m.goal = p;
    m.goingTime = 0;
}

void Halt(Scene& scene, MoverKind kind, int id, Motion& m) {
    if (kind != MoverKind::None && !m.halted) {
        game_x_navigation::NavWorldOf(scene).Stop(id);
        m.halted = true;
    }
    m.going = false;
}

// 頼んだ行き先に着いた (ナビの「着いた」)。
// ナビメッシュの者: `p` に一番近いメッシュの上の点 (無い・まだ読んでいない: そのまま)。`from`: 自分 (どのメッシュか)。
Vec3 OnMesh(Scene& scene, MoverKind kind, bool flat, Vec3 from, Vec3 p) {
    if (kind != MoverKind::Agent) return p;
    NavWorld* nav = game_x_navigation::FindNavWorld(scene);
    const game_x_navigation::NavSettings* settings = scene.Setting<game_x_navigation::NavSettings>();
    if (!nav || !settings || !nav->Loaded()) return p;
    const Vec3 at = flat ? game_x_navigation::ToNav({from.x, from.y}) : from;
    NavWorld::Mesh* m = nav->MeshAt(at, 0, flat);
    if (!m || !m->mesh) return p;
    const Vec3 want = flat ? game_x_navigation::ToNav({p.x, p.y}) : p;
    const Vec3 half{4, 4, 4};
    auto q = m->mesh->ClosestPoint(want, half, nav->Filter(*settings));
    if (!q) q = m->mesh->ClosestPoint({(want.x + at.x) * 0.5f, (want.y + at.y) * 0.5f, (want.z + at.z) * 0.5f}, half, nav->Filter(*settings));
    if (!q) return p;
    if (!flat) return *q;
    const Vec2 v = game_x_navigation::FromNav(*q);
    return {v.x, v.y, 0};
}

bool Arrived(Scene& scene, MoverKind kind, int id) {
    const NavWorld* nav = game_x_navigation::FindNavWorld(scene);
    if (!nav) return false;
    switch (kind) {
        case MoverKind::Agent: {
            const NavWorld::Agent* a = nav->FindAgent(id);
            return a && a->arrived;
        }
        case MoverKind::Side: {
            const NavWorld::SideAgent* a = nav->FindSideAgent(id);
            return a && a->arrived;
        }
        case MoverKind::Grid: {
            const NavWorld::GridAgent* a = nav->FindGridAgent(id);
            return a && a->arrived;
        }
        case MoverKind::None: break;
    }
    return false;
}

}  // namespace

MoverKind MoverOf(const SceneEntity& e) {
    auto has = [&](const reflect::TypeDesc& t) { return e.FindComponent(t.name) != nullptr; };
    if (has(reflect::TypeOf<game_x_navigation::NavSideAgent>())) return MoverKind::Side;
    if (has(reflect::TypeOf<game_x_navigation::NavGridAgent>())) return MoverKind::Grid;
    if (has(reflect::TypeOf<game_x_navigation::NavAgent>())) return MoverKind::Agent;
    return MoverKind::None;
}

bool PatrolPoints(Scene& scene, const RuntimeRegistry* registry, int pathEntity, std::vector<Vec3>& points, std::vector<float>& waits, bool& closed) {
    points.clear();
    waits.clear();
    closed = false;
    if (pathEntity == 0) return false;
    const auto r = path::PathWorldOf(scene).ResolvePath(scene, registry, pathEntity);
    if (!r || !r->path || !r->line) return false;
    const path::PathLine& line = *r->line;
    closed = line.closed;
    if (line.circle) {
        for (int k = 0; k < kCirclePoints; ++k) {
            points.push_back(path::WorldPoseAt(line, r->frame, line.length * static_cast<float>(k) / kCirclePoints).position);
            waits.push_back(0.f);
        }
    } else {
        for (size_t i = 0; i < r->path->points.size(); ++i) {
            points.push_back(path::WorldPoseAt(line, r->frame, path::PointDistance(line, static_cast<int>(i))).position);
            waits.push_back(std::max(0.f, r->path->points[i].wait));
        }
    }
    return !points.empty();
}

bool Act(Scene& scene, const RuntimeRegistry* registry, SceneEntity& e, Vec3 self, const AiBrain& brain, const AiState& state, Board& board, Motion& m,
         float dt) {
    const int id = e.data.id;
    const MoverKind kind = MoverOf(e);
    const bool flat = Flat(e);
    if (!m.homeSet) {
        m.home = self;
        m.homeSet = true;
    }
    const bool entered = m.state != board.state;
    if (entered) {
        m.state = board.state;
        m.going = false;
        m.wait = -1;
        m.point = -1;
        m.searchAround = false;
        m.searchLeft = 0;
        m.searchCenter = board.known;
        m.attackClock = 0;
        m.attacks = 0;
        // 速さ (0: 部品のまま)。
        if (kind != MoverKind::None && state.action != AiAction::Script) {
            game_x_navigation::NavWorldOf(scene).SetSpeed(id, state.speed > 0 ? state.speed : std::numeric_limits<float>::quiet_NaN());
        }
    }
    if (m.going) m.goingTime += dt;
    // (攻撃は動く者が無くても、その場で届く相手に合図する: 砲台)
    const bool moves = state.action == AiAction::Patrol || state.action == AiAction::Chase || state.action == AiAction::Search || state.action == AiAction::Flee;
    if (moves && kind == MoverKind::None) {
        if (!m.warnedMover) {
            log::Warn("AI ({}): 状態「{}」で動くには「ナビの動く者」(か 横の / マス目の動く者) の部品が要ります", e.data.name, state.name);
            m.warnedMover = true;
        }
        board.arrived = false;
        return false;
    }
    bool attacked = false;
    // 頼んだ行き先に着いた (か、長く着かない: あきらめる)。
    const bool reached = m.going && (Arrived(scene, kind, id) || m.goingTime > kGiveUp);

    switch (state.action) {
        case AiAction::Wait: {
            if (entered) Halt(scene, kind, id, m);
            board.arrived = true;
            break;
        }
        case AiAction::Script: break;  // (何もしない)
        case AiAction::Chase: {
            if (!board.aware) {
                // (気づいていない: 行く所が無い)
                if (m.going) Halt(scene, kind, id, m);
                board.arrived = true;
                break;
            }
            if (!m.going || Distance(board.known, m.goal) > kRegoal) {
                GoTo(scene, kind, id, flat, board.known, m);
                board.arrived = false;
            } else if (Arrived(scene, kind, id)) {
                board.arrived = true;
            }
            break;
        }
        case AiAction::Attack: {
            if (!board.aware) {
                if (m.going) Halt(scene, kind, id, m);
                board.arrived = false;
                AttackDue(m.attackClock, state.attackInterval, dt, false);
                break;
            }
            const bool inRange = board.seen && Distance(self, board.known) <= std::max(0.f, state.attackRange);
            if (inRange) {
                if (m.going || entered) Halt(scene, kind, id, m);
                board.arrived = true;
            } else {
                if (kind != MoverKind::None && (!m.going || Distance(board.known, m.goal) > kRegoal)) GoTo(scene, kind, id, flat, board.known, m);
                board.arrived = false;
            }
            if (AttackDue(m.attackClock, state.attackInterval, dt, inRange)) {
                attacked = true;
                ++m.attacks;
            }
            break;
        }
        case AiAction::Flee: {
            const float keep = std::max(0.f, state.fleeDistance);
            if (!board.aware || Distance(self, board.known) >= keep) {
                if (m.going) Halt(scene, kind, id, m);
                board.arrived = true;
                break;
            }
            board.arrived = false;
            if (!m.going || reached || Distance(board.known, m.fleeFrom) > kRegoal) {
                // 相手から自分の向きへ、離れる距離より少し先 (着いたときに離れている)。
                const Vec3 away = FleePoint(self, board.known, keep + 1.f, flat, {self.x - m.home.x, self.y - m.home.y, self.z - m.home.z});
                GoTo(scene, kind, id, flat, OnMesh(scene, kind, flat, self, away), m);
                m.fleeFrom = board.known;
            }
            break;
        }
        case AiAction::Search: {
            if (entered || (!m.searchAround && !m.going)) {
                m.searchCenter = board.aware ? board.known : self;
                GoTo(scene, kind, id, flat, m.searchCenter, m);
                board.arrived = false;
                break;
            }
            if (!reached && m.going) break;
            if (!m.searchAround) {
                m.searchAround = true;
                m.searchLeft = std::max(0, state.searchPoints);
            } else if (m.searchLeft > 0) {
                --m.searchLeft;
            }
            if (m.searchLeft <= 0) {
                Halt(scene, kind, id, m);
                board.arrived = true;
                m.going = false;
                break;
            }
            if (const auto p = RandomNear(scene, kind, flat, m.searchCenter, state.searchRadius, WanderSeed(id, m.picks++))) {
                GoTo(scene, kind, id, flat, *p, m);
            } else {
                m.going = true;  // (選べない: 少し待って次の点)
                m.goingTime = kGiveUp - kRetry;
            }
            break;
        }
        case AiAction::Patrol: {
            std::vector<Vec3> points;
            std::vector<float> waits;
            bool closed = false;
            const int pathId = brain.patrol.id <= static_cast<uint64_t>(std::numeric_limits<int>::max()) ? static_cast<int>(brain.patrol.id) : 0;
            const bool onPath = PatrolPoints(scene, registry, pathId, points, waits, closed);
            if (pathId != 0 && !onPath && !m.warnedPath) {
                log::Warn("AI ({}): 「見回る道」の物に部品「道」がありません (うろうろします)", e.data.name);
                m.warnedPath = true;
            }
            // 待っている: 数えて、終わったら次の点へ。
            if (m.wait >= 0) {
                board.arrived = true;
                m.wait -= dt;
                if (m.wait >= 0) break;
                m.wait = -1;
                board.arrived = false;
                if (onPath) {
                    m.point = NextPatrolPoint(static_cast<int>(points.size()), m.point, m.dir, closed);
                    GoTo(scene, kind, id, flat, points[static_cast<size_t>(m.point)], m);
                } else {
                    m.going = false;  // (下で次のうろうろの点)
                }
                break;
            }
            if (onPath) {
                if (m.point < 0 || static_cast<size_t>(m.point) >= points.size()) {
                    // 始め: 一番近い点から。
                    size_t best = 0;
                    for (size_t i = 1; i < points.size(); ++i) {
                        if (Distance(points[i], self) < Distance(points[best], self)) best = i;
                    }
                    m.point = static_cast<int>(best);
                    GoTo(scene, kind, id, flat, points[best], m);
                } else if (!m.going) {
                    GoTo(scene, kind, id, flat, points[static_cast<size_t>(m.point)], m);
                } else if (reached) {
                    m.going = false;
                    m.wait = waits[static_cast<size_t>(m.point)];
                    board.arrived = true;
                }
                break;
            }
            // うろうろ: 始めにいた所のまわり。
            if (!m.going) {
                if (const auto p = RandomNear(scene, kind, flat, m.home, brain.wanderRadius, WanderSeed(id, m.picks++))) {
                    GoTo(scene, kind, id, flat, *p, m);
                    board.arrived = false;
                } else {
                    m.wait = kRetry;  // (ナビをまだ読んでいない: 少し待つ)
                }
            } else if (reached) {
                m.going = false;
                m.wait = std::max(0.f, brain.wanderWait);
                board.arrived = true;
            }
            break;
        }
    }
    return attacked;
}

}  // namespace rm::game_ai
