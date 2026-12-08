#include "rm_engine/audio/runtime/Mixer.h"

#include "base/Json.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <unordered_map>
#include <unordered_set>

namespace rm::audio {

namespace {

MixerBus Bus(std::string_view id, std::string_view name, std::string_view parent) {
    MixerBus b;
    b.id = std::string(id);
    b.name = std::string(name);
    b.parent = std::string(parent);
    return b;
}

}  // namespace

Mixer DefaultMixer() {
    Mixer m;
    m.buses.push_back(Bus(kMasterBusId, "全体", ""));
    m.buses.push_back(Bus(kMusicBusId, "BGM", kMasterBusId));
    m.buses.push_back(Bus(kEffectsBusId, "効果音", kMasterBusId));
    return m;
}

const MixerBus* FindBus(const Mixer& mixer, std::string_view id) {
    for (const MixerBus& b : mixer.buses) {
        if (b.id == id) return &b;
    }
    return nullptr;
}

std::string NewBusId(const Mixer& mixer) {
    for (int n = 1;; ++n) {
        std::string id = std::format("bus_{}", n);
        if (!FindBus(mixer, id)) return id;
    }
}

void RepairMixer(Mixer& mixer) {
    // 全体はいつも先頭に 1 つ。
    auto master = std::find_if(mixer.buses.begin(), mixer.buses.end(), [](const MixerBus& b) { return b.id == kMasterBusId; });
    if (master == mixer.buses.end()) {
        mixer.buses.insert(mixer.buses.begin(), Bus(kMasterBusId, "全体", ""));
    } else if (master != mixer.buses.begin()) {
        std::rotate(mixer.buses.begin(), master, master + 1);
    }
    mixer.buses.front().parent.clear();
    // 空の id・重なった id は新しい id に (後に出たほう)。
    std::unordered_set<std::string> seen;
    for (MixerBus& b : mixer.buses) {
        if (b.id.empty() || seen.contains(b.id)) {
            Mixer tmp;
            tmp.buses.reserve(seen.size());
            for (const std::string& s : seen) tmp.buses.push_back(Bus(s, "", ""));
            b.id = NewBusId(tmp);
        }
        seen.insert(b.id);
    }
    // 親が無い・自分・めぐる: 全体へ。
    std::unordered_map<std::string, std::string> parentOf;
    for (const MixerBus& b : mixer.buses) parentOf[b.id] = b.parent;
    for (size_t i = 1; i < mixer.buses.size(); ++i) {
        MixerBus& b = mixer.buses[i];
        if (b.parent.empty() || !parentOf.contains(b.parent) || b.parent == b.id) {
            b.parent = std::string(kMasterBusId);
            parentOf[b.id] = b.parent;
            continue;
        }
        std::string at = b.parent;
        bool loops = false;
        for (size_t steps = 0; at != kMasterBusId; ++steps) {
            if (at == b.id || steps > mixer.buses.size() || !parentOf.contains(at)) {
                loops = true;
                break;
            }
            at = parentOf[at];
        }
        if (loops) {
            b.parent = std::string(kMasterBusId);
            parentOf[b.id] = b.parent;
        }
    }
}

std::optional<Mixer> ReadMixer(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kMixerKind) {
        if (error) *error = "ミキサーのファイルではありません";
        return std::nullopt;
    }
    MixerFile file;
    reflect::Unknowns u;
    reflect::Load(file, *v, &u);
    if (unknowns) *unknowns = std::move(u);
    RepairMixer(file.mixer);
    return std::move(file.mixer);
}

std::string WriteMixer(const Mixer& mixer, const reflect::Unknowns* unknowns) {
    MixerFile file;
    file.kind = kMixerKind;
    file.mixer = mixer;
    return json::Write(reflect::Save(file, unknowns));
}

float DbToGain(float db) {
    if (!(db > -80.f)) return 0.f;
    return std::pow(10.f, db / 20.f);
}

float GainToDb(float gain) {
    if (!(gain > 0.0001f)) return -80.f;
    return std::max(-80.f, 20.f * std::log10(gain));
}

}  // namespace rm::audio
