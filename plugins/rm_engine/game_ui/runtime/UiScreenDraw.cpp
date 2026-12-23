#include "rm_engine/game_ui/runtime/UiScreenDraw.h"

#include "rm_engine/game_ui/runtime/Register.h"
#include "rm_engine/game_ui/runtime/UiPlace.h"
#include "rm_engine/game_ui/runtime/UiService.h"

namespace rm::game_ui {

void UiScreenDrawer::Draw(const game_production::ScreenDrawFrame& f) {
    // Play を始めた / やめた: 動画は最初から (一時停止では変えない。2 回目の Play が前の続きにならないように)。
    if (f.playing != wasPlaying_) {
        wasPlaying_ = f.playing;
        renderer_.ResetVideos();
    }
    if (f.playing) {
        // シーンを始めた (か物が増えた): そのシーンの UI の絵を先に用意する (後から初めて出る絵を、出るコマでデコードしない)。
        const auto& all = f.scene.Entities();
        const Seen seen{all.size(), all.empty() ? 0 : all.front().data.id, all.empty() ? 0 : all.back().data.id};
        if (preloaded_ != seen) {
            preloaded_ = seen;
            const UiPreload preload = UiPreloadOf(f.scene);
            renderer_.Preload(f.gfx, preload.images, f.asset);
            renderer_.Warm(f.dc, preload.shadow, preload.glow, preload.blur);
        }
        renderer_.Adopt(f.dc, f.gfx);
    } else {
        preloaded_.reset();
    }
    if (f.screen.x <= 0 || f.screen.y <= 0 || f.width <= 0 || f.height <= 0) return;
    const UiElsewhere screenOnly = ScreenOnly(f.registry);  // (3D の世界に置くキャンバスは置く側が描く)
    const UiTree tree = BuildUi(f.scene, ScreenOf(f.settings, f.screen, f.scene.Setting<game_production::SplitScreen>()), {}, &screenOnly);
    if (tree.nodes.empty()) return;
    const Affine toDc = Translate({f.x, f.y}) * Scaling(f.width / f.screen.x, f.height / f.screen.y);
    language_.Refresh(f.settings.language, f.asset, f.playing);
    renderer_.SetLanguage(language_.Book(), language_.Current());
    renderer_.SetPlaying(f.playing && !f.paused);  // (動画 はゲームが動く間再生し - 一時停止中は待つ)
    renderer_.SetLivePictures(f.pictures);          // (画像に映す絵を選んだもの: カメラの今の絵)
    renderer_.Draw(f.dc, f.gfx, tree, toDc, f.asset);
}

std::unique_ptr<game_production::ScreenDrawer> CreateUiScreenDrawer() { return std::make_unique<UiScreenDrawer>(); }

const game_production::ScreenDrawInfo& ScreenDrawPart() {
    static const game_production::ScreenDrawInfo kDraw{0, &CreateUiScreenDrawer};
    return kDraw;
}

namespace {

// 書き出したゲームが ゲーム UI について登録するもの (生成された main が下の C の名前で呼ぶ): ランタイム
// の部分と、画面の上への描画。
void RegisterForGame(RuntimeRegistry& registry) {
    RegisterRuntime(registry);
    registry.Contribute(game_production::kScreenDrawPoint, ScreenDrawPart());
}

}  // namespace

}  // namespace rm::game_ui

RM_RUNTIME_ENTRY(rm_engine, game_ui, rm::game_ui::RegisterForGame)
