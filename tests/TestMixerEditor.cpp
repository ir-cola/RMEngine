// ミキサーの編集の純粋な計算 (plugins/rm_engine/audio/editor/MixerEdit.h。docs/AUDIO_MIXER.md 5 章) のテスト。
// 効果の種類はここで作る (組み込みの表は別に作る: それが空でも通るように)。

#include "Test.h"

#include "rm_engine/audio/editor/MixerEdit.h"

#include <cmath>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::audio;

namespace {

MixerBus MakeBus(std::string id, std::string parent, std::string name = "") {
    MixerBus b;
    b.id = std::move(id);
    b.parent = std::move(parent);
    b.name = std::move(name);
    return b;
}

// 全体 ─┬ BGM ── 戦い
//       └ 効果音 ┬ 足音
//                └ 声
Mixer Tree() {
    Mixer m = DefaultMixer();
    m.buses.push_back(MakeBus("steps", "effects", "足音"));
    m.buses.push_back(MakeBus("battle", "music", "戦い"));
    m.buses.push_back(MakeBus("voice", "effects", "声"));
    return m;
}

std::vector<std::string> Order(const Mixer& m) {
    std::vector<std::string> out;
    for (const BusColumn& c : BusColumns(m)) out.push_back(m.buses[c.index].id + ":" + std::to_string(c.depth));
    return out;
}

constexpr const wchar_t* kTypes[] = {L"部屋", L"ホール"};
constexpr EffectParam kParams[] = {
    {.name = "freq", .label = L"周波数", .type = EffectParamType::Number, .min = 20, .max = 20000, .initial = 1000, .step = 0, .unit = "Hz", .logScale = true},
    {.name = "gain", .label = L"量", .type = EffectParamType::Number, .min = -24, .max = 24, .initial = 0, .step = 0.5f, .unit = "dB"},
    {.name = "type", .label = L"型", .type = EffectParamType::Choice, .min = 0, .max = 1, .initial = 0, .choices = kTypes},
    {.name = "key", .label = L"鍵", .type = EffectParamType::Bus},
};
const EffectKind kEq{.id = "test_eq", .label = L"イコライザー", .folder = L"音色", .params = kParams};
const EffectKind kVerb{.id = "test_verb", .label = L"リバーブ", .folder = L"響き"};
const EffectKind kLow{.id = "test_low", .label = L"ローパス", .folder = L"音色"};
const EffectKind kOdd{.id = "test_odd", .label = L"何か"};

}  // namespace

RM_TEST(MixerEdit_ColumnsParentBeforeChildren) {
    const Mixer m = Tree();
    const std::vector<std::string> want{"master:0", "music:1", "battle:2", "effects:1", "steps:2", "voice:2"};
    CHECK(Order(m) == want);
}

RM_TEST(MixerEdit_ParentCandidatesSkipSelfAndBelow) {
    const Mixer m = Tree();
    const std::vector<std::string> forEffects = ParentCandidates(m, "effects");
    CHECK((forEffects == std::vector<std::string>{"master", "music", "battle"}));
    CHECK(ParentCandidates(m, "master").empty());
    CHECK(IsBusUnder(m, "voice", "effects") && IsBusUnder(m, "voice", "master") && !IsBusUnder(m, "voice", "music"));
}

RM_TEST(MixerEdit_SetParentRefusesLoopsAndMaster) {
    Mixer m = Tree();
    CHECK(!SetBusParent(m, "effects", "steps"));  // 自分の子の下へ: めぐる
    CHECK(!SetBusParent(m, "effects", "effects"));
    CHECK(!SetBusParent(m, "master", "music"));
    CHECK(!SetBusParent(m, "voice", "nothing"));
    CHECK(SetBusParent(m, "voice", "battle"));
    CHECK(FindBus(m, "voice")->parent == "battle");
    const std::vector<std::string> want{"master:0", "music:1", "battle:2", "voice:3", "effects:1", "steps:2"};
    CHECK(Order(m) == want);
}

RM_TEST(MixerEdit_RemoveReparentsChildrenAndClearsKeys) {
    Mixer m = Tree();
    EffectSlot duck;
    duck.kind = "ducking";
    EffectValue key;
    key.name = "key";
    key.text = "effects";
    duck.values.push_back(key);
    for (MixerBus& b : m.buses) {
        if (b.id == "music") b.effects.push_back(duck);
    }
    CHECK(!RemoveBus(m, "master"));
    CHECK(!RemoveBus(m, "nothing"));
    CHECK(RemoveBus(m, "effects"));
    CHECK(!FindBus(m, "effects"));
    CHECK(FindBus(m, "steps")->parent == "master" && FindBus(m, "voice")->parent == "master");
    CHECK(FindBus(m, "music")->effects[0].values[0].text.empty());
    // 消した後も、どのバスも全体へたどれる。
    for (const MixerBus& b : m.buses) CHECK(IsBusUnder(m, b.id, "master"));
}

RM_TEST(MixerEdit_AddBusAndUniqueNames) {
    Mixer m = DefaultMixer();
    const std::string a = AddBus(m, "music", UniqueBusName(m, "バス"));
    const std::string b = AddBus(m, "nothing", UniqueBusName(m, "バス"));
    CHECK(a == "bus_1" && b == "bus_2");
    CHECK(FindBus(m, a)->parent == "music" && FindBus(m, a)->name == "バス");
    CHECK(FindBus(m, b)->parent == "master" && FindBus(m, b)->name == "バス 2");
    CHECK(UniqueBusName(m, "BGM") == "BGM 2");
}

