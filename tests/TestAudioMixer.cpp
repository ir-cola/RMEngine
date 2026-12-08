// 音のミキサーを鳴らす所 (docs/AUDIO_MIXER.md 4 章) のテスト: バスの木 (MixGraph)・効果の順と飛ばす・音量と消音・
// サイドチェイン・無音のエンジンの Render (声の行き先・メーター・作り直し)・音源の mixerBus とピッチのゆらぎ・
// ゲームの設定のミキサーとエディターの編集・スクリプトの部分 (版 2)・書き出しにミキサーが入ること。
// 効果の計算 (dsp/) はここでは使わない: テストのための小さな種類 (足す・掛ける・鍵のバスで下げる) で確かめる。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/audio/runtime/AudioEngine.h"
#include "rm_engine/audio/runtime/Effect.h"
#include "rm_engine/audio/runtime/MixGraph.h"
#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/audio/runtime/Sound.h"
#include "rm_engine/game_production/editor/GameExport.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_audio/runtime/AudioService.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/game_x_audio/runtime/Id.h"
#include "rm_engine/game_x_audio/runtime/sdk/RMAudioAbi.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace rm;
using namespace rm::audio;
using namespace rm::game_production;
using namespace rm::game_x_audio;

namespace {

bool Near(float a, float b, float eps = 2e-3f) { return std::fabs(a - b) <= eps; }

// --- テストの効果の種類 -------------------------------------------------------------------------
struct AddFx final : Effect {
    float amount = 0;
    int channels = 2;
    int resets = 0;
    void Prepare(int, int ch) override { channels = ch; }
    void Set(std::span<const float> v) override { amount = v.empty() ? 0 : v[0]; }
    void Process(float* s, int frames, const EffectContext&) override {
        for (int i = 0; i < frames * channels; ++i) s[i] += amount;
    }
    void Reset() override { ++resets; }
};
struct MulFx final : Effect {
    float factor = 1;
    int channels = 2;
    void Prepare(int, int ch) override { channels = ch; }
    void Set(std::span<const float> v) override { factor = v.empty() ? 1 : v[0]; }
    void Process(float* s, int frames, const EffectContext&) override {
        for (int i = 0; i < frames * channels; ++i) s[i] *= factor;
    }
    void Reset() override {}
};
// 鍵のバスが鳴っている (ピーク > 0.01): 1/4 に下げる (ダッキングの小さな形)。
struct DuckFx final : Effect {
    int key = -1;
    int channels = 2;
    void Prepare(int, int ch) override { channels = ch; }
    void Set(std::span<const float> v) override { key = v.empty() ? -1 : static_cast<int>(v[0]); }
    void Process(float* s, int frames, const EffectContext& ctx) override {
        const float g = key >= 0 && ctx.BusLevel(key) > 0.01f ? 0.25f : 1.f;
        for (int i = 0; i < frames * channels; ++i) s[i] *= g;
    }
    void Reset() override {}
};

constexpr EffectParam kAddParams[] = {{.name = "amount", .label = L"足す量", .type = EffectParamType::Number, .min = -1, .max = 1, .initial = 0.1f}};
constexpr EffectParam kMulParams[] = {{.name = "factor", .label = L"倍率", .type = EffectParamType::Number, .min = 0, .max = 8, .initial = 2}};
constexpr EffectParam kDuckParams[] = {{.name = "key", .label = L"鍵のバス", .type = EffectParamType::Bus}};
std::unique_ptr<Effect> MakeAdd() { return std::make_unique<AddFx>(); }
std::unique_ptr<Effect> MakeMul() { return std::make_unique<MulFx>(); }
std::unique_ptr<Effect> MakeDuck() { return std::make_unique<DuckFx>(); }
const EffectKind kAdd{"test_add", L"足す", nullptr, kAddParams, &MakeAdd};
const EffectKind kMul{"test_mul", L"掛ける", nullptr, kMulParams, &MakeMul};
const EffectKind kDuck{"test_duck", L"下げる", nullptr, kDuckParams, &MakeDuck};

const EffectKind* TestLookup(std::string_view id) {
    for (const EffectKind* k : {&kAdd, &kMul, &kDuck}) {
        if (k->id == id) return k;
    }
    return FindBuiltinEffect(id);
}

MixerBus MakeBus(std::string id, std::string parent, std::vector<EffectSlot> effects = {}) {
    MixerBus b;
    b.name = id;
    b.id = std::move(id);
    b.parent = std::move(parent);
    b.effects = std::move(effects);
    return b;
}
EffectSlot Fx(std::string kind, std::vector<EffectValue> values = {}, bool enabled = true) {
    EffectSlot s;
    s.kind = std::move(kind);
    s.values = std::move(values);
    s.enabled = enabled;
    return s;
}

// 全体 → BGM / 効果音 → 効果音の下に sfx2 (掛ける 2)。
Mixer CustomMixer() {
    Mixer m = DefaultMixer();
    m.buses.push_back(MakeBus("sfx2", std::string(kEffectsBusId), {Fx("test_mul")}));
    RepairMixer(m);
    return m;
}

// `bus` に、どこも 0.1 のブロックを通した後の最初のサンプル。
float Through(MixGraph& g, int bus, float in = 0.1f, int frames = 64) {
    std::vector<float> buf(static_cast<size_t>(frames * g.Channels()), in);
    g.Process(bus, buf.data(), frames);
    return buf[0];
}

// 0.1 の一定の音 (48 kHz モノラル、1 秒)。
std::string Tone(float level = 0.1f) { return WriteWav16(std::vector<float>(48000, level), {48000, 1}); }

SoundSource ToneSource(const std::string& key) {
    SoundSource s;
    s.bytes = std::make_shared<const std::string>(Tone());
    s.key = key;
    s.name = key + ".wav";
    return s;
}

// 無音のエンジンで、声が読み込まれて `bus` のメーターが動くまで Render する。
template <class F>
bool RenderUntil(AudioEngine& e, F done, double seconds = 3) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < until) {
        e.Render(480);
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return done();
}

