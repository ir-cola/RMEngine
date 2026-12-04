#include "rm_engine/game_x_3d/runtime/Finish.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"

namespace rm::game_x_3d {

std::optional<space3d::PostSettings> PostSettingsOf(const Finish& finish) {
    if (!finish.enabled) return std::nullopt;
    space3d::PostSettings s;
    switch (finish.tone) {
        case FinishTone::None: s.tone = space3d::ToneCurve::None; break;
        case FinishTone::Neutral: s.tone = space3d::ToneCurve::Neutral; break;
        case FinishTone::Aces: s.tone = space3d::ToneCurve::Aces; break;
    }
    s.exposure = finish.exposure;
    s.autoExposure = finish.autoExposure.enabled;
    s.autoMin = finish.autoExposure.minEv;
    s.autoMax = finish.autoExposure.maxEv;
    s.darkSpeed = finish.autoExposure.darkSpeed;
    s.brightSpeed = finish.autoExposure.brightSpeed;
    s.bloom = finish.bloom.enabled;
    s.bloomIntensity = finish.bloom.intensity;
    s.bloomThreshold = finish.bloom.threshold;
    s.bloomKnee = finish.bloom.knee;
    s.bloomScatter = finish.bloom.scatter;
    s.bloomTint = {space3d::SrgbToLinear(finish.bloom.tint.r), space3d::SrgbToLinear(finish.bloom.tint.g), space3d::SrgbToLinear(finish.bloom.tint.b)};
    return s;
}

const Finish* FinishOf(const Camera* camera, const game_production::Scene& scene) {
    if (camera && camera->ownFinish) return &camera->finish;
    return scene.Setting<Finish>();
}

}  // namespace rm::game_x_3d
