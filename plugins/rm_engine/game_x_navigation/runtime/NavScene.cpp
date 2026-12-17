#include "rm_engine/game_x_navigation/runtime/NavScene.h"

#include "rm_engine/navigation/runtime/Bake.h"

#include "base/Json.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <numbers>
#include <unordered_map>
#include <unordered_set>

namespace rm::game_x_navigation {

namespace {

using game_production::Component;
using game_production::Scene;
using game_production::SceneEntity;
using navigation::NavBounds;

template <class T>
const T* Find(const SceneEntity& e) {
    const Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

std::optional<int> ParseId(std::string_view s) {
    int v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ec != std::errc{} || r.ptr != s.data() + s.size()) return std::nullopt;
    return v;
}

space3d::Mat4 WorldOf(const Worlds& worlds, int id) {
    const auto it = worlds.find(id);
    return it != worlds.end() ? it->second : space3d::Mat4{};
}

void Grow(NavBounds& b, Vec3 p) {
    b.min = {std::min(b.min.x, p.x), std::min(b.min.y, p.y), std::min(b.min.z, p.z)};
    b.max = {std::max(b.max.x, p.x), std::max(b.max.y, p.y), std::max(b.max.z, p.z)};
}
NavBounds Empty() {
    constexpr float big = std::numeric_limits<float>::max();
    return {{big, big, big}, {-big, -big, -big}};
}

// 真上から見た凸包 (x, z)。単調な鎖 (Andrew)。点が 3 つ未満なら空。
std::vector<Vec2> Hull(std::vector<Vec2> pts) {
    std::sort(pts.begin(), pts.end(), [](Vec2 a, Vec2 b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    if (pts.size() < 3) return {};
    auto cross = [](Vec2 o, Vec2 a, Vec2 b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
    std::vector<Vec2> h(pts.size() * 2);
    size_t k = 0;
    for (const Vec2& p : pts) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], p) <= 0) --k;
        h[k++] = p;
    }
    for (size_t i = pts.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    h.resize(k - 1);
    return h.size() >= 3 ? h : std::vector<Vec2>{};
}

}  // namespace

std::vector<Vec2> AreaPoints(const NavArea& a, bool flat) {
    if (a.shape == NavAreaShape::Polygon && a.points.size() >= 3) return a.points;
    const float hx = std::fabs(a.size.x) * 0.5f, hy = std::fabs(flat ? a.size.y : a.size.z) * 0.5f;
    if (a.shape == NavAreaShape::Cylinder) {
        constexpr int kSides = 24;
        const float hz = flat ? hx : std::fabs(a.size.x) * 0.5f;
        std::vector<Vec2> out;
        for (int i = 0; i < kSides; ++i) {
            const float t = 2 * std::numbers::pi_v<float> * static_cast<float>(i) / kSides;
            out.push_back({std::cos(t) * hx, std::sin(t) * hz});
        }
        return out;
    }
    return {{-hx, -hy}, {hx, -hy}, {hx, hy}, {-hx, hy}};
}

// 部品「ナビのエリア」-> エリアの柱 (形の角をワールドへ。高さの範囲)。
std::optional<navigation::NavAreaVolume> AreaVolumeOf(const NavArea& a, const space3d::Mat4& world, bool flat) {
    if (flat || a.shape == NavAreaShape::Polygon) {
        // そのままの形 (凸でなくてよい: Recast は箱の真ん中が中にあるかで塗る)。
        const std::vector<Vec2> pts = AreaPoints(a, flat);
        const float half = flat ? 0.f : std::fabs(a.size.y) * 0.5f;
        navigation::NavAreaVolume v;
        float low = std::numeric_limits<float>::max(), high = -low;
        for (const Vec2& p : pts) {
            const Vec3 bottom = space3d::TransformPoint(world, {p.x, -half, p.y}), top = space3d::TransformPoint(world, {p.x, half, p.y});
            if (!std::isfinite(bottom.x + bottom.y + bottom.z + top.y)) return std::nullopt;
            v.outline.push_back({bottom.x, bottom.z});
            low = std::min({low, bottom.y, top.y}), high = std::max({high, bottom.y, top.y});
        }
        v.minY = flat ? -1.f : low, v.maxY = flat ? 1.f : high;
        v.area = AreaCodeOf(a.area);
        if (v.outline.size() < 3 || !(v.maxY > v.minY)) return std::nullopt;
        return v;
    }
    std::vector<Vec3> local;
    const Vec3 h{std::fabs(a.size.x) * 0.5f, std::fabs(a.size.y) * 0.5f, std::fabs(a.size.z) * 0.5f};
    if (a.shape == NavAreaShape::Cylinder) {
        constexpr int kSides = 24;
        for (int i = 0; i < kSides; ++i) {
            const float t = 2 * std::numbers::pi_v<float> * static_cast<float>(i) / kSides;
            for (const float y : {-h.y, h.y}) local.push_back({std::cos(t) * h.x, y, std::sin(t) * h.x});
        }
    } else {
        for (const float x : {-h.x, h.x}) {
            for (const float y : {-h.y, h.y}) {
                for (const float z : {-h.z, h.z}) local.push_back({x, y, z});
            }
        }
    }
    navigation::NavAreaVolume v;
    v.minY = std::numeric_limits<float>::max(), v.maxY = -v.minY;
    std::vector<Vec2> footprint;
    for (const Vec3& p : local) {
        const Vec3 w = space3d::TransformPoint(world, p);
        if (!std::isfinite(w.x + w.y + w.z)) return std::nullopt;
        footprint.push_back({w.x, w.z});
        v.minY = std::min(v.minY, w.y), v.maxY = std::max(v.maxY, w.y);
    }
    v.outline = Hull(std::move(footprint));
    v.area = AreaCodeOf(a.area);
    if (v.outline.empty() || !(v.maxY > v.minY)) return std::nullopt;
    return v;
}

namespace {

bool SourceOn(const NavSourceInfo& s, const NavVolume& v) {
    if (std::string_view(s.space ? s.space : "3d") != (v.flat ? "2d" : "3d")) return false;
    const std::string_view id = s.id ? s.id : "";
    if (id == "meshes") return v.volume.meshes;
    if (id == "colliders") return v.volume.colliders;
    if (id == "tiles") return v.tiles;
    if (id == "terrain") return v.volume.terrain;
    return true;
}

// エンティティごとの、焼くときの扱い (親から受け継ぐ物も)。
struct Rule {
    bool moving = false;  // 自分か親が動く (子に受け継ぐ)
    bool skip = false;    // 焼かない: 切ってある・動く・「入れない」
    std::optional<NavGeometryMode> mode;  // ナビの形が決めた扱い (自分か、「中の物にも」の親)
    uint8_t code = navigation::kAreaNormal;  // その床のエリア (壁だけ: 0)
    bool inherit = false;  // 子にも同じ扱い
};

std::unordered_map<int, Rule> RulesOf(const Scene& scene, std::span<const NavSourceInfo* const> sources) {
    std::unordered_map<int, Rule> rules;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const SceneEntity& e = *t.entity;
        Rule r;
        if (const auto up = rules.find(e.data.parent); up != rules.end()) {
            r.moving = up->second.moving;
            if (up->second.inherit) r.mode = up->second.mode, r.code = up->second.code, r.inherit = true;
        }
        for (const NavSourceInfo* s : sources) {
            if (s->moves && s->moves(e)) r.moving = true;
        }
        // 動く者とナビの障害物は焼かない (よける相手か、穴にする物)。
        if (Find<NavAgent>(e) || Find<NavGridAgent>(e) || Find<NavSideAgent>(e) || Find<NavObstacle>(e)) r.moving = true;
        if (const NavGeometry* g = Find<NavGeometry>(e)) {
            r.mode = g->mode;
            r.code = g->mode == NavGeometryMode::Area ? AreaCodeOf(g->area) : navigation::kAreaNone;
            r.inherit = g->children;
        }
        r.skip = !t.activeInHierarchy || r.moving || r.mode == NavGeometryMode::Exclude;
        rules[e.data.id] = r;
    }
    return rules;
}

bool Touches(const NavBounds& b, Vec3 a, Vec3 c, Vec3 d) {
    const float x0 = std::min({a.x, c.x, d.x}), x1 = std::max({a.x, c.x, d.x});
    const float y0 = std::min({a.y, c.y, d.y}), y1 = std::max({a.y, c.y, d.y});
    const float z0 = std::min({a.z, c.z, d.z}), z1 = std::max({a.z, c.z, d.z});
    return x1 >= b.min.x && x0 <= b.max.x && y1 >= b.min.y && y0 <= b.max.y && z1 >= b.min.z && z0 <= b.max.z;
}

}  // namespace

