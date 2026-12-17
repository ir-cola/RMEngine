#include "rm_engine/accessibility/runtime/Effective.h"

#include "rm_engine/game_production/runtime/Scripts.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace rm::accessibility {

namespace {
float Percent(float v, float fallback) { return std::isfinite(v) ? std::clamp(v, 0.f, 100.f) : fallback; }
}  // namespace

AccessibilityOptions EffectiveOptions(const AccessibilitySettings& game, const AccessibilityOptions* player) {
    const AccessibilityOptions& d = game.defaults;
    AccessibilityOptions o = d;
    if (player) {
        const game_production::AccessibilityShown& shown = game.shown;
        if (shown.shake) o.shake = player->shake;
        if (shown.reduceMotion) o.reduceMotion = player->reduceMotion;
        if (shown.volume) {
            o.volumeMaster = player->volumeMaster;
            o.volumeMusic = player->volumeMusic;
            o.volumeEffects = player->volumeEffects;
        }
    }
    o.shake = Percent(o.shake, 100);
    o.volumeMaster = Percent(o.volumeMaster, 100);
    o.volumeMusic = Percent(o.volumeMusic, 100);
    o.volumeEffects = Percent(o.volumeEffects, 100);
    return o;
}

float Fraction(float percent) { return std::isfinite(percent) ? std::clamp(percent, 0.f, 100.f) / 100.f : 1.f; }

AccessibilityOptions CurrentOptions(const game_production::ScriptWorld* world, const game_production::GameSettings* settings) {
    const AccessibilitySettings game = settings ? settings->accessibility : AccessibilitySettings{};
    return EffectiveOptions(game, world ? world->options.Get<AccessibilityOptions>() : nullptr);
}

std::string Describe(const AccessibilityOptions& o) {
    return std::format("揺れ {:.0f}%・{}・音量 {:.0f} / {:.0f} / {:.0f}%", o.shake, o.reduceMotion ? "動きを減らす" : "動きはそのまま", o.volumeMaster, o.volumeMusic,
                       o.volumeEffects);
}

}  // namespace rm::accessibility
