#include "rm_engine/game_x_audio/editor/Connector.h"

#include "base/Utf.h"
#include "core/asset/AssetIndex.h"
#include "core/asset/ImportSettings.h"
#include "platform/Shell.h"
#include "rm_engine/audio/runtime/Sound.h"
#include "platform/SystemInfo.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/DebugPanel.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_audio/editor/MixerPanel.h"
#include "rm_engine/game_x_audio/runtime/AudioService.h"
#include "rm_engine/game_production/editor/GameExport.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "editor/lang/Lang.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/game_x_audio/runtime/SoundPack.h"

#include <format>
#include <span>

namespace rm::game_x_audio {

namespace {

using game_production::BakeResult;

bool IsSound(const game_production::ExportAsset& a) { return asset::KindOf(PathToUtf8(a.file.filename()), false) == asset::Kind::Audio; }

BakeResult Bake(const game_production::ExportAsset& a, game_production::ExportBaked& out, std::string* error) {
    if (!IsSound(a)) return BakeResult::NotMine;
    std::string why;
    const auto bytes = platform::ReadFileBytes(a.file, &why);
    if (!bytes) {
        if (error) *error = why;
        return BakeResult::Failed;
    }
    const std::string name = PathToUtf8(a.file.filename());
    out.path = "Baked/" + a.id + ".rmsound";
    out.files.push_back({out.path, PackSound(name, asset::ReadImportJson(a.file), *bytes)});
    // WAV と OGG はエンジン自身が読む。それ以外は、プレイヤーの PC の Media Foundation が要る。
    const std::span<const uint8_t> head(reinterpret_cast<const uint8_t*>(bytes->data()), bytes->size());
    const bool own = audio::LooksLikeWav(head) || bytes->starts_with("OggS");
    out.note = own ? std::format("音を入れました: {} ({} KB)", a.rel, (bytes->size() + 1023) / 1024)
                   : std::format("音を入れました: {} ({} KB)。この形は Media Foundation で読むので、それの無い PC (Windows の N エディションなど) では鳴りません。WAV か OGG を勧めます",
                                 a.rel, (bytes->size() + 1023) / 1024);
    return BakeResult::Done;
}

// 追加 ▸ 音 ▸ 音源: ゲームの空間に、音源を持つエンティティを置く。
void FillSource(game_production::Scene& scene, int entity) { game_production::AddComponentTo<AudioSource>(scene, entity); }

// デバッグ ▸ 音: 音がどこへ行くか、Play 中は何が鳴っているか。
void SoundLines(const game_production::DebugContext& ctx, std::vector<game_production::DebugInfoLine>& out) {
    // (デバイスの名前は Windows に 1 秒に 1 回までしか聞かない)
    static double askedAt = -1e9;
    static std::wstring output;
    const double now = platform::NowSeconds();
    if (now - askedAt > 1.0) {
        askedAt = now;
        output = platform::DefaultAudioOutput();
    }
    out.push_back({editor::Tr(L"出力先 (Windows の既定)"), output.empty() ? editor::Tr(L"(ありません)") : output});
    const auto* service = ctx.playing && ctx.world && ctx.world->services
                              ? dynamic_cast<const AudioService*>(ctx.world->services->Find(kAudioServiceName))
                              : nullptr;
    if (!service) {
        out.push_back({L"", editor::Tr(L"Play 中に、鳴っている音が出ます")});
        return;
    }
    const AudioService::Facts f = service->DebugFacts();
    out.push_back({editor::Tr(L"音を出す装置"), f.device ? editor::Tr(L"使っています") : editor::Tr(L"使えません (音は出ません)"), !f.device});
    out.push_back({editor::Tr(L"鳴っている音"), editor::TrF(L"{} 個", f.voices), f.voices > 0});
    out.push_back({editor::Tr(L"音源の部品 (動いている)"), editor::TrF(L"{} 個", f.sources)});
    out.push_back({editor::Tr(L"BGM"), f.music.empty() ? editor::Tr(L"(なし)") : Utf8ToWide(f.music), !f.music.empty()});
    out.push_back({editor::Tr(L"音量"), editor::TrF(L"全体 {:.2f} ・ BGM {:.2f} ・ 効果音 {:.2f}", f.master, f.musicVolume, f.effects)});
}

}  // namespace

// ミキサーのパネル ↔ Play 中の音 (MixerPanel.h の MixerPlayLink)。エディターの Play は 1 度に 1 つ: 今動いている音のサービス。
bool PlayingBusLevels(std::vector<std::pair<std::string, float>>& out) {
    const AudioService* service = AudioService::Running();
    if (!service) return false;
    out.clear();
    for (const audio::BusMeter& m : service->BusLevels()) out.emplace_back(m.id, m.peak);
    return true;
}

void ApplyPlayingMixer(const audio::Mixer& mixer) {
    if (AudioService* service = AudioService::Running()) service->EditPlayingMixer(mixer);
}

void RegisterEditor(editor::PluginRegistry& registry) {
    SetMixerPlayLink({.levels = &PlayingBusLevels, .apply = &ApplyPlayingMixer});
    static const game_production::DebugInfoInfo kDebug{editor::TrKey(L"音"), 30, game_production::DebugTab::Game, &SoundLines};
    registry.Contribute(game_production::kDebugInfoPoint, kDebug);
    // 音源: 階層の絵と、欄の下の「ミキサーのバス」(mixerBus をミキサーのバスの名前から選ぶ。MixerPanel.h)。
    static const game_production::ComponentLook kSource{.type = &reflect::TypeOf<AudioSource>,
                                                        .icon = "audio",
                                                        .panelTitle = editor::TrKey(L"ミキサー"),
                                                        .panelHeight = &SourceBusPanelHeight,
                                                        .panel = &DrawSourceBusPanel};
    registry.Contribute(game_production::kComponentLookPoint, kSource);
    // パネル「ミキサー」(シーンとゲームの隣のタブ)。
    static const game_production::ViewPanelInfo kMixer{"mixer", editor::TrKey(L"ミキサー"), &CreateMixerPanel};
    registry.Contribute(game_production::kViewPanelPoint, kMixer);
    static const game_production::ExportBaker kBaker{&Bake, &IsSound};
    registry.Contribute(game_production::kExportBakePoint, kBaker);
    static const game_production::CreateItemInfo kItem{.label = editor::TrKey(L"音源"), .folder = editor::TrKey(L"音"), .fill = &FillSource};
    registry.Contribute(game_production::kCreateItemPoint, kItem);
}

}  // namespace rm::game_x_audio
