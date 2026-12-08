// 音の空間とスナップショットの純粋な計算 (docs/AUDIO_MIXER.md 8 章。audio/runtime/Spatial.h・Mixer.h の ApplySnapshots、
// game_x_audio/runtime/AudioZone.h の ZoneWeight) のテスト。

#include "Test.h"

#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/audio/runtime/Sound.h"
#include "rm_engine/audio/runtime/Spatial.h"
#include "rm_engine/game_x_audio/runtime/AudioZone.h"

#include <cmath>
#include <vector>

using namespace rm;
using namespace rm::audio;

namespace {
bool Near(float a, float b, float eps = 1e-3f) { return std::abs(a - b) <= eps; }
}  // namespace

RM_TEST(AudioSpatial_RolloffShapes) {
    // どれも近い所は 1、遠い所は 0 (なしは除く)。
    for (const Rolloff r : {Rolloff::Inverse, Rolloff::Linear, Rolloff::Logarithmic}) {
        CHECK(Near(RolloffGain(r, 0.5f, 1, 30), 1));
        CHECK(Near(RolloffGain(r, 30, 1, 30), 0));
        CHECK(RolloffGain(r, 10, 1, 30) > RolloffGain(r, 20, 1, 30));
    }
    CHECK(Near(RolloffGain(Rolloff::Inverse, 7, 1, 30), DistanceGain(7, 1, 30)));
    CHECK(Near(RolloffGain(Rolloff::Linear, 15.5f, 1, 30), 0.5f));
    CHECK(Near(RolloffGain(Rolloff::Logarithmic, std::sqrt(30.f), 1, 30), 0.5f));
    CHECK(Near(RolloffGain(Rolloff::None, 1000, 1, 30), 1));
}

RM_TEST(AudioSpatial_CustomCurveIsPiecewiseLinear) {
    const std::vector<CurvePoint> curve = {{1.f, 0.f}, {0.f, 1.f}, {0.5f, 0.8f}};  // 並びはばらばらでよい
    CHECK(Near(RolloffGain(Rolloff::Custom, 0, 1, 10, curve), 1));
    CHECK(Near(RolloffGain(Rolloff::Custom, 2.5f, 1, 10, curve), 0.9f));
    CHECK(Near(RolloffGain(Rolloff::Custom, 7.5f, 1, 10, curve), 0.4f));
    CHECK(Near(RolloffGain(Rolloff::Custom, 50, 1, 10, curve), 0));
    // 点が無い: 現実と同じ。既定の曲線は現実を写す。
    CHECK(Near(RolloffGain(Rolloff::Custom, 7, 1, 30, {}), DistanceGain(7, 1, 30)));
    const auto def = DefaultCurve(1, 30);
    CHECK(def.size() == 5 && Near(def.front().volume, 1) && Near(def.back().volume, 0));
}

RM_TEST(AudioSpatial_AirAbsorptionLowersCutoffWithDistance) {
    CHECK(AirCutoffHz(10, 30, 0) == kOpenHz);
    CHECK(Near(AirCutoffHz(0, 30, 1), kOpenHz, 1));
    CHECK(Near(AirCutoffHz(30, 30, 1), kAirFarHz, 1));
    CHECK(AirCutoffHz(10, 30, 1) < AirCutoffHz(5, 30, 1));
    CHECK(AirCutoffHz(30, 30, 0.5f) > AirCutoffHz(30, 30, 1));
}

RM_TEST(AudioSpatial_DopplerRaisesWhenApproaching) {
    const Vec3 lis{0, 0, 0}, still{0, 0, 0};
    // 音源が 34.3 で近づく: 343 / (343 - 34.3) ≈ 1.111
    CHECK(Near(DopplerRatio({10, 0, 0}, {-34.3f, 0, 0}, lis, still, 1), 343.f / (343.f - 34.3f)));
    CHECK(DopplerRatio({10, 0, 0}, {34.3f, 0, 0}, lis, still, 1) < 1);  // 離れる: 低い
    CHECK(DopplerRatio({10, 0, 0}, still, lis, {34.3f, 0, 0}, 1) > 1);  // 聞く人が近づく: 高い
    CHECK(Near(DopplerRatio({10, 0, 0}, {0, 34.3f, 0}, lis, still, 1), 1));  // 横切るだけ: 変わらない
    CHECK(DopplerRatio({10, 0, 0}, {-34.3f, 0, 0}, lis, still, 0) == 1);   // 強さ 0
    CHECK(DopplerRatio({10, 0, 0}, {-1e6f, 0, 0}, lis, still, 1) <= kMaxDoppler);
}

RM_TEST(AudioSpatial_WallMuffleOcclusionAndObstruction) {
    CHECK(WallMuffle({}, 0.35f) == Muffle{});
    const float open[] = {1, 1, 1, 1, 1};
    CHECK(Near(WallMuffle(open, 0.35f).gain, 1) && Near(WallMuffle(open, 0.35f).cutoffHz, kOpenHz, 1));
    const float shut[] = {0, 0, 0, 0, 0};  // 全部ふさがれた: オクルージョン
    CHECK(Near(WallMuffle(shut, 0.35f).gain, 0.35f) && Near(WallMuffle(shut, 0.35f).cutoffHz, kOccludedHz, 1));
    const float some[] = {0, 1, 1, 1, 1};  // 真ん中だけふさがれた: 少しこもる
    const Muffle m = WallMuffle(some, 0.35f);
    CHECK(m.gain < 1 && m.gain > 0.9f && m.cutoffHz < kOpenHz && m.cutoffHz > kOccludedHz);
    // 滑らかに: 長く待てば着く。
    Muffle s{};
    for (int i = 0; i < 200; ++i) s = SmoothMuffle(s, WallMuffle(shut, 0.35f), 1.f / 60);
    CHECK(Near(s.gain, 0.35f, 0.01f) && Near(s.cutoffHz, kOccludedHz, 5));
}

