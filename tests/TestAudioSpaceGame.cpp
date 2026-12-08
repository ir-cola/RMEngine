// ゲーム制作 × 音 の段階 ② 空間と状態 (docs/AUDIO_MIXER.md 8 章) のテスト: AudioService のスナップショット (切り替えの
// フェード・重ね・重ねる順・試し聞き)、音の環境 (箱・球・大きさと向き・優先・2D)、壁の光線 (口 kSoundRayPoint の答え手を
// ここで差し出す)、音源の距離の設定 (鳴らし直さない)、スクリプトの版 3。無音のエンジン (エンジンのこもりの計算そのものは
// TestAudioSpatial と エンジンのテスト)。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/audio/runtime/Sound.h"
#include "rm_engine/audio_x_physics/runtime/Register.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_2d/runtime/Id.h"
#include "rm_engine/game_x_3d/runtime/Id.h"
#include "rm_engine/game_x_audio/runtime/AudioService.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/game_x_audio/runtime/AudioZone.h"
#include "rm_engine/game_x_audio/runtime/Id.h"
#include "rm_engine/game_x_audio/runtime/SoundRay.h"
#include "rm_engine/game_x_audio/runtime/sdk/RMAudioAbi.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

using namespace rm;
using namespace rm::game_production;
using namespace rm::game_x_audio;

namespace {

constexpr char kBeep[] = "0123456789abcdef0123456789abce01";
constexpr char kSong[] = "0123456789abcdef0123456789abce02";
constexpr char kMixerFile[] = "0123456789abcdef0123456789abce03";

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

audio::SnapshotValue VolumeOf(std::string_view bus, float db) {
    audio::SnapshotValue v;
    v.bus = std::string(bus);
    v.target = audio::SnapshotTarget::Volume;
    v.value = db;
    return v;
}

// 既定のミキサー (全体・BGM・効果音) と スナップショット 3 つ:
//   水中 (snapshot_1): BGM -20 dB、切り替え 1 秒 / ポーズ (snapshot_2): 効果音 -30 dB、0.5 秒 / 洞窟 (snapshot_3): 全体 -10 dB
audio::Mixer SpaceMixer() {
    audio::Mixer m = audio::DefaultMixer();
    m.snapshots.push_back({"snapshot_1", "水中", 1.f, {VolumeOf(audio::kMusicBusId, -20)}});
    m.snapshots.push_back({"snapshot_2", "ポーズ", 0.5f, {VolumeOf(audio::kEffectsBusId, -30)}});
    m.snapshots.push_back({"snapshot_3", "洞窟", 0.f, {VolumeOf(audio::kMasterBusId, -10)}});
    return m;
}

// 壁の答え手 (つなぎ 音 × 物理 の代わり): いつも gPass を返し、尋ねられた回数を数える。
float gPass = 1;
int gRays = 0;
float FakePass(Scene&, Vec3, Vec3, int, int) {
    ++gRays;
    return gPass;
}
const SoundRayInfo kFakeRay{&FakePass};

// 1 回の Play (無音): 3D と 2D のコネクター (エンティティの居場所) と 音 のランタイムの部品。ゲームの設定のミキサーは
// SpaceMixer。
struct Play {
    RuntimeRegistry registry;
    GameSettings settings;
    Scene scene;
    PlayServices services;
    std::unordered_map<std::string, std::string> files;
    int camera = 0;

