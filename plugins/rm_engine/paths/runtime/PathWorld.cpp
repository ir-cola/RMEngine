#include "rm_engine/paths/runtime/PathWorld.h"

#include "base/Log.h"
#include "rm_engine/game_production/runtime/Globals.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>

namespace rm::path {

using game_production::Component;
using game_production::Scene;
using game_production::SceneEntity;

int IdOf(const EntityRef& ref) { return ref.id <= static_cast<uint64_t>(std::numeric_limits<int>::max()) ? static_cast<int>(ref.id) : 0; }

PathLeg LegOf(const Path& path, const PathLine& line) {
    PathLeg leg;
    leg.line = &line;
    leg.points = &path.points;
    if (path.shape == PathShape::Line) {
        leg.mergeTo = IdOf(path.mergeTo);
        leg.mergePoint = path.mergePoint;
    }
    return leg;
}

int CurrentPathOf(const PathFollower& f) { return f.onPath != 0 ? f.onPath : IdOf(f.path); }

// --- 純粋: 進め方 ------------------------------------------------------------------------------

namespace {

// 止まる所 (点。円は道のり 0 の所が 1 つ: 待たない・送らない)。道のりの順。
struct StopInfo {
    float dist = 0;
    float wait = 0;
    float speed = 1;  // ここから次の止まる所までの速さの倍率
    const std::string* event = nullptr;
};

std::vector<StopInfo> StopsOf(const PathLine& line, const std::vector<PathPoint>* points) {
    std::vector<StopInfo> stops;
    if (line.circle) {
        stops.push_back({});
        return stops;
    }
    stops.resize(line.points.size());
    for (size_t i = 0; i < stops.size(); ++i) {
        StopInfo& s = stops[i];
        s.dist = i < line.pointDist.size() ? line.pointDist[i] : 0.f;
        if (!points || i >= points->size()) continue;
        const PathPoint& p = (*points)[i];
        s.wait = std::isfinite(p.wait) && p.wait > 0 ? std::min(p.wait, 3600.f) : 0.f;
        s.speed = std::isfinite(p.speed) && p.speed > 0 ? std::clamp(p.speed, 0.01f, 100.f) : 1.f;
        s.event = &p.event;
    }
    return stops;
}

// 道のり `d` が属する区間 (止まる所 i → i+1 の i)。線は 0..m-2、輪と円は 0..m-1。
int SegmentOf(const PathLine& line, const std::vector<StopInfo>& stops, float d) {
    const int m = static_cast<int>(stops.size());
    const auto it = std::upper_bound(stops.begin(), stops.end(), d, [](float v, const StopInfo& s) { return v < s.dist; });
    const int i = static_cast<int>(it - stops.begin()) - 1;
    return std::clamp(i, 0, line.closed ? m - 1 : std::max(m - 2, 0));
}

// 1 回の StepFollower の中の動き。
struct Stepper {
    PathFollower& f;
    const PathRouting* routing;  // null: 道を移らない (段階 ① の StepFollower)
    std::vector<PathArrival>* arrivals;
    PathLeg leg;                 // 今の道
    int legEntity = 0;           // その道の物 (イベントの entity)
    std::vector<StopInfo> stops;
    bool finished = false;
    bool stuck = false;
    int hops = 0;
    int landedAt = -1;  // 道を移って着いた点 (輪と円の始めの所に着いても、1 周したことにはしない)
    // 移ると決めた先 (Depart / End が決め、ループが移る: 枝と合流が続いても、関数を深く呼び合わないように)。
    struct Hop {
        int entity = 0;
        PathLeg leg;
        int point = 0;
    };
    std::optional<Hop> hop;

    void Use(const PathLeg& l, int entity) {
        leg = l;
        legEntity = entity;
        stops = StopsOf(*l.line, l.points);
    }
    const PathLine& Line() const { return *leg.line; }
    int Count() const { return static_cast<int>(stops.size()); }
    // 止まる所 `k` が、`sign` の向きに進むときの端か (線: 進む先の終わりの点。輪と円: 道のり 0 の所)。
    bool IsEnd(int k, int sign) const {
        if (Line().closed) return k == 0;
        return sign > 0 ? k == Count() - 1 : k == 0;
    }
    void Tell(const std::string& key, const std::string& text) const {
        if (routing && routing->tell) routing->tell(key, text);
    }

