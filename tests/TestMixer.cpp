// ミキサーのデータ (plugins/rm_engine/audio/runtime/Mixer.h。docs/AUDIO_MIXER.md 2 章) のテスト。

#include "Test.h"

#include "rm_engine/audio/runtime/Mixer.h"

#include <cmath>
#include <string>

using namespace rm;
using namespace rm::audio;

RM_TEST(Mixer_DefaultHasMasterMusicEffects) {
    const Mixer m = DefaultMixer();
    CHECK(m.buses.size() == 3 && m.buses[0].id == kMasterBusId && m.buses[0].parent.empty());
    CHECK(FindBus(m, kMusicBusId) && FindBus(m, kMusicBusId)->parent == kMasterBusId);
    CHECK(FindBus(m, kEffectsBusId) && FindBus(m, kEffectsBusId)->parent == kMasterBusId);
    CHECK(NewBusId(m) == "bus_1");
}

RM_TEST(Mixer_RepairFixesMasterIdsAndLoops) {
    Mixer m;
    MixerBus a;
    a.id = "a";
    a.parent = "b";
    MixerBus b;
    b.id = "b";
    b.parent = "a";  // めぐる
    MixerBus c;
    c.id = "a";  // 重なり
    c.parent = "nothing";
    MixerBus d;  // 空の id
    m.buses = {a, b, c, d};
    RepairMixer(m);
    CHECK(m.buses.size() == 5 && m.buses[0].id == kMasterBusId);
    for (size_t i = 1; i < m.buses.size(); ++i) {
        CHECK(!m.buses[i].id.empty());
        for (size_t j = 0; j < i; ++j) CHECK(m.buses[i].id != m.buses[j].id);
    }
    // どのバスからも親をたどると全体へ届く。
    for (const MixerBus& x : m.buses) {
        std::string at = x.id;
        int steps = 0;
        while (at != kMasterBusId && steps++ < 10) at = FindBus(m, at)->parent;
        CHECK(at == kMasterBusId);
    }
}

RM_TEST(Mixer_ReadWriteRoundTripKeepsUnknownKeys) {
    Mixer m = DefaultMixer();
    m.buses[1].volumeDb = -6;
    EffectSlot fx;
    fx.kind = "reverb";
    fx.values.push_back({"mix", 0.4f, ""});
    m.buses[2].effects.push_back(fx);
    std::string text = WriteMixer(m);
    const size_t brace = text.find('{');
    text.insert(brace + 1, "\"future\": 7, ");
    reflect::Unknowns unknowns;
    std::string error;
    const auto back = ReadMixer(text, &error, &unknowns);
    CHECK(back.has_value());
    if (!back) return;
    CHECK(back->buses.size() == 3 && std::fabs(back->buses[1].volumeDb + 6) < 1e-4f);
    CHECK(back->buses[2].effects.size() == 1 && back->buses[2].effects[0].kind == "reverb");
    CHECK(WriteMixer(*back, &unknowns).find("future") != std::string::npos);
    CHECK(!ReadMixer("{\"kind\": \"other\"}", &error).has_value() && !error.empty());
}

RM_TEST(Mixer_DbAndGain) {
    CHECK(std::fabs(DbToGain(0) - 1) < 1e-5f);
    CHECK(std::fabs(DbToGain(-6.0206f) - 0.5f) < 1e-3f);
    CHECK(DbToGain(-80) == 0 && DbToGain(-200) == 0);
    CHECK(std::fabs(GainToDb(1)) < 1e-4f && GainToDb(0) == -80);
}
