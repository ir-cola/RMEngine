// スクリプトの API (RMSubtitle.h / RMSubtitleAbi.h): 字幕。アクセシビリティのサービス (AccessibilityService) を通す。

#include "rm_engine/accessibility/runtime/ScriptSubtitle.h"

#include "rm_engine/accessibility/runtime/AccessibilityService.h"
#include "rm_engine/accessibility/runtime/sdk/RMSubtitleAbi.h"

namespace rm::accessibility {

namespace {

using game_production::ScriptWorld;

AccessibilityService* Service(void* ctx) {
    ScriptWorld& w = *static_cast<ScriptWorld*>(ctx);
    return w.services ? dynamic_cast<AccessibilityService*>(w.services->Find(kServiceName)) : nullptr;
}

int Show(void* ctx, const char* text, float seconds, const char* speaker) {
    AccessibilityService* s = Service(ctx);
    if (!s || !text || !*text || !s->SubtitlesOn()) return 0;
    s->ShowSubtitle(text, speaker ? speaker : "", seconds);
    return 1;
}

void Clear(void* ctx) {
    if (AccessibilityService* s = Service(ctx)) s->ClearSubtitles();
}

constexpr RmSubtitleApi kTable{&Show, &Clear};

}  // namespace

const game_production::ScriptApiPart& ScriptSubtitlePart() {
    static const game_production::ScriptApiPart part{RM_PART_SUBTITLE, RM_PART_SUBTITLE_VERSION, &kTable};
    return part;
}

}  // namespace rm::accessibility
