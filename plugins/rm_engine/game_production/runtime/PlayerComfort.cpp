#include "rm_engine/game_production/runtime/PlayerComfort.h"

#include "rm_engine/game_production/runtime/CameraShake.h"

namespace rm::game_production {

namespace {
bool g_reduceMotion = false;
}  // namespace

void SetReduceMotion(bool on) { g_reduceMotion = on; }
bool ReduceMotion() { return g_reduceMotion; }
float MotionSpeed() { return MotionSpeedFor(g_reduceMotion); }

void ResetComfort() {
    SetShakeScale(1);
    SetReduceMotion(false);
}

}  // namespace rm::game_production
