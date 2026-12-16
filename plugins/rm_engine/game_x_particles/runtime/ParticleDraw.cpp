#include "rm_engine/game_x_particles/runtime/ParticleDraw.h"

#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <cstring>
#include <optional>

namespace rm::game_x_particles {

namespace {

class ParticleDraw final : public game_x_3d::WorldDrawer {
public:
    void Prepare(const game_x_3d::WorldDrawFrame& f, std::vector<space3d::ExtraDraw>& out) override {
        if (f.gfx.Generation() != generation_ || f.playing != playing_) {
            view_ = {};  // (新しいデバイス、Play の開始か停止: 前の絵の深度は使わない)
            generation_ = f.gfx.Generation();
            playing_ = f.playing;
        }
        // ぶつかる相手: 形 (ランナーが集める) と、この絵の最後のフレームの深度 (描いている間に取る: 下の TakeView)。
        particles::CollisionWorld collide;
        if (view_.depth) {
            collide.depth = view_.depth.Get();
            collide.samples = view_.samples;
            std::copy(std::begin(view_.viewProj), std::end(view_.viewProj), collide.viewProj);
            std::copy(std::begin(view_.inverse), std::end(view_.inverse), collide.inverse);
            std::copy(std::begin(view_.eye), std::end(view_.eye), collide.eye);
            collide.width = view_.width;
            collide.height = view_.height;
        }
        viewTaken_ = false;
        out.push_back([this](const space3d::ExtraDrawContext& dc) { TakeView(dc); });
        const RunFrame rf{.scene = f.scene,
                          .gfx = f.gfx,
                          .world = f.world,
                          .dt = f.dt,
                          .playing = f.playing,
                          .selection = f.selection,
                          .asset = f.asset,
                          .name = f.name,
                          .registry = f.registry,
                          .picture = f.picture};
        for (const RunningEffect& r : runner_.Run(rf, collide)) {
            out.push_back([this, player = r.player, gfx = &f.gfx, read = f.asset, often = !f.playing](const space3d::ExtraDrawContext& dc) {
                player->Draw(dc.ctx, ViewOf(dc), [&](const AssetRef& ref) { return runner_.Image(ref, *gfx, read, often); });
            });
        }
    }

    bool Animating() const override { return runner_.Animating(); }

private:
    // この絵のフレームのカメラと深度 (次のフレームの衝突が読む)。
    struct View {
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> depth;
        uint32_t samples = 1;
        float viewProj[16]{};
        float inverse[16]{};
        float eye[3]{};
        uint32_t width = 0, height = 0;
    };
    void TakeView(const space3d::ExtraDrawContext& dc) {
        if (viewTaken_) return;
        viewTaken_ = true;
        const space3d::Mat4 viewProj = dc.projection * dc.view;
        const std::optional<space3d::Mat4> inverse = space3d::Inverse(viewProj);
        if (!dc.depth || !inverse) {
            view_ = {};
            return;
        }
        view_.depth = dc.depth;
        view_.samples = dc.samples;
        std::memcpy(view_.viewProj, &viewProj.m[0][0], sizeof(view_.viewProj));
        std::memcpy(view_.inverse, &inverse->m[0][0], sizeof(view_.inverse));
        view_.eye[0] = dc.eye.x;
        view_.eye[1] = dc.eye.y;
        view_.eye[2] = dc.eye.z;
        view_.width = dc.width;
        view_.height = dc.height;
    }

    ParticleRunner runner_;
    View view_;
    bool viewTaken_ = false;
    uint64_t generation_ = 0;
    bool playing_ = false;
};

}  // namespace

std::unique_ptr<game_x_3d::WorldDrawer> CreateParticleDraw() { return std::make_unique<ParticleDraw>(); }

particles::ViewConstants ViewOf(const space3d::ExtraDrawContext& c) {
    particles::ViewConstants v{};
    const space3d::Mat4 viewProj = c.projection * c.view;
    std::memcpy(v.viewProj, &viewProj.m[0][0], sizeof(v.viewProj));
    // ワールドでのカメラの右と上: ビューの回転の行 (m[列][行])。
    for (int i = 0; i < 3; ++i) {
        v.right[i] = c.view.m[i][0];
        v.up[i] = c.view.m[i][1];
    }
    v.eye[0] = c.eye.x;
    v.eye[1] = c.eye.y;
    v.eye[2] = c.eye.z;
    return v;
}

}  // namespace rm::game_x_particles
