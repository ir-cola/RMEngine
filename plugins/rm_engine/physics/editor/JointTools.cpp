// 関節のシーンビューの道具 (docs/PHYSICS_JOINTS.md 4 章): 3D (game_x_3d::SceneTool) と 2D (game_x_2d::SceneTool2D) の
// 「印の上でだけ働く道具」。線の形は JointEdit.h の JointLines の 1 本 (両方の空間が同じものを描く)。印 (菱形) は画面に
// 向けて描くので、それぞれの空間で。ドラッグの間はシーンを書き換えず (線と印はドラッグ中の値で描く)、離したときに
// シーンの編集 1 回 (SceneViewHost::editScene = Undo の 1 件) で入れる。

#include "rm_engine/physics/editor/JointTools.h"

#include "base/Log.h"
#include "editor/lang/Lang.h"
#include "editor/plugin/Software.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/game_x_2d/editor/SceneTool2D.h"
#include "rm_engine/game_x_3d/editor/SceneTool.h"
#include "rm_engine/physics/editor/JointEdit.h"
#include "rm_engine/space2d/runtime/View2D.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace rm::physics {

namespace {

namespace theme = editor::theme;
using editor::Tr;
using game_production::Scene;
using game_production::SceneViewHost;

constexpr float kPick = 9.f;     // 印に当たる、画面の距離 (DIP)
constexpr float kHandle = 5.f;   // 印 (菱形) の半分の大きさ (DIP)
constexpr float kMark = 40.f;    // 軸の矢印・扇の大きさ (DIP)
constexpr float kWidth = 1.5f;   // 2D の線の太さ (DIP)
constexpr float kSteep = 0.15f;  // 光線の上下の傾きがこれより小さいと、横の面でなく画面に向いた面で動かす

float Dist(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

Color ColorOf(JointLinePart part) {
    switch (part) {
        case JointLinePart::Link: return theme::SceneJointInner();
        case JointLinePart::Spring: return theme::SceneSpring();
        default: return theme::SceneJoint();
    }
}

// --- ドラッグ (3D と 2D で同じ) -----------------------------------------------------------------
// 押してから離すまで。動かしている間の値は自分で持ち (シーンは書き換えない)、離したら editScene で 1 回入れる。
class JointDrag {
public:
    bool Begin(SceneViewHost& host, const JointHandle& h) {
        End();
        const Joint* j = JointOn(host.scene, h.joint.entity, h.joint.nth);
        if (host.playing || !host.editScene || !j) return false;
        active_ = true;
        handle_ = h;
        value_ = h.otherEnd ? j->otherAnchor : j->anchor;
        changes_ = host.host.History().Changes();
        return true;
    }
    bool Active() const { return active_; }
    const JointHandle& Handle() const { return handle_; }
    Vec3 Value() const { return value_; }

    // 点をその物 (ばねの相手の点: 相手) から見た `local` へ。false: 続けられない (関節が消えた・ドラッグ中に Undo / Redo: やめた)。
    bool Move(SceneViewHost& host, Vec3 local) {
        if (!active_) return false;
        if (host.host.History().Changes() != changes_ || !JointOn(host.scene, handle_.joint.entity, handle_.joint.nth)) {
            End();
            log::Info("関節の点のドラッグ中に元に戻す / やり直しがあったので、ドラッグをやめました");
            return false;
        }
        value_ = local;
        return true;
    }

    // ドラッグ中の値を入れた関節 (線と印をそれで描く)。
    Joint Applied(const Joint& j, const JointRef& r) const {
        Joint out = j;
        if (active_ && handle_.joint == r) (handle_.otherEnd ? out.otherAnchor : out.anchor) = value_;
        return out;
    }

    void Commit(SceneViewHost& host) {
        if (!active_) return;
        const JointHandle h = handle_;
        const Vec3 v = value_;
        const bool same = host.host.History().Changes() == changes_;
        End();
        if (!same || host.playing || !host.editScene) return;
        const Joint* now = JointOn(host.scene, h.joint.entity, h.joint.nth);
        if (!now || (h.otherEnd ? now->otherAnchor : now->anchor) == v) return;  // (動かしていない)
        host.editScene({h.joint.entity}, h.otherEnd ? "ばねの相手の点を動かす" : "関節の点を動かす", [h, v](Scene& scene) {
            game_production::SceneEntity* e = scene.Find(h.joint.entity);
            game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Joint>().name, static_cast<size_t>(h.joint.nth)) : nullptr;
            if (c && c->Known()) {
                Joint& j = *static_cast<Joint*>(c->value.Get());
                (h.otherEnd ? j.otherAnchor : j.anchor) = v;
            }
            return std::vector<int>{};  // (選択はそのまま)
        });
    }
    void Cancel() { End(); }

private:
    void End() {
        active_ = false;
        handle_ = {};
    }

    bool active_ = false;
    JointHandle handle_;
    Vec3 value_{0, 0, 0};
    uint64_t changes_ = 0;  // 始めたときの履歴 (UndoHistory::Changes)
};

// このフレームに出す関節 1 つ (ドラッグ中の値を入れた形)。
struct Shown {
    JointRef ref;
    JointPose pose;
};

// 選んでいる物 (とドラッグ中の物) の関節のうち、`flat` の空間のもの。
std::vector<Shown> Collect(const Scene& scene, std::span<const int> selection, const JointDrag& drag, bool flat) {
    std::vector<JointRef> refs = ShownJoints(scene, selection);
    if (drag.Active() && std::find(refs.begin(), refs.end(), drag.Handle().joint) == refs.end()) refs.push_back(drag.Handle().joint);
    std::vector<Shown> out;
    for (const JointRef& r : refs) {
        const Joint* j = JointOn(scene, r.entity, r.nth);
        if (!j) continue;
        const std::optional<JointPose> pose = PoseInScene(scene, r.entity, drag.Applied(*j, r));
        if (pose && pose->flat == flat) out.push_back({r, *pose});
    }
    return out;
}

// 関節の印: つなぐ点と、ばねの相手の点。
template <class F>
void ForEachHandle(const std::vector<Shown>& shown, F&& f) {
    for (const Shown& s : shown) {
        f(JointHandle{s.ref, false}, HandleWorld(s.pose, false));
        if (s.pose.kind == JointKind::Spring) f(JointHandle{s.ref, true}, HandleWorld(s.pose, true));
    }
}

Color HandleColor(const JointHandle& h, bool hot) { return hot ? theme::GizmoHot() : h.otherEnd ? theme::SceneSpring() : theme::SceneJoint(); }

// --- 3D -------------------------------------------------------------------------------------------
using game_x_3d::SceneToolFrame;
using space3d::LineVertex;

// 画面の 1 DIP がワールドでどれだけか (`p` の所。印を画面で同じ大きさに描くため)。分からない: 0。
float WorldPerDip(const SceneToolFrame& f, const Vec3& p) {
    const auto s0 = f.toScreen ? f.toScreen(p) : std::nullopt;
    if (!s0) return 0;
    constexpr float kStep = 0.01f;
    float most = 0;
    for (const Vec3 d : {Vec3{kStep, 0, 0}, Vec3{0, kStep, 0}, Vec3{0, 0, kStep}}) {
        if (const auto s1 = f.toScreen(JointAdd(p, d))) most = std::max(most, Dist(*s0, *s1));
    }
    return most > 1e-6f ? kStep / most : 0;
}

class JointTool3D final : public game_x_3d::SceneTool {
public:
    bool Active(const SceneViewHost& host) const override { return !host.playing && (drag_.Active() || hover_.has_value()); }

