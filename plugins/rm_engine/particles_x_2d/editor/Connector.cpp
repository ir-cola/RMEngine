#include "rm_engine/particles_x_2d/editor/Connector.h"

#include "core/reflect/Reflect.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/game_x_particles/editor/ParticleTab.h"
#include "rm_engine/particles_x_2d/runtime/ParticleDraw2D.h"
#include "rm_engine/space2d/editor/Grid2D.h"
#include "rm_engine/space2d/runtime/Renderer2D.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space2d/runtime/View2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <memory>
#include <vector>

namespace rm::particles_x_2d {

namespace {

namespace theme = editor::theme;

// パーティクルのタブの 2D のプレビュー: 横から見た平面に、床 (高さ 0 の線) と格子。エフェクトはタブが
// 床から 1 上で進め、ここは描くだけ。ドラッグで動かし、ホイールで近づく。
class Preview2D final : public game_x_particles::ParticlePreview {
public:
    bool Draw(ui::Context& c, const ui::Rect& r, platform::Gfx& gfx, std::string_view id, particles::EffectPlayer& player,
              const particles::EffectPlayer::ImageLookup& images) override {
        if (r.w < 8 || r.h < 8) return true;
        ID2D1DeviceContext* dc = c.P().DC();
        if (!dc) return false;
        const space2d::ScreenRect sr{r.x, r.y, r.w, r.h};
        if (!framed_) {  // 初め: 床から 3 の高さまでが見える
            framed_ = true;
            camera_.center = {0, 1.2f};
            camera_.zoom = std::clamp(r.h / 3.5f, space2d::kMinZoom, space2d::kMaxZoom);
        }
        // マウス: どのボタンのドラッグでも動かし、ホイールで近づく (マウスの下の点はそのまま)。
        const ui::Context::ButtonResult b = c.ButtonBehavior(c.MakeId(id), r);
        const ui::Input& in = c.In();
        if (c.IsHovered(r) && (c.MousePressed(ui::Mouse::Right) || c.MousePressed(ui::Mouse::Middle))) panning_ = true;
        if (!(in.down[1] || in.down[2])) panning_ = false;
        if (b.held || panning_) {
            c.LockMouse();
            space2d::Pan(camera_, in.mouseDX, in.mouseDY);
        }
        if (c.IsHovered(r) && in.wheel != 0) space2d::ZoomAt(camera_, sr, {in.mouseX, in.mouseY}, in.wheel);

        lines_.clear();
        space2d::AddGridLines(camera_, sr, lines_);
        const Vec2 left = space2d::ToWorld(camera_, sr, {r.x, r.y}), right = space2d::ToWorld(camera_, sr, {r.Right(), r.y});
        lines_.push_back({{left.x, 0}, {right.x, 0}, theme::Text.Alpha(0.6f), 2.f});  // 床 (粒が当たる高さ 0)
        painter_.gfx = &gfx;
        painter_.player = &player;
        painter_.images = &images;
        space2d::SpriteDraw draw;
        draw.painter = &painter_;
        space2d::RenderFrame2D f;
        f.viewport = sr;
        f.camera = camera_;
        f.clear = theme::SceneBackground();
        f.lines = lines_;
        f.sprites = std::span(&draw, 1);
        c.P().PushClip(r);
        renderer_.Render(dc, f);
        c.P().PopClip();
        return true;
    }

private:
    struct Painter final : space2d::ScreenPainter2D {
        platform::Gfx* gfx = nullptr;
        particles::EffectPlayer* player = nullptr;
        const particles::EffectPlayer::ImageLookup* images = nullptr;
        ParticleCanvas2D canvas;
        void Paint(ID2D1DeviceContext* dc, const space2d::ScreenRect& viewport, const space2d::Camera2D& camera) override {
            if (!gfx || !player || !images) return;
            particles::EffectPlayer* const one[] = {player};
            canvas.Paint(dc, *gfx, viewport, camera, one, *images);
        }
    };

    space2d::Camera2D camera_;
    bool framed_ = false;
    bool panning_ = false;
    std::vector<space2d::Line2D> lines_;
    space2d::Renderer2D renderer_;
    Painter painter_;
};

// Transform 2D があって 3D の Transform が無い物 (2D の絵に出る物)。
bool IsFlat(const game_production::SceneEntity& e) {
    return e.FindComponent(reflect::TypeOf<space2d::Transform2D>().name) && !e.FindComponent(reflect::TypeOf<space3d::Transform>().name);
}

std::unique_ptr<game_x_particles::ParticlePreview> CreatePreview2D() { return std::make_unique<Preview2D>(); }

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    static const game_x_particles::ParticlePreviewInfo kPreview{&IsFlat, &CreatePreview2D};
    registry.Contribute(game_x_particles::kParticlePreviewPoint, kPreview);
}

}  // namespace rm::particles_x_2d