constexpr char kTone[] = "0123456789abcdef0123456789abcd01";
constexpr char kMixerFile[] = "0123456789abcdef0123456789abcd02";

// 1 回の Play (無音): 音 のランタイムの部品、ここで作ったファイルをアセットにするホスト (エディターのように取り込みの
// 設定も渡す: ミキサーのファイルを読み直す)。
struct Play {
    RuntimeRegistry registry;
    GameSettings settings;
    Scene scene;
    PlayServices services;
    std::unordered_map<std::string, std::string> files;
    std::vector<std::string> told;

    explicit Play(const Mixer* mixer = nullptr) {
        const PluginId ids[] = {game_x_audio::kPluginId.Id()};
        RegisterRuntimeParts(registry, ids);
        static const EffectKind* const kPluginKinds[] = {&kAdd, &kMul, &kDuck};
        for (const EffectKind* k : kPluginKinds) registry.Contribute(kAudioEffectPoint, *k);  // (プラグインが差し出した種類として)
        const reflect::TypeDesc* src = &reflect::TypeOf<AudioSource>();
        scene.SetComponentTypes({src}, {src});
        files[kTone] = Tone();
        if (mixer) {
            files[kMixerFile] = WriteMixer(*mixer);
            settings.mixer.guid = kMixerFile;
        }
        PlayHost host;
        host.registry = &registry;
        host.settings = &settings;
        host.asset = [this](const AssetRef& r) -> std::optional<std::string> {
            const auto it = files.find(r.guid);
            return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
        };
        host.import = [](const AssetRef&) { return json::Value::MakeObject(); };
        host.log = [this](int, std::string_view t) { told.emplace_back(t); };
        host.silent = true;
        services.Start(std::move(host));
    }
    AudioService& Audio() { return *static_cast<AudioService*>(services.Find(kAudioServiceName)); }
    void Frame(float dt = 0.02f) { services.Frame({scene, 0, dt}); }
    int Source(std::string mixerBus, AudioBus bus = AudioBus::Effects) {
        const int e = scene.Create("音");
        scene.AddComponent(e, reflect::TypeOf<AudioSource>());
        AudioSource& a = SourceOf(e);
        a.sound.guid = kTone;
        a.loop = true;
        a.bus = bus;
        a.mixerBus = std::move(mixerBus);
        return e;
    }
    AudioSource& SourceOf(int e) { return *static_cast<AudioSource*>(scene.Find(e)->FindComponent(reflect::TypeOf<AudioSource>().name)->value.Get()); }
    float Peak(std::string_view bus) { return Audio().Engine().Meter(bus).peak; }
    // フレームを回し、Render して、`done` になるまで待つ。
    template <class F>
    bool Within(F done, double seconds = 3) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
        while (std::chrono::steady_clock::now() < until) {
            Frame();
            Audio().Engine().Render(960);
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return done();
    }
    bool Told(std::string_view part) const {
        return std::any_of(told.begin(), told.end(), [&](const std::string& t) { return t.find(part) != std::string::npos; });
    }
};

}  // namespace

