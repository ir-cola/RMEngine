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
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "editor/lang/Lang.h"
#include "editor/help/HelpPage.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/game_x_audio/editor/AudioInspector.h"
#include "rm_engine/game_x_audio/editor/AudioLines.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/game_x_audio/runtime/AudioZone.h"
#include "rm_engine/game_x_audio/runtime/SoundPack.h"

#include <algorithm>
#include <format>
#include <span>
#include <string_view>
#include <vector>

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
// 追加 ▸ 音 ▸ 音の環境: 入るとミキサーのスナップショットが掛かる範囲 (スナップショットはインスペクターで選ぶ)。
void FillZone(game_production::Scene& scene, int entity) { game_production::AddComponentTo<AudioZone>(scene, entity); }

// シーンビューの線 (docs/AUDIO_MIXER.md 8 章): 選んだ音源の聞こえる範囲 (距離で小さくするとき) と、選んだ音の環境の
// 範囲 (外の形と、全部掛かる内側)。場所と 2D / 3D はゲームの空間のプラグイン (PlaceInfo: 音を鳴らす所と同じ
// EntityPose の順) から。音の環境の範囲は鳴らす所と同じ ZonePlaceOf (向き・Transform の大きさ) から。
void RangeLines(editor::SoftwareHost& host, const game_production::Scene& scene, std::span<const int> selection, bool all,
                game_production::DebugDraw& out) {
    if (!all && selection.empty()) return;
    const auto places = host.Registry().Contributions<game_production::PlaceInfo>(game_production::kPlacePoint);
    if (places.empty()) return;
    std::vector<LineSeg> outer, inner;
    for (const game_production::SceneEntity& e : scene.Entities()) {
        const int id = e.data.id;
        if (!all && std::find(selection.begin(), selection.end(), id) == selection.end()) continue;
        const AudioSource* src = ComponentOn<AudioSource>(scene, id);
        const AudioZone* zone = ComponentOn<AudioZone>(scene, id);
        if (!(src && src->spatial) && !zone) continue;
        game_production::Pose pose;
        bool flat = false, placed = false;
        for (const auto& c : places) {
            if (c.item && c.item->pose && c.item->pose(scene, id, pose)) {
                flat = std::string_view(c.item->space) == "2d";
                placed = true;
                break;
            }
        }
        if (!placed) continue;
        const game_production::DebugSpace space = flat ? game_production::DebugSpace::Space2D : game_production::DebugSpace::Space3D;
        outer.clear();
        inner.clear();
        if (src && src->spatial) SourceRangeSegments(pose.position, src->minDistance, src->maxDistance, flat, outer, inner);
        // 音の環境: 鳴らす所と同じ置き場所 (ZonePlaceOf: 向きと Transform の大きさ。2D は平面の中で回る)。
        if (ZonePlace zp; zone && ZonePlaceOf(scene, id, zp)) {
            LineFrame frame;
            frame.origin = zp.center;
            frame.right = zp.axisX;
            frame.up = zp.axisY;
            frame.forward = zp.axisZ;
            ZoneSegments(*zone, frame, zp.scale, zp.flat, outer, inner);
        }
        for (const LineSeg& s : outer) out.Add(space, s.a, s.b, editor::theme::SceneSound(), 0);
        for (const LineSeg& s : inner) out.Add(space, s.a, s.b, editor::theme::SceneSoundInner(), 0);
    }
}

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
    out.push_back({editor::Tr(L"スナップショット"), editor::TrF(L"{} (重ねている層 {} 個)", f.snapshot.empty() ? editor::Tr(L"(なし)") : Utf8ToWide(f.snapshot), f.layers),
                   f.layers > 0});
    // 立体音響 (docs/AUDIO_MIXER.md 9 章): 使う (ゲームの設定・スクリプトの SetHrtf)・ヘッドホン・掛けている声の数 / 上限。
    if (AudioService* live = AudioService::Running()) {
        const audio::AudioEngine::HrtfStatus h = live->Engine().Hrtf();
        const std::wstring mode = h.mode == audio::HrtfMode::On    ? editor::Tr(L"いつも")
                                  : h.mode == audio::HrtfMode::Off ? editor::Tr(L"使わない")
                                                                   : editor::Tr(L"自動 (ヘッドホンのとき)");
        out.push_back({editor::Tr(L"立体音響"), editor::TrF(L"{} ・ {}", mode, h.active ? editor::Tr(L"掛けています") : editor::Tr(L"掛けていません")), h.active});
        std::wstring phones = h.headphones ? editor::Tr(L"はい") : editor::Tr(L"いいえ");
        if (h.outChannels != 2) phones += L" " + editor::TrF(L"(出す先が {} チャンネル: 立体音響は 2 チャンネルのときだけ)", h.outChannels);
        out.push_back({editor::Tr(L"ヘッドホン"), phones});
        out.push_back({editor::Tr(L"立体音響の声 (今 / 上限)"), std::format(L"{} / {}", h.voices, h.maxVoices), h.voices > 0});
    }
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

