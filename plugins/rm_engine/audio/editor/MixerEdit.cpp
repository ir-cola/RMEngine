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

}  // namespace rm::audio