    Play() {
        const PluginId ids[] = {game_x_3d::kPluginId.Id(), game_x_2d::kPluginId.Id(), game_x_audio::kPluginId.Id()};
        RegisterRuntimeParts(registry, ids);
        const reflect::TypeDesc* tf = &reflect::TypeOf<space3d::Transform>();
        const reflect::TypeDesc* tf2 = &reflect::TypeOf<space2d::Transform2D>();
        const reflect::TypeDesc* src = &reflect::TypeOf<AudioSource>();
        const reflect::TypeDesc* zone = &reflect::TypeOf<AudioZone>();
        scene.SetComponentTypes({tf, tf2, src, zone}, {src});
        files[kBeep] = audio::WriteWav16(std::vector<float>(800, 0.1f), {8000, 1});
        files[kSong] = audio::WriteWav16(std::vector<float>(1600, 0.1f), {8000, 1});
        files[kMixerFile] = audio::WriteMixer(SpaceMixer());
        settings.mixer.guid = kMixerFile;
        PlayHost host;
        host.registry = &registry;
        host.settings = &settings;
        host.asset = [this](const AssetRef& r) -> std::optional<std::string> {
            const auto it = files.find(r.guid);
            return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
        };
        host.silent = true;
        services.Start(std::move(host));
    }
    AudioService& Audio() { return *static_cast<AudioService*>(services.Find(kAudioServiceName)); }
    void Frame(float dt = 0.02f) { services.Frame({scene, static_cast<uint64_t>(camera), dt}); }
    void Frames(int n, float dt = 0.02f) {
        for (int i = 0; i < n; ++i) Frame(dt);
    }
    float BusDb(std::string_view bus) {
        const audio::MixerBus* b = audio::FindBus(Audio().CurrentMixer(), bus);
        return b ? b->volumeDb : 999.f;
    }
    // 3D の Transform のエンティティ (位置・回転・大きさ)。
    int Entity3D(Vec3 at, Vec3 rotation = {}, Vec3 scale = {1, 1, 1}) {
        const int e = scene.Create("物");
        scene.AddComponent(e, reflect::TypeOf<space3d::Transform>());
        auto* t = static_cast<space3d::Transform*>(scene.Find(e)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get());
        t->position = at;
        t->rotation = rotation;
        t->scale = scale;
        return e;
    }
    int Entity2D(Vec2 at) {
        const int e = scene.Create("物 2D");
        scene.AddComponent(e, reflect::TypeOf<space2d::Transform2D>());
        static_cast<space2d::Transform2D*>(scene.Find(e)->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get())->position = at;
        return e;
    }
    space3d::Transform& TransformOf(int e) {
        return *static_cast<space3d::Transform*>(scene.Find(e)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get());
    }
    space2d::Transform2D& Transform2DOf(int e) {
        return *static_cast<space2d::Transform2D*>(scene.Find(e)->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get());
    }
    AudioZone& Zone(int e, std::string snapshot) {
        scene.AddComponent(e, reflect::TypeOf<AudioZone>());
        auto& z = *static_cast<AudioZone*>(scene.Find(e)->FindComponent(reflect::TypeOf<AudioZone>().name)->value.Get());
        z.snapshot = std::move(snapshot);
        return z;
    }
    AudioSource& Source(int e, const char* sound = kBeep) {
        scene.AddComponent(e, reflect::TypeOf<AudioSource>());
        auto& a = *static_cast<AudioSource*>(scene.Find(e)->FindComponent(reflect::TypeOf<AudioSource>().name)->value.Get());
        a.sound.guid = sound;
        a.loop = true;
        a.spatial = true;
        return a;
    }
};

}  // namespace

RM_TEST(AudioSpaceGame_SwitchFadesInAndOut) {
    Play p;
    AudioService& a = p.Audio();
    CHECK(a.CurrentMixer().snapshots.size() == 3 && a.SnapshotLayers().empty());
    CHECK(!a.SetSnapshot("無い") && a.CurrentSnapshot().empty());
    // 水中へ 1 秒: 半分で重み 0.5 (BGM -10 dB)、1 秒で 1。
    CHECK(a.SetSnapshot("水中", 1));
    CHECK(a.CurrentSnapshot() == "snapshot_1" && a.SnapshotWeight("水中") == 0.f);
    p.Frame(0.5f);
    CHECK(Near(a.SnapshotWeight("水中"), 0.5f) && Near(a.SnapshotWeight("snapshot_1"), 0.5f));
    CHECK(Near(p.BusDb(audio::kMusicBusId), -10.f) && Near(p.BusDb(audio::kEffectsBusId), 0.f));
    p.Frame(0.5f);
    CHECK(Near(a.SnapshotWeight("水中"), 1) && Near(p.BusDb(audio::kMusicBusId), -20.f));
    // ポーズへ切り替え: 水中は同じ秒数で抜ける。
    CHECK(a.SetSnapshot("ポーズ", 1));
    p.Frame(0.25f);
    CHECK(Near(a.SnapshotWeight("水中"), 0.75f) && Near(a.SnapshotWeight("ポーズ"), 0.25f));
    CHECK(a.SnapshotLayers().size() == 2 && a.SnapshotLayers().back().id == "snapshot_2");  // (今の物が上)
    p.Frame(1);
    CHECK(a.SnapshotWeight("水中") == 0.f && Near(a.SnapshotWeight("ポーズ"), 1) && a.SnapshotLayers().size() == 1);
    CHECK(Near(p.BusDb(audio::kMusicBusId), 0.f) && Near(p.BusDb(audio::kEffectsBusId), -30.f));
    // 空: 何も掛けない状態へ (秒数を決めない: 今のもの (ポーズ) の切り替えの秒数 0.5)。
    CHECK(a.SetSnapshot(""));
    CHECK(a.CurrentSnapshot().empty());
    p.Frame(0.25f);
    CHECK(Near(a.SnapshotWeight("ポーズ"), 0.5f));
    p.Frame(0.25f);
    CHECK(a.SnapshotLayers().empty() && Near(p.BusDb(audio::kEffectsBusId), 0.f));
    // 秒数 0: すぐ。秒数を決めない: そのスナップショットの切り替えの秒数 (水中 1 秒)。
    CHECK(a.SetSnapshot("snapshot_3", 0) && Near(a.SnapshotWeight("洞窟"), 1) && Near(p.BusDb(audio::kMasterBusId), -10.f));
    CHECK(a.SetSnapshot("水中"));
    p.Frame(0.5f);
    CHECK(Near(a.SnapshotWeight("水中"), 0.5f));
    // デバッグ パネル: 今の切り替え先の名前と層の数。
    const AudioService::Facts f = a.DebugFacts();
    CHECK(f.snapshot == "水中" && f.layers == 2);
}

