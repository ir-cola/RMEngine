#include "rm_engine/game_x_3d/editor/MaterialView.h"

#include "base/Utf.h"
#include "editor/assets/AssetView.h"
#include "editor/lang/Lang.h"
#include "rm_engine/game_x_3d/editor/MaterialThumbnail.h"
#include "rm_engine/game_x_3d/runtime/Material.h"
#include "rm_engine/space3d/editor/ModelView.h"
#include "rm_engine/space3d/runtime/Primitives.h"

#include <optional>
#include <span>

namespace rm::game_x_3d {

namespace {

using editor::Tr;
using editor::TrF;

class MaterialView final : public editor::AssetViewPart {
public:
    explicit MaterialView(const editor::AssetViewRequest& request) : gfx_(request.gfx), camera_(space3d::StageCamera()) { Refresh(request); }
    bool Refresh(const editor::AssetViewRequest& request) override {
        material_.Start(
            [request](std::stop_token, std::string* error) -> std::shared_ptr<PreparedMaterial> {
                const auto bytes = editor::ReadViewBytes(request, 16u << 20, nullptr, error);
                return bytes ? PrepareMaterial(*bytes, request.find, 512, error) : nullptr;
            },
            request.redraw);
        return true;
    }
    bool Loading() const override { return material_.Busy(); }

    void Draw(ui::Context& c, const ui::Rect& r) override {
        if (material_.DrawInstead(c, r)) return;
        space3d::Preview3D& stage = space3d::PreviewStage();
        space3d::Renderer* renderer = stage.Gpu(*gfx_);
        const space3d::GpuMesh* sphere = renderer ? renderer->ShapeOf(space3d::Shape::Sphere) : nullptr;
        if (!sphere) {
            editor::DrawViewMessage(c, r, Tr(L"3D を描く準備ができませんでした (GPU)"));
            return;
        }
        if (generation_ != stage.Generation() || count_ != material_.Count()) {
            generation_ = stage.Generation();
            count_ = material_.Count();
            look_ = LookOf(*renderer, *material_.Get());
        }
        const space3d::MeshDraw draw{sphere, space3d::OnStage(sphere->min, sphere->max), {1, 1, 1, 1}, false,
                                     std::span<const space3d::DrawMaterial>(&*look_, 1), {0, 0, 0, 0}};
        bool again = false;
        space3d::Preview3D::Content content;
        content.meshes = std::span<const space3d::MeshDraw>(&draw, 1);
        content.doubleClicked = &again;
        stage.Camera() = camera_;
        if (!stage.Draw(c, r, *gfx_, "asset.material", content)) editor::DrawViewMessage(c, r, Tr(L"3D を描く準備ができませんでした (GPU)"));
        camera_ = again ? space3d::StageCamera() : stage.Camera();
        if (again) c.RequestRedraw();
    }

private:
    platform::Gfx* gfx_;
    space3d::OrbitView camera_;
    editor::ViewLoad<PreparedMaterial> material_;
    std::optional<space3d::DrawMaterial> look_;
    uint64_t generation_ = 0, count_ = 0;
};

std::unique_ptr<editor::AssetViewPart> OpenMaterialView(const editor::AssetViewRequest& request) { return std::make_unique<MaterialView>(request); }

}  // namespace

void RegisterMaterialView(editor::PluginRegistry& registry) {
    static const editor::AssetViewer kMaterial{.kind = asset::Kind::Other, .extensions = kMaterialExtension, .open = &OpenMaterialView};
    registry.Contribute(editor::kAssetViewPoint, kMaterial);
}

}  // namespace rm::game_x_3d
