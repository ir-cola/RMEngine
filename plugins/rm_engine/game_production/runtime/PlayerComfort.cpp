#include "rm_engine/game_production/runtime/PlayerComfort.h"

#include "rm_engine/game_production/runtime/CameraShake.h"
#include "rm_engine/game_production/runtime/Input.h"

namespace rm::game_production {

namespace {
bool g_reduceMotion = false;
std::string g_toggleList;
std::vector<std::string> g_toggles;
}  // namespace

void SetReduceMotion(bool on) { g_reduceMotion = on; }
bool ReduceMotion() { return g_reduceMotion; }
float MotionSpeed() { return MotionSpeedFor(g_reduceMotion); }

void SetToggleActions(std::string_view list) {
    if (list == g_toggleList) return;  // (毎フレーム書かれる: 変わったときだけ分ける)
    g_toggleList = list;
    g_toggles = SplitNames(list);
}
const std::vector<std::string>& ToggleActions() { return g_toggles; }

void ResetComfort() {
    SetShakeScale(1);
    SetReduceMotion(false);
    SetToggleActions("");
}

}  // namespace rm::game_production