RM_TEST(AudioSpaceGame_BlendsZonesPreviewInOrder) {
    Play p;
    AudioService& a = p.Audio();
    // スクリプトの変更はスナップショットの下: 水中が全部掛かれば BGM は水中の -20。BusVolume はスクリプトの値のまま。
    CHECK(a.SetBusVolumeDb("music", -6));
    CHECK(a.SetSnapshot("水中", 0));
    CHECK(Near(p.BusDb(audio::kMusicBusId), -20.f) && Near(a.BusVolumeDb("music"), -6.f));
    // 重ね: 重みへフェード。無い: false。
    CHECK(a.BlendSnapshot("洞窟", 0.6f, 0) && !a.BlendSnapshot("無い", 1) && !a.BlendSnapshot("洞窟", std::nanf(""), 0));
    CHECK(Near(a.SnapshotWeight("洞窟"), 0.6f) && Near(p.BusDb(audio::kMasterBusId), -6.f));
    CHECK(a.BlendSnapshot("ポーズ", 1, 1));
    p.Frame(0.5f);
    CHECK(Near(a.SnapshotWeight("ポーズ"), 0.5f));
    // 音の環境 (聞く人が中) と 試し聞き: 重ねる順は 切り替え → 重ね (頼んだ順) → 音の環境 → 試し聞き。
    p.camera = p.Entity3D({0, 0, 0});
    p.Zone(p.Entity3D({0, 0, 0}), "snapshot_2");
    a.PreviewSnapshot("snapshot_3");
    p.Frame(0.f);
    const std::vector<audio::SnapshotLayer> want = {{"snapshot_1", 1}, {"snapshot_3", 0.6f}, {"snapshot_2", 0.5f}, {"snapshot_2", 1}, {"snapshot_3", 1}};
    const auto layers = a.SnapshotLayers();
    CHECK(layers.size() == want.size());
    for (size_t i = 0; i < layers.size() && i < want.size(); ++i) CHECK(layers[i].id == want[i].id && Near(layers[i].weight, want[i].weight));
    CHECK(Near(a.SnapshotWeight("ポーズ"), 1) && Near(a.SnapshotWeight("洞窟"), 1));  // (一番大きい物)
    CHECK(Near(p.BusDb(audio::kMasterBusId), -10.f));                              // (試し聞きが一番上)
    a.PreviewSnapshot("");
    CHECK(a.SnapshotLayers().size() == 4);
    // 重ねを 0 へ: 抜ける。
    CHECK(a.BlendSnapshot("洞窟", 0, 1));
    p.Frame(0.5f);
    CHECK(Near(a.SnapshotWeight("洞窟"), 0.3f));
    p.Frame(0.5f);
    CHECK(a.SnapshotWeight("洞窟") == 0.f && a.SnapshotLayers().size() == 3);
}

