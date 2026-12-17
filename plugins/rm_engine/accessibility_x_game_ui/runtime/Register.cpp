#include "rm_engine/accessibility_x_game_ui/runtime/Register.h"

#include "rm_engine/accessibility/runtime/Effective.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_ui/runtime/UiLayout.h"

#include <memory>

namespace rm::accessibility_x_game_ui {

namespace {

namespace gp = game_production;

// 遊ぶ人の文字の大きさを毎フレームゲーム UI へ。消えるとき (■・ゲームの終わり) に 1 に戻す。
class TextScaleService final : public gp::PlayService {
public:
    explicit TextScaleService(const gp::PlayHost& host) : host_(host) {}
    ~TextScaleService() override { game_ui::SetTextScale(1); }

    void Frame(const gp::PlayFrame& f) override { game_ui::SetTextScale(accessibility::CurrentOptions(f.world, host_.settings).textScale); }

private:
    const gp::PlayHost& host_;
};

std::unique_ptr<gp::PlayService> CreateService(const gp::PlayHost& host) { return std::make_unique<TextScaleService>(host); }

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    static const gp::PlayServiceInfo kService{"rm_engine.accessibility_x_game_ui.text_scale", &CreateService, "アクセシビリティ (文字の大きさ)"};
    registry.Contribute(gp::kPlayServicePoint, kService);
}

}  // namespace rm::accessibility_x_game_ui

RM_RUNTIME_ENTRY(rm_engine, accessibility_x_game_ui, rm::accessibility_x_game_ui::RegisterRuntime)
