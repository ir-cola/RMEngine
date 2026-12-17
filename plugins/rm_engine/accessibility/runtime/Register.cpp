#include "rm_engine/accessibility/runtime/Register.h"

#include "rm_engine/accessibility/runtime/AccessibilityService.h"
#include "rm_engine/accessibility/runtime/ScriptSubtitle.h"
#include "rm_engine/game_production/runtime/CameraShake.h"
#include "rm_engine/game_production/runtime/PlayerComfort.h"
#include "rm_engine/game_production/runtime/PlayerOptions.h"
#include "rm_engine/game_production/runtime/ScreenColor.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <cmath>
#include <memory>
#include <string>
#include <utility>

namespace rm::accessibility {

namespace gp = game_production;

AccessibilityService::~AccessibilityService() {
    gp::ResetComfort();
    gp::ResetScreenFinish();
}

void AccessibilityService::Frame(const gp::PlayFrame& f) {
    options_ = CurrentOptions(f.world, host_.settings);
    gp::SetShakeScale(Fraction(options_.shake));
    gp::SetReduceMotion(options_.reduceMotion);
    gp::SetFlashScale(Fraction(options_.flash));
    gp::SetToggleActions(options_.toggleActions);
    gp::SetScreenColor(gp::CorrectVision(options_.colorVision, Fraction(options_.colorStrength)));
    if (std::string line = Describe(options_); line != told_) {  // (変わったときだけ知らせる)
        if (host_.log) host_.log(0, "アクセシビリティ: " + line);
        told_ = std::move(line);
    }
    subtitles_.SetMaxLines(host_.settings ? host_.settings->accessibility.subtitleBar.maxLines : kSubtitleMaxLines);
    if (!options_.subtitles) subtitles_.Clear();
    subtitles_.Step(std::isfinite(f.dt) ? f.dt : 0.f);  // (実際の秒数: ゲームが止まっていても字幕は消える)
}

void AccessibilityService::ShowSubtitle(std::string text, std::string speaker, float seconds) {
    if (!options_.subtitles || text.empty()) return;
    if (!(seconds > 0)) seconds = host_.settings ? host_.settings->accessibility.subtitleBar.seconds : kSubtitleSeconds;
    if (!firstShown_) {
        firstShown_ = true;
        const Subtitle s{text, speaker, seconds};
        if (host_.log) host_.log(0, "アクセシビリティ: 最初の字幕「" + SubtitleText(s, options_.subtitleSpeaker) + "」");
    }
    subtitles_.Show(std::move(text), std::move(speaker), seconds);
}

void AccessibilityService::ShowSoundCaption(std::string_view caption, std::string speaker, SoundSide side) {
    if (!options_.subtitles || !options_.soundCaptions) return;
    ShowSubtitle(SoundCaption(caption, options_.soundDirection ? side : SoundSide::None), std::move(speaker));
}

SubtitleLook AccessibilityService::Look() const {
    SubtitleLook l;
    l.size = options_.subtitleSize / 100.f;  // (50..200 % → 0.5..2)
    l.background = Fraction(options_.subtitleBackground);
    l.speaker = options_.subtitleSpeaker;
    l.top = host_.settings && host_.settings->accessibility.subtitleBar.top;
    return l;
}

namespace {

std::unique_ptr<gp::PlayService> CreateService(const gp::PlayHost& host) { return std::make_unique<AccessibilityService>(host); }

const void* GameDefaults(const gp::GameSettings& s) { return &s.accessibility.defaults; }

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    // 遊ぶ人の設定の組 "accessibility" (options.json・rm::Options)。既定はゲームの設定の「アクセシビリティ」。
    static const gp::PlayerOptionGroup kGroup{kGroupName, &reflect::TypeOf<AccessibilityOptions>, &GameDefaults};
    registry.Contribute(gp::kPlayerOptionPoint, kGroup);
    static const gp::PlayServiceInfo kService{kServiceName, &CreateService, "アクセシビリティ"};
    registry.Contribute(gp::kPlayServicePoint, kService);
    registry.Contribute(gp::kScriptApiPoint, ScriptSubtitlePart());
}

}  // namespace rm::accessibility

// (書き出したゲームの入口 RM_RUNTIME_ENTRY は SubtitleDraw.cpp: 字幕の帯も一緒に登録する)
