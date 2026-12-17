#include "rm_engine/accessibility_x_audio/runtime/Register.h"

#include "rm_engine/accessibility/runtime/AccessibilityService.h"
#include "rm_engine/accessibility/runtime/Effective.h"
#include "rm_engine/accessibility/runtime/Subtitles.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_audio/runtime/AudioService.h"

#include <format>
#include <limits>
#include <memory>
#include <string>

namespace rm::accessibility_x_audio {

namespace {

namespace gp = game_production;
using game_x_audio::AudioService;

// 遊ぶ人の音量を毎フレーム音のサービスへ (音のサービスはこの後の Frame でエンジンに送る。前のフレームに送った分は次で直る)。
// 音の字幕: 字幕のある音が鳴り始めたら、聞く人 (ゲームのカメラ) から見た向きを付けて字幕の帯へ。
class VolumeService final : public gp::PlayService {
public:
    explicit VolumeService(const gp::PlayHost& host) : host_(host) {}

    void Frame(const gp::PlayFrame& f) override {
        auto* audio = f.services ? dynamic_cast<AudioService*>(f.services->Find(game_x_audio::kAudioServiceName)) : nullptr;
        if (!audio) return;
        const accessibility::AccessibilityOptions o = accessibility::CurrentOptions(f.world, host_.settings);
        audio->SetPlayerVolume(AudioService::BusVolume::Master, accessibility::Fraction(o.volumeMaster));
        audio->SetPlayerVolume(AudioService::BusVolume::Music, accessibility::Fraction(o.volumeMusic));
        audio->SetPlayerVolume(AudioService::BusVolume::Effects, accessibility::Fraction(o.volumeEffects));
        const std::string line = std::format("{:.0f} / {:.0f} / {:.0f}%", o.volumeMaster, o.volumeMusic, o.volumeEffects);
        if (line != told_) {  // (変わったときだけ知らせる)
            if (host_.log) host_.log(0, "アクセシビリティ × 音: 遊ぶ人の音量 " + line);
            told_ = line;
        }
        Captions(f, *audio, o);
    }

private:
    void Captions(const gp::PlayFrame& f, AudioService& audio, const accessibility::AccessibilityOptions& o) {
        auto* a = f.services ? dynamic_cast<accessibility::AccessibilityService*>(f.services->Find(accessibility::kServiceName)) : nullptr;
        const bool want = a && o.subtitles && o.soundCaptions;
        audio.ListenForCaptions(want);
        if (!want) return;
        gp::Pose ear;
        const bool heard = f.camera != 0 && f.camera <= static_cast<uint64_t>(std::numeric_limits<int>::max()) && host_.registry &&
                           gp::EntityPose(*host_.registry, f.scene, static_cast<int>(f.camera), ear);
        for (const AudioService::HeardSound& h : audio.TakeHeard()) {
            const accessibility::SoundSide side =
                h.placed && heard ? accessibility::SoundSideOf(ear.position, ear.forward, ear.up, h.at, h.flat) : accessibility::SoundSide::None;
            a->ShowSoundCaption(h.caption, h.who, side);
        }
    }

    const gp::PlayHost& host_;
    std::string told_;
};

std::unique_ptr<gp::PlayService> CreateService(const gp::PlayHost& host) { return std::make_unique<VolumeService>(host); }

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    static const gp::PlayServiceInfo kService{"rm_engine.accessibility_x_audio.volume", &CreateService, "アクセシビリティ (音量)"};
    registry.Contribute(gp::kPlayServicePoint, kService);
}

}  // namespace rm::accessibility_x_audio

RM_RUNTIME_ENTRY(rm_engine, accessibility_x_audio, rm::accessibility_x_audio::RegisterRuntime)