    void Watch(const SceneToolFrame& f, std::vector<LineVertex>& out) override {
        hover_.reset();
        if (f.host.playing) return;
        const std::vector<Shown> shown = Collect(f.host.scene, f.host.selection, drag_, false);
        if (shown.empty()) return;
        const Vec3 view = f.ray ? f.ray->dir : Vec3{0, 0, 1};
        if (f.hovered && !drag_.Active() && f.toScreen) {
            const Vec2 mouse{f.c.In().mouseX, f.c.In().mouseY};
            float best = kPick;
            ForEachHandle(shown, [&](const JointHandle& h, const Vec3& world) {
                const auto at = f.toScreen(world);
                if (!at) return;
                if (const float d = Dist(*at, mouse); d <= best) {
                    best = d;
                    hover_ = h;
                }
            });
        }
        std::vector<JointLine> lines;
        for (const Shown& s : shown) {
            const float unit = WorldPerDip(f, s.pose.anchor);
            if (!(unit > 0)) continue;
            lines.clear();
            JointLines(s.pose, kMark * unit, view, lines);
            for (const JointLine& l : lines) {
                out.push_back({l.a, ColorOf(l.part)});
                out.push_back({l.b, ColorOf(l.part)});
            }
        }
        ForEachHandle(shown, [&](const JointHandle& h, const Vec3& world) {
            const bool hot = (hover_ && *hover_ == h) || (drag_.Active() && drag_.Handle() == h);
            Diamond(f, out, world, view, HandleColor(h, hot));
        });
    }