void PreviewPlayingSnapshot(std::string_view id) {
    if (AudioService* service = AudioService::Running()) service->PreviewSnapshot(id);
}

bool PlayingSnapshotLayers(std::vector<audio::SnapshotLayer>& out) {
    const AudioService* service = AudioService::Running();
    if (!service) return false;
    out = service->SnapshotLayers();
    return true;
}

int PlayingEffectReadout(std::string_view busId, int slot, std::span<float> out) {
    const AudioService* service = AudioService::Running();
    return service ? service->EffectReadout(busId, slot, out) : 0;
}

void RegisterEditor(editor::PluginRegistry& registry) {
    SetMixerPlayLink({.levels = &PlayingBusLevels,
                      .apply = &ApplyPlayingMixer,
                      .preview = &PreviewPlayingSnapshot,
                      .layers = &PlayingSnapshotLayers,
                      .readout = &PlayingEffectReadout});
    static const game_production::DebugInfoInfo kDebug{editor::TrKey(L"音"), 30, game_production::DebugTab::Game, &SoundLines};
    registry.Contribute(game_production::kDebugInfoPoint, kDebug);
    // 音源: 階層の絵と、欄の下の「ミキサーのバス」(mixerBus をミキサーのバスの名前から選ぶ) と、小さくなり方が
    // 「自分で描く」のときの距離の曲線 (AudioInspector.h)。
    static const game_production::ComponentLook kSource{.type = &reflect::TypeOf<AudioSource>,
                                                        .icon = "audio",
                                                        .panelTitle = editor::TrKey(L"バスと距離の曲線"),
                                                        .panelHeight = &SourcePanelHeight,
                                                        .panel = &DrawSourcePanel,
                                                        .help = editor::HelpPage("rm_engine/game_x_audio")};
    registry.Contribute(game_production::kComponentLookPoint, kSource);
    // 音の環境: 階層の絵と、スナップショットをミキサーのスナップショットの名前から選ぶ段。
    static const game_production::ComponentLook kZone{.type = &reflect::TypeOf<AudioZone>,
                                                      .icon = "audio",
                                                      .panelTitle = editor::TrKey(L"ミキサー"),
                                                      .panelHeight = &ZonePanelHeight,
                                                      .panel = &DrawZonePanel,
                                                      .help = editor::HelpPage("rm_engine/game_x_audio/zone")};
    registry.Contribute(game_production::kComponentLookPoint, kZone);
    // シーンビュー: 選んだ音源・音の環境の範囲の線。
    static const game_production::SceneLinesInfo kLines{.hostLines = &RangeLines};
    registry.Contribute(game_production::kSceneLinesPoint, kLines);
    // パネル「ミキサー」(シーンとゲームの隣のタブ)。
    static const game_production::ViewPanelInfo kMixer{"mixer", editor::TrKey(L"ミキサー"), &CreateMixerPanel};
    registry.Contribute(game_production::kViewPanelPoint, kMixer);
    static const game_production::ExportBaker kBaker{&Bake, &IsSound};
    registry.Contribute(game_production::kExportBakePoint, kBaker);
    static const game_production::CreateItemInfo kItem{.label = editor::TrKey(L"音源"), .folder = editor::TrKey(L"音"), .fill = &FillSource};
    registry.Contribute(game_production::kCreateItemPoint, kItem);
    static const game_production::CreateItemInfo kZoneItem{.label = editor::TrKey(L"音の環境"), .folder = editor::TrKey(L"音"), .fill = &FillZone};
    registry.Contribute(game_production::kCreateItemPoint, kZoneItem);
}

}  // namespace rm::game_x_audio
