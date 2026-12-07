#include "rm_engine/path_x_2d/editor/Connector.h"

#include "editor/plugin/Software.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/game_x_2d/editor/SceneTool2D.h"
#include "rm_engine/paths/editor/PathEdit.h"
#include "rm_engine/paths/editor/PointDrag.h"
#include "rm_engine/paths/runtime/PathMath.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space2d/runtime/View2D.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace rm::path_x_2d {

namespace {

namespace theme = editor::theme;
using game_production::Scene;
using game_production::SceneViewHost;
using game_x_2d::SceneTool2DFrame;
using space2d::Line2D;

constexpr float kPointPick = 9.f;    // 点の印に当たる、画面の距離 (DIP)
constexpr float kCurvePick = 6.f;    // 線 (Ctrl: 点を足す)
constexpr float kHandle = 5.f;       // 点の印の半分の大きさ (DIP)
constexpr float kStartHandle = 8.f;  // 始めの点
constexpr float kWidth = 1.5f;       // 線の太さ (DIP)
constexpr float kThin = 1.f;         // つなぐ先の道 (薄く) の線の太さ (DIP)
constexpr float kDash = 6.f;         // 分岐と合流のつなぎの破線の 1 つの長さ (DIP)

space2d::ScreenRect ScreenOf(const ui::Rect& r) { return {r.x, r.y, r.w, r.h}; }

// 2D の物の枠 (平面の X-Y。Z はそのまま)。
path::PathFrame FrameOf(const space2d::Mat3& m) { return {{m.tx, m.ty, 0}, {m.a, m.b, 0}, {m.c, m.d, 0}, {0, 0, 1}}; }

Vec2 Flat(const Vec3& v) { return {v.x, v.y}; }

float Dist(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

struct Shown {
    int entity = 0;
    const path::Path* path = nullptr;
    path::PathFrame frame;
    path::PathLine line;
    std::vector<Vec3> curve;   // 曲線を線にする点 (ワールド)
    std::vector<Vec3> points;  // 道の点 (ワールド)
};

class PathTool2D final : public game_x_2d::SceneTool2D {
public:
    // 道 (かそれを使う動く物) を選んでいる間か、ドラッグの途中。
    bool Available(const SceneViewHost& host) const override {
        return !host.playing && (drag_.Active() || !path::ShownPaths(host.scene, host.selection).empty());
    }
    std::span<const game_x_2d::SceneTool2DButton> Buttons() const override { return {}; }  // (帯のボタンは無い: いつも働く)

    bool Watch(const SceneTool2DFrame& f, std::vector<Line2D>& lines) override {
        hover_ = {};
        insert_.reset();
        if (f.host.playing) return false;
        const Scene& scene = f.host.scene;
        const space2d::ScreenRect sr = ScreenOf(f.view);
        std::vector<int> ids = path::ShownPaths(scene, f.host.selection);
        if (drag_.Active() && std::find(ids.begin(), ids.end(), drag_.Entity()) == ids.end()) ids.push_back(drag_.Entity());
        const Vec2 mouse{f.c.In().mouseX, f.c.In().mouseY};
        const bool look = f.hovered && !drag_.Active();
        std::vector<Shown> shown;
        float best = kPointPick;
        for (const int id : ids) {
            std::optional<Shown> made = Make(f, scene, id);
            if (!made) continue;  // (Transform 2D の無い物)
            Shown& s = *made;
            if (look) {
                for (size_t i = 0; i < s.points.size(); ++i) {
                    const float d = Dist(space2d::ToScreen(f.camera, sr, Flat(s.points[i])), mouse);
                    if (d <= best) {
                        best = d;
                        hover_ = {id, static_cast<int>(i), s.points[i]};
                    }
                }
            }
            shown.push_back(std::move(s));
        }
        const bool ctrl = f.c.In().ctrl;
        if (look && ctrl && hover_.entity == 0) {
            float closest = kCurvePick;
            for (const Shown& s : shown) {
                if (s.line.circle || s.curve.size() < 2) continue;
                std::vector<std::optional<Vec2>> screen;
                screen.reserve(s.curve.size());
                for (const Vec3& w : s.curve) screen.push_back(space2d::ToScreen(f.camera, sr, Flat(w)));
                const auto hit = path::NearestOnPolyline(screen, mouse, closest);
                if (!hit) continue;
                closest = hit->distance;
                const float d = s.line.length * (static_cast<float>(hit->index) + hit->t) / static_cast<float>(s.curve.size() - 1);
                const int index = path::InsertIndexAt(s.line, d);
                if (index < 0) continue;
                const Vec3 local = path::PathPoseAt(s.line, d).position;
                insert_ = Insert{s.entity, index, local, path::FrameToWorld(s.frame, local)};
            }
        }
        const float unit = f.camera.zoom > 1e-6f ? 1.f / f.camera.zoom : 0.f;  // 1 DIP のワールドの長さ
        for (const Shown& s : shown) Draw(s, unit, lines);
        DrawLinks(f, scene, ids, shown, unit, lines);
        if (insert_) Diamond(lines, Flat(insert_->world), kHandle * unit, theme::GizmoHot());
        return drag_.Active() || hover_.entity != 0 || insert_.has_value();
    }

    void Input(const SceneTool2DFrame& f, int mode) override {
        if (mode != game_x_2d::kWatchMode) return;
        SceneViewHost& host = f.host;
        const ui::Input& in = f.c.In();
        const Vec2 mouse = space2d::ToWorld(f.camera, ScreenOf(f.view), {in.mouseX, in.mouseY});
        if (drag_.Active() && f.c.KeyPressed(ui::Key::Escape)) {
            drag_.Cancel();
            return;
        }
        if (f.c.MousePressed() && f.hovered && !drag_.Active()) {
            if (hover_.entity != 0) {
                if (drag_.Begin(host, hover_.entity, hover_.point)) Anchor(hover_.world, mouse);
            } else if (insert_) {
                const path::Path* p = path::PathOn(host.scene, insert_->entity);
                if (p && drag_.Begin(host, insert_->entity, insert_->index, std::pair{insert_->index, path::InsertedPoint(*p, insert_->index, insert_->local)})) {
                    Anchor(insert_->world, mouse);
                }
            }
        }
        if (!drag_.Active()) return;
        if (!in.down[0]) {
            drag_.Commit(host);
            return;
        }
        const int entity = drag_.Entity();
        const path::Path* p = path::PathOn(host.scene, entity);
        const game_x_2d::Placed2D* placed = game_x_2d::FindPlaced(f.placed, entity);
        if (!p || !placed || static_cast<size_t>(drag_.Point()) >= p->points.size()) {
            drag_.Cancel();
            return;
        }
        const Vec3 old = p->points[static_cast<size_t>(drag_.Point())].position;
        const Vec3 world{anchor_.x + mouse.x - anchorMouse_.x, anchor_.y + mouse.y - anchorMouse_.y, 0};
        if (auto local = path::FrameToLocal(FrameOf(placed->world), world)) {
            local->z = old.z;  // (2D は X と Y だけ)
            drag_.Move(host, *local);
        }
    }

    void Draw(const SceneTool2DFrame& f, int mode, std::vector<space2d::SpriteDraw>& sprites, std::vector<Line2D>& lines) override {
        (void)f, (void)mode, (void)sprites, (void)lines;  // (帯で選ぶ道具ではない: 線と点は Watch で描く)
    }
    bool Busy() const override { return drag_.Active(); }
    void Cancel(SceneViewHost& host) override {
        (void)host;
        drag_.Cancel();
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

    void Anchor(const Vec3& world, Vec2 mouse) {
        anchor_ = world;
        anchorMouse_ = mouse;
    }

    // 1 本の道の、このフレームの形 (Transform 2D の無い物・道の無い物: なし)。
    static std::optional<Shown> Make(const SceneTool2DFrame& f, const Scene& scene, int id) {
        const path::Path* p = path::PathOn(scene, id);
        const game_x_2d::Placed2D* placed = p ? game_x_2d::FindPlaced(f.placed, id) : nullptr;
        if (!placed) return std::nullopt;
        Shown s;
        s.entity = id;
        s.path = p;
        s.frame = FrameOf(placed->world);
        s.line = path::BakePath(*p, true);
        for (const Vec3& local : path::CurvePoints(s.line, path::CurveSampleCount(s.line))) s.curve.push_back(path::FrameToWorld(s.frame, local));
        if (!s.line.circle) {
            for (const path::PathPoint& pt : p->points) s.points.push_back(path::FrameToWorld(s.frame, pt.position));
        }
        return s;
    }

    // 分岐と合流 (docs/PATH.md 8 章): つなぐ先の道を薄く、つなぎを破線で (枝: 始めの点の色、合流: 道の色)。
    static void DrawLinks(const SceneTool2DFrame& f, const Scene& scene, const std::vector<int>& ids, const std::vector<Shown>& shown, float unit,
                          std::vector<Line2D>& out) {
        const std::vector<path::PathLink> links = path::PathLinks(scene, ids);
        if (links.empty()) return;
        std::vector<Shown> others;
        for (const int id : path::LinkedPaths(links, ids)) {
            std::optional<Shown> s = Make(f, scene, id);
            if (!s) continue;
            for (size_t i = 0; i + 1 < s->curve.size(); ++i) out.push_back({Flat(s->curve[i]), Flat(s->curve[i + 1]), theme::ScenePathInner(), kThin});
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
            const Color c = l.merge ? theme::ScenePath() : theme::ScenePathStart();
            for (const auto& [p, q] : path::DashedLine(Vec3{from.x, from.y, 0}, Vec3{to.x, to.y, 0}, kDash * unit)) {
                out.push_back({Flat(p), Flat(q), c, kWidth});
            }
        }
    }

    static void Diamond(std::vector<Line2D>& out, Vec2 p, float size, Color c) {
        if (!(size > 0)) return;
        const Vec2 k[4] = {{p.x + size, p.y}, {p.x, p.y + size}, {p.x - size, p.y}, {p.x, p.y - size}};
        for (int i = 0; i < 4; ++i) out.push_back({k[i], k[(i + 1) % 4], c, kWidth});
    }

    void Draw(const Shown& s, float unit, std::vector<Line2D>& out) const {
        const Color line = theme::ScenePath();
        for (size_t i = 0; i + 1 < s.curve.size(); ++i) out.push_back({Flat(s.curve[i]), Flat(s.curve[i + 1]), line, kWidth});
        if (s.line.circle) {
            // 円: 中心の十字と、中心から始めの所への薄い線 (どこから回り始めるか)。
            const Color inner = theme::ScenePathInner();
            const Vec2 o = Flat(s.frame.origin);
            const float size = kHandle * unit;
            out.push_back({{o.x - size, o.y}, {o.x + size, o.y}, inner, kWidth});
            out.push_back({{o.x, o.y - size}, {o.x, o.y + size}, inner, kWidth});
            if (!s.curve.empty()) {
                out.push_back({o, Flat(s.curve.front()), inner, kWidth});
                Diamond(out, Flat(s.curve.front()), kStartHandle * unit, theme::ScenePathStart());
            }
            return;
        }
        for (size_t i = 0; i < s.points.size(); ++i) {
            const bool hot = (hover_.entity == s.entity && hover_.point == static_cast<int>(i)) ||
                             (drag_.Entity() == s.entity && drag_.Point() == static_cast<int>(i));
            const Vec2 at = Flat(s.points[i]);
            if (i == 0) {  // 始めの点: 大きく、色を分け、内に小さい菱形
                const Color c = hot ? theme::GizmoHot() : theme::ScenePathStart();
                Diamond(out, at, kStartHandle * unit, c);
                Diamond(out, at, kStartHandle * 0.45f * unit, c);
            } else {
                Diamond(out, at, kHandle * unit, hot ? theme::GizmoHot() : line);
            }
        }
    }

    path::PointDrag drag_;
    Hover hover_;
    std::optional<Insert> insert_;
    Vec3 anchor_{0, 0, 0};
    Vec2 anchorMouse_{0, 0};
};

std::unique_ptr<game_x_2d::SceneTool2D> CreatePathTool() { return std::make_unique<PathTool2D>(); }

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    // (道の口 rm_engine.path.space の 2D の答えはランタイム側のもの: runtime/Register.cpp。ここはシーンビューの線と点。)
    static const game_x_2d::SceneTool2DInfo kTool{&CreatePathTool};
    registry.Contribute(game_x_2d::kSceneTool2DPoint, kTool);
}

}  // namespace rm::path_x_2d
