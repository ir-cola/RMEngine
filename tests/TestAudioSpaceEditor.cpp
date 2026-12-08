// 音の段階 ② (空間と状態) のエディターの純粋な計算のテスト (docs/AUDIO_MIXER.md 8 章):
//   スナップショットの編集 (plugins/rm_engine/audio/editor/MixerEdit.h)・距離の曲線の編集 (CurveEdit.h)・
//   シーンビューの音の範囲の線 (plugins/rm_engine/game_x_audio/editor/AudioLines.h)。

#include "Test.h"

#include "rm_engine/audio/editor/CurveEdit.h"
#include "rm_engine/audio/editor/MixerEdit.h"
#include "rm_engine/game_x_audio/editor/AudioLines.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::audio;
using rm::game_x_audio::AudioZone;
using rm::game_x_audio::LineFrame;
using rm::game_x_audio::LineSeg;
using rm::game_x_audio::ZoneShape;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

constexpr size_t kOneCircle = static_cast<size_t>(game_x_audio::kCircleSegments);
constexpr size_t kThreeCircles = 3 * kOneCircle;

MixerBus* Bus(Mixer& m, std::string_view id) {
    for (MixerBus& b : m.buses) {
        if (b.id == id) return &b;
    }
    return nullptr;
}

EffectSlot Slot(std::string kind, float gain = 0) {
    EffectSlot s;
    s.kind = std::move(kind);
    EffectValue v;
    v.name = "gain";
    v.value = gain;
    s.values.push_back(v);
    return s;
}

// 全体 → BGM / 効果音。効果音に効果 2 つ (a: gain 1、b: gain 2)。スナップショット「水中」1 つ。
Mixer WithSnapshot(std::string* id) {
    Mixer m = DefaultMixer();
    Bus(m, "effects")->effects = {Slot("fx_a", 1), Slot("fx_b", 2)};
    *id = AddSnapshot(m, "水中");
    return m;
}

}  // namespace

// --- スナップショット ---------------------------------------------------------------------------

RM_TEST(SnapshotEdit_AddRemoveAndUniqueNames) {
    Mixer m = DefaultMixer();
    const std::string a = AddSnapshot(m, UniqueSnapshotName(m, "スナップショット"));
    const std::string b = AddSnapshot(m, UniqueSnapshotName(m, "スナップショット"));
    CHECK(a == "snapshot_1" && b == "snapshot_2");
    CHECK(FindSnapshot(m, b)->name == "スナップショット 2");
    CHECK(FindSnapshotMut(m, a) == &m.snapshots[0]);
    CHECK(FindSnapshotMut(m, "") == nullptr);
    CHECK(RemoveSnapshot(m, a));
    CHECK(!RemoveSnapshot(m, a));
    CHECK(m.snapshots.size() == 1 && m.snapshots[0].id == b);
    // 消した後の新しい id は、使っていない物。
    CHECK(AddSnapshot(m, "") == "snapshot_1");
    CHECK(FindSnapshot(m, "snapshot_1")->name == "snapshot_1");  // (名前が空: id)
}

RM_TEST(SnapshotEdit_RecordAddsThenUpdates) {
    std::string id;
    Mixer m = WithSnapshot(&id);
    MixerSnapshot& s = *FindSnapshotMut(m, id);
    RecordSnapshotValue(s, "music", SnapshotTarget::Volume, -12.f);
    RecordSnapshotValue(s, "music", SnapshotTarget::Volume, -20.f);  // 同じ的: 書き換え
    RecordSnapshotValue(s, "music", SnapshotTarget::Mute, 1.f);
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectEnabled, 0.f, 1, "fx_b");
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 5.f, 0, "fx_a", "gain");
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 6.f, 0, "fx_a", "gain");
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 7.f, 0, "fx_a", "freq");  // 別の欄: 足す
    CHECK(s.values.size() == 5);
    const SnapshotValue* vol = FindSnapshotValue(s, "music", SnapshotTarget::Volume);
    CHECK(vol && vol->value == -20.f && vol->slot == -1 && vol->kind.empty());
    const SnapshotValue* on = FindSnapshotValue(s, "effects", SnapshotTarget::EffectEnabled, 1);
    CHECK(on && on->value == 0.f && on->kind == "fx_b" && on->name.empty());
    const SnapshotValue* gain = FindSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 0, "gain");
    CHECK(gain && gain->value == 6.f && gain->kind == "fx_a");
    // 種類が変わった (並べ替えで別の効果が来た所にまた覚えた): 種類も書き換える。
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 3.f, 0, "fx_b", "gain");
    CHECK(FindSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 0, "gain")->kind == "fx_b");
}

