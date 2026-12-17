#include "rm_engine/accessibility_x_dialog/runtime/Register.h"

#include "rm_engine/accessibility/runtime/AccessibilityService.h"
#include "rm_engine/game_dialog/runtime/DialogService.h"
#include "rm_engine/game_production/runtime/PlayServices.h"

#include <cstdint>
#include <memory>

namespace rm::accessibility_x_dialog {

namespace {

namespace gp = game_production;

// 会話のサービスが新しい行を出したら (DialogService::Said が進んだら)、その行を字幕へ。
class DialogSubtitleService final : public gp::PlayService {
public:
    void Frame(const gp::PlayFrame& f) override {
        const auto* d = f.services ? dynamic_cast<const game_dialog::DialogService*>(f.services->Find(game_dialog::kDialogServiceName)) : nullptr;
        auto* a = f.services ? dynamic_cast<accessibility::AccessibilityService*>(f.services->Find(accessibility::kServiceName)) : nullptr;
        if (!d || !a) return;
        if (d->Said() == seen_) return;
        seen_ = d->Said();
        if (d->SaidAsSubtitle()) a->ShowSubtitle(d->SaidText(), d->SaidName());
    }

private:
    uint64_t seen_ = 0;
};

std::unique_ptr<gp::PlayService> CreateService(const gp::PlayHost&) { return std::make_unique<DialogSubtitleService>(); }

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    static const gp::PlayServiceInfo kService{"rm_engine.accessibility_x_dialog.subtitles", &CreateService, "アクセシビリティ (会話の字幕)"};
    registry.Contribute(gp::kPlayServicePoint, kService);
}

}  // namespace rm::accessibility_x_dialog

RM_RUNTIME_ENTRY(rm_engine, accessibility_x_dialog, rm::accessibility_x_dialog::RegisterRuntime)