std::vector<NavAgentType> DefaultAgentTypes() { return {NavAgentType{}}; }

std::vector<NavAreaKind> DefaultAreaKinds() {
    std::vector<NavAreaKind> out(3);
    out[0].id = 0, out[0].name = "ふつう", out[0].color = AreaKindColor(0);
    out[1].id = 1, out[1].name = "沼", out[1].color = AreaKindColor(1), out[1].cost = 3.f;
    out[2].id = 2, out[2].name = "立入禁止", out[2].color = AreaKindColor(2), out[2].blocked = true;
    return out;
}

namespace {
bool gFillInSceneView = true;
}  // namespace
bool FillInSceneView() { return gFillInSceneView; }
void SetFillInSceneView(bool on) { gFillInSceneView = on; }

Color AreaKindColor(size_t n) {
    // (データの色: ユーザーが変える。テーマの色ではない)
    static constexpr Color kColors[] = {{0.36f, 0.72f, 0.52f, 1}, {0.55f, 0.45f, 0.25f, 1}, {0.85f, 0.32f, 0.30f, 1}, {0.30f, 0.55f, 0.85f, 1},
                                        {0.80f, 0.65f, 0.20f, 1}, {0.60f, 0.40f, 0.80f, 1}, {0.25f, 0.70f, 0.75f, 1}, {0.85f, 0.50f, 0.65f, 1}};
    return kColors[n % std::size(kColors)];
}