RM_TEST(AudioSpaceGame_FollowsTheMixerWhenEdited) {
    // エディターのミキサーのパネルで、Play 中にスナップショットの値を変えた: すぐ重ね直す。
    Play p;
    AudioService& a = p.Audio();
    CHECK(a.SetSnapshot("水中", 0));
    audio::Mixer edited = SpaceMixer();
    edited.snapshots[0].values[0].value = -40;
    a.EditMixer(AssetRef{kMixerFile}, edited);
    CHECK(Near(p.BusDb(audio::kMusicBusId), -40.f));
    // スナップショットを消した: 層から外れる (切り替え先は覚えたまま。戻せば また掛かる)。
    edited.snapshots.erase(edited.snapshots.begin());
    a.EditMixer(AssetRef{kMixerFile}, edited);
    CHECK(a.SnapshotLayers().empty() && Near(p.BusDb(audio::kMusicBusId), 0.f) && a.SnapshotWeight("水中") == 0.f);
}

RM_TEST(AudioSpaceGame_ZoneWeightFromTheListener) {
    Play p;
    AudioService& a = p.Audio();
    p.camera = p.Entity3D({0, 0, 0});
    const int box = p.Entity3D({0, 0, 0});
    AudioZone& z = p.Zone(box, "snapshot_1");
    z.shape = ZoneShape::Box;
    z.size = {10, 10, 10};
    z.blend = 2;
    auto weightAt = [&](Vec3 at) {
        p.TransformOf(p.camera).position = at;
        p.Frame(0.f);
        return a.SnapshotWeight("水中");
    };
    CHECK(Near(weightAt({0, 0, 0}), 1));     // 中
    CHECK(Near(weightAt({4, 0, 0}), 0.5f));  // 境のぼかしの中 (面まで 1)
    CHECK(weightAt({6, 0, 0}) == 0.f && a.SnapshotLayers().empty());  // 外: 層が無い
    // 大きさ (x 2) と向き (Y まわりに 90 度: 箱の幅は世界の z へ)。
    p.TransformOf(box).scale = {2, 1, 1};
    CHECK(Near(weightAt({9, 0, 0}), 0.5f));
    p.TransformOf(box).rotation = {0, 90, 0};
    CHECK(weightAt({9, 0, 0}) == 0.f && Near(weightAt({0, 0, 9}), 0.5f));
    // 強さ。
    z.strength = 0.5f;
    CHECK(Near(weightAt({0, 0, 0}), 0.5f));
    z.strength = 1;
    // 優先: 低い物から (同じ: エンティティの id 順)。球。
    const int ball = p.Entity3D({0, 0, 0});
    AudioZone& low = p.Zone(ball, "snapshot_2");
    low.shape = ZoneShape::Sphere;
    low.radius = 5;
    low.blend = 0;
    low.priority = -1;
    const int same = p.Entity3D({0, 0, 0});
    p.Zone(same, "snapshot_3").blend = 0;
    p.TransformOf(p.camera).position = {0, 0, 0};
    p.Frame(0.f);
    auto layers = a.SnapshotLayers();
    CHECK(layers.size() == 3 && layers[0].id == "snapshot_2" && layers[1].id == "snapshot_1" && layers[2].id == "snapshot_3");
    // 切ったエンティティ・スナップショットの無い環境は掛からない。カメラが無い: 掛けない。
    p.scene.Find(ball)->data.active = false;
    p.Zone(p.Entity3D({0, 0, 0}), "");
    p.Frame(0.f);
    CHECK(a.SnapshotLayers().size() == 2 && a.SnapshotWeight("ポーズ") == 0.f);
    p.camera = 0;
    p.Frame(0.f);
    CHECK(a.SnapshotLayers().empty());
}

RM_TEST(AudioSpaceGame_ZoneIn2D) {
    // 2D のゲーム (Transform 2D): z を見ない。
    Play p;
    AudioService& a = p.Audio();
    p.camera = p.Entity2D({4, 0});
    AudioZone& z = p.Zone(p.Entity2D({0, 0}), "snapshot_1");
    z.size = {10, 10, 0.1f};  // (奥行きは見ない)
    z.blend = 2;
    p.Frame(0.f);
    CHECK(Near(a.SnapshotWeight("水中"), 0.5f));
    p.Transform2DOf(p.camera).position = {0, 6};
    p.Frame(0.f);
    CHECK(a.SnapshotWeight("水中") == 0.f);
    // 置き場所: 2D の物は flat。
    ZonePlace place;
    CHECK(ZonePlaceOf(p.scene, p.camera, place) && place.flat && Near(place.center.y, 6));
    CHECK(IsFlatEntity(p.scene, p.camera) && !ZonePlaceOf(p.scene, p.scene.Create("場所なし"), place));
}

