#include "rm_engine/audio/editor/MixerEdit.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <iterator>
#include <utility>

namespace rm::audio {

namespace {

// 親 `parent` の子を、深さ `depth` で列に足す (その子も続けて)。`placed` は列に入れたバス。
void PlaceChildren(const Mixer& mixer, std::string_view parent, int depth, std::vector<bool>& placed, std::vector<BusColumn>& out) {
    if (depth > static_cast<int>(mixer.buses.size())) return;  // (めぐる木を直していないとき)
    for (size_t i = 0; i < mixer.buses.size(); ++i) {
        if (placed[i] || mixer.buses[i].parent != parent) continue;
        placed[i] = true;
        out.push_back({i, depth});
        PlaceChildren(mixer, mixer.buses[i].id, depth + 1, placed, out);
    }
}

MixerBus* FindBusMut(Mixer& mixer, std::string_view id) {
    for (MixerBus& b : mixer.buses) {
        if (b.id == id) return &b;
    }
    return nullptr;
}

// フェーダーの表: dB とつまみの位置 (上ほど大きい。どちらも増えるだけ)。
struct FaderPoint {
    float db, position;
};
constexpr FaderPoint kFader[] = {
    {-80.f, 0.f}, {-60.f, 0.06f}, {-40.f, 0.17f}, {-30.f, 0.27f}, {-20.f, 0.40f}, {-10.f, 0.58f},
    {-5.f, 0.68f}, {0.f, 0.78f},   {6.f, 0.89f},   {12.f, 1.f},
};
constexpr float kTicks[] = {12.f, 6.f, 0.f, -10.f, -20.f, -40.f, -60.f, -80.f};

bool UseLog(const EffectParam& p) { return p.logScale && p.min > 0 && p.max > p.min; }

}  // namespace

std::vector<BusColumn> BusColumns(const Mixer& mixer) {
    std::vector<BusColumn> out;
    std::vector<bool> placed(mixer.buses.size(), false);
    for (size_t i = 0; i < mixer.buses.size(); ++i) {
        if (placed[i] || !mixer.buses[i].parent.empty()) continue;  // 一番上 (全体)
        placed[i] = true;
        out.push_back({i, 0});
        PlaceChildren(mixer, mixer.buses[i].id, 1, placed, out);
    }
    for (size_t i = 0; i < mixer.buses.size(); ++i) {
        if (!placed[i]) out.push_back({i, 1});
    }
    return out;
}

bool IsBusUnder(const Mixer& mixer, std::string_view id, std::string_view ancestor) {
    std::string_view at = id;
    for (size_t steps = 0; steps <= mixer.buses.size(); ++steps) {
        if (at == ancestor) return true;
        const MixerBus* b = FindBus(mixer, at);
        if (!b || b->parent.empty()) return false;
        at = b->parent;
    }
    return false;
}

std::vector<std::string> ParentCandidates(const Mixer& mixer, std::string_view id) {
    std::vector<std::string> out;
    const MixerBus* self = FindBus(mixer, id);
    if (!self || self->id == kMasterBusId) return out;
    for (const BusColumn& col : BusColumns(mixer)) {
        const MixerBus& b = mixer.buses[col.index];
        if (!IsBusUnder(mixer, b.id, id)) out.push_back(b.id);
    }
    return out;
}

std::string AddBus(Mixer& mixer, std::string_view parent, std::string name) {
    MixerBus b;
    b.id = NewBusId(mixer);
    b.name = std::move(name);
    b.parent = FindBus(mixer, parent) ? std::string(parent) : std::string(kMasterBusId);
    mixer.buses.push_back(std::move(b));
    return mixer.buses.back().id;
}

bool SetBusParent(Mixer& mixer, std::string_view id, std::string_view parent) {
    MixerBus* b = FindBusMut(mixer, id);
    if (!b || b->id == kMasterBusId || !FindBus(mixer, parent) || IsBusUnder(mixer, parent, id)) return false;
    if (b->parent == parent) return false;
    b->parent = std::string(parent);
    return true;
}

bool RemoveBus(Mixer& mixer, std::string_view id) {
    if (id == kMasterBusId) return false;
    const auto it = std::find_if(mixer.buses.begin(), mixer.buses.end(), [&](const MixerBus& b) { return b.id == id; });
    if (it == mixer.buses.end()) return false;
    const std::string gone = it->id;
    const std::string parent = it->parent.empty() ? std::string(kMasterBusId) : it->parent;
    mixer.buses.erase(it);
    for (MixerBus& b : mixer.buses) {
        if (b.parent == gone) b.parent = parent;
        for (EffectSlot& s : b.effects) {
            for (EffectValue& v : s.values) {
                if (v.text == gone) v.text.clear();
            }
        }
    }
    SnapshotsBusRemoved(mixer, gone);
    return true;
}

std::string UniqueBusName(const Mixer& mixer, std::string_view base) {
    auto used = [&](std::string_view name) {
        return std::any_of(mixer.buses.begin(), mixer.buses.end(), [&](const MixerBus& b) { return b.name == name; });
    };
    if (!used(base)) return std::string(base);
    for (int n = 2;; ++n) {
        std::string name = std::format("{} {}", base, n);
        if (!used(name)) return name;
    }
}

float FaderPosition(float db) {
    if (!(db > kFader[0].db)) return 0.f;
    for (size_t i = 1; i < std::size(kFader); ++i) {
        const FaderPoint a = kFader[i - 1], b = kFader[i];
        if (db <= b.db) return a.position + (db - a.db) / (b.db - a.db) * (b.position - a.position);
    }
    return 1.f;
}

float FaderDb(float position) {
    if (!(position > 0.f)) return kFaderMinDb;
    float db = kFaderMaxDb;
    for (size_t i = 1; i < std::size(kFader); ++i) {
        const FaderPoint a = kFader[i - 1], b = kFader[i];
        if (position <= b.position) {
            db = a.db + (position - a.position) / (b.position - a.position) * (b.db - a.db);
            break;
        }
    }
    db = std::round(db * 10.f) / 10.f;
    return std::clamp(db == 0.f ? 0.f : db, kFaderMinDb, kFaderMaxDb);  // (-0.0 を 0 に)
}

std::span<const float> FaderTicks() { return kTicks; }

void StepMeter(MeterState& m, float peakDb, float dt) {
    const float now = std::isfinite(peakDb) ? std::clamp(peakDb, kFaderMinDb, kFaderMaxDb) : kFaderMinDb;
    const float fall = kMeterFallDbPerSecond * std::max(0.f, dt);
    m.peakDb = now >= m.peakDb ? now : std::max(now, m.peakDb - fall);
    if (now >= m.holdDb) {
        m.holdDb = now;
        m.holdLeft = kMeterHoldSeconds;
    } else if (m.holdLeft > 0) {
        m.holdLeft = std::max(0.f, m.holdLeft - std::max(0.f, dt));
    } else {
        m.holdDb = std::max(m.peakDb, m.holdDb - fall);
    }
}

float ClampParam(const EffectParam& p, float value) {
    const float lo = std::min(p.min, p.max), hi = std::max(p.min, p.max);
    float v = std::isfinite(value) ? std::clamp(value, lo, hi) : p.initial;
    if (p.type == EffectParamType::Choice || p.type == EffectParamType::Toggle) return std::round(v);
    if (p.step > 0) v = std::clamp(lo + std::round((v - lo) / p.step) * p.step, lo, hi);
    return v;
}

float EffectValueOf(const EffectSlot& slot, const EffectParam& param) {
    for (const EffectValue& v : slot.values) {
        if (v.name == param.name) return ClampParam(param, v.value);
    }
    return param.initial;
}

std::string EffectTextOf(const EffectSlot& slot, const EffectParam& param) {
    for (const EffectValue& v : slot.values) {
        if (v.name == param.name) return v.text;
    }
    return {};
}

namespace {
EffectValue& ValueSlot(EffectSlot& slot, const EffectParam& param) {
    for (EffectValue& v : slot.values) {
        if (v.name == param.name) return v;
    }
    EffectValue v;
    v.name = std::string(param.name);
    v.value = param.initial;
    slot.values.push_back(std::move(v));
    return slot.values.back();
}
}  // namespace

void SetEffectValue(EffectSlot& slot, const EffectParam& param, float value) { ValueSlot(slot, param).value = ClampParam(param, value); }

void SetEffectText(EffectSlot& slot, const EffectParam& param, std::string text) { ValueSlot(slot, param).text = std::move(text); }

float ParamPosition(const EffectParam& p, float value) {
    const float v = ClampParam(p, value);
    if (!(p.max > p.min)) return 0.f;
    if (UseLog(p)) return std::clamp(std::log(v / p.min) / std::log(p.max / p.min), 0.f, 1.f);
    return std::clamp((v - p.min) / (p.max - p.min), 0.f, 1.f);
}

float ParamFromPosition(const EffectParam& p, float position) {
    const float t = std::isfinite(position) ? std::clamp(position, 0.f, 1.f) : 0.f;
    if (!(p.max > p.min)) return ClampParam(p, p.min);
    if (UseLog(p)) return ClampParam(p, p.min * std::pow(p.max / p.min, t));
    return ClampParam(p, p.min + t * (p.max - p.min));
}

EffectSlot NewEffectSlot(const EffectKind& kind) {
    EffectSlot s;
    s.kind = std::string(kind.id);
    s.enabled = true;
    return s;
}

bool MoveEffect(MixerBus& bus, size_t i, int by) {
    if (i >= bus.effects.size() || by == 0) return false;
    if (by < 0 && i == 0) return false;
    const size_t j = by < 0 ? i - 1 : i + 1;
    if (j >= bus.effects.size()) return false;
    std::swap(bus.effects[i], bus.effects[j]);
    return true;
}

std::vector<EffectMenuGroup> GroupEffects(std::span<const EffectKind* const> kinds) {
    std::vector<EffectMenuGroup> out;
    EffectMenuGroup other;
    for (const EffectKind* k : kinds) {
        if (!k) continue;
        if (!k->folder || !*k->folder) {
            other.kinds.push_back(k);
            continue;
        }
        const std::wstring_view folder = k->folder;
        auto it = std::find_if(out.begin(), out.end(), [&](const EffectMenuGroup& g) { return g.folder && folder == g.folder; });
        if (it == out.end()) {
            out.push_back({k->folder, {}});
            it = std::prev(out.end());
        }
        it->kinds.push_back(k);
    }
    if (!other.kinds.empty()) out.push_back(std::move(other));
    return out;
}

bool RemoveEffect(Mixer& mixer, std::string_view bus, size_t i) {
    MixerBus* b = FindBusMut(mixer, bus);
    if (!b || i >= b->effects.size()) return false;
    b->effects.erase(b->effects.begin() + static_cast<std::ptrdiff_t>(i));
    SnapshotsEffectRemoved(mixer, bus, static_cast<int>(i));
    return true;
}

bool MoveEffectIn(Mixer& mixer, std::string_view bus, size_t i, int by) {
    MixerBus* b = FindBusMut(mixer, bus);
    if (!b || !MoveEffect(*b, i, by)) return false;
    const size_t j = by < 0 ? i - 1 : i + 1;
    SnapshotsEffectsSwapped(mixer, bus, static_cast<int>(i), static_cast<int>(j));
    return true;
}

// --- スナップショット ---------------------------------------------------------------------------

MixerSnapshot* FindSnapshotMut(Mixer& mixer, std::string_view id) {
    if (id.empty()) return nullptr;
    for (MixerSnapshot& s : mixer.snapshots) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

std::string UniqueSnapshotName(const Mixer& mixer, std::string_view base) {
    auto used = [&](std::string_view name) {
        return std::any_of(mixer.snapshots.begin(), mixer.snapshots.end(), [&](const MixerSnapshot& s) { return s.name == name; });
    };
    if (!used(base)) return std::string(base);
    for (int n = 2;; ++n) {
        std::string name = std::format("{} {}", base, n);
        if (!used(name)) return name;
    }
}

std::string AddSnapshot(Mixer& mixer, std::string name) {
    MixerSnapshot s;
    s.id = NewSnapshotId(mixer);
    s.name = name.empty() ? s.id : std::move(name);
    mixer.snapshots.push_back(std::move(s));
    return mixer.snapshots.back().id;
}

bool RemoveSnapshot(Mixer& mixer, std::string_view id) {
    const auto it = std::find_if(mixer.snapshots.begin(), mixer.snapshots.end(), [&](const MixerSnapshot& s) { return s.id == id; });
    if (it == mixer.snapshots.end()) return false;
    mixer.snapshots.erase(it);
    return true;
}

Mixer ComposedMixer(const Mixer& base, std::string_view snapshot, const EffectLookup* lookup) {
    if (snapshot.empty() || !FindSnapshot(base, snapshot)) return base;
    const SnapshotLayer layer{std::string(snapshot), 1.f};
    return ApplySnapshots(base, std::span<const SnapshotLayer>(&layer, 1), lookup);
}

void RecordSnapshotValue(MixerSnapshot& snapshot, std::string_view bus, SnapshotTarget target, float value, int slot, std::string_view kind,
                         std::string_view name) {
    const bool ofBus = target == SnapshotTarget::Volume || target == SnapshotTarget::Mute;
    if (const SnapshotValue* found = FindSnapshotValue(snapshot, bus, target, slot, name)) {
        SnapshotValue& v = snapshot.values[static_cast<size_t>(found - snapshot.values.data())];
        v.value = value;
        if (!ofBus) v.kind = std::string(kind);
        return;
    }
    SnapshotValue v;
    v.bus = std::string(bus);
    v.target = target;
    v.value = value;
    if (!ofBus) {
        v.slot = slot;
        v.kind = std::string(kind);
        if (target == SnapshotTarget::EffectValue) v.name = std::string(name);
    }
    snapshot.values.push_back(std::move(v));
}

bool ForgetSnapshotValue(MixerSnapshot& snapshot, std::string_view bus, SnapshotTarget target, int slot, std::string_view name) {
    const SnapshotValue* found = FindSnapshotValue(snapshot, bus, target, slot, name);
    if (!found) return false;
    snapshot.values.erase(snapshot.values.begin() + (found - snapshot.values.data()));
    return true;
}

namespace {
bool OfSlot(const SnapshotValue& v) { return v.target == SnapshotTarget::EffectEnabled || v.target == SnapshotTarget::EffectValue; }
}  // namespace

size_t ForgetSnapshotSlot(MixerSnapshot& snapshot, std::string_view bus, int slot) {
    return static_cast<size_t>(
        std::erase_if(snapshot.values, [&](const SnapshotValue& v) { return v.bus == bus && OfSlot(v) && v.slot == slot; }));
}

void SnapshotsEffectRemoved(Mixer& mixer, std::string_view bus, int index) {
    for (MixerSnapshot& s : mixer.snapshots) {
        ForgetSnapshotSlot(s, bus, index);
        for (SnapshotValue& v : s.values) {
            if (v.bus == bus && OfSlot(v) && v.slot > index) --v.slot;
        }
    }
}

void SnapshotsEffectsSwapped(Mixer& mixer, std::string_view bus, int a, int b) {
    if (a == b) return;
    for (MixerSnapshot& s : mixer.snapshots) {
        for (SnapshotValue& v : s.values) {
            if (v.bus != bus || !OfSlot(v)) continue;
            if (v.slot == a) {
                v.slot = b;
            } else if (v.slot == b) {
                v.slot = a;
            }
        }
    }
}

void SnapshotsBusRemoved(Mixer& mixer, std::string_view bus) {
    for (MixerSnapshot& s : mixer.snapshots) std::erase_if(s.values, [&](const SnapshotValue& v) { return v.bus == bus; });
}

}  // namespace rm::audio
