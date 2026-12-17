#include "rm_engine/game_x_3d/runtime/Finish.h"

#include "base/Log.h"

#include "rm_engine/game_production/runtime/PlayerComfort.h"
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
    const Vec3 balance = space3d::WhiteBalance(finish.color.temperature, finish.color.tint);
    s.colorScale = {balance.x * space3d::SrgbToLinear(finish.color.filter.r), balance.y * space3d::SrgbToLinear(finish.color.filter.g),
                    balance.z * space3d::SrgbToLinear(finish.color.filter.b)};
    s.contrast = finish.color.contrast;
    s.saturation = finish.color.saturation;
    s.lutAmount = finish.color.lutAmount;
    s.vignette = finish.vignette.intensity;
    s.vignetteSoftness = finish.vignette.softness;
    s.msaa = finish.antiAlias == FinishAntiAlias::Msaa || finish.antiAlias == FinishAntiAlias::MsaaFxaa;
    s.fxaa = finish.antiAlias == FinishAntiAlias::MsaaFxaa || finish.antiAlias == FinishAntiAlias::Fxaa;
    s.taa = finish.antiAlias == FinishAntiAlias::Taa;  // (MSAA と FXAA は使わない)
    s.taaSharpness = finish.taaSharpness;
    s.dof = finish.depthOfField.enabled;
    s.dofFocus = finish.depthOfField.focusDistance;
    s.dofRange = finish.depthOfField.focusRange;
    s.dofStrength = finish.depthOfField.strength;
    s.dofNear = finish.depthOfField.nearBlur;
    s.motionBlur = finish.motionBlur.enabled;
    s.motionStrength = finish.motionBlur.strength;
    s.motionMax = finish.motionBlur.maxLength;
    s.motionCamera = finish.motionBlur.cameraMotion;
    // 遊ぶ人の設定「動きを減らす」(アクセシビリティ): 動きのブレと被写界深度を切る。
    if (game_production::ReduceMotion()) s.dof = s.motionBlur = false;
    s.showVelocity = finish.showVelocity;
    s.ao = finish.ao.enabled;
    s.aoIntensity = finish.ao.intensity;
    s.aoRadius = finish.ao.radius;
    s.vignetteColor = {space3d::SrgbToLinear(finish.vignette.color.r), space3d::SrgbToLinear(finish.vignette.color.g), space3d::SrgbToLinear(finish.vignette.color.b)};
    return s;
}

std::shared_ptr<const space3d::CubeLut> LutReader::Read(const AssetRef& ref, const Sources& sources) {
    if (ref.Empty()) {
        guid_.clear();
        text_.reset();
        lut_.reset();
        return nullptr;
    }
    const bool changed = ref.guid != guid_;
    if (!changed && !(sources.readEvery >= 0 && sources.now - readAt_ >= sources.readEvery)) return lut_;
    readAt_ = sources.now;
    std::optional<std::string> text = sources.text ? sources.text(ref) : std::nullopt;
    if (!changed && text == text_) return lut_;
    guid_ = ref.guid;
    text_ = std::move(text);
    lut_.reset();
    const std::string name = sources.name ? sources.name(ref) : ref.guid;
    if (!text_) {
        if (told_.insert("missing:" + ref.guid).second) log::Warn("色の表 (LUT)「{}」が見つかりません", name);
        return nullptr;
    }
    std::string error;
    if (auto lut = space3d::ParseCube(*text_, &error)) {
        lut_ = std::make_shared<const space3d::CubeLut>(std::move(*lut));
    } else if (told_.insert("bad:" + ref.guid + error).second) {
        log::Warn("色の表 (LUT)「{}」を読めません: {}", name, error);
    }
    return lut_;
}

const Finish* FinishOf(const Camera* camera, const game_production::Scene& scene) {
    if (camera && camera->ownFinish) return &camera->finish;
    return scene.Setting<Finish>();
}

}  // namespace rm::game_x_3d