RM_TEST(SnapshotEdit_ForgetRemovesOnlyThatValue) {
    std::string id;
    Mixer m = WithSnapshot(&id);
    MixerSnapshot& s = *FindSnapshotMut(m, id);
    RecordSnapshotValue(s, "music", SnapshotTarget::Volume, -12.f);
    RecordSnapshotValue(s, "music", SnapshotTarget::Mute, 1.f);
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 5.f, 0, "fx_a", "gain");
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectEnabled, 0.f, 0, "fx_a");
    CHECK(ForgetSnapshotValue(s, "music", SnapshotTarget::Volume));
    CHECK(!ForgetSnapshotValue(s, "music", SnapshotTarget::Volume));
    CHECK(!ForgetSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 0, "freq"));
    CHECK(FindSnapshotValue(s, "music", SnapshotTarget::Mute) != nullptr);
    CHECK(ForgetSnapshotSlot(s, "effects", 0) == 2);
    CHECK(s.values.size() == 1);
}

RM_TEST(SnapshotEdit_ComposedViewIsApplySnapshots) {
    std::string id;
    Mixer m = WithSnapshot(&id);
    MixerSnapshot& s = *FindSnapshotMut(m, id);
    RecordSnapshotValue(s, "music", SnapshotTarget::Volume, -12.f);
    RecordSnapshotValue(s, "effects", SnapshotTarget::Mute, 1.f);
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 9.f, 1, "fx_b", "gain");
    // 選んでいない・無いスナップショット: 元のまま。
    CHECK(WriteMixer(ComposedMixer(m, "")) == WriteMixer(m));
    CHECK(WriteMixer(ComposedMixer(m, "nothing")) == WriteMixer(m));
    // 選んでいる: 重み 1 で重ねた物と同じ。
    const SnapshotLayer layer{id, 1.f};
    const Mixer view = ComposedMixer(m, id);
    CHECK(WriteMixer(view) == WriteMixer(ApplySnapshots(m, std::span<const SnapshotLayer>(&layer, 1))));
    CHECK(Near(FindBus(view, "music")->volumeDb, -12.f));
    CHECK(FindBus(view, "effects")->mute);
    CHECK(Near(FindBus(view, "effects")->effects[1].values[0].value, 9.f));
    CHECK(Near(FindBus(view, "effects")->effects[0].values[0].value, 1.f));  // 覚えていない効果はそのまま
    // 元のミキサーは変わらない。
    CHECK(Near(FindBus(m, "music")->volumeDb, 0.f) && !FindBus(m, "effects")->mute);
}

