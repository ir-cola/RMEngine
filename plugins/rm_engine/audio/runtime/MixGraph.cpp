#include "rm_engine/audio/runtime/MixGraph.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace rm::audio {

namespace {

constexpr double kMeterSeconds = 0.3;  // メーターのピークが下がる速さ・RMS の平均の長さ

// 効果の 1 つの欄の、計算に渡す値 (保存した値。無い: 初期値。バスの欄: そのバスの番号、無い: -1)。
float ValueOf(const EffectParam& p, const EffectSlot& slot, const MixGraph& graph) {
    const EffectValue* v = nullptr;
    for (const EffectValue& e : slot.values) {
        if (e.name == p.name) {
            v = &e;
            break;
        }
    }
    switch (p.type) {
        case EffectParamType::Bus: return v ? static_cast<float>(graph.Find(v->text)) : -1.f;
        case EffectParamType::Toggle: return v ? (v->value >= 0.5f ? 1.f : 0.f) : p.initial;
        case EffectParamType::Choice: {
            const float last = p.choices.empty() ? 0.f : static_cast<float>(p.choices.size() - 1);
            return v ? std::clamp(std::round(v->value), 0.f, last) : p.initial;
        }
        case EffectParamType::Number:
        default: {
            if (!v || !std::isfinite(v->value)) return p.initial;
            return p.min <= p.max ? std::clamp(v->value, p.min, p.max) : v->value;
        }
    }
}

// 効果に渡す EffectContext: ほかのバスの直前のブロックのピーク。
struct GraphContext final : EffectContext {
    explicit GraphContext(const MixGraph& g) : graph(g) {}
    float BusLevel(int bus) const override { return graph.BlockPeak(bus); }
    const MixGraph& graph;
};

}  // namespace

struct MixGraph::Slot {
    const EffectKind* kind = nullptr;  // null: 知らない種類 (音はそのまま通る)
    std::unique_ptr<Effect> fx;
    std::vector<std::atomic<float>> values;  // 種類の欄の順 (ゲームのスレッドが書く)
    std::vector<float> scratch;              // 音のスレッドが Set に渡す写し (作ったときに取る)
    std::atomic<bool> enabled{true};
    std::atomic<uint32_t> version{0};  // 値を書いたら増やす
    uint32_t seen = 0;                 // 音のスレッド: Set に渡した版
    bool wasOn = true;                 // 音のスレッド: 前のブロックで使った (飛ばした後に使う: Reset してから)
};

struct MixGraph::Bus {
    std::string id;
    int parent = -1;
    int depth = 0;
    std::vector<std::unique_ptr<Slot>> slots;
    std::atomic<float> gain{1};     // 目標の倍率 (ゲームのスレッドが書く)
    float gainNow = -1;             // 音のスレッド: 今の倍率 (-1: まだ鳴らしていない)
    std::atomic<float> blockPeak{0};
    std::atomic<float> peak{0};
    std::atomic<float> meanSquare{0};
    std::vector<float> scratch;     // Render の置き場
};

std::string MixGraph::ShapeOf(const Mixer& mixer) {
    std::string s;
    for (const MixerBus& b : mixer.buses) {
        s += b.id;
        s += '\x1f';
        s += b.parent;
        for (const EffectSlot& e : b.effects) {
            s += '\x1f';
            s += e.kind;
        }
        s += '\x1e';
    }
    return s;
}