    // 止まる所 `k` (道のり `d`) に着いた: 待つ。待たないなら、すぐ発つ。
    void Arrive(int k, float d) {
        f.distance = d;
        f.atPoint = k;
        f.waitLeft = stops[static_cast<size_t>(k)].wait;
        if (!(f.waitLeft > 0)) {
            f.waitLeft = 0;
            Depart();
        }
    }

    // 待ち終えた: イベントを送り、枝 (進む向きが始め → 終わりのときだけ)、端なら合流か端の決まり。
    void Depart() {
        const int k = f.atPoint;
        if (k < 0 || k >= Count()) return;
        const StopInfo& s = stops[static_cast<size_t>(k)];
        if (arrivals && s.event && !s.event->empty()) arrivals->push_back({k, *s.event, legEntity});
        const int sign = TravelSign(f);
        if (sign > 0 && Branch(k)) return;
        if (!IsEnd(k, sign) || (Line().closed && landedAt == k)) return;
        if (sign > 0 && Merge()) return;
        End();
    }

    // 点 `k` の枝へ移るか: スクリプトの SetRoute (1 回使うと消える) > 「切り替える変数」 > 移らない。移る: hop を決めて true。
    bool Branch(int k) {
        if (!routing || Line().circle || !leg.points || k >= static_cast<int>(leg.points->size())) return false;
        const PathPoint& p = (*leg.points)[static_cast<size_t>(k)];
        const int target = IdOf(p.branch);
        if (target == 0) return false;
        bool take = false;
        if (f.routeSet) {
            take = f.route == target;
            f.routeSet = false;
            f.route = 0;
        } else if (!p.branchSwitch.empty()) {
            const std::optional<bool> on = routing->flag ? routing->flag(p.branchSwitch) : std::nullopt;
            if (!on) {
                Tell("switch:" + p.branchSwitch,
                     std::format("枝の「切り替える変数」の「{}」という bool のグローバル変数がありません (枝へは行きません)", p.branchSwitch));
            }
            take = on.value_or(false);
        }
        if (!take) return false;
        return Go(target, 0, std::format("点 {} の枝", k));
    }

    // 線の道の終わり: 「合流する道」の「合流する点」へ。
    bool Merge() {
        if (!routing || Line().closed || leg.mergeTo == 0) return false;
        return Go(leg.mergeTo, leg.mergePoint, "合流する道");
    }

    // 道 `entity` の点 `point` へ移ると決める。false: その道が使えない (今の道のまま)。
    bool Go(int entity, int point, const std::string& what) {
        std::string why;
        const PathLeg l = routing && routing->leg ? routing->leg(entity, &why) : PathLeg{};
        if (!l.line || !l.line->Valid()) {
            Tell(std::format("leg:{}:{}", legEntity, entity), std::format("{}へ移れません ({})", what, why.empty() ? std::string("使えない道です") : why));
            return false;
        }
        hop = Hop{entity, l, point};
        return true;
    }

    void End() {
        switch (f.end) {
            case PathEnd::Stop:
                f.playing = false;
                finished = true;
                break;
            case PathEnd::PingPong: f.dir = -f.dir; break;
            case PathEnd::Loop:
                // 線: 反対の端へ飛ぶ (その点でも待つ。同じ点ではないので 2 度待ちにはならない)。輪と円: そのまま回る。
                // 枝の道の終わり (合流なし) から始めへ戻るのは、「道」の始め。
                if (!Line().closed) {
                    if (TravelSign(f) > 0) {
                        if (routing && legEntity != routing->own && Go(routing->own, 0, "「道」の始め")) break;
                        Arrive(0, 0.f);
                    } else {
                        Arrive(Count() - 1, Line().length);
                    }
                }
                break;
        }
    }