RM_TEST(AudioSpaceGame_WallRaysMuffleTheSource) {
    gPass = 0;
    gRays = 0;
    Play p;
    AudioService& a = p.Audio();
    p.camera = p.Entity3D({0, 0, 5});
    const int e = p.Entity3D({0, 0, 0});
    AudioSource& s = p.Source(e);
    s.occlusion = true;
    s.wallVolume = 0.35f;
    // 答え手が無い (物理が無い): 何もしない。
    p.Frames(20);
    CHECK(a.SourceVoice(p.scene, e) != 0 && a.SourceMuffle(p.scene, e) == audio::Muffle{} && gRays == 0);
    // 全部ふさがれた (光線がどれも通さない): 少しずつ 壁の向こうの大きさ・800 Hz へ。
    p.registry.Contribute(kSoundRayPoint, kFakeRay);
    p.Frame();
    CHECK(gRays == 5);  // (始めは待たない。真ん中 + まわり 4 本)
    const audio::Muffle early = a.SourceMuffle(p.scene, e);
    CHECK(early.gain < 1 && early.gain > 0.4f);  // (滑らかに)
    p.Frames(99);
    const audio::Muffle shut = a.SourceMuffle(p.scene, e);
    CHECK(Near(shut.gain, 0.35f) && Near(shut.cutoffHz, audio::kOccludedHz, 1.f));
    CHECK(gRays % 5 == 0 && gRays >= 5 * 25 && gRays <= 5 * 27);  // (4 フレームに 1 回)
    // 何も無い: こもらない へ戻る。
    gPass = 1;
    p.Frames(100);
    CHECK(a.SourceMuffle(p.scene, e) == audio::Muffle{});
    // 聞こえなくなる距離より遠い: 光線を飛ばさない。
    p.TransformOf(p.camera).position = {0, 0, 100};
    const int before = gRays;
    p.Frames(10);
    CHECK(gRays == before);
    // 壁でこもるを外した: すぐ こもらない (送る)。
    p.TransformOf(p.camera).position = {0, 0, 5};
    gPass = 0;
    p.Frames(40);
    CHECK(a.SourceMuffle(p.scene, e).gain < 0.5f);
    s.occlusion = false;
    p.Frame();
    CHECK(a.SourceMuffle(p.scene, e) == audio::Muffle{});
    gPass = 1;
}

RM_TEST(AudioSpaceGame_WallRaysIn2D) {
    // 2D の音源: 平面の中の横 2 本と真ん中 (3 本)。
    gPass = 0.5f;
    gRays = 0;
    Play p;
    p.registry.Contribute(kSoundRayPoint, kFakeRay);
    p.camera = p.Entity2D({5, 0});
    const int e = p.Entity2D({0, 0});
    p.Source(e).occlusion = true;
    p.Frame();
    CHECK(gRays == 3);
    p.Frames(100);
    // 全部半分通る: オクルージョン 0.5、オブストラクション 0 (WallMuffle)。
    const float rays[] = {0.5f, 0.5f, 0.5f};
    const audio::Muffle want = audio::WallMuffle(rays, 0.35f);
    CHECK(Near(p.Audio().SourceMuffle(p.scene, e).gain, want.gain) && Near(p.Audio().SourceMuffle(p.scene, e).cutoffHz, want.cutoffHz, 1.f));
    gPass = 1;
}