bool IsFlat(const SceneEntity& e) { return Find<space2d::Transform2D>(e) && !e.FindComponent(reflect::TypeOf<space3d::Transform>().name); }

space3d::Mat4 Lift(const space2d::Mat3& m) {
    space3d::Mat4 r;
    r.m[0][0] = m.a, r.m[0][2] = m.b;
    r.m[2][0] = m.c, r.m[2][2] = m.d;
    r.m[3][0] = m.tx, r.m[3][2] = m.ty;
    return r;
}

space2d::Mat3 Unlift(const space3d::Mat4& m) { return {m.m[0][0], m.m[0][2], m.m[2][0], m.m[2][2], m.m[3][0], m.m[3][2]}; }

Worlds WorldsOf(const Scene& scene) {
    const std::string t3 = reflect::TypeOf<space3d::Transform>().name, t2 = reflect::TypeOf<space2d::Transform2D>().name;
    Worlds worlds;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const SceneEntity& e = *t.entity;
        space3d::Mat4 world = WorldOf(worlds, e.data.parent);
        if (const Component* c = e.FindComponent(t3); c && c->Known()) {
            world = space3d::WorldMatrix(world, *static_cast<const space3d::Transform*>(c->value.Get()));
        } else if (const Component* f = e.FindComponent(t2); f && f->Known()) {
            world = world * Lift(space2d::LocalMatrix(*static_cast<const space2d::Transform2D*>(f->value.Get())));
        }
        worlds[e.data.id] = world;
    }
    return worlds;
}

const NavAgentType* FindAgentType(const NavSettings& s, std::string_view id) {
    if (const auto n = ParseId(id)) {
        for (const NavAgentType& t : s.agentTypes) {
            if (t.id == *n) return &t;
        }
    }
    return s.agentTypes.empty() ? nullptr : &s.agentTypes.front();
}

