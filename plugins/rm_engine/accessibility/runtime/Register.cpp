#include "rm_engine/accessibility/runtime/Register.h"

#include "rm_engine/accessibility/runtime/Effective.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/PlayerComfort.h"
#include "rm_engine/game_production/runtime/PlayerOptions.h"
#include "rm_engine/game_production/runtime/CameraShake.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <memory>
#include <string>

namespace rm::accessibility {

namespace {

namespace gp = game_production;

// 遊ぶ人の設定を、値の置き場 (ゲーム制作: 揺れの倍率・動きを減らす) へ毎フレーム書く。音量・文字の大きさ・字幕はつなぎが書く。
// 消えるとき (■・ゲームの終わり) に置き場を既定へ戻す。
class AccessibilityService final : public gp::PlayService {
public:
    explicit AccessibilityService(const gp::PlayHost& host) : host_(host) {}
    ~AccessibilityService() override { gp::ResetComfort(); }

    void Frame(const gp::PlayFrame& f) override {
        const AccessibilityOptions o = CurrentOptions(f.world, host_.settings);
        gp::SetShakeScale(Fraction(o.shake));
        gp::SetReduceMotion(o.reduceMotion);
        if (std::string line = Describe(o); line != told_) {  // (変わったときだけ知らせる)
            if (host_.log) host_.log(0, "アクセシビリティ: " + line);
            told_ = std::move(line);
        }
    }

private:
    const gp::PlayHost& host_;
    std::string told_;
};

std::unique_ptr<gp::PlayService> CreateService(const gp::PlayHost& host) { return std::make_unique<AccessibilityService>(host); }

const void* GameDefaults(const gp::GameSettings& s) { return &s.accessibility.defaults; }

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    // 遊ぶ人の設定の組 "accessibility" (options.json・rm::Options)。既定はゲームの設定の「アクセシビリティ」。
    static const gp::PlayerOptionGroup kGroup{kGroupName, &reflect::TypeOf<AccessibilityOptions>, &GameDefaults};
    registry.Contribute(gp::kPlayerOptionPoint, kGroup);
    static const gp::PlayServiceInfo kService{"rm_engine.accessibility", &CreateService, "アクセシビリティ"};
    registry.Contribute(gp::kPlayServicePoint, kService);
}

}  // namespace rm::accessibility

RM_RUNTIME_ENTRY(rm_engine, accessibility, rm::accessibility::RegisterRuntime)
