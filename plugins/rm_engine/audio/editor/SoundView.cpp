#include "rm_engine/audio/editor/SoundView.h"

#include "base/Utf.h"
#include "core/asset/ImportSettings.h"
#include "core/reflect/Data.h"
#include "editor/assets/AssetView.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Transport.h"
#include "platform/Win.h"
#include "rm_engine/audio/editor/Preview.h"
#include "rm_engine/audio/runtime/AudioEngine.h"

#include <objbase.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <vector>

namespace rm::audio {

namespace {

using editor::Tr;
using editor::TrF;
using ui::Rect;

constexpr size_t kSoundBytes = 1u << 30;
constexpr double kPeakSeconds = 0.02;  // 波形の 1 本の長さ

struct SoundContent {
    SoundSource sound;
    Format format;
    double seconds = 0;
    std::string codec;
    std::vector<float> peaks;
};

std::shared_ptr<SoundContent> LoadContent(const editor::AssetViewRequest& request, std::stop_token stop, std::string* error) {
    auto bytes = editor::ReadViewBytes(request, kSoundBytes, nullptr, error);
    if (!bytes) return nullptr;
    // Media Foundation は、COM を始めた糸で使う (Decoder.h)。
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    struct Leave {
        bool on;
        ~Leave() {
            if (on) CoUninitialize();
        }
    } leave{SUCCEEDED(com)};
    auto out = std::make_shared<SoundContent>();
    SoundSource& s = out->sound;
    s.bytes = std::make_shared<const std::string>(std::move(*bytes));
    s.name = PathToUtf8(request.file.filename());
    s.key = std::format("view|{}|{}|{:x}", PathToUtf8(request.file), s.bytes->size(), std::hash<std::string_view>{}(*s.bytes));
    asset::SoundImport import;
    reflect::Load(import, request.import);
    ApplyImport(s, import);
    std::unique_ptr<Decoder> dec = OpenDecoder(s.bytes, {}, error);
    if (!dec) return nullptr;
    out->format = dec->format;
    out->codec = dec->codec;
    const size_t piece = std::max<size_t>(1, static_cast<size_t>(dec->format.sampleRate * kPeakSeconds));
    std::vector<float> samples(piece * dec->format.channels);
    uint64_t frames = 0;
    while (!stop.stop_requested()) {
        const size_t got = dec->Read(samples.data(), piece);
        if (got == 0) break;
        frames += got;
        float peak = 0;
        for (size_t i = 0; i < got * dec->format.channels; ++i) peak = std::max(peak, std::abs(samples[i]));
        out->peaks.push_back(peak);
    }
    if (dec->format.sampleRate) out->seconds = static_cast<double>(frames) / dec->format.sampleRate;
    return out;
}

class SoundView final : public editor::AssetViewPart {
public:
    explicit SoundView(const editor::AssetViewRequest& request) : volume_(request.volume) {
        sound_.Start([request](std::stop_token stop, std::string* error) { return LoadContent(request, stop, error); }, request.redraw);
    }
    ~SoundView() override { Stop(); }
    bool Loading() const override { return sound_.Busy(); }
    bool Playing() const override { return voice_ != 0; }
    void Pause() override {
        if (!Playing()) return;
        position_ = Position();
        Stop();
    }

    void Draw(ui::Context& c, const Rect& r) override {
        if (sound_.DrawInstead(c, r)) return;
        const SoundContent& s = *sound_.Get();
        AudioEngine& engine = PreviewEngine();
        StepPreviewEngine();
        if (voice_ && !engine.IsPlaying(voice_)) {  // 最後まで鳴った (か、ほかの試し聞きが止めた)
            voice_ = 0;
            position_ = 0;
        }
        if (voice_) {
            position_ = Position();
            engine.SetVolume(voice_, Volume());
            c.RequestFrameAfter(1.0 / 30.0);
        }
        Rect area = r;
        const Rect bar = ui::TakeBottom(area, editor::w::kTransportH);
        const Rect facts = ui::TakeBottom(area, 20);
        const float at = s.seconds > 0 ? static_cast<float>(position_ / s.seconds) : 0.f;
        if (const auto to = editor::w::Waveform(c, "sound.wave", area, s.peaks, at)) Seek(*to * s.seconds);
        ui::TextStyle style;
        style.size = 11;
        style.color = editor::theme::TextFaint;
        const std::wstring channels = s.format.channels == 1 ? Tr(L"モノラル") : s.format.channels == 2 ? Tr(L"ステレオ") : TrF(L"{} チャンネル", s.format.channels);
        c.P().Text(facts.Inset(8, 0, 8, 0), std::format(L"{}  ·  {:.1f} kHz  ·  {}", Utf8ToWide(s.codec), s.format.sampleRate / 1000.0, channels), style);
        const auto res = editor::w::TransportBar(c, "sound", bar, {voice_ != 0, position_, s.seconds, volume_});
        if (res.seek) Seek(*res.seek);
        if (res.toggle) {
            if (voice_) {
                Pause();
            } else {
                Start(position_);
            }
            c.RequestRedraw();
        }
    }

private:
    float Volume() const { return volume_ ? *volume_ : 1.f; }
    double Position() const {
        const double at = PreviewEngine().PositionOf(voice_);
        return at >= 0 ? at : position_;
    }
    void Start(double from) {
        PreviewEngine().StopAll();  // (インスペクターの「鳴らしてみる」と重ねない)
        PlayParams p;
        p.volume = Volume();
        p.startAt = from;
        voice_ = PreviewEngine().Play(sound_.Get()->sound, p);
        position_ = from;
    }
    void Seek(double to) {
        const double most = std::max(0.0, sound_.Get()->seconds - 0.05);
        if (voice_) {
            Start(std::clamp(to, 0.0, most));
        } else {
            position_ = std::clamp(to, 0.0, most);
        }
    }
    void Stop() {
        if (voice_) PreviewEngine().Stop(voice_);
        voice_ = 0;
    }

    float* volume_;
    editor::ViewLoad<SoundContent> sound_;
    AudioEngine::VoiceId voice_ = 0;
    double position_ = 0;
};

std::unique_ptr<editor::AssetViewPart> OpenSoundView(const editor::AssetViewRequest& request) { return std::make_unique<SoundView>(request); }

}  // namespace

void RegisterSoundView(editor::PluginRegistry& registry) {
    static const editor::AssetViewer kSound{.kind = asset::Kind::Audio, .extensions = nullptr, .open = &OpenSoundView};
    registry.Contribute(editor::kAssetViewPoint, kSound);
}

}  // namespace rm::audio