const NavAreaKind* FindAreaKind(const NavSettings& s, int id) {
    for (const NavAreaKind& a : s.areas) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

navigation::BakeOptions BakeOptionsOf(const NavVolume& v, const NavAgentType& type) {
    navigation::BakeOptions o;
    o.agent = AgentFor(type, v.flat);
    o.bounds = v.bounds;
    o.obstacles = v.volume.obstacles;
    if (!v.flat && v.volume.autoLinks) o.autoDrop = std::max(0.f, v.volume.autoDrop), o.autoGap = std::max(0.f, v.volume.autoGap);
    return o;
}

navigation::NavAgent AgentFor(const NavAgentType& t, bool flat) {
    navigation::NavAgent a = AgentOf(t);
    if (flat) a.height = 1.f, a.maxClimb = 0.3f, a.maxSlope = 45.f;  // (平らな地図: 半径と細かさだけが効く)
    return navigation::Sanitized(a);
}

navigation::NavAgent AgentOf(const NavAgentType& t) {
    navigation::NavAgent a;
    a.radius = t.radius;
    a.height = t.height;
    a.maxSlope = t.maxSlope;
    a.maxClimb = t.stepHeight;
    const float divisor = t.detail == NavDetail::Coarse ? 2.f : t.detail == NavDetail::Fine ? 5.f : 3.f;
    a.cellSize = std::max(0.02f, (std::isfinite(t.radius) ? t.radius : 0.3f) / divisor);
    a.cellHeight = std::max(0.01f, a.cellSize * 0.5f);
    return navigation::Sanitized(a);
}

uint8_t AreaCodeOf(std::string_view areaId) {
    const auto n = ParseId(areaId);
    if (!n || *n <= 0 || *n > navigation::kMaxAreaKinds) return navigation::kAreaNormal;
    return static_cast<uint8_t>(*n);
}

int AreaIdOfCode(uint8_t code) { return code == navigation::kAreaNormal || code > navigation::kMaxAreaKinds ? 0 : code; }

navigation::NavFilter FilterOf(const NavSettings& s) {
    navigation::NavFilter f;
    for (const NavAreaKind& a : s.areas) {
        if (a.id < 0 || a.id > navigation::kMaxAreaKinds) continue;
        const uint8_t code = a.id == 0 ? navigation::kAreaNormal : static_cast<uint8_t>(a.id);
        f.costs[code] = std::isfinite(a.cost) ? std::clamp(a.cost, 1.f, 1000.f) : 1.f;
    }
    return f;
}

std::bitset<64> BlockedOf(const NavSettings& s) {
    std::bitset<64> b;
    for (const NavAreaKind& a : s.areas) {
        if (a.id < 0 || a.id > navigation::kMaxAreaKinds || !a.blocked) continue;
        b.set(a.id == 0 ? navigation::kAreaNormal : static_cast<size_t>(a.id));
    }
    return b;
}

int NewAgentTypeId(const NavSettings& s) {
    int id = 1;
    for (const NavAgentType& t : s.agentTypes) id = std::max(id, t.id + 1);
    return id;
}

int NewAreaKindId(const NavSettings& s) {
    for (int id = 1; id <= navigation::kMaxAreaKinds; ++id) {
        if (!FindAreaKind(s, id)) return id;
    }
    return 0;
}

std::vector<NavVolume> Volumes(const Scene& scene, const Worlds& worlds) {
    std::vector<NavVolume> out;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const SceneEntity& e = *t.entity;
        if (const NavMeshVolume2D* f = Find<NavMeshVolume2D>(e)) {
            NavVolume nv;
            nv.entity = e.data.id;
            nv.name = e.data.name;
            nv.active = t.activeInHierarchy;
            nv.flat = true;
            nv.tiles = f->tiles;
            nv.volume.agentType = f->agentType;
            nv.volume.meshes = false;
            nv.volume.colliders = f->colliders;
            nv.volume.obstacles = f->obstacles;
            nv.volume.baked = f->baked;
            nv.volume.autoBake = f->autoBake;
            nv.volume.runtimeBake = f->runtimeBake;
            nv.volume.streamRadius = f->streamRadius;
            nv.bounds = Empty();
            const space3d::Mat4 world = WorldOf(worlds, e.data.id);
            const float hx = std::fabs(f->size.x) * 0.5f, hy = std::fabs(f->size.y) * 0.5f;
            for (const float x : {-hx, hx}) {
                for (const float y : {-hy, hy}) Grow(nv.bounds, space3d::TransformPoint(world, {f->offset.x + x, 0, f->offset.y + y}));
            }
            nv.bounds.min.y = -1.f, nv.bounds.max.y = 2.f;
            if (!std::isfinite(nv.bounds.min.x + nv.bounds.min.z + nv.bounds.max.x + nv.bounds.max.z)) nv.bounds = {};
            out.push_back(std::move(nv));
            continue;
        }
        const NavMeshVolume* v = Find<NavMeshVolume>(e);
        if (!v) continue;
        NavVolume nv;
        nv.entity = e.data.id;
        nv.name = e.data.name;
        nv.active = t.activeInHierarchy;
        nv.volume = *v;
        nv.bounds = Empty();
        const space3d::Mat4 world = WorldOf(worlds, e.data.id);
        const Vec3 h{std::fabs(v->size.x) * 0.5f, std::fabs(v->size.y) * 0.5f, std::fabs(v->size.z) * 0.5f};
        for (const float x : {-h.x, h.x}) {
            for (const float y : {-h.y, h.y}) {
                for (const float z : {-h.z, h.z}) Grow(nv.bounds, space3d::TransformPoint(world, {v->offset.x + x, v->offset.y + y, v->offset.z + z}));
            }
        }
        if (!std::isfinite(nv.bounds.min.x + nv.bounds.min.y + nv.bounds.min.z + nv.bounds.max.x + nv.bounds.max.y + nv.bounds.max.z)) nv.bounds = {};
        out.push_back(std::move(nv));
    }
    return out;
}

