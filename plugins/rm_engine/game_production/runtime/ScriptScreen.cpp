// スクリプトの API (RMScreen.h / RMScreenAbi.h): 画面のフラッシュ。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/game_production/runtime/ScriptScreen.h"

#include "rm_engine/game_production/runtime/sdk/RMScreenAbi.h"

namespace rm::game_production {

namespace {

void Flash(void* ctx, float r, float g, float b, float a, float strength, float seconds) {
    ScriptWorld& w = *static_cast<ScriptWorld*>(ctx);
    StartFlash(w.flash, Color{r, g, b, a}, strength, seconds, w.unscaledTime);
}

constexpr RmScreenApi kTable{&Flash};

}  // namespace

const ScriptApiPart& ScriptScreenPart() {
    static const ScriptApiPart part{RM_PART_SCREEN, RM_PART_SCREEN_VERSION, &kTable};
    return part;
}

}  // namespace rm::game_production