RM_TEST(MixerEdit_FaderMapping) {
    CHECK(FaderPosition(kFaderMinDb) == 0.f && FaderPosition(-200.f) == 0.f);
    CHECK(FaderPosition(kFaderMaxDb) == 1.f && FaderPosition(40.f) == 1.f);
    CHECK(std::fabs(FaderPosition(0.f) - 0.78f) < 1e-6f);
    CHECK(FaderDb(0.f) == kFaderMinDb && FaderDb(1.f) == kFaderMaxDb);
    CHECK(FaderDb(FaderPosition(0.f)) == 0.f);
    float last = -1;
    for (float db = -80.f; db <= 12.f; db += 0.5f) {
        const float p = FaderPosition(db);
        CHECK(p > last);  // 増えるだけ
        last = p;
        CHECK(std::fabs(FaderDb(p) - db) < 0.051f);  // 行って戻る (0.1 dB に丸める)
    }
    // 0 dB の辺りは -60 dB の辺りより広い (よく使う所を細かく)。
    CHECK(FaderPosition(1.f) - FaderPosition(-1.f) > FaderPosition(-59.f) - FaderPosition(-61.f));
    CHECK(!FaderTicks().empty() && FaderTicks().front() == kFaderMaxDb && FaderTicks().back() == kFaderMinDb);
}

RM_TEST(MixerEdit_MeterHoldsThenFalls) {
    MeterState s;
    StepMeter(s, -6.f, 0.f);
    CHECK(s.peakDb == -6.f && s.holdDb == -6.f);
    StepMeter(s, -40.f, 0.5f);  // 下がる: 24 dB/秒 で 0.5 秒 = 12 dB
    CHECK(std::fabs(s.peakDb - -18.f) < 1e-4f);
    CHECK(s.holdDb == -6.f);  // 最大は残る
    StepMeter(s, -40.f, 0.6f);  // 残す 1 秒が過ぎる
    CHECK(s.holdDb == -6.f && s.holdLeft == 0.f);
    StepMeter(s, -40.f, 0.5f);
    CHECK(s.holdDb < -6.f && s.holdDb >= s.peakDb);
    StepMeter(s, -3.f, 0.1f);  // 上がるのはすぐ
    CHECK(s.peakDb == -3.f && s.holdDb == -3.f);
    StepMeter(s, std::nanf(""), 10.f);
    CHECK(s.peakDb == kFaderMinDb);
}

RM_TEST(MixerEdit_EffectValues) {
    EffectSlot s = NewEffectSlot(kEq);
    CHECK(s.kind == "test_eq" && s.enabled && s.values.empty());
    CHECK(EffectValueOf(s, kParams[0]) == 1000.f);
    SetEffectValue(s, kParams[1], 3.3f);
    CHECK(EffectValueOf(s, kParams[1]) == 3.5f);  // 刻み 0.5
    SetEffectValue(s, kParams[1], 100.f);
    CHECK(EffectValueOf(s, kParams[1]) == 24.f);
    CHECK(s.values.size() == 1);
    SetEffectValue(s, kParams[2], 0.7f);
    CHECK(EffectValueOf(s, kParams[2]) == 1.f);
    SetEffectText(s, kParams[3], "music");
    CHECK(EffectTextOf(s, kParams[3]) == "music");
    CHECK(EffectTextOf(s, kParams[0]).empty());
}

RM_TEST(MixerEdit_LogParamPosition) {
    const EffectParam& f = kParams[0];
    CHECK(ParamPosition(f, 20.f) == 0.f && std::fabs(ParamPosition(f, 20000.f) - 1.f) < 1e-5f);
    // 対数: 200 Hz は 20 Hz と 2 kHz の真ん中 (3 けたの 1/3)。
    CHECK(std::fabs(ParamPosition(f, 200.f) - 1.f / 3.f) < 1e-4f);
    CHECK(std::fabs(ParamFromPosition(f, 2.f / 3.f) - 2000.f) < 0.5f);
    const EffectParam& g = kParams[1];  // ふつうの (まっすぐな) 欄
    CHECK(ParamPosition(g, 0.f) == 0.5f && ParamFromPosition(g, 0.75f) == 12.f);
}

RM_TEST(MixerEdit_MoveEffect) {
    MixerBus b;
    b.effects = {NewEffectSlot(kEq), NewEffectSlot(kVerb), NewEffectSlot(kLow)};
    CHECK(!MoveEffect(b, 0, -1) && !MoveEffect(b, 2, 1) && !MoveEffect(b, 5, 1));
    CHECK(MoveEffect(b, 0, 1));
    CHECK(b.effects[0].kind == "test_verb" && b.effects[1].kind == "test_eq");
    CHECK(MoveEffect(b, 2, -1));
    CHECK(b.effects[1].kind == "test_low" && b.effects[2].kind == "test_eq");
}

RM_TEST(MixerEdit_GroupEffectsByFolder) {
    const EffectKind* list[] = {&kOdd, &kEq, &kVerb, nullptr, &kLow};
    const std::vector<EffectMenuGroup> g = GroupEffects(list);
    CHECK(g.size() == 3);
    CHECK(g[0].folder && std::wstring(g[0].folder) == L"音色" && g[0].kinds.size() == 2 && g[0].kinds[1] == &kLow);
    CHECK(g[1].folder && std::wstring(g[1].folder) == L"響き" && g[1].kinds.size() == 1);
    CHECK(!g[2].folder && g[2].kinds.size() == 1 && g[2].kinds[0] == &kOdd);  // その他は最後
}
