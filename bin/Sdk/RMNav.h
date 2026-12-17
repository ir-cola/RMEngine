// RMNav.h - スクリプト用のナビゲーション (つなぎ ゲーム制作 × ナビゲーション が提供する。中身は Recast / Detour)。
//
// シーンに部品「ナビメッシュ」を置いて「ナビ」タブで焼き、歩かせる物に部品「ナビの動く者」を付ける。そのうえで:
//
//   #include "RMNav.h"
//   rm::NavAgent agent(self);
//   agent.SetDestination(target);        // 行き先 (道は次の刻みから探す)
//   agent.Stop();  agent.Resume();
//   bool waiting = agent.PathPending();  // まだ道を探している
//   bool partial = agent.PathPartial();  // 行き先まで行けない (一番近い所へ行く)
//   float left   = agent.RemainingDistance();
//   rm::Vec3 v   = agent.Velocity();
//   agent.SetSpeed(5.0f);
//   agent.Warp(pos);                     // 道を捨ててその場所へ (ナビメッシュの上の一番近い点)
//
//   std::vector<rm::Vec3> path;
//   if (rm::Nav::FindPath(a, b, path)) { ... }      // 動く者なしで道だけ
//   bool clear = rm::Nav::Raycast(a, b);             // まっすぐ歩けるか
//   rm::Vec3 p  = rm::Nav::ClosestPoint(clicked);
//   rm::Vec3 r  = rm::Nav::RandomPoint(center, 10.0f);
//   rm::Nav::SetAreaCost("沼", 5.0f);                // エリアの費用をゲームの中で変える
//   rm::Nav::SetAreaOpen("立入禁止", true);          // 通れないエリアの種類を通れるように
//   rm::Nav::SetAreaClosed(door, true);              // 部品「ナビのエリア」の物を閉じる (扉。焼き直さない)
//   rm::Nav::SetLinkEnabled(ladder, false);          // 部品「つなぎの線」の物を使えなくする
//   agent.CompleteLink();                            // 「スクリプトにまかせる」線を渡り終えた (終わりへ移って続ける)
//
//   // 2D (部品「ナビメッシュ 2D」と Transform 2D の動く者)
//   agent.SetDestination(rm::Vec2{x, y});
//   std::vector<rm::Vec2> way;  rm::Nav2D::FindPath(a2, b2, way);
//   // マス目 (タイルマップ。部品「マス目の動く者」)
//   rm::NavGridAgent grid(self);  grid.SetDestination(target2);   // そのマスへ 1 マスずつ
//   rm::NavSideAgent side(self);  side.SetDestination(target2);   // 横スクロール: 歩く・跳ぶ・落ちる
//   rm::NavGrid::FindPath(a2, b2, way, 4);                        // 4 / 8 / 16 方向
//   rm::Nav::RebakeAll();                                        // 壁を壊した後など (裏で焼いて差し替える)
//
//   void Enemy::OnEvent(rm::Entity self, const rm::Event& e) {
//       if (e.Is("NavArrived")) { ... }              // 着いた (動く者のエンティティへ)
//       if (e.Is("NavLink")) { ... }                 // 「スクリプトにまかせる」線の始めに来た (e.text: 線の名前・e.entity: 線)
//   }
//
// ナビメッシュは最初の固定の刻みで読むので、BeginPlay の中ではまだ道を探せない (行き先は覚えておく: 頼んでよい)。
// プラグインが無い・ナビメッシュが無いと何も起きず、取得は 0 を返す。
#pragma once

#include "RM.h"
#include "RMNavAbi.h"

#include <vector>