RM_TEST(AudioMixer_Graph_TreeFromDefaultAndCustom) {
    const Mixer d = DefaultMixer();
    MixGraph g(d, &TestLookup, 48000, 2);
    CHECK(g.Count() == 3 && g.Id(0) == kMasterBusId && g.Parent(0) == -1);
    CHECK(g.Parent(g.Find(kMusicBusId)) == 0 && g.Parent(g.Find(kEffectsBusId)) == 0 && g.MaxDepth() == 1);
    CHECK(g.Find("nope") == -1 && g.Find("") == -1);
    CHECK(g.Order().back() == 0);  // 全体は最後 (子が先)
    // 木の深いもの: sfx2 は 効果音 の子 (深さ 2) で、効果音より先に計算する。
    const Mixer c = CustomMixer();
    MixGraph h(c, &TestLookup, 48000, 2);
    const int sfx2 = h.Find("sfx2"), effects = h.Find(kEffectsBusId);
    CHECK(sfx2 > 0 && h.Parent(sfx2) == effects && h.Depth(sfx2) == 2 && h.MaxDepth() == 2);
    const auto order = h.Order();
    CHECK(std::find(order.begin(), order.end(), sfx2) < std::find(order.begin(), order.end(), effects));
    // 形: 値 (音量・消音・効果の値) では変わらず、バス・効果の種類の足し引きで変わる。
    Mixer louder = c;
    louder.buses[1].volumeDb = -6;
    louder.buses[3].effects[0].values.push_back({"factor", 3, {}});
    CHECK(MixGraph::ShapeOf(louder) == h.Shape());
    Mixer more = c;
    more.buses[3].effects.push_back(Fx("test_add"));
    CHECK(MixGraph::ShapeOf(more) != h.Shape());
    Mixer moved = c;
    moved.buses[3].parent = std::string(kMusicBusId);
    CHECK(MixGraph::ShapeOf(moved) != h.Shape());
}

RM_TEST(AudioMixer_Graph_EffectsInOrderAndBypassed) {
    // 足す (0.1) → 掛ける (2): (0.1 + 0.1) × 2 = 0.4。逆の順: 0.1 × 2 + 0.1 = 0.3。順が効く。
    Mixer m = DefaultMixer();
    m.buses[2].effects = {Fx("test_add"), Fx("test_mul")};
    MixGraph g(m, &TestLookup, 48000, 2);
    const int fx = g.Find(kEffectsBusId);
    CHECK(Near(Through(g, fx), 0.4f));
    Mixer swapped = DefaultMixer();
    swapped.buses[2].effects = {Fx("test_mul"), Fx("test_add")};
    MixGraph s(swapped, &TestLookup, 48000, 2);
    CHECK(Near(Through(s, s.Find(kEffectsBusId)), 0.3f));
    // 使わない効果は飛ばす (音はそのまま): 掛けるだけ = 0.2。値だけの変化は作り直さずに次のブロックから。
    m.buses[2].effects[0].enabled = false;
    g.Update(m, {});
    CHECK(Near(Through(g, fx), 0.2f));
    m.buses[2].effects[1].values.push_back({"factor", 3, {}});
    g.Update(m, {});
    CHECK(Near(Through(g, fx), 0.3f));
    // 範囲の外の値は収める (掛ける: 0..8)。
    m.buses[2].effects[1].values[0].value = 100;
    g.Update(m, {});
    CHECK(Near(Through(g, fx), 0.8f));
    // 知らない種類: 音はそのまま通り、名前が分かる。
    Mixer unknown = DefaultMixer();
    unknown.buses[2].effects = {Fx("from_missing_plugin")};
    std::vector<std::string> told;
    MixGraph u(unknown, &TestLookup, 48000, 2, &told);
    CHECK(told.size() == 1 && told[0] == "from_missing_plugin");
    CHECK(Near(Through(u, u.Find(kEffectsBusId)), 0.1f));
}