std::vector<SideVolume> SideVolumes(const Scene& scene, const Worlds& worlds) {
    std::vector<SideVolume> out;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const SceneEntity& e = *t.entity;
        const NavSideVolume* v = Find<NavSideVolume>(e);
        if (!v) continue;
        SideVolume s;
        s.entity = e.data.id;
        s.name = e.data.name;
        s.active = t.activeInHierarchy;
        s.comp = *v;
        NavBounds b = Empty();
        const space3d::Mat4 world = WorldOf(worlds, e.data.id);
        const float hx = std::fabs(v->size.x) * 0.5f, hy = std::fabs(v->size.y) * 0.5f;
        for (const float x : {-hx, hx}) {
            for (const float y : {-hy, hy}) Grow(b, space3d::TransformPoint(world, {v->offset.x + x, 0, v->offset.y + y}));
        }
        if (std::isfinite(b.min.x + b.min.z + b.max.x + b.max.z)) s.min = {b.min.x, b.min.z}, s.max = {b.max.x, b.max.z};
        out.push_back(std::move(s));
    }
    return out;
}

namespace {

// 2D の焼く物を集める形を借りる (固いもの = 歩けない柱)。
NavVolume AsVolume(const SideVolume& v) {
    NavVolume out;
    out.entity = v.entity;
    out.name = v.name;
    out.flat = true;
    out.tiles = v.comp.tiles;
    out.volume.colliders = v.comp.colliders;
    out.volume.meshes = false;
    out.volume.agentType = v.comp.agentType;
    out.bounds = {{v.min.x, -1, v.min.y}, {v.max.x, 2, v.max.y}};
    return out;
}

}  // namespace

navigation::SideInput SideInputOf(const Scene& scene, const Worlds& worlds, const SideVolume& v, std::span<const NavSourceInfo* const> sources,
                                  const game_production::AssetAccess* assets) {
    navigation::NavInput in;
    CollectInput(scene, worlds, AsVolume(v), sources, assets, {}, in);
    navigation::SideInput out;
    for (navigation::NavAreaVolume& w : in.walls) out.solids.push_back({std::move(w.outline), w.oneWayUp});
    out.ladders = std::move(in.ladders);
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const NavLadder* l = t.activeInHierarchy ? Find<NavLadder>(*t.entity) : nullptr;
        if (l) out.ladders.push_back(LadderOutline(*l, WorldOf(worlds, t.entity->data.id)));
    }
    // 動く床: 通る所が範囲に触れる、乗れる床 (18-4)。
    std::vector<NavPlatform> platforms;
    for (const NavSourceInfo* s : sources) {
        if (s->platforms && std::string_view(s->space ? s->space : "3d") == "2d") s->platforms(scene, worlds, platforms);
    }
    for (NavPlatform& p : platforms) {
        const bool inside = std::any_of(p.track.begin(), p.track.end(), [&](Vec2 q) {
            return q.x >= v.min.x - p.half && q.x <= v.max.x + p.half && q.y >= v.min.y && q.y <= v.max.y;
        });
        if (p.ride && inside) out.platforms.push_back({p.entity, std::move(p.track), p.closed, p.half, p.top});
    }
    return out;
}

navigation::SideParams SideParamsOf(const SideVolume& v, const NavSettings& settings) {
    navigation::SideParams p;
    if (const NavAgentType* t = FindAgentType(settings, v.comp.agentType)) p.radius = t->radius, p.height = std::min(t->height, 100.f), p.maxSlope = t->maxSlope;
    p.jumpHeight = std::max(0.f, v.comp.jumpHeight);
    p.jumpDistance = std::max(0.f, v.comp.jumpDistance);
    p.dropHeight = std::max(0.f, v.comp.dropHeight);
    p.cell = v.comp.cell;
    return p;
}

uint64_t SideFingerprint(const Scene& scene, const Worlds& worlds, const SideVolume& v, const NavSettings& settings,
                         std::span<const NavSourceInfo* const> sources, const game_production::AssetAccess* assets) {
    const NavAgentType* t = FindAgentType(settings, v.comp.agentType);
    navigation::Hasher h;
    h.Int(static_cast<int64_t>(Fingerprint(scene, worlds, AsVolume(v), t ? *t : NavAgentType{}, sources, assets)));
    const navigation::SideParams p = SideParamsOf(v, settings);
    for (const float f : {p.radius, p.height, p.jumpHeight, p.jumpDistance, p.dropHeight, p.cell, p.maxSlope}) h.Float(f);
    for (const game_production::TreeEntry& te : scene.TreeOrder()) {
        const SceneEntity& e = *te.entity;
        const Component* c = e.FindComponent(reflect::TypeOf<NavLadder>().name);
        if (!c || !c->Known()) continue;
        h.Int(te.activeInHierarchy ? 1 : 0);
        HashComponent(h, e, *c, worlds);
    }
    return h.Value();
}