RM_TEST(SnapshotEdit_EffectRemovedDropsAndShifts) {
    std::string id;
    Mixer m = WithSnapshot(&id);
    Bus(m, "effects")->effects.push_back(Slot("fx_c", 3));
    MixerSnapshot& s = *FindSnapshotMut(m, id);
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 10.f, 0, "fx_a", "gain");
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 20.f, 1, "fx_b", "gain");
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectEnabled, 0.f, 2, "fx_c");
    RecordSnapshotValue(s, "effects", SnapshotTarget::Volume, -3.f);
    RecordSnapshotValue(s, "music", SnapshotTarget::EffectValue, 1.f, 1, "fx_x", "gain");  // 別のバス: そのまま
    CHECK(RemoveEffect(m, "effects", 1));
    CHECK(!RemoveEffect(m, "effects", 5));
    CHECK(!RemoveEffect(m, "nothing", 0));
    const MixerSnapshot& after = *FindSnapshot(m, id);
    CHECK(after.values.size() == 4);
    CHECK(FindSnapshotValue(after, "effects", SnapshotTarget::EffectValue, 0, "gain")->value == 10.f);
    CHECK(FindSnapshotValue(after, "effects", SnapshotTarget::EffectValue, 1, "gain") == nullptr);  // 消した効果の値は外れた
    const SnapshotValue* c = FindSnapshotValue(after, "effects", SnapshotTarget::EffectEnabled, 1);
    CHECK(c && c->kind == "fx_c");  // 後ろの効果は番号が詰まった
    CHECK(FindSnapshotValue(after, "music", SnapshotTarget::EffectValue, 1, "gain") != nullptr);
    // 重ねても、残った効果に正しく掛かる。
    const Mixer view = ComposedMixer(m, id);
    CHECK(!FindBus(view, "effects")->effects[1].enabled);
    CHECK(Near(FindBus(view, "effects")->effects[0].values[0].value, 10.f));
}

RM_TEST(SnapshotEdit_EffectMovedSwapsSlots) {
    std::string id;
    Mixer m = WithSnapshot(&id);
    MixerSnapshot& s = *FindSnapshotMut(m, id);
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 10.f, 0, "fx_a", "gain");
    RecordSnapshotValue(s, "effects", SnapshotTarget::EffectValue, 20.f, 1, "fx_b", "gain");
    CHECK(MoveEffectIn(m, "effects", 0, 1));
    CHECK(!MoveEffectIn(m, "effects", 1, 1));  // 一番下は下へ動かせない
    CHECK(Bus(m, "effects")->effects[0].kind == "fx_b");
    const MixerSnapshot& after = *FindSnapshot(m, id);
    CHECK(FindSnapshotValue(after, "effects", SnapshotTarget::EffectValue, 0, "gain")->kind == "fx_b");
    CHECK(FindSnapshotValue(after, "effects", SnapshotTarget::EffectValue, 1, "gain")->kind == "fx_a");
    const Mixer view = ComposedMixer(m, id);
    CHECK(Near(FindBus(view, "effects")->effects[0].values[0].value, 20.f));  // fx_b は今 0 番目
    CHECK(Near(FindBus(view, "effects")->effects[1].values[0].value, 10.f));
}

RM_TEST(SnapshotEdit_RemoveBusDropsItsValues) {
    std::string id;
    Mixer m = WithSnapshot(&id);
    const std::string voice = AddBus(m, "effects", "声");
    MixerSnapshot& s = *FindSnapshotMut(m, id);
    RecordSnapshotValue(s, voice, SnapshotTarget::Volume, -6.f);
    RecordSnapshotValue(s, "music", SnapshotTarget::Volume, -6.f);
    CHECK(RemoveBus(m, voice));
    const MixerSnapshot& after = *FindSnapshot(m, id);
    CHECK(after.values.size() == 1 && after.values[0].bus == "music");
}

// --- 距離の曲線 ---------------------------------------------------------------------------------

RM_TEST(CurveEdit_EmptyStartsFromDefaultSorted) {
    const std::vector<CurvePoint> start = EditableCurve({}, 1, 30);
    const std::vector<CurvePoint> def = DefaultCurve(1, 30);
    CHECK(start.size() == def.size() && !start.empty());
    for (size_t i = 0; i < start.size(); ++i) CHECK(Near(start[i].distance, def[i].distance) && Near(start[i].volume, def[i].volume));
    // 並んでいない・範囲の外の点は、収めて距離の順に。
    const std::vector<CurvePoint> messy{{0.8f, 0.1f}, {-0.5f, 2.f}, {0.4f, 0.5f}};
    const std::vector<CurvePoint> tidy = EditableCurve(messy, 1, 30);
    CHECK(tidy.size() == 3);
    CHECK(Near(tidy[0].distance, 0.f) && Near(tidy[0].volume, 1.f));
    CHECK(Near(tidy[1].distance, 0.4f) && Near(tidy[2].distance, 0.8f));
}