MixGraph::MixGraph(const Mixer& mixer, const EffectLookup& lookup, int sampleRate, int channels, std::vector<std::string>* unknown)
    : shape_(ShapeOf(mixer)), rate_(std::max(1, sampleRate)), channels_(std::max(1, channels)) {
    std::unordered_map<std::string_view, int> index;
    for (const MixerBus& b : mixer.buses) {
        auto bus = std::make_unique<Bus>();
        bus->id = b.id;
        index.emplace(bus->id, static_cast<int>(buses_.size()));
        buses_.push_back(std::move(bus));
    }
    // 親と深さ (RepairMixer 済み: めぐらない。それでも親が無いものは一番上へ)。
    for (size_t i = 0; i < buses_.size(); ++i) {
        if (i == 0) continue;
        const auto it = index.find(mixer.buses[i].parent);
        buses_[i]->parent = it != index.end() && it->second != static_cast<int>(i) ? it->second : 0;
    }
    for (size_t i = 0; i < buses_.size(); ++i) {
        int d = 0;
        for (int at = buses_[i]->parent; at >= 0 && d <= static_cast<int>(buses_.size()); at = buses_[static_cast<size_t>(at)]->parent) ++d;
        buses_[i]->depth = d;
        maxDepth_ = std::max(maxDepth_, d);
    }
    order_.resize(buses_.size());
    for (size_t i = 0; i < order_.size(); ++i) order_[i] = static_cast<int>(i);
    std::stable_sort(order_.begin(), order_.end(), [&](int a, int b) { return buses_[static_cast<size_t>(a)]->depth > buses_[static_cast<size_t>(b)]->depth; });
    // 効果を作る (ゲームのスレッド: メモリはここで取る)。
    for (size_t i = 0; i < buses_.size(); ++i) {
        for (const EffectSlot& e : mixer.buses[i].effects) {
            auto slot = std::make_unique<Slot>();
            slot->kind = lookup ? lookup(e.kind) : FindBuiltinEffect(e.kind);
            if (slot->kind && slot->kind->create) slot->fx = slot->kind->create();
            if (!slot->fx) {
                slot->kind = nullptr;
                if (unknown && std::find(unknown->begin(), unknown->end(), e.kind) == unknown->end()) unknown->push_back(e.kind);
            } else {
                slot->values = std::vector<std::atomic<float>>(slot->kind->params.size());
                slot->scratch.assign(slot->kind->params.size(), 0.f);
                slot->fx->Prepare(rate_, channels_);
            }
            buses_[i]->slots.push_back(std::move(slot));
        }
    }
    Update(mixer, PlayerVolumes{});
    // 初めの値は、ここで (音のスレッドが動く前に) 渡しておく。
    for (auto& bus : buses_) {
        for (auto& slot : bus->slots) {
            if (!slot->fx) continue;
            for (size_t k = 0; k < slot->scratch.size(); ++k) slot->scratch[k] = slot->values[k].load(std::memory_order_relaxed);
            slot->fx->Set(slot->scratch);
            slot->seen = slot->version.load(std::memory_order_relaxed);
        }
    }
}

MixGraph::~MixGraph() = default;

void MixGraph::Update(const Mixer& mixer, const PlayerVolumes& players) {
    const size_t n = std::min(buses_.size(), mixer.buses.size());
    for (size_t i = 0; i < n; ++i) {
        const MixerBus& b = mixer.buses[i];
        Bus& bus = *buses_[i];
        float player = 1;
        if (bus.id == kMasterBusId) player = players.master;
        if (bus.id == kMusicBusId) player = players.music;
        if (bus.id == kEffectsBusId) player = players.effects;
        player = std::isfinite(player) ? std::clamp(player, 0.f, 4.f) : 1.f;
        bus.gain.store(b.mute ? 0.f : DbToGain(b.volumeDb) * player, std::memory_order_relaxed);
        const size_t m = std::min(bus.slots.size(), b.effects.size());
        for (size_t j = 0; j < m; ++j) {
            Slot& slot = *bus.slots[j];
            const EffectSlot& e = b.effects[j];
            slot.enabled.store(e.enabled, std::memory_order_relaxed);
            if (!slot.kind) continue;
            bool changed = false;
            for (size_t k = 0; k < slot.kind->params.size(); ++k) {
                const float v = ValueOf(slot.kind->params[k], e, *this);
                if (slot.values[k].load(std::memory_order_relaxed) != v) {
                    slot.values[k].store(v, std::memory_order_relaxed);
                    changed = true;
                }
            }
            if (changed) slot.version.fetch_add(1, std::memory_order_release);
        }
    }
}

const std::string& MixGraph::Id(int bus) const {
    static const std::string kNone;
    return bus >= 0 && bus < Count() ? buses_[static_cast<size_t>(bus)]->id : kNone;
}

int MixGraph::Parent(int bus) const { return bus >= 0 && bus < Count() ? buses_[static_cast<size_t>(bus)]->parent : -1; }

int MixGraph::Depth(int bus) const { return bus >= 0 && bus < Count() ? buses_[static_cast<size_t>(bus)]->depth : 0; }

int MixGraph::Find(std::string_view id) const {
    if (id.empty()) return -1;
    for (size_t i = 0; i < buses_.size(); ++i) {
        if (buses_[i]->id == id) return static_cast<int>(i);
    }
    return -1;
}