std::vector<Vec2> LadderOutline(const NavLadder& l, const space3d::Mat4& world) {
    std::vector<Vec2> out;
    const float hx = std::fabs(l.size.x) * 0.5f, hy = std::fabs(l.size.y) * 0.5f;
    for (const Vec2 c : {Vec2{-hx, -hy}, Vec2{hx, -hy}, Vec2{hx, hy}, Vec2{-hx, hy}}) {
        const Vec3 w = space3d::TransformPoint(world, {l.offset.x + c.x, 0, l.offset.y + c.y});
        out.push_back({w.x, w.z});
    }
    return out;
}

std::optional<NavVolume> FindVolume(const Scene& scene, const Worlds& worlds, int entity) {
    for (NavVolume& v : Volumes(scene, worlds)) {
        if (v.entity == entity) return std::move(v);
    }
    return std::nullopt;
}

std::vector<std::shared_ptr<const void>> HoldSources(const Scene& scene, std::span<const NavSourceInfo* const> sources,
                                                     const game_production::AssetAccess* assets) {
    std::vector<std::shared_ptr<const void>> out;
    out.reserve(sources.size());
    for (const NavSourceInfo* s : sources) out.push_back(s->hold ? s->hold(scene, assets) : nullptr);
    return out;
}

bool CollectInput(const Scene& scene, const Worlds& worlds, const NavVolume& volume, std::span<const NavSourceInfo* const> sources,
                  const game_production::AssetAccess* assets, std::stop_token stop, navigation::NavInput& out,
                  std::span<const std::shared_ptr<const void>> held) {
    out = {};
    const std::unordered_map<int, Rule> rules = RulesOf(scene, sources);
    // 範囲のすぐ外の壁も、区画のふちの計算に要る。
    NavBounds near = volume.bounds;
    constexpr float kMargin = 2.f;
    near.min = {near.min.x - kMargin, near.min.y - kMargin, near.min.z - kMargin};
    near.max = {near.max.x + kMargin, near.max.y + kMargin, near.max.z + kMargin};
    NavSourceContext ctx{scene, worlds, near, assets, stop};
    std::vector<NavShape> shapes;
    if (volume.flat) {
        // 床: 範囲の長方形が全部歩ける (表が上)。
        const Vec3 a{volume.bounds.min.x, 0, volume.bounds.min.z}, b{volume.bounds.min.x, 0, volume.bounds.max.z},
            c{volume.bounds.max.x, 0, volume.bounds.max.z}, d{volume.bounds.max.x, 0, volume.bounds.min.z};
        out.AddTriangle(a, b, c, navigation::kAreaNormal);
        out.AddTriangle(a, c, d, navigation::kAreaNormal);
    }
    for (size_t si = 0; si < sources.size(); ++si) {
        const NavSourceInfo* s = sources[si];
        if (stop.stop_requested()) return false;
        if (!s->collect || !SourceOn(*s, volume)) continue;
        shapes.clear();
        // (写しが渡されなかった: 同じスレッドなので、今ここで写す)
        std::shared_ptr<const void> mine;
        if (si < held.size()) {
            ctx.held = held[si].get();
        } else {
            if (s->hold) mine = s->hold(scene, assets);
            ctx.held = mine.get();
        }
        s->collect(ctx, shapes);
        for (const NavShape& shape : shapes) {
            const auto r = rules.find(shape.entity);
            if (r != rules.end() && r->second.skip) continue;
            if (shape.entity == volume.entity) continue;  // (ナビメッシュ自身)
            const uint8_t code = r != rules.end() && r->second.mode ? r->second.code : navigation::kAreaNormal;
            // 2D の壁: ふつうは歩けない柱。ナビの形が「エリアを決める」なら、そのエリアの床に。
            for (size_t pi = 0; pi < shape.polygons.size(); ++pi) {
                const std::vector<Vec2>& poly = shape.polygons[pi];
                if (poly.size() < 3) continue;
                navigation::NavAreaVolume v;
                v.outline = poly;
                if (pi < shape.oneWayUps.size()) v.oneWayUp = shape.oneWayUps[pi];
                v.minY = -1.f, v.maxY = 1.f;
                const bool area = r != rules.end() && r->second.mode == NavGeometryMode::Area;
                v.area = area ? code : navigation::kAreaNone;
                (area ? out.volumes : out.walls).push_back(std::move(v));
            }
            for (const std::vector<Vec2>& ladder : shape.ladders) out.ladders.push_back(ladder);
            // 三角形ごとのエリア (口が決めた物): 物の部品「ナビの形」がエリアを決めていなければ、それを使う。
            const bool own = !shape.areas.empty() && !(r != rules.end() && r->second.mode);
            for (size_t i = 0; i + 2 < shape.indices.size(); i += 3) {
                const uint32_t a = shape.indices[i], b = shape.indices[i + 1], c = shape.indices[i + 2];
                if (a >= shape.points.size() || b >= shape.points.size() || c >= shape.points.size()) continue;
                if (!Touches(near, shape.points[a], shape.points[b], shape.points[c])) continue;
                const size_t t = i / 3;
                out.AddTriangle(shape.points[a], shape.points[b], shape.points[c], own && t < shape.areas.size() ? shape.areas[t] : code);
            }
        }
    }
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        if (!t.activeInHierarchy) continue;
        const NavArea* a = Find<NavArea>(*t.entity);
        if (!a || IsFlat(*t.entity) != volume.flat) continue;
        auto v = AreaVolumeOf(*a, WorldOf(worlds, t.entity->data.id), volume.flat);
        if (!v) continue;
        if (volume.flat && a->wall) {
            v->area = navigation::kAreaNone;
            out.walls.push_back(std::move(*v));
        } else {
            out.volumes.push_back(std::move(*v));
        }
    }
    // つなぎの線: 始めか終わりが範囲の近くにある物 (使えるかどうかはゲームの中で変える: ここでは全部入れる)。
    for (const navigation::NavLinkInput& l : LinksOf(scene, worlds)) {
        if (const SceneEntity* owner = scene.Find(static_cast<int>(l.id)); !owner || IsFlat(*owner) != volume.flat) continue;
        auto in = [&](Vec3 p) { return p.x >= near.min.x && p.x <= near.max.x && p.y >= near.min.y && p.y <= near.max.y && p.z >= near.min.z && p.z <= near.max.z; };
        if (in(l.a) || in(l.b)) out.links.push_back(l);
    }
    return !stop.stop_requested();
}

