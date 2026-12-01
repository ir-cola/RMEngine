#include "rm_engine/navigation_x_2d/editor/PolygonTool.h"

#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <vector>

namespace rm::navigation_x_2d {

namespace {

namespace theme = editor::theme;
using game_x_2d::SceneTool2DButton;
using game_x_2d::SceneTool2DFrame;
using game_x_navigation::NavArea;
using game_x_navigation::NavAreaShape;

constexpr float kGrab = 9.f;  // 点や辺をつかめる距離 (DIP)
constexpr size_t kMaxPoints = 256;

const std::array<SceneTool2DButton, 1> kButtons{{
    {editor::w::Icon::Pen, editor::TrKey(L"多角形の点 (N): 点をドラッグで動かす・辺をクリックで点を足す・Shift+クリックで点を消す"), ui::Key::N},
}};

const NavArea* AreaOf(const game_production::Scene& scene, int id) {
    const game_production::SceneEntity* e = scene.Find(id);
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<NavArea>().name) : nullptr;
    return c && c->Known() && game_x_navigation::IsFlat(*e) ? static_cast<const NavArea*>(c->value.Get()) : nullptr;
}

std::optional<size_t> FieldIndex(std::string_view name) {
    const reflect::TypeDesc& type = reflect::TypeOf<NavArea>();
    for (size_t i = 0; i < type.fields.size(); ++i) {
        if (std::string_view(type.fields[i].name) == name) return i;
    }
    return std::nullopt;
}

class PolygonTool final : public game_x_2d::SceneTool2D {
public:
    bool Available(const game_production::SceneViewHost& host) const override {
        return !host.playing && host.selection.size() == 1 && host.component && AreaOf(host.scene, host.selection[0]);
    }
    std::span<const SceneTool2DButton> Buttons() const override { return kButtons; }
    bool Busy() const override { return drag_; }

    void Input(const SceneTool2DFrame& f, int) override {
        game_production::SceneViewHost& host = f.host;
        if (host.selection.size() != 1) return;
        const int id = drag_ ? entity_ : host.selection[0];
        const game_x_2d::Placed2D* p = game_x_2d::FindPlaced(f.placed, id);
        const auto inv = p ? space2d::Inverse(p->world) : std::nullopt;
        if (!p || !inv) return;
        const space2d::ScreenRect sr{f.view.x, f.view.y, f.view.w, f.view.h};
        const Vec2 mouse{f.c.In().mouseX, f.c.In().mouseY};
        const Vec2 local = space2d::TransformPoint(*inv, space2d::ToWorld(f.camera, sr, mouse));
        if (!drag_) {
            if (f.hovered && f.c.MousePressed()) Press(f, id, p->world, sr, mouse, local);
            return;
        }
        if (history_ != std::pair{host.host.History().UndoCount(), host.host.History().RedoCount()}) {
            Abandon();  // (ボタンを押したまま Ctrl+Z した)
            return;
        }
        if (f.c.KeyPressed(ui::Key::Escape)) {
            Cancel(host);
            return;
        }
        const reflect::EditTarget t = resolve_ ? resolve_() : reflect::EditTarget{};
        if (!t.object) {
            drag_ = false;
            return;
        }
        auto& a = *static_cast<NavArea*>(t.object);
        if (index_ < a.points.size()) a.points[index_] = {local.x + grab_.x, local.y + grab_.y};
        last_ = a.points;
        if (!f.c.In().down[0]) End(host);
        f.c.RequestRedraw();
    }

    void Draw(const SceneTool2DFrame& f, int, std::vector<space2d::SpriteDraw>&, std::vector<space2d::Line2D>& lines) override {
        if (f.host.selection.size() != 1) return;
        const int id = f.host.selection[0];
        const NavArea* a = AreaOf(f.host.scene, id);
        const game_x_2d::Placed2D* p = game_x_2d::FindPlaced(f.placed, id);
        if (!a || !p) return;
        const std::vector<Vec2> pts = game_x_navigation::AreaPoints(*a, true);
        const float half = 4.5f / std::max(f.camera.zoom, 1e-3f);  // (画面で約 9 DIP の四角)
        for (size_t i = 0; i < pts.size(); ++i) {
            const Vec2 w0 = space2d::TransformPoint(p->world, pts[i]), w1 = space2d::TransformPoint(p->world, pts[(i + 1) % pts.size()]);
            lines.push_back({w0, w1, theme::Accent, 1.5f});
            const Vec2 k[4] = {{w0.x - half, w0.y - half}, {w0.x + half, w0.y - half}, {w0.x + half, w0.y + half}, {w0.x - half, w0.y + half}};
            for (int s = 0; s < 4; ++s) lines.push_back({k[s], k[(s + 1) % 4], theme::Accent, 1.5f});
        }
    }