RM_TEST(CurveEdit_InsertKeepsOrder) {
    std::vector<CurvePoint> c{{0.f, 1.f}, {1.f, 0.f}};
    CHECK(InsertCurvePoint(c, {0.5f, 0.3f}) == 1);
    CHECK(InsertCurvePoint(c, {0.25f, 0.8f}) == 1);
    CHECK(InsertCurvePoint(c, {2.f, -1.f}) == 4);  // 収めて (1, 0)、同じ距離の後ろ
    CHECK(c.size() == 5);
    for (size_t i = 1; i < c.size(); ++i) CHECK(c[i - 1].distance <= c[i].distance);
    CHECK(Near(c[4].distance, 1.f) && Near(c[4].volume, 0.f));
}

RM_TEST(CurveEdit_MoveClampsBetweenNeighbours) {
    std::vector<CurvePoint> c{{0.f, 1.f}, {0.5f, 0.5f}, {1.f, 0.f}};
    CHECK(MoveCurvePoint(c, 1, {0.9f, 1.4f}));
    CHECK(Near(c[1].distance, 0.9f) && Near(c[1].volume, 1.f));
    CHECK(MoveCurvePoint(c, 1, {1.5f, 0.2f}));  // 右の点を越えない
    CHECK(Near(c[1].distance, 1.f));
    CHECK(MoveCurvePoint(c, 0, {0.7f, 0.6f}));  // 最初の点は右の点まで
    CHECK(Near(c[0].distance, 0.7f) && Near(c[0].volume, 0.6f));
    CHECK(MoveCurvePoint(c, 1, {0.1f, 0.2f}));  // 左の点を越えない
    CHECK(Near(c[1].distance, 0.7f));
    CHECK(!MoveCurvePoint(c, 3, {0.5f, 0.5f}));
}

RM_TEST(CurveEdit_RemoveKeepsLastPoint) {
    std::vector<CurvePoint> c{{0.f, 1.f}, {1.f, 0.f}};
    CHECK(!RemoveCurvePoint(c, 2));
    CHECK(RemoveCurvePoint(c, 0));
    CHECK(c.size() == 1 && Near(c[0].distance, 1.f));
    CHECK(!RemoveCurvePoint(c, 0));  // 最後の 1 点は残す
    CHECK(c.size() == 1);
}

RM_TEST(CurveEdit_LineReadsRolloffGain) {
    const std::vector<CurvePoint> c{{0.f, 1.f}, {0.37f, 0.2f}, {1.f, 0.f}};
    const std::vector<Vec2> line = RolloffLine(Rolloff::Custom, 1, 20, c, 16);
    CHECK(line.size() == 17);  // 16 点 + 曲線の角 (0.37)。0 と 1 は重なる
    for (size_t i = 1; i < line.size(); ++i) CHECK(line[i - 1].x < line[i].x);
    for (const Vec2 p : line) CHECK(Near(p.y, RolloffGain(Rolloff::Custom, p.x * 20, 1, 20, c)));
    bool corner = false;
    for (const Vec2 p : line) corner = corner || (Near(p.x, 0.37f) && Near(p.y, 0.2f));
    CHECK(corner);
    const std::vector<Vec2> real = RolloffLine(Rolloff::Inverse, 1, 20, {}, 8);
    CHECK(real.size() == 8 && Near(real.front().y, 1.f) && Near(real.back().y, 0.f));
    CHECK(RolloffLine(Rolloff::Linear, 1, 0, {}).empty());
}

// --- シーンビューの線 ---------------------------------------------------------------------------

