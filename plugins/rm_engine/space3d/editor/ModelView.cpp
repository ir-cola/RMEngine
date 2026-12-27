#include "rm_engine/space3d/editor/ModelView.h"

#include "base/Utf.h"
#include "editor/assets/AssetView.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/space3d/editor/Thumbnail.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace rm::space3d {

namespace {

using editor::Tr;
using editor::TrF;
using ui::Rect;

constexpr uint32_t kPictureSize = 512;  // 絵を読む細かさ (サムネイルより細かく。実際の上限はその 2 倍)
constexpr float kStageSize = 2.f;       // 舞台の上での大きさ (一番長い辺)

class ModelView final : public editor::AssetViewPart {
public:
    explicit ModelView(const editor::AssetViewRequest& request) : gfx_(request.gfx), camera_(StageCamera()) { Refresh(request); }
    bool Refresh(const editor::AssetViewRequest& request) override {  // (読み直しても、見ている向きはそのまま)
        model_.Start([file = request.file, root = request.root](std::stop_token, std::string* error) { return PrepareModelThumbnail(file, root, kPictureSize, error); },
                     request.redraw);
        return true;
    }
    bool Loading() const override { return model_.Busy(); }

    void Draw(ui::Context& c, const Rect& r) override {
        if (model_.DrawInstead(c, r)) return;
        Preview3D& stage = PreviewStage();
        Renderer* renderer = stage.Gpu(*gfx_);
        if (renderer && (generation_ != stage.Generation() || count_ != model_.Count())) {
            generation_ = stage.Generation();
            count_ = model_.Count();
            why_.clear();
            uploaded_ = UploadModel(*renderer, model_.Get(), &why_);
        }
        if (!renderer || !uploaded_) {
            editor::DrawViewMessage(c, r, why_.empty() ? Tr(L"3D を描く準備ができませんでした (GPU)") : TrF(L"読めません: {}", Utf8ToWide(why_)));
            return;
        }
        Rect area = r;
        const Rect facts = ui::TakeBottom(area, 20);
        const GpuMesh& mesh = *uploaded_->mesh;
        const MeshDraw draw{&mesh, OnStage(mesh.min, mesh.max), {1, 1, 1, 1}, false, uploaded_->materials, {0, 0, 0, 0}};
        bool again = false;
        Preview3D::Content content;
        content.meshes = std::span<const MeshDraw>(&draw, 1);
        content.doubleClicked = &again;
        stage.Camera() = camera_;
        if (!stage.Draw(c, area, *gfx_, "asset.model", content)) editor::DrawViewMessage(c, area, Tr(L"3D を描く準備ができませんでした (GPU)"));
        camera_ = again ? StageCamera() : stage.Camera();
        if (again) c.RequestRedraw();
        ui::TextStyle s;
        s.size = 11;
        s.color = editor::theme::TextFaint;
        const Vec3 size = mesh.max - mesh.min;
        const ModelFacts f = FactsOfModel(model_.Get());
        std::wstring line = TrF(L"{:.2f} x {:.2f} x {:.2f} m  ·  三角形 {}  ·  材質 {}", size.x, size.y, size.z, f.triangles, f.materials);
        if (f.bones > 0) line += TrF(L"  ·  骨 {}", f.bones);
        if (f.clips > 0) line += TrF(L"  ·  アニメーション {}", f.clips);
        c.P().Text(facts.Inset(8, 0, 8, 0), line, s);
    }

private:
    platform::Gfx* gfx_;
    OrbitView camera_;
    editor::ViewLoad<void> model_;
    std::optional<UploadedModel> uploaded_;
    std::string why_;
    uint64_t generation_ = 0, count_ = 0;
};

std::unique_ptr<editor::AssetViewPart> OpenModelView(const editor::AssetViewRequest& request) { return std::make_unique<ModelView>(request); }

}  // namespace

Preview3D& PreviewStage() {
    static Preview3D stage;
    return stage;
}

Mat4 OnStage(Vec3 min, Vec3 max) {
    const Vec3 size = max - min;
    const float longest = std::max({size.x, size.y, size.z, 1e-5f}), k = kStageSize / longest;
    Mat4 m;
    m.m[0][0] = m.m[1][1] = m.m[2][2] = k;
    // (真ん中を原点に、一番下を床に)
    const Vec3 to{-(min.x + max.x) * 0.5f * k, -min.y * k, -(min.z + max.z) * 0.5f * k};
    m.m[3][0] = to.x, m.m[3][1] = to.y, m.m[3][2] = to.z;
    return m;
}

OrbitView StageCamera() {
    OrbitView v;
    v.pivot = {0, kStageSize * 0.5f, 0};
    v.yaw = 35;
    v.pitch = 20;
    v.fovY = 30;
    v.distance = 6.2f;
    return v;
}

void RegisterModelView(editor::PluginRegistry& registry) {
    static const editor::AssetViewer kModel{.kind = asset::Kind::Model, .extensions = nullptr, .open = &OpenModelView};
    registry.Contribute(editor::kAssetViewPoint, kModel);
}

}  // namespace rm::space3d
