#include "rm_engine/path_x_3d/editor/Connector.h"

#include "editor/lang/Lang.h"
#include "editor/plugin/Software.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/game_x_3d/editor/SceneTool.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/paths/editor/PathEdit.h"
#include "rm_engine/paths/editor/PointDrag.h"
#include "rm_engine/paths/runtime/PathMath.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rm::path_x_3d {

namespace {

namespace theme = editor::theme;
using editor::Tr;
using game_production::Scene;
using game_production::SceneViewHost;
using game_x_3d::SceneToolFrame;
using path::Add;
using path::Cross;
using path::Dot;
using path::Mul;
using path::Normalized;
using path::Sub;
using space3d::LineVertex;

constexpr float kPointPick = 9.f;   // 点の印に当たる、画面の距離 (DIP)
constexpr float kCurvePick = 6.f;   // 線 (Ctrl: 点を足す)
constexpr float kHandle = 5.f;      // 点の印の半分の大きさ (DIP)
constexpr float kStartHandle = 8.f;  // 始めの点
constexpr float kSteep = 0.15f;     // 光線の上下の傾きがこれより小さいと、横の面でなく画面に向いた面で動かす
constexpr float kDash = 6.f;        // 分岐と合流のつなぎの破線の 1 つの長さ (DIP)

path::PathFrame FrameOf(const space3d::Mat4& m) {
    return {{m.m[3][0], m.m[3][1], m.m[3][2]}, {m.m[0][0], m.m[0][1], m.m[0][2]}, {m.m[1][0], m.m[1][1], m.m[1][2]}, {m.m[2][0], m.m[2][1], m.m[2][2]}};
}

bool Has3D(const Scene& scene, int entity) {
    const game_production::SceneEntity* e = scene.Find(entity);
    return e && e->FindComponent(reflect::TypeOf<space3d::Transform>().name);
}

float Dist(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

// 画面の 1 DIP がワールドでどれだけか (`p` の所。印を画面で同じ大きさに描くため)。分からない: 0。
float WorldPerDip(const SceneToolFrame& f, const Vec3& p) {
    const auto s0 = f.toScreen ? f.toScreen(p) : std::nullopt;
    if (!s0) return 0;
    constexpr float kStep = 0.01f;
    float most = 0;
    for (const Vec3 d : {Vec3{kStep, 0, 0}, Vec3{0, kStep, 0}, Vec3{0, 0, kStep}}) {
        if (const auto s1 = f.toScreen(Add(p, d))) most = std::max(most, Dist(*s0, *s1));
    }
    return most > 1e-6f ? kStep / most : 0;
}

// 1 本の道の、このフレームの形 (ワールド)。
struct Shown {
    int entity = 0;
    const path::Path* path = nullptr;
    path::PathFrame frame;
    path::PathLine line;
    std::vector<Vec3> curve;   // 曲線を線にする点
    std::vector<Vec3> points;  // 道の点
};

class PathTool3D final : public game_x_3d::SceneTool {
public:
    bool Active(const SceneViewHost& host) const override {
        return !host.playing && (drag_.Active() || hover_.entity != 0 || insert_.has_value());
    }

    void Watch(const SceneToolFrame& f, std::vector<LineVertex>& out) override {
        hover_ = {};
        insert_.reset();
        if (f.host.playing) return;
        const Scene& scene = f.host.scene;
        std::vector<int> ids = path::ShownPaths(scene, f.host.selection);
        if (drag_.Active() && std::find(ids.begin(), ids.end(), drag_.Entity()) == ids.end()) ids.push_back(drag_.Entity());
        const Vec2 mouse{f.c.In().mouseX, f.c.In().mouseY};
        const bool look = f.hovered && !drag_.Active();
        std::vector<Shown> shown;
        float best = kPointPick;
        for (const int id : ids) {
            std::optional<Shown> made = Make(scene, id);
            if (!made) continue;
            Shown& s = *made;
            if (look && f.toScreen) {
                for (size_t i = 0; i < s.points.size(); ++i) {
                    const auto at = f.toScreen(s.points[i]);
                    if (!at) continue;
                    const float d = Dist(*at, mouse);
                    if (d <= best) {
                        best = d;
                        hover_ = {id, static_cast<int>(i), s.points[i]};
                    }
                }
            }
            shown.push_back(std::move(s));
        }
        // Ctrl: 点の上でなければ、線の上に点を足す所。
        if (look && f.ctrl && hover_.entity == 0 && f.toScreen) {
            float closest = kCurvePick;
            for (const Shown& s : shown) {
                if (s.line.circle || s.curve.size() < 2) continue;
                std::vector<std::optional<Vec2>> screen;
                screen.reserve(s.curve.size());
                for (const Vec3& w : s.curve) screen.push_back(f.toScreen(w));
                const auto hit = path::NearestOnPolyline(screen, mouse, closest);
                if (!hit) continue;
                closest = hit->distance;
                const float count = static_cast<float>(s.curve.size() - 1);
                const float d = s.line.length * (static_cast<float>(hit->index) + hit->t) / count;
                const int index = path::InsertIndexAt(s.line, d);
                if (index < 0) continue;
                const Vec3 local = path::PathPoseAt(s.line, d).position;
                insert_ = Insert{s.entity, index, local, path::FrameToWorld(s.frame, local)};
            }
        }
        for (const Shown& s : shown) Draw(f, s, out);
        DrawLinks(f, scene, ids, shown, out);
        if (insert_) Diamond(f, out, insert_->world, kHandle, theme::GizmoHot());
    }

    void Input(const SceneToolFrame& f) override {
        SceneViewHost& host = f.host;
        if (f.escape && drag_.Active()) {
            drag_.Cancel();
            return;
        }
        if (f.pressed && !drag_.Active() && f.ray) {
            if (hover_.entity != 0) {
                if (drag_.Begin(host, hover_.entity, hover_.point)) Anchor(f, hover_.world);
            } else if (insert_) {
                const path::Path* p = path::PathOn(host.scene, insert_->entity);
                if (p && drag_.Begin(host, insert_->entity, insert_->index, std::pair{insert_->index, path::InsertedPoint(*p, insert_->index, insert_->local)})) {
                    Anchor(f, insert_->world);
                }
            }
        }
        if (drag_.Active() && f.held && f.ray) {
            const int entity = drag_.Entity();
            const path::Path* p = path::PathOn(host.scene, entity);
            if (!p || static_cast<size_t>(drag_.Point()) >= p->points.size()) {
                drag_.Cancel();
                return;
            }
            const path::PathFrame frame = FrameOf(game_x_3d::WorldMatrixOf(host.scene, entity));
            if (f.shift != vertical_) {  // Shift を押した / 離した: 今の所から測り直す
                vertical_ = f.shift;
                Anchor(f, path::FrameToWorld(frame, p->points[static_cast<size_t>(drag_.Point())].position));
            }
            if (const auto hit = Hit(*f.ray); hit && anchorHit_) {
                const Vec3 world = Add(anchor_, Sub(*hit, *anchorHit_));
                if (const auto local = path::FrameToLocal(frame, world)) drag_.Move(host, *local);
            }
        }
        if (drag_.Active() && f.released) drag_.Commit(host);
    }

    void Lines(const SceneToolFrame& f, std::vector<LineVertex>& out) override {
        (void)f;
        (void)out;  // (線と点は Watch で描く: 道具を使っていないときも出す)
    }

    std::wstring Hint(const SceneViewHost& host) const override {
        (void)host;
        if (drag_.Active()) return Tr(L"道の点: 横の面で動かす (Shift: 上下だけ) ・ Esc: やめる");
        if (insert_) return Tr(L"クリック: ここに道の点を足す (そのままドラッグで動かせます)");
        return Tr(L"道の点: ドラッグで動かす (横の面で。Shift: 上下だけ) ・ Ctrl + クリック (道の線の上): 点を足す");
    }

    bool Busy() const override { return drag_.Active(); }
    void Cancel(SceneViewHost& host) override {
        (void)host;
        drag_.Cancel();
    }
    void Leave(SceneViewHost& host) override {
        Cancel(host);
        hover_ = {};
        insert_.reset();
    }

private:
    struct Hover {
        int entity = 0;
        int point = -1;
        Vec3 world{0, 0, 0};
    };
    struct Insert {
        int entity = 0;
        int index = 0;
        Vec3 local{0, 0, 0};
        Vec3 world{0, 0, 0};
    };

    // ドラッグの基準: 点の今の所と、そのときの光線の当たる所。動かす面は押したときの光線で決める (上下に急でなければ
    // 横の面、ほぼ水平に見ているときは画面に向いた面)。Shift の間は、点を通る縦の線の上だけ。
    void Anchor(const SceneToolFrame& f, const Vec3& world) {
        anchor_ = world;
        vertical_ = f.shift;
        facing_ = std::abs(f.ray->dir.y) < kSteep;
        facingNormal_ = f.ray->dir;
        anchorHit_ = Hit(*f.ray);
    }

    std::optional<Vec3> Hit(const space3d::Ray& ray) const {
        const Vec3 o = ray.origin, d = ray.dir;
        if (vertical_) {
            // 点を通る縦の線 (anchor_ + up * s) の、光線に一番近い所。
            const Vec3 up{0, 1, 0};
            const Vec3 w0 = Sub(anchor_, o);
            const float b = Dot(up, d), dd = Dot(up, w0), e = Dot(d, w0);
            const float denom = 1.f - b * b;
            if (denom < 1e-6f) return std::nullopt;  // (真上・真下から見ている)
            const float s = (b * e - dd) / denom;
            return Add(anchor_, Mul(up, s));
        }
        const Vec3 n = facing_ ? facingNormal_ : Vec3{0, 1, 0};
        const float dn = Dot(d, n);
        if (std::abs(dn) < 1e-4f) return std::nullopt;
        const float t = Dot(Sub(anchor_, o), n) / dn;
        if (t < 0) return std::nullopt;
        return Add(o, Mul(d, t));
    }

    // 1 本の道の、このフレームの形 (Transform の無い物・道の無い物: なし)。
    static std::optional<Shown> Make(const Scene& scene, int id) {
        const path::Path* p = path::PathOn(scene, id);
        if (!p || !Has3D(scene, id)) return std::nullopt;
        Shown s;
        s.entity = id;
        s.path = p;
        s.frame = FrameOf(game_x_3d::WorldMatrixOf(scene, id));
        s.line = path::BakePath(*p, false);
        for (const Vec3& local : path::CurvePoints(s.line, path::CurveSampleCount(s.line))) s.curve.push_back(path::FrameToWorld(s.frame, local));
        if (!s.line.circle) {
            for (const path::PathPoint& pt : p->points) s.points.push_back(path::FrameToWorld(s.frame, pt.position));
        }
        return s;
    }

    // 分岐と合流 (docs/PATH.md 8 章): つなぐ先の道を薄い色で、つなぎを破線で (枝: 始めの点の色、合流: 道の色)。
    void DrawLinks(const SceneToolFrame& f, const Scene& scene, const std::vector<int>& ids, const std::vector<Shown>& shown,
                   std::vector<LineVertex>& out) const {
        const std::vector<path::PathLink> links = path::PathLinks(scene, ids);
        if (links.empty()) return;
        std::vector<Shown> others;
        for (const int id : path::LinkedPaths(links, ids)) {
            std::optional<Shown> s = Make(scene, id);
            if (!s) continue;
            for (size_t i = 0; i + 1 < s->curve.size(); ++i) Line(out, s->curve[i], s->curve[i + 1], theme::ScenePathInner());
            others.push_back(std::move(*s));
        }
        auto find = [&](int id) -> const Shown* {
            for (const Shown& s : shown) {
                if (s.entity == id) return &s;
            }
            for (const Shown& s : others) {
                if (s.entity == id) return &s;
            }
            return nullptr;
        };
        for (const path::PathLink& l : links) {
            const Shown* a = find(l.from);
            const Shown* b = find(l.to);
            if (!a || !b) continue;
            const Vec3 from = path::FrameToWorld(a->frame, path::StopPosition(*a->path, a->line, l.fromPoint));
            const Vec3 to = path::FrameToWorld(b->frame, path::StopPosition(*b->path, b->line, l.toPoint));
            const float dash = WorldPerDip(f, Mul(Add(from, to), 0.5f)) * kDash;
            const Color c = l.merge ? theme::ScenePath() : theme::ScenePathStart();
            for (const auto& [p, q] : path::DashedLine(from, to, dash)) Line(out, p, q, c);
        }
    }

    static void Line(std::vector<LineVertex>& out, const Vec3& a, const Vec3& b, Color c) {
        out.push_back({a, c});
        out.push_back({b, c});
    }

    // 画面に向いた菱形 (半分の大きさ `dip`)。
    void Diamond(const SceneToolFrame& f, std::vector<LineVertex>& out, const Vec3& p, float dip, Color c) const {
        const float size = WorldPerDip(f, p) * dip;
        if (!(size > 0)) return;
        const Vec3 view = f.ray ? f.ray->dir : Vec3{0, 0, 1};
        const Vec3 right = Normalized(Cross(Vec3{0, 1, 0}, view)).value_or(Vec3{1, 0, 0});
        const Vec3 up = Normalized(Cross(view, right)).value_or(Vec3{0, 1, 0});
        const Vec3 k[4] = {Add(p, Mul(right, size)), Add(p, Mul(up, size)), Sub(p, Mul(right, size)), Sub(p, Mul(up, size))};
        for (int i = 0; i < 4; ++i) Line(out, k[i], k[(i + 1) % 4], c);
    }

    void Draw(const SceneToolFrame& f, const Shown& s, std::vector<LineVertex>& out) const {
        const Color line = theme::ScenePath();
        for (size_t i = 0; i + 1 < s.curve.size(); ++i) Line(out, s.curve[i], s.curve[i + 1], line);
        if (s.line.circle) {
            // 円: 中心の十字と、中心から始めの所への薄い線 (どこから回り始めるか)。
            const float size = WorldPerDip(f, s.frame.origin) * kHandle;
            const Color inner = theme::ScenePathInner();
            for (const Vec3 axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}) {
                Line(out, Sub(s.frame.origin, Mul(axis, size)), Add(s.frame.origin, Mul(axis, size)), inner);
            }
            if (!s.curve.empty()) {
                Line(out, s.frame.origin, s.curve.front(), inner);
                Diamond(f, out, s.curve.front(), kStartHandle, theme::ScenePathStart());
            }
            return;
        }
        for (size_t i = 0; i < s.points.size(); ++i) {
            const bool hot = (hover_.entity == s.entity && hover_.point == static_cast<int>(i)) ||
                             (drag_.Entity() == s.entity && drag_.Point() == static_cast<int>(i));
            if (i == 0) {  // 始めの点: 大きく、色を分け、内に小さい菱形
                Diamond(f, out, s.points[i], kStartHandle, hot ? theme::GizmoHot() : theme::ScenePathStart());
                Diamond(f, out, s.points[i], kStartHandle * 0.45f, hot ? theme::GizmoHot() : theme::ScenePathStart());
            } else {
                Diamond(f, out, s.points[i], kHandle, hot ? theme::GizmoHot() : line);
            }
        }
    }

    path::PointDrag drag_;
    Hover hover_;
    std::optional<Insert> insert_;
    Vec3 anchor_{0, 0, 0};
    std::optional<Vec3> anchorHit_;
    bool vertical_ = false;
    bool facing_ = false;
    Vec3 facingNormal_{0, 0, 1};
};

std::unique_ptr<game_x_3d::SceneTool> CreatePathTool() { return std::make_unique<PathTool3D>(); }

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    // (道の口 rm_engine.path.space の 3D の答えはランタイム側のもの: runtime/Register.cpp。ここはシーンビューの線と点。)
    static const game_x_3d::SceneToolInfo kTool{&CreatePathTool};
    registry.Contribute(game_x_3d::kSceneToolPoint, kTool);
}

}  // namespace rm::path_x_3d