void MixGraph::Process(int b, float* samples, int frames) {
    if (b < 0 || b >= Count() || !samples || frames <= 0) return;
    Bus& bus = *buses_[static_cast<size_t>(b)];
    const GraphContext context(*this);
    for (auto& sp : bus.slots) {
        Slot& slot = *sp;
        if (!slot.fx || !slot.enabled.load(std::memory_order_relaxed)) {
            slot.wasOn = false;  // (飛ばす: 音はそのまま)
            continue;
        }
        if (!slot.wasOn) {
            slot.fx->Reset();  // 飛ばしていた間の古い尾・記憶を消す
            slot.wasOn = true;
        }
        const uint32_t version = slot.version.load(std::memory_order_acquire);
        if (version != slot.seen) {
            for (size_t k = 0; k < slot.scratch.size(); ++k) slot.scratch[k] = slot.values[k].load(std::memory_order_relaxed);
            slot.fx->Set(slot.scratch);
            slot.seen = version;
        }
        slot.fx->Process(samples, frames, context);
    }
    // 音量 (前のブロックの値から、このブロックの間に目標へ: ぷつっとしない) とメーター。
    const float target = bus.gain.load(std::memory_order_relaxed);
    const float from = bus.gainNow < 0 ? target : bus.gainNow;
    const float step = (target - from) / static_cast<float>(frames);
    float peak = 0;
    double sum = 0;
    const int ch = channels_;
    for (int f = 0; f < frames; ++f) {
        const float g = from + step * static_cast<float>(f + 1);
        float* s = samples + static_cast<size_t>(f) * static_cast<size_t>(ch);
        for (int c = 0; c < ch; ++c) {
            const float x = s[c] * g;
            s[c] = x;
            const float a = std::fabs(x);
            if (a > peak) peak = a;
            sum += static_cast<double>(x) * x;
        }
    }
    bus.gainNow = target;
    if (!std::isfinite(peak)) peak = 0;
    const double meanSquare = std::isfinite(sum) ? sum / (static_cast<double>(frames) * ch) : 0.0;
    const float fall = static_cast<float>(std::exp(-static_cast<double>(frames) / (rate_ * kMeterSeconds)));
    bus.blockPeak.store(peak, std::memory_order_relaxed);
    bus.peak.store(std::max(peak, bus.peak.load(std::memory_order_relaxed) * fall), std::memory_order_relaxed);
    const float ms = bus.meanSquare.load(std::memory_order_relaxed);
    bus.meanSquare.store(static_cast<float>(meanSquare + (ms - meanSquare) * fall), std::memory_order_relaxed);
}

float MixGraph::Peak(int bus) const { return bus >= 0 && bus < Count() ? buses_[static_cast<size_t>(bus)]->peak.load(std::memory_order_relaxed) : 0.f; }

float MixGraph::Rms(int bus) const {
    return bus >= 0 && bus < Count() ? std::sqrt(std::max(0.f, buses_[static_cast<size_t>(bus)]->meanSquare.load(std::memory_order_relaxed))) : 0.f;
}

float MixGraph::BlockPeak(int bus) const {
    return bus >= 0 && bus < Count() ? buses_[static_cast<size_t>(bus)]->blockPeak.load(std::memory_order_relaxed) : 0.f;
}

int MixGraph::Readout(int bus, int slot, std::span<float> out) const {
    if (bus < 0 || bus >= Count() || slot < 0) return 0;
    const Bus& b = *buses_[static_cast<size_t>(bus)];
    if (slot >= static_cast<int>(b.slots.size())) return 0;
    const Slot& s = *b.slots[static_cast<size_t>(slot)];
    return s.fx ? s.fx->Readout(out) : 0;
}

std::vector<BusMeter> MixGraph::Meters() const {
    std::vector<BusMeter> out;
    out.reserve(buses_.size());
    for (int i = 0; i < Count(); ++i) out.push_back({Id(i), Peak(i), Rms(i)});
    return out;
}

std::span<float> MixGraph::Scratch(int bus, size_t frames) {
    if (bus < 0 || bus >= Count()) return {};
    std::vector<float>& s = buses_[static_cast<size_t>(bus)]->scratch;
    const size_t n = frames * static_cast<size_t>(channels_);
    if (s.size() < n) s.resize(n);
    return {s.data(), n};
}

}  // namespace rm::audio