std::vector<navigation::NavLinkInput> LinksOf(const Scene& scene, const Worlds& worlds) {
    std::vector<navigation::NavLinkInput> out;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        if (!t.activeInHierarchy) continue;
        const NavLink* l = Find<NavLink>(*t.entity);
        if (!l) continue;
        const space3d::Mat4 world = WorldOf(worlds, t.entity->data.id);
        navigation::NavLinkInput in;
        in.a = {world.m[3][0], world.m[3][1], world.m[3][2]};
        // 2D の物の終わりは (X, Y)。
        in.b = space3d::TransformPoint(world, IsFlat(*t.entity) ? Vec3{l->end.x, 0, l->end.y} : l->end);
        if (!l->endEntity.Empty() && scene.Find(static_cast<int>(l->endEntity.id))) {
            const space3d::Mat4 to = WorldOf(worlds, static_cast<int>(l->endEntity.id));
            in.b = {to.m[3][0], to.m[3][1], to.m[3][2]};
        }
        in.radius = std::max(0.05f, (std::isfinite(l->width) ? l->width : 1.f) * 0.5f);
        in.both = l->bothWays;
        in.area = AreaCodeOf(l->area);
        in.id = static_cast<uint32_t>(t.entity->data.id);
        out.push_back(in);
    }
    return out;
}

void AddMeshTo(NavShape& out, std::span<const Vec3> local, std::span<const uint32_t> indices, const space3d::Mat4& world) {
    const auto& m = world.m;
    const float det = m[0][0] * (m[1][1] * m[2][2] - m[2][1] * m[1][2]) - m[1][0] * (m[0][1] * m[2][2] - m[2][1] * m[0][2]) +
                      m[2][0] * (m[0][1] * m[1][2] - m[1][1] * m[0][2]);
    const uint32_t base = static_cast<uint32_t>(out.points.size());
    for (const Vec3& p : local) out.points.push_back(space3d::TransformPoint(world, p));
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const uint32_t a = indices[i], b = indices[i + 1], c = indices[i + 2];
        if (a >= local.size() || b >= local.size() || c >= local.size()) continue;
        out.indices.push_back(base + a);
        out.indices.push_back(base + (det < 0 ? c : b));
        out.indices.push_back(base + (det < 0 ? b : c));
    }
}

void HashComponent(navigation::Hasher& h, const SceneEntity& e, const Component& c, const Worlds& worlds, std::span<const std::string_view> ignore) {
    h.Int(e.data.id);
    const space3d::Mat4 m = WorldOf(worlds, e.data.id);
    for (const auto& col : m.m) {
        for (const float f : col) h.Float(f);
    }
    json::Value saved = Scene::SaveComponent(c);
    saved.Erase("key");  // (部品の変わらない番号は形に関わらない: 前の版で焼いたものも古くならない)
    if (json::Value* data = saved.Find("data")) {
        for (const std::string_view key : ignore) data->Erase(key);
    }
    h.Text(json::Write(saved, false));
}