RM_TEST(AudioMixer_Graph_VolumeMuteAndMeters) {
    Mixer m = DefaultMixer();
    m.buses[1].volumeDb = GainToDb(0.5f);
    MixGraph g(m, &TestLookup, 48000, 2);
    const int music = g.Find(kMusicBusId);
    CHECK(Near(Through(g, music), 0.05f));
    CHECK(Near(g.BlockPeak(music), 0.05f) && Near(g.Peak(music), 0.05f));
    // RMS は約 0.3 秒の平均: 1 秒の一定の音のあとは、ほぼその大きさ。
    MixGraph r(m, &TestLookup, 48000, 2);
    Through(r, music, 0.1f, 48000);
    CHECK(Near(r.Rms(music), 0.05f, 0.003f) && r.Rms(0) == 0.f);
    // 遊ぶ人の音量 (BGM 0.5) はフェーダーに掛かる: 0.1 × 0.5 × 0.5。音量の変化はブロックの中で滑らかに (終わりで目標)。
    g.Update(m, {1, 0.5f, 1});
    std::vector<float> buf(128, 0.1f);
    g.Process(music, buf.data(), 64);
    CHECK(buf[0] > 0.025f && Near(buf[126], 0.025f));
    CHECK(Near(Through(g, music), 0.025f));
    // 消音: 0、メーターも (ピークは少しずつ下がり、ブロックのピークはすぐ 0)。
    m.buses[1].mute = true;
    g.Update(m, {});
    Through(g, music);
    CHECK(Near(Through(g, music), 0.f) && g.BlockPeak(music) == 0.f && g.Peak(music) < 0.05f);
    const auto meters = g.Meters();
    CHECK(meters.size() == 3 && meters[0].id == kMasterBusId && meters[1].id == kMusicBusId);
}

RM_TEST(AudioMixer_Graph_SidechainReadsAnotherBus) {
    // 効果音 のバスに「BGM が鳴ると下げる」: BGM が鳴っている間は 1/4、止むと戻る (鍵は直前のブロックの大きさ)。
    Mixer m = DefaultMixer();
    m.buses[2].effects = {Fx("test_duck", {{"key", 0, std::string(kMusicBusId)}})};
    MixGraph g(m, &TestLookup, 48000, 2);
    const int music = g.Find(kMusicBusId), fx = g.Find(kEffectsBusId);
    CHECK(Near(Through(g, fx), 0.1f));  // (BGM はまだ鳴っていない)
    Through(g, music, 0.5f);
    CHECK(Near(Through(g, fx), 0.025f));
    Through(g, music, 0.f);
    CHECK(Near(Through(g, fx), 0.1f));
    // 鍵のバスが無い: 下げない。
    m.buses[2].effects[0].values[0].text = "nope";
    g.Update(m, {});
    Through(g, music, 0.5f);
    CHECK(Near(Through(g, fx), 0.1f));
}