    // 決めた道へ移り、その点に着く (待つ・イベント・枝・端)。移った回数が上限を超えたら止める。
    void TakeHop() {
        const Hop h = *hop;
        hop.reset();
        if (++hops > kMaxHopsPerStep) {
            stuck = true;
            f.playing = false;
            f.waitLeft = 0;
            return;
        }
        Use(h.leg, h.entity);
        f.onPath = routing && h.entity == routing->own ? 0 : h.entity;
        int k = h.point;
        if (k < 0 || k >= Count()) {
            Tell(std::format("point:{}:{}", h.entity, k), std::format("合流する点 {} がありません (点は 0 から {})。近い方の端の点に着きます", k, Count() - 1));
            k = std::clamp(k, 0, Count() - 1);
        }
        landedAt = k;
        Arrive(k, stops[static_cast<size_t>(k)].dist);
    }

    // `sign` の向きの次の止まる所 `k` と、そこまでの道のり `to` (輪と円は 0..長さ: 始めの所へ戻るのは長さ)。
    // false: 線の端にいて、その向きに先が無い。
    bool Next(int sign, int& k, float& to) {
        const PathLine& line = Line();
        const int m = Count();
        const int a = f.atPoint;
        if (!line.closed) {
            if (a >= 0) {
                k = a + sign;
                if (k < 0 || k >= m) return false;
            } else {
                const int seg = SegmentOf(line, stops, f.distance);
                k = sign > 0 ? seg + 1 : seg;
            }
            to = stops[static_cast<size_t>(k)].dist;
            return true;
        }
        if (a >= 0) {
            if (sign > 0) {
                k = (a + 1) % m;
                to = a + 1 < m ? stops[static_cast<size_t>(a + 1)].dist : line.length;
            } else if (a == 0) {
                f.distance = line.length;  // (始めの所から後ろへ: 長さの所から数える)
                k = m - 1;
                to = m == 1 ? 0.f : stops[static_cast<size_t>(m - 1)].dist;
            } else {
                k = a - 1;
                to = stops[static_cast<size_t>(k)].dist;
            }
            return true;
        }
        const int seg = SegmentOf(line, stops, f.distance);
        if (sign > 0) {
            k = (seg + 1) % m;
            to = seg + 1 < m ? stops[static_cast<size_t>(seg + 1)].dist : line.length;
        } else {
            k = seg;
            to = stops[static_cast<size_t>(seg)].dist;
        }
        return true;
    }
};

float Finite(float v, float otherwise = 0.f) { return std::isfinite(v) ? v : otherwise; }

// 1 フレーム進める (今の道 `leg`。`routing`: null なら道を移らない)。
PathStep Run(PathFollower& f, const PathLeg& leg, int entity, const PathRouting* routing, float dt, std::vector<PathArrival>* arrivals) {
    PathStep out;
    if (!f.started || !f.playing || !leg.line || !leg.line->Valid()) return out;
    if (f.dir != 1 && f.dir != -1) f.dir = 1;
    if (!std::isfinite(f.distance)) f.distance = 0;
    Stepper st{f, routing, arrivals};
    st.Use(leg, entity);
    if (f.atPoint >= st.Count()) f.atPoint = -1;  // (点が減った)
    float t = std::isfinite(dt) && dt > 0 ? dt : 0.f;
    // (1 フレームに止まる所をいくつも過ぎてよい。とても短い道をとても速く回るときは、ここで打ち切る。道を移ると増やす)
    int budget = 4 * st.Count() + 16;
    for (int i = 0; i < budget && f.playing; ++i) {
        if (st.hop) {
            st.TakeHop();
            budget += 4 * st.Count() + 16;
            continue;
        }
        if (f.waitLeft > 0) {
            if (t < f.waitLeft) {
                f.waitLeft -= t;
                break;
            }
            t -= f.waitLeft;
            f.waitLeft = 0;
            st.Depart();
            continue;
        }
        if (!(t > 0)) break;
        const float speed = std::fabs(Finite(f.speed));
        if (!(speed > 0)) break;
        const int sign = TravelSign(f);
        const int m = st.Count();
        int k = 0;
        float to = 0;
        if (!st.Next(sign, k, to)) {  // (端に置かれていた: そのまま端の決まり)
            st.End();
            continue;
        }
        // 速さの倍率は、今通る区間の始めの点のもの (逆に進むときも同じ区間)。
        const PathLine& line = st.Line();
        const int segment = sign > 0 ? (line.closed ? (k - 1 + m) % m : k - 1) : k;
        const float v = speed * st.stops[static_cast<size_t>(std::clamp(segment, 0, m - 1))].speed;
        const float left = std::fabs(to - f.distance);
        const float need = left / v;
        st.landedAt = -1;  // (動いた: 着いた点を離れた)
        if (t >= need) {
            t -= need;
            st.Arrive(k, line.closed && k == 0 ? 0.f : to);
        } else {
            f.distance += static_cast<float>(sign) * v * t;
            t = 0;
            f.atPoint = -1;
        }
    }
    // (打ち切ったときも、決めた乗り換えは済ませる: 着いた点の待つ・イベントを落とさない)
    while (st.hop && !st.stuck) st.TakeHop();
    if (!st.Line().closed) f.distance = std::clamp(f.distance, 0.f, st.Line().length);
    out.finished = st.finished;
    out.stuck = st.stuck;
    out.hops = st.hops;
    return out;
}

}  // namespace

int TravelSign(const PathFollower& f) {
    const int dir = f.dir < 0 ? -1 : 1;
    return f.speed < 0 ? -dir : dir;
}

void PlaceFollower(PathFollower& f, const PathLine& line, float distance) {
    f.waitLeft = 0;
    f.atPoint = -1;
    if (!line.Valid()) {
        f.distance = 0;
        return;
    }
    f.distance = WrapDistance(line, distance);
    const float eps = 1e-5f * std::max(1.f, line.length);
    if (line.closed && line.length - f.distance <= eps) f.distance = 0;  // (輪と円: 長さの所は始めの所)
    const std::vector<StopInfo> stops = StopsOf(line, nullptr);
    // 点の上なら、その点は済ませたことにする。同じ所に点が重なるときは、進む向きで最後のもの。
    const bool forward = TravelSign(f) > 0;
    for (int i = 0; i < static_cast<int>(stops.size()); ++i) {
        if (std::fabs(stops[static_cast<size_t>(i)].dist - f.distance) > eps) continue;
        if (f.atPoint < 0 || forward) f.atPoint = i;
    }
    if (f.atPoint >= 0) f.distance = stops[static_cast<size_t>(f.atPoint)].dist;
}

void BeginFollower(PathFollower& f, const PathLine& line) {
    f.started = true;
    f.dir = 1;
    f.playing = f.playOnStart;
    f.faced = false;
    f.onPath = 0;
    f.routeSet = false;
    f.route = 0;
    float fraction = std::clamp(Finite(f.start), 0.f, 1.f);
    if (!line.closed && f.speed < 0) fraction = 1 - fraction;  // (逆に進む線: 終わりから数える)
    PlaceFollower(f, line, fraction * line.length);
}

bool StepFollower(PathFollower& f, const PathLine& line, const std::vector<PathPoint>& points, float dt, std::vector<PathArrival>* arrivals) {
    PathLeg leg;
    leg.line = &line;
    leg.points = &points;
    return Run(f, leg, 0, nullptr, dt, arrivals).finished;
}

PathStep StepFollower(PathFollower& f, const PathRouting& routing, float dt, std::vector<PathArrival>* arrivals) {
    if (!f.started || !f.playing || !routing.leg) return {};
    std::string why;
    int entity = f.onPath != 0 ? f.onPath : routing.own;
    PathLeg leg = routing.leg(entity, &why);
    if ((!leg.line || !leg.line->Valid()) && f.onPath != 0) {
        // 走っていた枝の道が使えなくなった: 「道」の始めへ。
        if (routing.tell) routing.tell(std::format("lost:{}", f.onPath), std::format("走っていた道が使えなくなったので、「道」の始めに戻ります ({})", why));
        f.onPath = 0;
        entity = routing.own;
        leg = routing.leg(entity, &why);
        if (leg.line) PlaceFollower(f, *leg.line, 0);
    }
    if (!leg.line || !leg.line->Valid()) return {};
    return Run(f, leg, entity, &routing, dt, arrivals);
}

PathPose WorldPoseAt(const PathLine& line, const PathFrame& frame, float distance, int sign) {
    const PathPose local = PathPoseAt(line, distance);
    PathPose out;
    const Vec3& p = local.position;
    out.position = Add(Add(frame.origin, Mul(frame.x, p.x)), Add(Mul(frame.y, p.y), Mul(frame.z, p.z)));
    if (local.tangent) {
        const Vec3& t = *local.tangent;
        const Vec3 w = Add(Add(Mul(frame.x, t.x), Mul(frame.y, t.y)), Mul(frame.z, t.z));
        out.tangent = Normalized(sign < 0 ? Mul(w, -1.f) : w);
    }
    return out;
}

FollowerPlacement FollowerPoseAt(const PathFollower& f, const PathLine& line, const PathFrame& frame, bool flat2d, float distance) {
    FollowerPlacement out;
    const PathPose pose = WorldPoseAt(line, frame, distance, TravelSign(f));
    // 位置のずれ: 道の物の向き (大きさは掛けない: Transform と同じ単位のまま)。
    const Vec3 ax = Normalized(frame.x).value_or(Vec3{1, 0, 0});
    const Vec3 ay = Normalized(frame.y).value_or(Vec3{0, 1, 0});
    const Vec3 az = Normalized(frame.z).value_or(Vec3{0, 0, 1});
    const Vec3 o{Finite(f.offset.x), Finite(f.offset.y), Finite(f.offset.z)};
    out.position = Add(Add(pose.position, Mul(ax, o.x)), Add(Mul(ay, o.y), Mul(az, o.z)));
    const bool level = f.facing == PathFacing::ForwardFlat || f.facing == PathFacing::CenterFlat;
    out.up = flat2d || level ? Vec3{0, 1, 0} : ay;
    if (f.facing == PathFacing::Keep) return out;
    out.face = FacingDirection(f.facing, out.position, pose.tangent, frame.origin, flat2d);
    if (out.face && flat2d) out.face = Normalized(Vec3{out.face->x, out.face->y, 0});  // (2D: 平面の中だけ)
    return out;
}

FollowerPlacement PlaceOnPath(PathFollower& f, const PathLine& line, const PathFrame& frame, bool flat2d, float dt) {
    FollowerPlacement out = FollowerPoseAt(f, line, frame, flat2d, f.distance);
    if (f.facing == PathFacing::Keep) return out;
    const std::optional<Vec3> want = out.face;
    out.face.reset();
    if (want) {
        if (!f.faced) {
            f.facingNow = *want;
            f.faced = true;
        } else {
            // 真反対 (引き返した) は回す軸が決まらない: 上 (2D は画面の奥) のまわりに少しだけ回しておく
            // (3D で頭の上を越えて回らないように)。
            Vec3 now = f.facingNow;
            if (const auto n = Normalized(now); n && Dot(*n, *want) < -0.9999f) {
                const Vec3 axis = flat2d ? Vec3{0, 0, 1} : out.up;
                now = Add(Mul(*n, std::cos(1e-3f)), Mul(Cross(axis, *n), std::sin(1e-3f)));
            }
            f.facingNow = TurnToward(now, *want, Finite(f.turnSpeed), dt);
        }
    }
    if (f.faced) out.face = f.facingNow;
    return out;
}

// --- Play の間 --------------------------------------------------------------------------------

namespace {

std::string NameOf(const Scene& scene, int entity) {
    const SceneEntity* e = scene.Find(entity);
    return e ? e->data.name : std::string();
}

template <class T>
T* PartOf(Scene& scene, int entity) {
    SceneEntity* e = scene.Find(entity);
    Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

std::vector<Contributed<PathSpaceInfo>> Spaces(const RuntimeRegistry* registry) {
    return registry ? registry->Contributions<PathSpaceInfo>(kPathSpacePoint) : std::vector<Contributed<PathSpaceInfo>>{};
}
std::vector<Contributed<PathMoverInfo>> Movers(const RuntimeRegistry* registry) {
    return registry ? registry->Contributions<PathMoverInfo>(kPathMoverPoint) : std::vector<Contributed<PathMoverInfo>>{};
}

// 焼き直すか: 線の形が変わった (待つ・速さ・イベント・枝・合流は焼かない: 毎フレーム部品から読む)。
bool SameShape(const Path& a, const Path& b) {
    if (a.shape != b.shape || a.smooth != b.smooth || a.radius != b.radius || a.points.size() != b.points.size()) return false;
    for (size_t i = 0; i < a.points.size(); ++i) {
        if (!(a.points[i].position == b.points[i].position)) return false;
    }
    return true;
}

}  // namespace

void PathWorld::Tell(const std::string& key, const std::string& text) {
    if (told_.insert(key).second) log::Warn("道: {}", text);
}

std::optional<PathWorld::Resolved> PathWorld::ResolvePath(Scene& scene, const RuntimeRegistry* registry, int entity, std::string* why) {
    auto fail = [&](std::string text) {
        if (why) *why = std::move(text);
        return std::nullopt;
    };
    if (entity <= 0) return fail("道が選ばれていません");
    if (!scene.Find(entity)) return fail("選んだ道の物がシーンにありません");
    const Path* path = PartOf<Path>(scene, entity);
    if (!path) return fail(std::format("「{}」に部品「道」がありません", NameOf(scene, entity)));
    Resolved r;
    r.entity = entity;
    r.path = path;
    for (const auto& s : Spaces(registry)) {
        if (s.item->frame && s.item->frame(scene, entity, r.frame)) {
            r.space = s.item;
            break;
        }
    }
    if (!r.space) return fail(std::format("道の物「{}」に Transform (3D か 2D) がありません", NameOf(scene, entity)));
    auto it = baked_.find(entity);
    if (it == baked_.end() || it->second.flat != r.space->flat || !SameShape(it->second.shape, *path)) {
        Baked b;
        b.shape = *path;
        b.flat = r.space->flat;
        b.line = BakePath(*path, r.space->flat);
        it = baked_.insert_or_assign(entity, std::move(b)).first;
    }
    r.line = &it->second.line;
    if (!r.line->Valid()) return fail(std::format("道「{}」が使えません (点が 2 つ未満か、長さが 0 です)", NameOf(scene, entity)));
    return r;
}

std::optional<PathWorld::Resolved> PathWorld::CurrentPath(Scene& scene, const RuntimeRegistry* registry, PathFollower& f, std::string* why) {
    if (f.onPath != 0) {
        std::string lost;
        if (auto r = ResolvePath(scene, registry, f.onPath, &lost)) return r;
        Tell(std::format("lost:{}", f.onPath), std::format("走っていた道が使えなくなったので、「道」の始めに戻ります ({})", lost));
        f.onPath = 0;
        auto r = ResolvePath(scene, registry, IdOf(f.path), why);
        if (r) PlaceFollower(f, *r->line, 0);
        return r;
    }
    return ResolvePath(scene, registry, IdOf(f.path), why);
}

PathFollower* PathWorld::Prepare(Scene& scene, const RuntimeRegistry* registry, int entity, const PathLine** line, std::string* why) {
    PathFollower* f = PartOf<PathFollower>(scene, entity);
    if (!f) {
        if (why) *why = scene.Find(entity) ? std::format("「{}」に部品「道に沿って動く」がありません", NameOf(scene, entity)) : "その物はシーンにありません";
        return nullptr;
    }
    const auto own = ResolvePath(scene, registry, IdOf(f->path), why);
    if (!own) return nullptr;
    if (!f->started) {
        BeginFollower(*f, *own->line);
        placeOnce_.insert(entity);
        finished_.erase(entity);
    }
    const auto r = CurrentPath(scene, registry, *f, why);
    if (!r) return nullptr;
    if (line) *line = r->line;
    return f;
}

bool PathWorld::Play(Scene& scene, const RuntimeRegistry* registry, int entity, std::string* why) {
    PathFollower* f = Prepare(scene, registry, entity, nullptr, why);
    if (!f) return false;
    if (finished_.erase(entity) > 0) {  // 端で止まっていた: 「道」の始めから
        const auto own = ResolvePath(scene, registry, IdOf(f->path), why);
        if (!own) return false;
        BeginFollower(*f, *own->line);
    }
    f->playing = true;
    placeOnce_.insert(entity);
    return true;
}

bool PathWorld::Stop(Scene& scene, const RuntimeRegistry* registry, int entity) {
    PathFollower* f = Prepare(scene, registry, entity);
    if (!f) return false;
    f->playing = false;
    return true;
}

bool PathWorld::Playing(Scene& scene, const RuntimeRegistry* registry, int entity) {
    const PathFollower* f = Prepare(scene, registry, entity);
    return f && f->playing;
}

bool PathWorld::SetDistance(Scene& scene, const RuntimeRegistry* registry, int entity, float distance, std::string* why) {
    const PathLine* line = nullptr;
    PathFollower* f = Prepare(scene, registry, entity, &line, why);
    if (!f || !std::isfinite(distance)) return false;
    PlaceFollower(*f, *line, distance);
    finished_.erase(entity);
    placeOnce_.insert(entity);
    return true;
}

bool PathWorld::SetRoute(Scene& scene, const RuntimeRegistry* registry, int entity, int path, std::string* why) {
    PathFollower* f = Prepare(scene, registry, entity, nullptr, why);
    if (!f) return false;
    if (path != 0 && !ResolvePath(scene, registry, path, why)) return false;
    f->routeSet = true;
    f->route = path;
    return true;
}

void PathWorld::Advance(Scene& scene, const RuntimeRegistry* registry, float dt, std::vector<game_production::SystemEvent>* events,
                        const game_production::GlobalStore* globals) {
    const auto spaces = Spaces(registry);
    const auto movers = Movers(registry);
    const float step = std::isfinite(dt) && dt > 0 ? dt : 0.f;
    // (先に物を集める: mover の begin が部品を足すと、部品の場所が変わる)
    std::vector<int> ids;
    game_production::ForEachComponent(scene, reflect::TypeOf<PathFollower>().name, [&](SceneEntity& e, Component&) { ids.push_back(e.data.id); });
    std::unordered_set<int> driven;
    for (const int id : ids) {
        PathFollower* f = PartOf<PathFollower>(scene, id);
        if (!f) continue;
        // 動く物の空間 (それが置く)。
        const PathSpaceInfo* own = nullptr;
        PathFrame unused;
        for (const auto& s : spaces) {
            if (s.item->frame && s.item->place && s.item->frame(scene, id, unused)) {
                own = s.item;
                break;
            }
        }
        if (!own) {
            Tell(std::format("space:{}", id), std::format("「{}」には Transform (3D か 2D) が無いので、道に沿って動きません", NameOf(scene, id)));
            continue;
        }
        std::string why;
        if (!ResolvePath(scene, registry, IdOf(f->path), &why)) {
            Tell(std::format("path:{}", id), std::format("「{}」の道に沿って動く: {}。動きません", NameOf(scene, id), why));
            continue;
        }
        // 道で動かしてよいか (物理のキャラクターは動かさない) と、動かし始め (物理: キネマティック)。
        if (!moving_.contains(id)) {
            if (refused_.contains(id)) continue;
            const bool allowed = std::all_of(movers.begin(), movers.end(), [&](const auto& m) { return !m.item->allow || m.item->allow(scene, id); });
            if (!allowed) {
                refused_.insert(id);
                continue;
            }
            moving_.insert(id);
            for (const auto& m : movers) {
                if (m.item->begin) m.item->begin(scene, id);
            }
        }
        // (begin が部品を足したかもしれない: 読み直す)
        f = PartOf<PathFollower>(scene, id);
        const auto r = f ? ResolvePath(scene, registry, IdOf(f->path)) : std::nullopt;
        if (!r) continue;
        driven.insert(id);
        bool place = placeOnce_.erase(id) > 0;
        if (!f->started) {
            BeginFollower(*f, *r->line);
            finished_.erase(id);
            place = true;
            if (!toldStart_) {
                toldStart_ = true;
                log::Info("道: 「{}」が道「{}」に沿って動き始めました (この Play で最初のもの)", NameOf(scene, id), NameOf(scene, r->entity));
            }
        }
        if (f->playing) {
            // 分岐と合流: 道を移るときに見る道・枝の「切り替える変数」・知らせ。
            PathRouting routing;
            routing.own = r->entity;
            routing.leg = [&](int entity, std::string* reason) {
                const auto leg = ResolvePath(scene, registry, entity, reason);
                return leg ? LegOf(*leg->path, *leg->line) : PathLeg{};
            };
            routing.flag = [globals](const std::string& name) -> std::optional<bool> {
                const game_production::GlobalValue* v = globals ? globals->Find(name) : nullptr;
                if (!v || v->type != game_production::GlobalType::Bool) return std::nullopt;
                return v->v[0] != 0;
            };
            routing.tell = [&](const std::string& key, const std::string& text) {
                Tell(std::format("{}:{}", id, key), std::format("「{}」の道に沿って動く: {}", NameOf(scene, id), text));
            };
            std::vector<PathArrival> arrivals;
            const PathStep moved = StepFollower(*f, routing, step, &arrivals);
            if (moved.finished || moved.stuck) finished_.insert(id);
            if (moved.stuck) {
                Tell(std::format("stuck:{}", id),
                     std::format("「{}」の道に沿って動く: 枝と合流が長さのほとんど無い輪になっていて、1 フレームに道を {} 回より多く移りました。止めます",
                                 NameOf(scene, id), kMaxHopsPerStep));
            }
            for (const PathArrival& a : arrivals) {
                const int at = a.path != 0 ? a.path : r->entity;
                if (events) events->push_back({id, a.event, static_cast<double>(a.point), std::string(), at});
                if (!toldEvent_) {
                    toldEvent_ = true;
                    log::Info("道: 「{}」が点 {} でイベント「{}」を送りました (この Play で最初のもの)", NameOf(scene, id), a.point, a.event);
                }
            }
            place = true;
        }
        if (!place) continue;
        const auto on = CurrentPath(scene, registry, *f);  // (分岐と合流で「道」と別のことがある)
        if (!on) continue;
        const FollowerPlacement p = PlaceOnPath(*f, *on->line, on->frame, own->flat, step);
        const Vec3 offsetDeg{Finite(f->facingOffset.x), Finite(f->facingOffset.y), Finite(f->facingOffset.z)};
        const PathCarry carry = f->carry;
        PathFrame from, to;
        const bool hadFrom = own->frame(scene, id, from);
        if (!own->place(scene, id, p.position, p.face ? &*p.face : nullptr, p.up, offsetDeg)) {
            Tell(std::format("place:{}", id), std::format("「{}」を道の上に置けなくなりました", NameOf(scene, id)));
            continue;
        }
        // 動いた分を知らせる (物理: 動く床に乗った物。docs/PATH.md 7 章)。
        if (hadFrom && own->frame(scene, id, to)) {
            for (const auto& m : movers) {
                if (m.item->moved) m.item->moved(scene, id, carry, from, to);
            }
        }
    }
    // 道で動かさなくなった物 (部品が外れた・道が使えなくなった・物が消えた): 動かす前に戻す (物理: 元の剛体の種類)。
    for (auto it = moving_.begin(); it != moving_.end();) {
        const int id = *it;
        if (driven.contains(id)) {
            ++it;
            continue;
        }
        if (scene.Find(id)) {
            for (const auto& m : movers) {
                if (m.item->end) m.item->end(scene, id);
            }
        }
        it = moving_.erase(it);
    }
}

PathWorld& PathWorldOf(Scene& scene) { return scene.PlayState<PathWorld>("rm_engine.path.world"); }

void RunPath(game_production::SystemContext& ctx) {
    PathWorldOf(ctx.scene).Advance(ctx.scene, ctx.registry, ctx.dt, ctx.events, ctx.globals);
}

}  // namespace rm::path
