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
    // スナップショット: 空の id・重なった id は新しい id に (後に出たほう)。名前が空: id。
    std::unordered_set<std::string> snapSeen;
    for (MixerSnapshot& s : mixer.snapshots) {
        if (s.id.empty() || snapSeen.contains(s.id)) {
            for (int n = 1;; ++n) {
                std::string id = std::format("snapshot_{}", n);
                if (!snapSeen.contains(id) &&
                    std::none_of(mixer.snapshots.begin(), mixer.snapshots.end(), [&](const MixerSnapshot& o) { return o.id == id; })) {
                    s.id = std::move(id);
                    break;
                }
            }
        }
        snapSeen.insert(s.id);
        if (s.name.empty()) s.name = s.id;
    }
}

const MixerSnapshot* FindSnapshot(const Mixer& mixer, std::string_view idOrName) {
    if (idOrName.empty()) return nullptr;
    for (const MixerSnapshot& s : mixer.snapshots) {
        if (s.id == idOrName) return &s;
    }
    for (const MixerSnapshot& s : mixer.snapshots) {
        if (s.name == idOrName) return &s;
    }
    return nullptr;
}

std::string NewSnapshotId(const Mixer& mixer) {
    for (int n = 1;; ++n) {
        std::string id = std::format("snapshot_{}", n);
        if (std::none_of(mixer.snapshots.begin(), mixer.snapshots.end(), [&](const MixerSnapshot& s) { return s.id == id; })) return id;
    }
}

const SnapshotValue* FindSnapshotValue(const MixerSnapshot& snapshot, std::string_view bus, SnapshotTarget target, int slot, std::string_view name) {
    const bool ofBus = target == SnapshotTarget::Volume || target == SnapshotTarget::Mute;
    for (const SnapshotValue& v : snapshot.values) {
        if (v.bus != bus || v.target != target) continue;
        if (!ofBus && v.slot != slot) continue;
        if (target == SnapshotTarget::EffectValue && v.name != name) continue;
        return &v;
    }
    return nullptr;
}

Mixer ApplySnapshots(const Mixer& base, std::span<const SnapshotLayer> layers, const EffectLookup* lookup) {
    Mixer out = base;
    for (const SnapshotLayer& layer : layers) {
        if (!(layer.weight > 0)) continue;
        const float w = std::min(1.f, layer.weight);
        const MixerSnapshot* snap = FindSnapshot(base, layer.id);
        if (!snap) continue;
        for (const SnapshotValue& v : snap->values) {
            auto bus = std::find_if(out.buses.begin(), out.buses.end(), [&](const MixerBus& b) { return b.id == v.bus; });
            if (bus == out.buses.end()) continue;
            switch (v.target) {
                case SnapshotTarget::Volume: bus->volumeDb += (v.value - bus->volumeDb) * w; break;
                case SnapshotTarget::Mute:
                    if (w >= 0.5f) bus->mute = v.value >= 0.5f;
                    break;
                case SnapshotTarget::EffectEnabled:
                case SnapshotTarget::EffectValue: {
                    if (v.slot < 0 || v.slot >= static_cast<int>(bus->effects.size())) break;
                    EffectSlot& slot = bus->effects[static_cast<size_t>(v.slot)];
                    if (slot.kind != v.kind) break;
                    if (v.target == SnapshotTarget::EffectEnabled) {
                        if (w >= 0.5f) slot.enabled = v.value >= 0.5f;
                        break;
                    }
                    auto it = std::find_if(slot.values.begin(), slot.values.end(), [&](const EffectValue& e) { return e.name == v.name; });
                    if (it == slot.values.end()) {  // 欄がまだ無い (初期値のまま): 種類の初期値から混ぜる
                        const EffectKind* k = lookup && *lookup ? (*lookup)(slot.kind) : FindBuiltinEffect(slot.kind);
                        EffectValue e;
                        e.name = v.name;
                        e.value = EffectInitial(k, v.name);
                        slot.values.push_back(std::move(e));
                        it = slot.values.end() - 1;
                    }
                    it->value += (v.value - it->value) * w;
                    break;
                }
            }
        }
    }
    return out;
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