    void Cancel(game_production::SceneViewHost&) override {
        if (!drag_) return;
        if (const reflect::EditTarget t = resolve_ ? resolve_() : reflect::EditTarget{}; t.object) {
            auto& a = *static_cast<NavArea*>(t.object);
            a.shape = before_.shape;
            a.points = before_.points;
        }
        drag_ = false;
    }

private:
    void Press(const SceneTool2DFrame& f, int id, const space2d::Mat3& world, const space2d::ScreenRect& sr, Vec2 mouse, Vec2 local) {
        game_production::SceneViewHost& host = f.host;
        resolve_ = host.component(id, reflect::TypeOf<NavArea>().name);
        const reflect::EditTarget t = resolve_ ? resolve_() : reflect::EditTarget{};
        if (!t.object) return;
        auto& a = *static_cast<NavArea*>(t.object);
        before_ = a;
        std::vector<Vec2> pts = game_x_navigation::AreaPoints(a, true);
        auto screen = [&](Vec2 v) { return space2d::ToScreen(f.camera, sr, space2d::TransformPoint(world, v)); };
        // 点か、辺の上か。
        std::optional<size_t> vertex, edge;
        float best = kGrab;
        for (size_t i = 0; i < pts.size(); ++i) {
            const Vec2 s = screen(pts[i]);
            const float d = std::hypot(s.x - mouse.x, s.y - mouse.y);
            if (d <= best) best = d, vertex = i;
        }
        Vec2 onEdge{};
        if (!vertex) {
            best = kGrab;
            for (size_t i = 0; i < pts.size(); ++i) {
                const Vec2 a0 = screen(pts[i]), a1 = screen(pts[(i + 1) % pts.size()]);
                const float dx = a1.x - a0.x, dy = a1.y - a0.y, len = dx * dx + dy * dy;
                const float u = len > 0 ? std::clamp(((mouse.x - a0.x) * dx + (mouse.y - a0.y) * dy) / len, 0.f, 1.f) : 0.f;
                const float d = std::hypot(a0.x + dx * u - mouse.x, a0.y + dy * u - mouse.y);
                if (d <= best) {
                    best = d, edge = i;
                    const Vec2 q = pts[i], r = pts[(i + 1) % pts.size()];
                    onEdge = {q.x + (r.x - q.x) * u, q.y + (r.y - q.y) * u};
                }
            }
        }
        if (!vertex && !edge) return;
        if (f.c.In().shift) {
            if (!vertex || pts.size() <= 3) return;
            pts.erase(pts.begin() + static_cast<std::ptrdiff_t>(*vertex));
        } else if (edge) {
            if (pts.size() >= kMaxPoints) return;
            pts.insert(pts.begin() + static_cast<std::ptrdiff_t>(*edge + 1), onEdge);
            vertex = *edge + 1;
        }
        a.shape = NavAreaShape::Polygon;
        a.points = pts;
        last_ = pts;
        entity_ = id;
        history_ = {host.host.History().UndoCount(), host.host.History().RedoCount()};
        drag_ = true;
        if (f.c.In().shift) {
            End(host);  // (消すのはその場で 1 件)
            return;
        }
        index_ = *vertex;
        grab_ = {a.points[index_].x - local.x, a.points[index_].y - local.y};
    }

    // 変わった欄だけを Undo の 1 件に (ドラッグ中にもう反映済み)。
    void End(game_production::SceneViewHost& host) {
        drag_ = false;
        const reflect::EditTarget t = resolve_ ? resolve_() : reflect::EditTarget{};
        if (!t.object) return;
        const reflect::TypeDesc& type = reflect::TypeOf<NavArea>();
        auto group = std::make_unique<CommandGroup>("多角形の点");
        for (const char* name : {"shape", "points"}) {
            const auto index = FieldIndex(name);
            if (!index) continue;
            const reflect::FieldDesc& fd = type.fields[*index];
            json::Value before = reflect::SaveField(fd, &before_, nullptr);
            json::Value after = reflect::SaveField(fd, t.object, nullptr);
            if (before == after) continue;
            group->Add(std::make_unique<reflect::SetFieldCommand>(type, reflect::FieldPath{*index}, std::move(before), std::move(after), resolve_,
                                                                  "多角形の点"));
        }
        if (!group->Empty()) host.host.History().Push(std::move(group));
    }

    // 履歴がドラッグの下で動いた (ボタンを押したまま Ctrl+Z): ドラッグが書いた欄 - で、そのあと
    // ほかに変わっていないもの - は始めの値に戻す (Undo / Redo が設定したものは残る)。何も積まない (憲法 7)。
    void Abandon() {
        drag_ = false;
        const reflect::EditTarget t = resolve_ ? resolve_() : reflect::EditTarget{};
        if (!t.object) return;  // (なくなった)
        auto& a = *static_cast<NavArea*>(t.object);
        if (a.points == last_) {
            a.points = before_.points;
            if (a.shape == NavAreaShape::Polygon) a.shape = before_.shape;
        }
    }

    bool drag_ = false;
    int entity_ = 0;
    size_t index_ = 0;
    Vec2 grab_{0, 0};
    NavArea before_;
    std::vector<Vec2> last_;  // ドラッグが最後に書いた点
    std::function<reflect::EditTarget()> resolve_;
    std::pair<size_t, size_t> history_{};
};

}  // namespace

std::unique_ptr<game_x_2d::SceneTool2D> CreatePolygonTool() { return std::make_unique<PolygonTool>(); }

}  // namespace rm::navigation_x_2d