    void Input(const SceneToolFrame& f) override {
        SceneViewHost& host = f.host;
        if (f.escape && drag_.Active()) {
            drag_.Cancel();
            return;
        }
        if (f.pressed && !drag_.Active() && hover_ && f.ray) {
            const Joint* j = JointOn(host.scene, hover_->joint.entity, hover_->joint.nth);
            const std::optional<JointPose> pose = j ? PoseInScene(host.scene, hover_->joint.entity, *j) : std::nullopt;
            if (pose && drag_.Begin(host, *hover_)) Anchor(f, HandleWorld(*pose, hover_->otherEnd));
        }
        if (drag_.Active() && f.held && f.ray) {
            const JointHandle h = drag_.Handle();
            const Joint* j = JointOn(host.scene, h.joint.entity, h.joint.nth);
            const std::optional<JointPose> pose = j ? PoseInScene(host.scene, h.joint.entity, drag_.Applied(*j, h.joint)) : std::nullopt;
            if (!pose) {
                drag_.Cancel();
                return;
            }
            if (f.shift != vertical_) {  // Shift を押した / 離した: 今の所から測り直す
                vertical_ = f.shift;
                Anchor(f, HandleWorld(*pose, h.otherEnd));
            }
            if (const auto hit = Hit(*f.ray); hit && anchorHit_) {
                const Vec3 world = JointAdd(anchor_, JointSub(*hit, *anchorHit_));
                if (const auto local = HandleLocal(*pose, h.otherEnd, world)) drag_.Move(host, *local);
            }
        }
        if (drag_.Active() && f.released) drag_.Commit(host);
    }

    void Lines(const SceneToolFrame& f, std::vector<LineVertex>& out) override {
        (void)f;
        (void)out;  // (線と印は Watch で描く: 道具を使っていないときも出す)
    }

    std::wstring Hint(const SceneViewHost& host) const override {
        (void)host;
        if (drag_.Active()) return Tr(L"関節の点: 横の面で動かす (Shift: 上下だけ) ・ Esc: やめる");
        return Tr(L"関節の点: ドラッグで動かす (横の面で。Shift: 上下だけ)");
    }

    bool Busy() const override { return drag_.Active(); }
    void Cancel(SceneViewHost& host) override {
        (void)host;
        drag_.Cancel();
    }
    void Leave(SceneViewHost& host) override {
        Cancel(host);
        hover_.reset();
    }

private:
    // ドラッグの基準 (道の点と同じ動かし方): 点の今の所と、そのときの光線の当たる所。動かす面は押したときの光線で決める
    // (上下に急でなければ横の面、ほぼ水平に見ているときは画面に向いた面)。Shift の間は、点を通る縦の線の上だけ。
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
            const Vec3 w0 = JointSub(anchor_, o);
            const float b = JointDot(up, d), dd = JointDot(up, w0), e = JointDot(d, w0);
            const float denom = 1.f - b * b;
            if (denom < 1e-6f) return std::nullopt;  // (真上・真下から見ている)
            return JointAdd(anchor_, JointMul(up, (b * e - dd) / denom));
        }
        const Vec3 n = facing_ ? facingNormal_ : Vec3{0, 1, 0};
        const float dn = JointDot(d, n);
        if (std::abs(dn) < 1e-4f) return std::nullopt;
        const float t = JointDot(JointSub(anchor_, o), n) / dn;
        if (t < 0) return std::nullopt;
        return JointAdd(o, JointMul(d, t));
    }

    // 画面に向いた菱形。
    static void Diamond(const SceneToolFrame& f, std::vector<LineVertex>& out, const Vec3& p, const Vec3& view, Color c) {
        const float size = WorldPerDip(f, p) * kHandle;
        if (!(size > 0)) return;
        const Vec3 right = JointNormalized(JointCross(Vec3{0, 1, 0}, view)).value_or(Vec3{1, 0, 0});
        const Vec3 up = JointNormalized(JointCross(view, right)).value_or(Vec3{0, 1, 0});
        const Vec3 k[4] = {JointAdd(p, JointMul(right, size)), JointAdd(p, JointMul(up, size)), JointSub(p, JointMul(right, size)),
                           JointSub(p, JointMul(up, size))};
        for (int i = 0; i < 4; ++i) {
            out.push_back({k[i], c});
            out.push_back({k[(i + 1) % 4], c});
        }
    }

    JointDrag drag_;
    std::optional<JointHandle> hover_;
    Vec3 anchor_{0, 0, 0};
    std::optional<Vec3> anchorHit_;
    bool vertical_ = false;
    bool facing_ = false;
    Vec3 facingNormal_{0, 0, 1};
};

std::unique_ptr<game_x_3d::SceneTool> CreateTool3D() { return std::make_unique<JointTool3D>(); }

// --- 2D -------------------------------------------------------------------------------------------
using game_x_2d::SceneTool2DFrame;
using space2d::Line2D;

space2d::ScreenRect ScreenOf(const ui::Rect& r) { return {r.x, r.y, r.w, r.h}; }
Vec2 Flat(const Vec3& v) { return {v.x, v.y}; }

