#include "rm_engine/accessibility/runtime/Effective.h"

#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>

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
        if (shown.flash) o.flash = player->flash;
        if (shown.toggle) o.toggleActions = player->toggleActions;
        if (shown.colorVision) {
            o.colorVision = player->colorVision;
            o.colorStrength = player->colorStrength;
        }
        if (shown.volume) {
            o.volumeMaster = player->volumeMaster;
            o.volumeMusic = player->volumeMusic;
            o.volumeEffects = player->volumeEffects;
        }
        if (shown.textScale) o.textScale = player->textScale;
        if (shown.subtitles) {
            o.subtitles = player->subtitles;
            o.subtitleSize = player->subtitleSize;
            o.subtitleBackground = player->subtitleBackground;
            o.subtitleSpeaker = player->subtitleSpeaker;
            o.soundCaptions = player->soundCaptions;
            o.soundDirection = player->soundDirection;
        }
    }
    o.shake = Percent(o.shake, 100);
    o.flash = Percent(o.flash, 100);
    o.colorStrength = Percent(o.colorStrength, 100);
    if (o.colorVision != ColorVision::Protan && o.colorVision != ColorVision::Deutan && o.colorVision != ColorVision::Tritan) o.colorVision = ColorVision::None;
    o.volumeMaster = Percent(o.volumeMaster, 100);
    o.volumeMusic = Percent(o.volumeMusic, 100);
    o.volumeEffects = Percent(o.volumeEffects, 100);
    o.textScale = std::isfinite(o.textScale) ? std::clamp(o.textScale, 0.8f, 2.f) : 1.f;
    o.subtitleSize = std::isfinite(o.subtitleSize) ? std::clamp(o.subtitleSize, 50.f, 200.f) : 100.f;
    o.subtitleBackground = Percent(o.subtitleBackground, 60);
    return o;
}

float Fraction(float percent) { return std::isfinite(percent) ? std::clamp(percent, 0.f, 100.f) / 100.f : 1.f; }

AccessibilityOptions CurrentOptions(const game_production::ScriptWorld* world, const game_production::GameSettings* settings) {
    const AccessibilitySettings game = settings ? settings->accessibility : AccessibilitySettings{};
    return EffectiveOptions(game, world ? world->options.Get<AccessibilityOptions>() : nullptr);
}

std::string Describe(const AccessibilityOptions& o) {
    const char* vision = o.colorVision == ColorVision::Protan   ? "P 型"
                         : o.colorVision == ColorVision::Deutan ? "D 型"
                         : o.colorVision == ColorVision::Tritan ? "T 型"
                                                                : "";
    const std::string color = *vision ? std::format("{} {:.0f}%", vision, o.colorStrength) : std::string("なし");
    std::string toggles;
    for (const std::string& name : game_production::SplitNames(o.toggleActions)) toggles += (toggles.empty() ? "" : ", ") + name;
    return std::format("揺れ {:.0f}%・{}・音量 {:.0f} / {:.0f} / {:.0f}%・文字 ×{:.1f}・字幕 {}・点滅 {:.0f}%・色覚の補正 {}・切り替え {}", o.shake,
                       o.reduceMotion ? "動きを減らす" : "動きはそのまま", o.volumeMaster, o.volumeMusic, o.volumeEffects, o.textScale,
                       !o.subtitles ? "なし" : o.soundCaptions ? (o.soundDirection ? "あり (音・向きも)" : "あり (音も)") : "あり", o.flash, color,
                       toggles.empty() ? std::string("なし") : toggles);
}

}  // namespace rm::accessibility