RM_TEST(AudioMixer_Engine_RoutesAndRendersInSilence) {
    AudioEngine e(true);
    e.SetEffectLookup(&TestLookup);
    e.SetMixer(CustomMixer());
    PlayParams onSfx2;
    onSfx2.loop = true;
    onSfx2.mixerBus = "sfx2";
    const auto a = e.Play(ToneSource("a"), onSfx2);
    CHECK(e.BusOf(a) == "sfx2");
    CHECK(RenderUntil(e, [&] { return e.Meter("sfx2").peak > 0.15f; }));
    // sfx2 (× 2) → 効果音 → 全体。BGM は鳴っていない。出てきた音も 0.2。
    std::vector<float> out(480 * AudioEngine::kRenderChannels);
    CHECK(e.Render(480, out.data()) == 480);
    CHECK(Near(out[0], 0.2f) && Near(out[1], 0.2f) && Near(out[959], 0.2f));
    CHECK(Near(e.Meter(kEffectsBusId).peak, 0.2f) && Near(e.Meter(kMasterBusId).peak, 0.2f) && e.Meter(kMusicBusId).peak == 0.f);
    // 行き先: 空 → 鳴らす先 (BGM / 効果音)。ミキサーに無い id → 全体。
    PlayParams music;
    music.bus = Bus::Music;
    const auto b = e.Play(ToneSource("b"), music);
    CHECK(e.BusOf(b) == kMusicBusId);
    PlayParams lost;
    lost.mixerBus = "nope";
    const auto c = e.Play(ToneSource("c"), lost);
    CHECK(e.BusOf(c) == kMasterBusId && e.BusOf(9999).empty());
    e.Stop(b);
    e.Stop(c);
    // 遊ぶ人の音量: 効果音 0.5 → 全体に出るのは 0.1。
    e.SetVolumes(1, 1, 0.5f);
    e.Render(960);
    CHECK(e.Render(480, out.data()) == 480 && Near(out[0], 0.1f));
    e.SetVolumes(1, 1, 1);
    // ミキサーの形が変わった (作り直す): 鳴っている声はそのまま新しいバスへ。sfx2 が無くなった: 全体へ。
    Mixer more = CustomMixer();
    more.buses.push_back(MakeBus("voice", std::string(kMasterBusId), {Fx("test_mul")}));  // (鳴っていない: 0 のまま)
    e.SetMixer(more);
    CHECK(e.BusOf(a) == "sfx2");
    e.Render(960);
    CHECK(e.Render(480, out.data()) == 480 && Near(out[0], 0.2f));
    e.SetMixer(DefaultMixer());
    CHECK(e.BusOf(a) == kMasterBusId);
    e.Render(960);
    CHECK(e.Render(480, out.data()) == 480 && Near(out[0], 0.1f));
    CHECK(e.Meters().size() == 3);
}

RM_TEST(AudioMixer_Engine_UnknownEffectToldOnce) {
    AudioEngine e(true);
    e.SetEffectLookup(&TestLookup);
    Mixer m = DefaultMixer();
    m.buses[0].effects = {Fx("from_missing_plugin")};
    e.SetMixer(m);
    m.buses[0].volumeDb = -3;
    e.SetMixer(m);
    m.buses.push_back(MakeBus("x", std::string(kMasterBusId)));
    e.SetMixer(m);  // (作り直す: もう言わない)
    const auto said = e.TakeMessages();
    CHECK(std::count_if(said.begin(), said.end(), [](const std::string& s) { return s.find("from_missing_plugin") != std::string::npos; }) == 1);
}

RM_TEST(AudioMixer_RandomPitch) {
    CHECK(Near(RandomizedPitch(1, 12, 0), 0.5f) && Near(RandomizedPitch(1, 12, 1), 2.f) && Near(RandomizedPitch(1, 12, 0.5f), 1.f));
    CHECK(Near(RandomizedPitch(1.5f, 0, 0), 1.5f) && Near(RandomizedPitch(2, 7, 0.5f), 2.f));
    // 音源: 鳴らすたびに [2^(-2/12), 2^(2/12)] × ピッチのどこか (いつも同じではない)。
    Play p;
    const int s = p.Source("");
    p.SourceOf(s).playOnStart = false;
    p.SourceOf(s).pitchRandom = 2;
    p.SourceOf(s).pitch = 1.5f;
    p.Frame();
    // 今鳴っている 1 つの声のピッチ。
    auto playing = [&] {
        float pitch = 0;
        for (uint64_t v = 1; v < 200; ++v) {
            if (p.Audio().Engine().IsPlaying(v)) pitch = p.Audio().Engine().PitchOf(v);
        }
        return pitch;
    };
    float low = 100, high = 0;
    for (int i = 0; i < 40; ++i) {
        CHECK(p.Audio().SourcePlay(p.scene, s));
        const float pitch = playing();
        low = std::min(low, pitch);
        high = std::max(high, pitch);
        p.Frame();
    }
    CHECK(low >= 1.5f * std::exp2(-2.f / 12) - 1e-3f && high <= 1.5f * std::exp2(2.f / 12) + 1e-3f && high - low > 0.01f);
    // 毎フレームのピッチの追従は、鳴らし始めたときのゆらぎを保つ (音源のピッチ 1.5 に戻さない)。
    const float before = playing();
    p.Frame();
    p.Frame();
    CHECK(Near(playing(), before, 1e-5f) && p.Audio().SourcePlaying(p.scene, s));
}