RM_TEST(AudioSpaceGame_DistanceChangesDoNotRestart) {
    AudioSource src;
    src.spatial = true;
    src.minDistance = 2;
    src.maxDistance = 40;
    src.rolloff = audio::Rolloff::Linear;
    src.curve = {{0, 1}, {1, 0}};
    src.airAbsorption = 0.25f;
    src.dopplerScale = 3;
    audio::PlayParams pp = DistanceParams(src);
    CHECK(pp.spatial && Near(pp.minDistance, 2) && Near(pp.maxDistance, 40) && pp.rolloff == audio::Rolloff::Linear && pp.curve.size() == 2);
    CHECK(Near(pp.airAbsorption, 0.25f) && pp.doppler == 0.f);  // (ドップラー効果がオフ: 0)
    src.doppler = true;
    CHECK(Near(DistanceParams(src).doppler, 3));
    // Play 中: 距離の設定を変えても同じ声 (SetDistanceModel)。音を変えたら鳴らし直す。
    Play p;
    p.camera = p.Entity3D({0, 0, 3});
    const int e = p.Entity3D({0, 0, 0});
    AudioSource& s = p.Source(e);
    p.Frame();
    const auto voice = p.Audio().SourceVoice(p.scene, e);
    CHECK(voice != 0);
    s.maxDistance = 50;
    s.rolloff = audio::Rolloff::Logarithmic;
    s.doppler = true;
    s.spatial = false;
    p.Frame();
    s.curve = {{0.5f, 0.5f}};
    p.Frame();
    CHECK(p.Audio().SourceVoice(p.scene, e) == voice);
    s.sound.guid = kSong;
    p.Frame();
    CHECK(p.Audio().SourceVoice(p.scene, e) != 0 && p.Audio().SourceVoice(p.scene, e) != voice);
}

RM_TEST(AudioSpaceGame_ScriptPart3) {
    Play p;
    ScriptWorld w;
    w.scene = &p.scene;
    w.services = &p.services;
    const auto& part = ScriptAudioPart3();
    CHECK(std::string_view(part.name) == RM_PART_AUDIO && part.version == RM_PART_AUDIO_VERSION3);
    const auto* api = static_cast<const RmAudioApi3*>(part.table);
    // 版 1・版 2 と同じ並び。
    CHECK(api->v2.v1.play == static_cast<const RmAudioApi*>(ScriptAudioPart().table)->play);
    CHECK(api->v2.setBusVolume == static_cast<const RmAudioApi2*>(ScriptAudioPart2().table)->setBusVolume);
    // 版 3 も Register が口に出す。
    bool found = false;
    for (const auto& c : p.registry.Contributions<ScriptApiPart>(kScriptApiPoint)) found = found || (std::string_view(c.item->name) == RM_PART_AUDIO && c.item->version == RM_PART_AUDIO_VERSION3);
    CHECK(found);
    CHECK(api->setSnapshot(&w, "水中", 0) == 1 && Near(api->snapshotWeight(&w, "水中"), 1));
    CHECK(api->setSnapshot(&w, "無い", 0) == 0 && api->snapshotWeight(&w, "無い") == 0.f);
    CHECK(api->blendSnapshot(&w, "snapshot_3", 0.5f, 0) == 1 && Near(api->snapshotWeight(&w, "洞窟"), 0.5f));
    CHECK(api->blendSnapshot(&w, "無い", 1, 0) == 0 && api->blendSnapshot(&w, nullptr, 1, 0) == 0);
    // 秒数が負: そのスナップショットの切り替えの秒数 (ポーズ 0.5 秒)。
    CHECK(api->setSnapshot(&w, "ポーズ", -1) == 1);
    p.Frame(0.25f);
    CHECK(Near(api->snapshotWeight(&w, "ポーズ"), 0.5f) && Near(api->snapshotWeight(&w, "水中"), 0.5f));
    CHECK(api->setSnapshot(&w, nullptr, 0) == 1 && p.Audio().CurrentSnapshot().empty());  // (空: 戻す)
    // サービスがない: 何もしない。
    ScriptWorld none;
    CHECK(api->setSnapshot(&none, "水中", 0) == 0 && api->blendSnapshot(&none, "水中", 1, 0) == 0 && api->snapshotWeight(&none, "水中") == 0.f);
}

// 壁の光線は聞く人 (カメラ) とその親 (一人称のプレイヤーの体) を通り抜ける (つなぎ 音 × 物理)。
RM_TEST(AudioSpaceGame_WallRaysSkipTheListenersBody) {
    game_production::Scene scene;
    const int body = scene.Create("体");
    const int cam = scene.Create("カメラ", body);
    const int wall = scene.Create("壁");
    CHECK(audio_x_physics::HoldsListener(scene, body, cam));
    CHECK(audio_x_physics::HoldsListener(scene, cam, cam));
    CHECK(!audio_x_physics::HoldsListener(scene, wall, cam));
    CHECK(!audio_x_physics::HoldsListener(scene, body, 0));
    CHECK(!audio_x_physics::HoldsListener(scene, cam, body));  // (子は通り抜けない)
}