RM_TEST(AudioLines_SourceSpheresAndCircles) {
    std::vector<LineSeg> outer, inner;
    game_x_audio::SourceRangeSegments({1, 2, 3}, 2, 10, false, outer, inner);
    CHECK(outer.size() == kThreeCircles);  // 大きな円 3 つ
    CHECK(inner.size() == kThreeCircles);
    for (const LineSeg& s : outer) {
        const float d = std::sqrt((s.a.x - 1) * (s.a.x - 1) + (s.a.y - 2) * (s.a.y - 2) + (s.a.z - 3) * (s.a.z - 3));
        CHECK(Near(d, 10.f, 1e-3f));
    }
    outer.clear();
    inner.clear();
    game_x_audio::SourceRangeSegments({1, 2, 3}, 2, 10, true, outer, inner);  // 2D: XY の円 1 つずつ
    CHECK(outer.size() == kOneCircle && inner.size() == outer.size());
    for (const LineSeg& s : outer) CHECK(s.a.z == 0.f && s.b.z == 0.f);
    outer.clear();
    inner.clear();
    game_x_audio::SourceRangeSegments({0, 0, 0}, 10, 10, false, outer, inner);  // そのままの距離 = 聞こえなくなる距離: 内側なし
    CHECK(!outer.empty() && inner.empty());
}

RM_TEST(AudioLines_ZoneBoxAndInner) {
    AudioZone z;
    z.shape = ZoneShape::Box;
    z.size = {10, 4, 6};
    z.blend = 1;
    std::vector<LineSeg> outer, inner;
    LineFrame f;
    f.origin = {5, 0, 0};
    game_x_audio::ZoneSegments(z, f, {1, 1, 1}, false, outer, inner);
    CHECK(outer.size() == 12 && inner.size() == 12);
    float maxX = -1e9f, maxInnerY = -1e9f;
    for (const LineSeg& s : outer) maxX = std::max({maxX, s.a.x, s.b.x});
    for (const LineSeg& s : inner) maxInnerY = std::max({maxInnerY, s.a.y, s.b.y});
    CHECK(Near(maxX, 10.f));      // 5 + 10 / 2
    CHECK(Near(maxInnerY, 1.f));  // 4 / 2 - 1
    // 大きさを掛ける。
    outer.clear();
    inner.clear();
    game_x_audio::ZoneSegments(z, LineFrame{}, {2, 1, 1}, false, outer, inner);
    maxX = -1e9f;
    for (const LineSeg& s : outer) maxX = std::max({maxX, s.a.x, s.b.x});
    CHECK(Near(maxX, 10.f));
    // ぼかしが半分の大きさ以上: 内側なし。2D: 4 辺。
    z.blend = 2;
    outer.clear();
    inner.clear();
    game_x_audio::ZoneSegments(z, LineFrame{}, {1, 1, 1}, false, outer, inner);
    CHECK(outer.size() == 12 && inner.empty());
    outer.clear();
    z.blend = 0;
    game_x_audio::ZoneSegments(z, LineFrame{}, {1, 1, 1}, true, outer, inner);
    CHECK(outer.size() == 4 && inner.empty());
}

RM_TEST(AudioLines_ZoneSphere) {
    AudioZone z;
    z.shape = ZoneShape::Sphere;
    z.radius = 5;
    z.blend = 2;
    std::vector<LineSeg> outer, inner;
    game_x_audio::ZoneSegments(z, LineFrame{}, {1, 3, 1}, false, outer, inner);
    CHECK(outer.size() == kThreeCircles && inner.size() == outer.size());
    const float r = std::sqrt(outer[0].a.x * outer[0].a.x + outer[0].a.y * outer[0].a.y + outer[0].a.z * outer[0].a.z);
    CHECK(Near(r, 15.f, 1e-3f));  // 一番大きい向きの大きさ (3) を掛ける
    outer.clear();
    inner.clear();
    game_x_audio::ZoneSegments(z, LineFrame{}, {1, 1, 1}, true, outer, inner);
    CHECK(outer.size() == kOneCircle && inner.size() == outer.size());
}