RM_TEST(AudioMixer_Service_SettingsMixerAndRouting) {
    const Mixer custom = CustomMixer();
    Play p(&custom);
    CHECK(p.Told("ミキサー") && p.Audio().CurrentMixer().buses.size() == 4);
    const int onSfx2 = p.Source("sfx2");
    p.Frame();
    CHECK(p.Within([&] { return p.Peak("sfx2") > 0.15f; }));
    CHECK(Near(p.Peak(kMasterBusId), 0.2f) && p.Peak(kMusicBusId) == 0.f);
    // 空の mixerBus: 鳴らす先 BGM → music。
    const int song = p.Source("", AudioBus::Music);
    CHECK(p.Within([&] { return p.Peak(kMusicBusId) > 0.05f; }));
    // mixerBus を変えた: 鳴らし直して、新しいバスへ (無い id: 全体へ直に)。
    const int gone[] = {song};
    p.scene.Delete(gone);
    p.SourceOf(onSfx2).mixerBus = "nope";
    CHECK(p.Within([&] { return p.Peak("sfx2") < 0.01f && p.Peak(kEffectsBusId) < 0.01f && p.Peak(kMasterBusId) > 0.05f; }));
    // BusLevels (ミキサーのパネル): ミキサーの並び。
    const auto levels = p.Audio().BusLevels();
    CHECK(levels.size() == 4 && levels[0].id == kMasterBusId && levels[3].id == "sfx2");
}

RM_TEST(AudioMixer_Service_EditorEditsAndFileChanges) {
    const Mixer custom = CustomMixer();
    Play p(&custom);
    p.Source("sfx2");
    CHECK(p.Within([&] { return p.Peak("sfx2") > 0.15f; }));
    // エディターのパネルの編集 (保存する前): sfx2 を消音 → すぐ聞こえる (値だけ: 作り直さない)。
    Mixer edited = custom;
    edited.buses[3].mute = true;
    p.Audio().EditMixer(AssetRef{kMixerFile}, edited);
    CHECK(p.Audio().CurrentMixer().buses[3].mute);
    CHECK(p.Within([&] { return p.Peak("sfx2") < 0.01f; }));
    // ほかのファイルの編集: 何もしない。
    p.Audio().EditMixer(AssetRef{kTone}, DefaultMixer());
    CHECK(p.Audio().CurrentMixer().buses.size() == 4);
    // ゲームの設定で別のファイルにした: そのファイルを読む (エディターの編集はもう使わない)。
    constexpr char kOther[] = "0123456789abcdef0123456789abcd03";
    Mixer other = DefaultMixer();
    other.buses.push_back(MakeBus("ambience", std::string(kMasterBusId)));
    p.files[kOther] = WriteMixer(other);
    p.settings.mixer.guid = kOther;
    CHECK(p.Within([&] { return p.Audio().CurrentMixer().buses.size() == 4 && FindBus(p.Audio().CurrentMixer(), "ambience"); }));
    CHECK(p.Within([&] { return p.Peak(kMasterBusId) > 0.05f; }));  // (sfx2 が無い: 全体へ)
    // ファイルを保存した (中身が変わった): 少し後に読み直す。
    other.buses[1].volumeDb = -20;
    p.files[kOther] = WriteMixer(other);
    CHECK(p.Within([&] { return Near(p.Audio().CurrentMixer().buses[1].volumeDb, -20.f); }));
    // 読めないファイル: 前のまま (知らせる)。
    p.files[kOther] = "{";
    CHECK(p.Within([&] { return p.Told("読めません"); }));
    CHECK(Near(p.Audio().CurrentMixer().buses[1].volumeDb, -20.f));
    // ミキサーを外した: 既定 (全体・BGM・効果音)。
    p.settings.mixer = {};
    CHECK(p.Within([&] { return p.Audio().CurrentMixer().buses.size() == 3; }));
}