uint64_t Fingerprint(const Scene& scene, const Worlds& worlds, const NavVolume& volume, const NavAgentType& type,
                     std::span<const NavSourceInfo* const> sources, const game_production::AssetAccess* assets) {
    navigation::Hasher h;
    const navigation::NavAgent a = AgentFor(type, volume.flat);
    if (volume.flat) h.Int(volume.tiles ? 2 : 3);
    for (const float f : {a.radius, a.height, a.maxSlope, a.maxClimb, a.cellSize, a.cellHeight}) h.Float(f);
    for (const float f : {volume.bounds.min.x, volume.bounds.min.y, volume.bounds.min.z, volume.bounds.max.x, volume.bounds.max.y, volume.bounds.max.z}) h.Float(f);
    h.Int(volume.volume.meshes ? 1 : 0);
    h.Int(volume.volume.colliders ? 1 : 0);
    h.Int(volume.volume.obstacles ? 1 : 0);
    if (volume.volume.autoLinks && !volume.flat) h.Float(volume.volume.autoDrop), h.Float(volume.volume.autoGap), h.Int(7);
    // (口ごとに別に数え、名前の順に混ぜる: プラグインを読んだ順・何も読まなかった口に左右されない)
    // 焼かない物 (CollectInput と同じ決まり) は指紋に入れない: 動く者・剛体・キャラクターが動いても、
    // 光や UI を足しても「古い」にならない (前は全部のエンティティの id と、動く物の位置まで入れていた)。
    const std::unordered_map<int, Rule> rules = RulesOf(scene, sources);
    std::unordered_set<int> skip;
    for (const auto& [id, r] : rules) {
        if (r.skip) skip.insert(id);
    }
    std::vector<std::pair<std::string, uint64_t>> parts;
    const uint64_t nothing = navigation::Hasher{}.Value();
    for (const NavSourceInfo* s : sources) {
        if (!SourceOn(*s, volume) || !s->fingerprint) continue;
        navigation::Hasher sub;
        s->fingerprint(scene, worlds, assets, skip, sub);
        if (sub.Value() != nothing) parts.push_back({s->id ? s->id : "", sub.Value()});
    }
    std::sort(parts.begin(), parts.end());
    for (const auto& [id, value] : parts) {
        h.Text(id);
        h.Int(static_cast<int64_t>(value));
    }
    const std::string geometry = reflect::TypeOf<NavGeometry>().name, area = reflect::TypeOf<NavArea>().name, link = reflect::TypeOf<NavLink>().name;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const int id = t.entity->data.id;
        // 焼く物のエリアの扱い (「中の物にも」で親から受け継ぐ分も)。
        if (const auto r = rules.find(id); r != rules.end() && !r->second.skip && r->second.mode) {
            h.Int(id);
            h.Int(static_cast<int64_t>(*r->second.mode));
            h.Int(r->second.code);
        }
        // (エリアとつなぎの線は、切ってある物を焼かない)
        const bool active = t.activeInHierarchy;
        for (const Component& c : t.entity->components) {
            if (c.type == geometry && !skip.contains(id)) HashComponent(h, *t.entity, c, worlds);
            if (!active) continue;
            // (扉の「閉じている」と線の「使える」はゲームの中で変える物: 焼き直しは要らないので指紋に入れない)
            if (c.type == area && c.Known()) {
                NavArea copy = *static_cast<const NavArea*>(c.value.Get());
                copy.closed = false;
                Component cc = c;
                *static_cast<NavArea*>(cc.value.Get()) = copy;
                HashComponent(h, *t.entity, cc, worlds);
            }
            if (c.type == link && c.Known()) {
                NavLink copy = *static_cast<const NavLink*>(c.value.Get());
                copy.enabled = true;
                Component cc = c;
                *static_cast<NavLink*>(cc.value.Get()) = copy;
                HashComponent(h, *t.entity, cc, worlds);
                if (!copy.endEntity.Empty()) {  // (終わりの物が動いても古い)
                    const space3d::Mat4 to = WorldOf(worlds, static_cast<int>(copy.endEntity.id));
                    for (const auto& col : to.m) {
                        for (const float f : col) h.Float(f);
                    }
                }
            }
        }
    }
    return h.Value();
}

}  // namespace rm::game_x_navigation