class JointTool2D final : public game_x_2d::SceneTool2D {
public:
    // 関節を持つ物を選んでいる間か、ドラッグの途中。
    bool Available(const SceneViewHost& host) const override {
        return !host.playing && (drag_.Active() || !ShownJoints(host.scene, host.selection).empty());
    }
    std::span<const game_x_2d::SceneTool2DButton> Buttons() const override { return {}; }  // (帯のボタンは無い: いつも働く)

    bool Watch(const SceneTool2DFrame& f, std::vector<Line2D>& out) override {
        hover_.reset();
        if (f.host.playing) return false;
        const std::vector<Shown> shown = Collect(f.host.scene, f.host.selection, drag_, true);
        const space2d::ScreenRect sr = ScreenOf(f.view);
        if (f.hovered && !drag_.Active()) {
            const Vec2 mouse{f.c.In().mouseX, f.c.In().mouseY};
            float best = kPick;
            ForEachHandle(shown, [&](const JointHandle& h, const Vec3& world) {
                if (const float d = Dist(space2d::ToScreen(f.camera, sr, Flat(world)), mouse); d <= best) {
                    best = d;
                    hover_ = h;
                }
            });
        }
        const float unit = f.camera.zoom > 1e-6f ? 1.f / f.camera.zoom : 0.f;  // 1 DIP のワールドの長さ
        if (unit > 0) {
            std::vector<JointLine> lines;
            for (const Shown& s : shown) JointLines(s.pose, kMark * unit, {0, 0, 1}, lines);
            for (const JointLine& l : lines) out.push_back({Flat(l.a), Flat(l.b), ColorOf(l.part), kWidth});
            ForEachHandle(shown, [&](const JointHandle& h, const Vec3& world) {
                const bool hot = (hover_ && *hover_ == h) || (drag_.Active() && drag_.Handle() == h);
                Diamond(out, Flat(world), kHandle * unit, HandleColor(h, hot));
            });
        }
        return drag_.Active() || hover_.has_value();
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
        if (f.c.MousePressed() && f.hovered && !drag_.Active() && hover_) {
            const Joint* j = JointOn(host.scene, hover_->joint.entity, hover_->joint.nth);
            const std::optional<JointPose> pose = j ? PoseInScene(host.scene, hover_->joint.entity, *j) : std::nullopt;
            if (pose && drag_.Begin(host, *hover_)) {
                anchor_ = HandleWorld(*pose, hover_->otherEnd);
                anchorMouse_ = mouse;
            }
        }
        if (!drag_.Active()) return;
        if (!in.down[0]) {
            drag_.Commit(host);
            return;
        }
        const JointHandle h = drag_.Handle();
        const Joint* j = JointOn(host.scene, h.joint.entity, h.joint.nth);
        const std::optional<JointPose> pose = j ? PoseInScene(host.scene, h.joint.entity, drag_.Applied(*j, h.joint)) : std::nullopt;
        if (!pose) {
            drag_.Cancel();
            return;
        }
        const Vec3 world{anchor_.x + mouse.x - anchorMouse_.x, anchor_.y + mouse.y - anchorMouse_.y, anchor_.z};
        if (auto local = HandleLocal(*pose, h.otherEnd, world)) {
            local->z = drag_.Value().z;  // (2D は X と Y だけ)
            drag_.Move(host, *local);
        }
    }

    void Draw(const SceneTool2DFrame& f, int mode, std::vector<space2d::SpriteDraw>& sprites, std::vector<Line2D>& lines) override {
        (void)f, (void)mode, (void)sprites, (void)lines;  // (帯で選ぶ道具ではない: 線と印は Watch で描く)
    }
    bool Busy() const override { return drag_.Active(); }
    void Cancel(SceneViewHost& host) override {
        (void)host;
        drag_.Cancel();
    }

private:
    static void Diamond(std::vector<Line2D>& out, Vec2 p, float size, Color c) {
        if (!(size > 0)) return;
        const Vec2 k[4] = {{p.x + size, p.y}, {p.x, p.y + size}, {p.x - size, p.y}, {p.x, p.y - size}};
        for (int i = 0; i < 4; ++i) out.push_back({k[i], k[(i + 1) % 4], c, kWidth});
    }

    JointDrag drag_;
    std::optional<JointHandle> hover_;
    Vec3 anchor_{0, 0, 0};
    Vec2 anchorMouse_{0, 0};
};

std::unique_ptr<game_x_2d::SceneTool2D> CreateTool2D() { return std::make_unique<JointTool2D>(); }

}  // namespace

void RegisterJointEditor(editor::PluginRegistry& registry) {
    static const game_x_3d::SceneToolInfo kTool3D{&CreateTool3D};
    registry.Contribute(game_x_3d::kSceneToolPoint, kTool3D);
    static const game_x_2d::SceneTool2DInfo kTool2D{&CreateTool2D};
    registry.Contribute(game_x_2d::kSceneTool2DPoint, kTool2D);
    RegisterJointPanel(registry);
}

}  // namespace rm::physics