RM_TEST(AudioMixer_ScriptPart) {
    Mixer m = CustomMixer();
    m.buses[2].effects = {Fx("test_add")};  // 効果音: 足す 0.1
    Play p(&m);
    ScriptWorld w;
    w.scene = &p.scene;
    w.services = &p.services;
    const auto& part = ScriptAudioPart2();
    CHECK(std::string_view(part.name) == RM_PART_AUDIO && part.version == RM_PART_AUDIO_VERSION2);
    const auto* api = static_cast<const RmAudioApi2*>(part.table);
    CHECK(api->v1.play == static_cast<const RmAudioApi*>(ScriptAudioPart().table)->play);  // (版 1 と同じ並び)
    // バスは id か名前で。音量は dB (範囲に収める)。
    CHECK(api->setBusVolume(&w, "music", -12) == 1 && Near(api->busVolume(&w, "BGM"), -12.f));
    CHECK(api->setBusVolume(&w, "効果音", 50) == 1 && Near(api->busVolume(&w, "effects"), 12.f));
    CHECK(api->setBusVolume(&w, "nope", 0) == 0 && api->setBusVolume(&w, nullptr, 0) == 0 && api->busVolume(&w, "nope") == 0.f);
    api->setBusVolume(&w, "effects", 0);
    // 効果: 使う / 値。無い番号・無い欄: 0。
    CHECK(api->setEffectEnabled(&w, "effects", 0, 0) == 1 && !p.Audio().CurrentMixer().buses[2].effects[0].enabled);
    CHECK(api->setEffectEnabled(&w, "effects", 1, 0) == 0 && api->setEffectEnabled(&w, "effects", -1, 0) == 0);
    CHECK(api->setEffectValue(&w, "sfx2", 0, "factor", 3) == 1);
    CHECK(api->setEffectValue(&w, "sfx2", 0, "nope", 3) == 0 && api->setEffectValue(&w, "sfx2", 3, "factor", 3) == 0);
    // 聞こえる: sfx2 (× 3) → 効果音 (足すは外した) = 0.3。今の大きさが読める。
    p.Source("sfx2");
    CHECK(p.Within([&] { return api->busLevel(&w, "sfx2") > 0.25f; }));
    CHECK(Near(api->busLevel(&w, "sfx2"), 0.3f, 0.01f) && api->busLevel(&w, "nope") == 0.f);
    // スクリプトの変更は、エディターがファイルを編集しても残る (ファイルの値の上に重ねる)。
    Mixer edited = m;
    edited.buses[1].volumeDb = -3;  // (BGM: スクリプトが -12 にした)
    p.Audio().EditMixer(AssetRef{kMixerFile}, edited);
    CHECK(Near(api->busVolume(&w, "music"), -12.f) && Near(api->busLevel(&w, "sfx2"), 0.3f, 0.01f));
    // サービスがない: 何もしない。
    ScriptWorld none;
    CHECK(api->setBusVolume(&none, "music", 0) == 0 && api->busLevel(&none, "music") == 0.f && api->setEffectValue(&none, "sfx2", 0, "factor", 1) == 0);
}

RM_TEST(AudioMixer_ExportTakesTheSettingsMixer) {
    // ゲームの設定が名指すミキサーのファイルは、どのシーンも名指さなくてもゲームに入る。
    namespace fs = std::filesystem;
    const fs::path root = rmtest::TempPath(L"rm_mixer_export_test");
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "Assets", ec);
    const std::string mixerId(32, 'c');
    std::ofstream(root / "Assets" / "Main.rmmixer", std::ios::binary) << WriteMixer(CustomMixer());
    GameExportInput in;
    in.projectRoot = root;
    in.settings = json::Value::MakeObject();
    in.settings.Set("mixer", mixerId);
    in.scenes.push_back({"Assets/Scenes/Main.rmscene", "{\"entities\": []}"});
    in.assetFile = [&](const AssetRef& ref) -> fs::path { return ref.guid == mixerId ? root / "Assets" / "Main.rmmixer" : fs::path(); };
    const auto assets = CollectAssets(in);
    CHECK(std::any_of(assets.begin(), assets.end(), [&](const ExportAsset& a) { return a.id == mixerId && a.rel == "Assets/Main.rmmixer"; }));
    fs::remove_all(root, ec);
}