RM_TEST(AudioSpatial_SnapshotsBlendVolumesAndSwitchToggles) {
    Mixer m = DefaultMixer();
    MixerSnapshot under;
    under.id = "snapshot_1";
    under.name = "水中";
    under.values.push_back({.bus = "music", .target = SnapshotTarget::Volume, .value = -20});
    under.values.push_back({.bus = "effects", .target = SnapshotTarget::Mute, .value = 1});
    m.snapshots.push_back(under);
    m.buses[1].volumeDb = 0;  // music
    const SnapshotLayer half[] = {{"水中", 0.5f}};
    const Mixer a = ApplySnapshots(m, half);
    CHECK(Near(FindBus(a, "music")->volumeDb, -10));
    CHECK(FindBus(a, "effects")->mute);  // 0.5 以上で切り替わる
    const SnapshotLayer little[] = {{"snapshot_1", 0.2f}};
    const Mixer b = ApplySnapshots(m, little);
    CHECK(Near(FindBus(b, "music")->volumeDb, -4) && !FindBus(b, "effects")->mute);
    const SnapshotLayer none[] = {{"無い", 1.f}};
    CHECK(FindBus(ApplySnapshots(m, none), "music")->volumeDb == 0);
}

RM_TEST(AudioSpatial_SnapshotEffectValueStartsFromInitial) {
    Mixer m = DefaultMixer();
    EffectSlot lp;
    lp.kind = "lowpass";  // 欄は初期値のまま (values が空)
    m.buses[2].effects.push_back(lp);
    const float initial = EffectInitial(FindBuiltinEffect("lowpass"), "freq");
    MixerSnapshot s;
    s.id = "s";
    s.values.push_back({.bus = "effects", .target = SnapshotTarget::EffectValue, .slot = 0, .kind = "lowpass", .name = "freq", .value = 500});
    s.values.push_back({.bus = "effects", .target = SnapshotTarget::EffectValue, .slot = 0, .kind = "eq", .name = "freq", .value = 1});  // 種類が違う: 飛ばす
    m.snapshots.push_back(s);
    const SnapshotLayer half[] = {{"s", 0.5f}};
    const Mixer a = ApplySnapshots(m, half);
    const auto& vals = FindBus(a, "effects")->effects[0].values;
    CHECK(vals.size() == 1 && vals[0].name == "freq" && Near(vals[0].value, initial + (500 - initial) * 0.5f, 0.5f));
}

RM_TEST(AudioSpatial_RepairGivesSnapshotsIds) {
    Mixer m = DefaultMixer();
    m.snapshots.resize(3);
    m.snapshots[1].id = "x";
    m.snapshots[2].id = "x";
    RepairMixer(m);
    CHECK(!m.snapshots[0].id.empty() && m.snapshots[1].id == "x" && m.snapshots[2].id != "x" && m.snapshots[0].id != m.snapshots[2].id);
    CHECK(m.snapshots[0].name == m.snapshots[0].id);
    CHECK(FindSnapshot(m, "x") == &m.snapshots[1]);
    CHECK(NewSnapshotId(m) != m.snapshots[0].id && NewSnapshotId(m) != m.snapshots[2].id);
    // 保存して読むと同じ。
    std::string err;
    const auto back = ReadMixer(WriteMixer(m), &err);
    CHECK(back && back->snapshots.size() == 3 && back->snapshots[2].id == m.snapshots[2].id);
}

RM_TEST(AudioSpatial_ZoneWeightBlendsAtTheBorder) {
    using game_x_audio::ZoneShape;
    using game_x_audio::ZoneWeight;
    const Vec3 size{10, 4, 10};
    CHECK(Near(ZoneWeight(ZoneShape::Box, {0, 0, 0}, size, 0, 1), 1));
    CHECK(Near(ZoneWeight(ZoneShape::Box, {4.5f, 0, 0}, size, 0, 1), 0.5f));  // 端から 0.5 内側
    CHECK(ZoneWeight(ZoneShape::Box, {6, 0, 0}, size, 0, 1) == 0);
    CHECK(Near(ZoneWeight(ZoneShape::Box, {4.9f, 0, 0}, size, 0, 0), 1));     // ぼかし 0
    CHECK(Near(ZoneWeight(ZoneShape::Sphere, {0, 3, 0}, {}, 5, 4), 0.5f));
    CHECK(ZoneWeight(ZoneShape::Sphere, {0, 6, 0}, {}, 5, 4) == 0);
    // 2D: z を見ない。
    CHECK(Near(ZoneWeight(ZoneShape::Box, {0, 0, 100}, size, 0, 1, true), 1));
    CHECK(Near(ZoneWeight(ZoneShape::Sphere, {0, 3, -50}, {}, 5, 4, true), 0.5f));
}