namespace rm {

namespace Nav {
namespace detail {
inline const RmNavApi* Api() { return Part<RmNavApi>(RM_PART_NAV, RM_PART_NAV_VERSION); }
inline const RmNavApi2* Api2() { return Part<RmNavApi2>(RM_PART_NAV, RM_PART_NAV_VERSION2); }
inline const RmNavApi3* Api3() { return Part<RmNavApi3>(RM_PART_NAV, RM_PART_NAV_VERSION3); }
inline const RmNavApi4* Api4() { return Part<RmNavApi4>(RM_PART_NAV, RM_PART_NAV_VERSION4); }
inline std::vector<Vec2> Points2D(const float* p, int n) {
    std::vector<Vec2> out;
    for (int i = 0; i < n; ++i) out.push_back({p[i * 2], p[i * 2 + 1]});
    return out;
}
}  // namespace detail

inline bool SetAreaClosed(Entity area, bool closed) {
    const RmNavApi2* api = detail::Api2();
    return api && api->setAreaClosed(rm::Api()->ctx, area.id, closed ? 1 : 0) != 0;
}
inline bool SetLinkEnabled(Entity link, bool enabled) {
    const RmNavApi2* api = detail::Api2();
    return api && api->setLinkEnabled(rm::Api()->ctx, link.id, enabled ? 1 : 0) != 0;
}
// ゲームの中で焼き直す (壁を壊した・足した後)。裏で焼いて、終わったら差し替える。
inline bool Rebake(Entity volume) {
    const RmNavApi4* api = detail::Api4();
    return api && api->rebake(rm::Api()->ctx, volume.id) != 0;
}
inline bool RebakeAll() {
    const RmNavApi4* api = detail::Api4();
    return api && api->rebake(rm::Api()->ctx, 0) != 0;
}
inline bool IsRebaking() {
    const RmNavApi4* api = detail::Api4();
    return api && api->isRebaking(rm::Api()->ctx) != 0;
}

// 道 (角の点。始めと終わりを含む)。行き先まで行けないときも、一番近い所までの道で true (`partial` が true)。
inline bool FindPath(Vec3 a, Vec3 b, std::vector<Vec3>& out, bool* partial = nullptr) {
    out.clear();
    const RmNavApi* api = detail::Api();
    if (!api) return false;
    const float fa[3] = {a.x, a.y, a.z}, fb[3] = {b.x, b.y, b.z};
    float pts[3 * 256];
    int n = 0;
    const int r = api->findPath(rm::Api()->ctx, fa, fb, pts, 256, &n);
    for (int i = 0; i < n; ++i) out.push_back({pts[i * 3], pts[i * 3 + 1], pts[i * 3 + 2]});
    if (partial) *partial = r == 2;
    return r != 0;
}
inline bool Raycast(Vec3 a, Vec3 b) {
    const RmNavApi* api = detail::Api();
    const float fa[3] = {a.x, a.y, a.z}, fb[3] = {b.x, b.y, b.z};
    return api && api->raycast(rm::Api()->ctx, fa, fb) != 0;
}
// ナビメッシュの上の一番近い点 (無い: `p` のまま)。
inline Vec3 ClosestPoint(Vec3 p) {
    const RmNavApi* api = detail::Api();
    const float f[3] = {p.x, p.y, p.z};
    float o[3] = {p.x, p.y, p.z};
    if (api) api->closestPoint(rm::Api()->ctx, f, o);
    return {o[0], o[1], o[2]};
}
// `center` から `radius` 以内の歩ける所のでたらめな点 (無い: `center` のまま)。
inline Vec3 RandomPoint(Vec3 center, float radius) {
    const RmNavApi* api = detail::Api();
    const float f[3] = {center.x, center.y, center.z};
    float o[3] = {center.x, center.y, center.z};
    if (api) api->randomPoint(rm::Api()->ctx, f, radius, o);
    return {o[0], o[1], o[2]};
}
inline bool SetAreaCost(const char* name, float cost) {
    const RmNavApi* api = detail::Api();
    return api && api->setAreaCost(rm::Api()->ctx, name, cost) != 0;
}
inline bool SetAreaOpen(const char* name, bool open) {
    const RmNavApi* api = detail::Api();
    return api && api->setAreaOpen(rm::Api()->ctx, name, open ? 1 : 0) != 0;
}
}  // namespace Nav

// 部品「ナビの動く者」のある物。
class NavAgent {
public:
    explicit NavAgent(Entity e) : e_(e) {}
    bool SetDestination(Vec2 target) const { return SetDestination(Vec3{target.x, target.y, 0}); }
    bool SetDestination(Vec3 target) const {
        const RmNavApi* api = Nav::detail::Api();
        const float f[3] = {target.x, target.y, target.z};
        return api && api->setDestination(rm::Api()->ctx, e_.id, f) != 0;
    }
    bool Stop() const {
        const RmNavApi* api = Nav::detail::Api();
        return api && api->stop(rm::Api()->ctx, e_.id) != 0;
    }
    bool Resume() const {
        const RmNavApi* api = Nav::detail::Api();
        return api && api->resume(rm::Api()->ctx, e_.id) != 0;
    }
    bool SetSpeed(float speed) const {
        const RmNavApi* api = Nav::detail::Api();
        return api && api->setSpeed(rm::Api()->ctx, e_.id, speed) != 0;
    }
    bool Warp(Vec3 p) const {
        const RmNavApi* api = Nav::detail::Api();
        const float f[3] = {p.x, p.y, p.z};
        return api && api->warp(rm::Api()->ctx, e_.id, f) != 0;
    }
    bool CompleteLink() const {
        const RmNavApi2* api = Nav::detail::Api2();
        return api && api->completeLink(rm::Api()->ctx, e_.id) != 0;
    }
    bool OnMesh() const { return State().onMesh != 0; }
    bool HasPath() const { return State().hasPath != 0; }
    bool PathPending() const { return State().pending != 0; }
    bool PathPartial() const { return State().partial != 0; }
    bool Arrived() const { return State().arrived != 0; }
    float RemainingDistance() const { return State().remaining; }
    Vec3 Velocity() const {
        const RmNavAgentState s = State();
        return {s.velocity[0], s.velocity[1], s.velocity[2]};
    }
    Vec3 DesiredVelocity() const {
        const RmNavAgentState s = State();
        return {s.desired[0], s.desired[1], s.desired[2]};
    }

private:
    RmNavAgentState State() const {
        RmNavAgentState s{};
        const RmNavApi* api = Nav::detail::Api();
        if (api) api->state(rm::Api()->ctx, e_.id, &s);
        return s;
    }
    Entity e_;
};

// 2D のナビメッシュ (点は平面の x, y)。
namespace Nav2D {
inline bool FindPath(Vec2 a, Vec2 b, std::vector<Vec2>& out, bool* partial = nullptr) {
    out.clear();
    const RmNavApi3* api = Nav::detail::Api3();
    const float fa[2] = {a.x, a.y}, fb[2] = {b.x, b.y};
    float pts[2 * 256];
    int n = 0;
    const int r = api ? api->findPath2D(rm::Api()->ctx, fa, fb, pts, 256, &n) : 0;
    out = Nav::detail::Points2D(pts, n);
    if (partial) *partial = r == 2;
    return r != 0;
}
inline bool Raycast(Vec2 a, Vec2 b) {
    const RmNavApi3* api = Nav::detail::Api3();
    const float fa[2] = {a.x, a.y}, fb[2] = {b.x, b.y};
    return api && api->raycast2D(rm::Api()->ctx, fa, fb) != 0;
}
inline Vec2 ClosestPoint(Vec2 p) {
    const RmNavApi3* api = Nav::detail::Api3();
    const float f[2] = {p.x, p.y};
    float o[2] = {p.x, p.y};
    if (api) api->closestPoint2D(rm::Api()->ctx, f, o);
    return {o[0], o[1]};
}
inline Vec2 RandomPoint(Vec2 center, float radius) {
    const RmNavApi3* api = Nav::detail::Api3();
    const float f[2] = {center.x, center.y};
    float o[2] = {center.x, center.y};
    if (api) api->randomPoint2D(rm::Api()->ctx, f, radius, o);
    return {o[0], o[1]};
}
}  // namespace Nav2D

// マス目 (タイルマップ) の道だけ: マスの真ん中を順に。
namespace NavGrid {
inline bool FindPath(Vec2 a, Vec2 b, std::vector<Vec2>& out, int directions = 4) {
    out.clear();
    const RmNavApi3* api = Nav::detail::Api3();
    const float fa[2] = {a.x, a.y}, fb[2] = {b.x, b.y};
    float pts[2 * 512];
    int n = 0;
    const int r = api ? api->gridFindPath(rm::Api()->ctx, fa, fb, directions, pts, 512, &n) : 0;
    out = Nav::detail::Points2D(pts, n);
    return r != 0;
}
}  // namespace NavGrid

// 部品「横の動く者」のある物 (横スクロール: 行き先の下の足場へ。歩く・跳ぶ・落ちる。着いたら NavArrived、
// 跳ぶ / 落ちる / すり抜け床から降りる始めに NavJump: e.number 0 / 1 / 2)。部品「横から見るナビ」が要る。
class NavSideAgent {
public:
    explicit NavSideAgent(Entity e) : agent_(e) {}
    bool SetDestination(Vec2 target) const { return agent_.SetDestination(target); }
    bool Stop() const { return agent_.Stop(); }
    bool Resume() const { return agent_.Resume(); }
    bool SetSpeed(float speed) const { return agent_.SetSpeed(speed); }
    bool Arrived() const { return agent_.Arrived(); }
    bool HasPath() const { return agent_.HasPath(); }
    float RemainingDistance() const { return agent_.RemainingDistance(); }
    Vec2 Velocity() const {
        const Vec3 v = agent_.Velocity();
        return {v.x, v.y};
    }

private:
    NavAgent agent_;
};

// 部品「マス目の動く者」のある物 (行き先はそのマス。着いたら NavArrived)。
class NavGridAgent {
public:
    explicit NavGridAgent(Entity e) : agent_(e) {}
    bool SetDestination(Vec2 target) const { return agent_.SetDestination(target); }
    bool Stop() const { return agent_.Stop(); }  // (向かっているマスまでは進む)
    bool Resume() const { return agent_.Resume(); }
    bool SetSpeed(float cellsPerSecond) const { return agent_.SetSpeed(cellsPerSecond); }
    bool Arrived() const { return agent_.Arrived(); }
    bool HasPath() const { return agent_.HasPath(); }
    float RemainingDistance() const { return agent_.RemainingDistance(); }
    Vec2 Velocity() const {
        const Vec3 v = agent_.Velocity();
        return {v.x, v.y};
    }

private:
    NavAgent agent_;
};

}  // namespace rm
