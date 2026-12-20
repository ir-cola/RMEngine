#include "base/Profiler.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <functional>
#include <map>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace rm::profile {

namespace {

using Clock = std::chrono::steady_clock;

// --- 名前 ----------------------------------------------------------------------------------------
struct Names {
    std::mutex mutex;
    std::vector<std::pair<std::string, Category>> list{{std::string(), Category::Inherit}};  // 0: 無し
    std::unordered_map<std::string, uint32_t> ids;
};
Names& TheNames() {
    static Names names;
    return names;
}

// --- 記録 (記録するスレッドだけが触る) -----------------------------------------------------------
struct Recorder {
    std::deque<Frame> history;
    Frame current;
    bool open = false;          // current を記録している
    Clock::time_point start{};  // current の始まり
    std::vector<int32_t> stack;  // 開いている区切り (current.samples の位置)
    uint64_t number = 0;
};
Recorder& TheRecorder() {
    static Recorder r;
    return r;
}
// 起きたこと (Note): どのスレッドからも来るので、ここに溜めて、NewFrame が閉じるフレームに移す。
struct Notes {
    std::mutex mutex;
    std::vector<Happening> pending;
};
Notes& TheNotes() {
    static Notes notes;
    return notes;
}
thread_local bool t_recorder = false;  // NewFrame を呼んだスレッド
thread_local int t_suppress = 0;

float Since(Clock::time_point from, Clock::time_point to) { return std::chrono::duration<float, std::milli>(to - from).count(); }

}  // namespace

uint32_t Intern(std::string_view name, Category category) {
    Names& n = TheNames();
    const std::lock_guard lock(n.mutex);
    if (const auto it = n.ids.find(std::string(name)); it != n.ids.end()) return it->second;
    const uint32_t id = static_cast<uint32_t>(n.list.size());
    n.list.emplace_back(std::string(name), category);
    n.ids.emplace(std::string(name), id);
    return id;
}

std::string NameOf(uint32_t name) {
    Names& n = TheNames();
    const std::lock_guard lock(n.mutex);
    return name < n.list.size() ? n.list[name].first : std::string();
}

Category CategoryOf(uint32_t name) {
    // 名前のカテゴリーは変わらない: このスレッドで 1 度読んだら覚える (グラフは何万回も聞く)。
    thread_local std::vector<int8_t> known;
    if (name < known.size() && known[name] >= 0) return static_cast<Category>(known[name]);
    Names& n = TheNames();
    const std::lock_guard lock(n.mutex);
    if (name >= n.list.size()) return Category::Inherit;
    if (known.size() < n.list.size()) known.resize(n.list.size(), -1);
    known[name] = static_cast<int8_t>(n.list[name].second);
    return n.list[name].second;
}

void SetRecording(bool on) {
    if (Recording() == on) return;
    g_recording.store(on, std::memory_order_relaxed);
    if (!on) {
        TheRecorder().open = false;  // (途中のフレームは捨てる)
        TheRecorder().stack.clear();
    }
}

void Clear() {
    Recorder& r = TheRecorder();
    r.history.clear();
    r.open = false;
    r.stack.clear();
    Notes& n = TheNotes();
    const std::lock_guard lock(n.mutex);
    n.pending.clear();
}

uint64_t NewFrame() {
    if (!Recording()) return 0;
    t_recorder = true;
    Recorder& r = TheRecorder();
    const Clock::time_point now = Clock::now();
    {
        Notes& n = TheNotes();
        const std::lock_guard lock(n.mutex);
        if (r.open) {
            r.current.notes = std::move(n.pending);
            std::sort(r.current.notes.begin(), r.current.notes.end(), [](const Happening& a, const Happening& b) { return a.name < b.name; });
        }
        n.pending.clear();
    }
    if (r.open && !r.current.samples.empty()) {
        // (閉じていない区切りはここまで)
        for (const int32_t i : r.stack) r.current.samples[static_cast<size_t>(i)].ms = Since(r.start, now) - r.current.samples[static_cast<size_t>(i)].start;
        r.current.intervalMs = Since(r.start, now);
        r.history.push_back(std::move(r.current));
        while (r.history.size() > kHistory) r.history.pop_front();
    }
    r.current = Frame{};
    r.current.number = ++r.number;
    r.current.samples.reserve(256);
    r.stack.clear();
    r.start = now;
    r.open = true;
    return r.number;
}

const std::deque<Frame>& History() { return TheRecorder().history; }

void Note(uint32_t name, float amount) {
    if (!Recording() || name == 0) return;
    Notes& n = TheNotes();
    const std::lock_guard lock(n.mutex);
    for (Happening& h : n.pending) {
        if (h.name != name) continue;
        h.amount += amount;
        ++h.count;
        return;
    }
    n.pending.push_back({name, amount, 1});
}

void AttachGpu(uint64_t frame, float totalMs, std::vector<GpuSample> samples) {
    Recorder& r = TheRecorder();
    for (auto it = r.history.rbegin(); it != r.history.rend(); ++it) {
        if (it->number != frame) continue;
        it->gpuMs = totalMs;
        it->gpu = std::move(samples);
        return;
    }
    if (r.open && r.current.number == frame) {
        r.current.gpuMs = totalMs;
        r.current.gpu = std::move(samples);
    }
}

// 番号 (token): 上の 32 ビットがフレームの番号の下、下の 32 ビットが samples の位置 + 1。
uint64_t Begin(uint32_t name) {
    if (!t_recorder || t_suppress > 0) return 0;
    Recorder& r = TheRecorder();
    if (!r.open) return 0;
    if (r.current.samples.size() >= kMaxSamples) {
        r.current.truncated = true;
        return 0;
    }
    const int32_t index = static_cast<int32_t>(r.current.samples.size());
    Sample s;
    s.name = name;
    s.parent = r.stack.empty() ? -1 : r.stack.back();
    s.start = Since(r.start, Clock::now());
    r.current.samples.push_back(s);
    r.stack.push_back(index);
    return (r.current.number << 32) | static_cast<uint32_t>(index + 1);
}

void End(uint64_t token) {
    const Clock::time_point now = Clock::now();
    if (!t_recorder || token == 0) return;
    Recorder& r = TheRecorder();
    if (!r.open || (token >> 32) != (r.current.number & 0xFFFFFFFFull)) return;  // (前のフレームの区切り)
    const int32_t index = static_cast<int32_t>(token & 0xFFFFFFFFull) - 1;
    while (!r.stack.empty()) {
        const int32_t top = r.stack.back();
        r.stack.pop_back();
        Sample& s = r.current.samples[static_cast<size_t>(top)];
        s.ms = Since(r.start, now) - s.start;
        if (top == index) break;
    }
}

Suppress::Suppress() { ++t_suppress; }
Suppress::~Suppress() { --t_suppress; }

Tree BuildTree(const Frame& frame) {
    const Frame* one = &frame;
    return BuildTree(std::span<const Frame* const>(&one, 1));
}

Tree BuildTree(std::span<const Frame* const> frames) {
    Tree tree;
    std::map<std::pair<int, uint32_t>, int> found;  // (親の節, 名前) → 節
    std::vector<int> nodeOf;
    for (const Frame* frame : frames) {
        if (!frame) continue;
        nodeOf.assign(frame->samples.size(), -1);
        for (size_t i = 0; i < frame->samples.size(); ++i) {
            const Sample& s = frame->samples[i];
            const int parent = s.parent >= 0 && static_cast<size_t>(s.parent) < i ? nodeOf[static_cast<size_t>(s.parent)] : -1;
            auto [it, added] = found.try_emplace({parent, s.name}, static_cast<int>(tree.nodes.size()));
            if (added) {
                Node n;
                n.name = s.name;
                n.parent = parent;
                n.depth = parent < 0 ? 0 : tree.nodes[static_cast<size_t>(parent)].depth + 1;
                tree.nodes.push_back(std::move(n));
                if (parent < 0) {
                    tree.roots.push_back(it->second);
                } else {
                    tree.nodes[static_cast<size_t>(parent)].children.push_back(it->second);
                }
            }
            Node& n = tree.nodes[static_cast<size_t>(it->second)];
            n.ms += s.ms;
            n.selfMs += s.ms;
            ++n.calls;
            if (parent >= 0) tree.nodes[static_cast<size_t>(parent)].selfMs -= s.ms;
            nodeOf[i] = it->second;
        }
    }
    if (frames.size() > 1) {
        const float each = 1.f / static_cast<float>(frames.size());
        for (Node& n : tree.nodes) {
            n.ms *= each;
            n.selfMs *= each;
            n.calls = std::max(1, static_cast<int>(static_cast<float>(n.calls) * each + 0.5f));
        }
    }
    auto byTime = [&](int a, int b) { return tree.nodes[static_cast<size_t>(a)].ms > tree.nodes[static_cast<size_t>(b)].ms; };
    std::stable_sort(tree.roots.begin(), tree.roots.end(), byTime);
    for (Node& n : tree.nodes) {
        n.selfMs = std::max(0.f, n.selfMs);
        std::stable_sort(n.children.begin(), n.children.end(), byTime);
    }
    return tree;
}

ByCategory Categories(const Frame& frame) {
    ByCategory out;
    std::vector<float> self(frame.samples.size(), 0);
    std::vector<Category> kind(frame.samples.size(), Category::Editor);
    for (size_t i = 0; i < frame.samples.size(); ++i) {
        const Sample& s = frame.samples[i];
        const bool child = s.parent >= 0 && static_cast<size_t>(s.parent) < i;
        Category c = CategoryOf(s.name);
        if (c == Category::Inherit) c = child ? kind[static_cast<size_t>(s.parent)] : Category::Editor;
        kind[i] = c;
        self[i] += s.ms;
        if (child) self[static_cast<size_t>(s.parent)] -= s.ms;
    }
    for (size_t i = 0; i < frame.samples.size(); ++i) out.ms[static_cast<size_t>(kind[i])] += std::max(0.f, self[i]);
    return out;
}

std::vector<int> Depths(const Frame& frame) {
    std::vector<int> out(frame.samples.size(), 0);
    for (size_t i = 0; i < frame.samples.size(); ++i) {
        const int32_t p = frame.samples[i].parent;
        if (p >= 0 && static_cast<size_t>(p) < i) out[i] = out[static_cast<size_t>(p)] + 1;
    }
    return out;
}

std::vector<std::string> ReportTree(const Tree& tree, std::string_view head) {
    std::vector<std::string> out;
    std::function<void(int)> line = [&](int i) {
        const Node& n = tree.nodes[static_cast<size_t>(i)];
        if (n.ms < 0.05f || n.depth > 6) return;
        out.push_back(std::format("{}{}{}  {:.2f} ms (自分 {:.2f} ms、{} 回)", head, std::string(static_cast<size_t>(n.depth) * 2, ' '), NameOf(n.name), n.ms, n.selfMs,
                                  n.calls));
        for (const int ch : n.children) line(ch);
    };
    for (const int r : tree.roots) line(r);
    return out;
}

std::vector<std::string> ReportHead(std::span<const Frame* const> frames, int frameCount, double wallMs) {
    std::vector<float> intervals;
    float gpu = 0, gpuMost = 0;
    int gpuCount = 0;
    for (const Frame* f : frames) {
        intervals.push_back(f->intervalMs);
        if (f->gpuMs >= 0) gpu += f->gpuMs, ++gpuCount, gpuMost = std::max(gpuMost, f->gpuMs);
    }
    std::sort(intervals.begin(), intervals.end());
    const auto at = [&](double q) {
        return intervals.empty() ? 0.f : intervals[std::min(intervals.size() - 1, static_cast<size_t>(q * static_cast<double>(intervals.size())))];
    };
    const auto slow = std::count_if(intervals.begin(), intervals.end(), [&](float ms) { return ms > static_cast<float>(wallMs) * 1.5f; });
    return {std::format("{} コマ、1 コマ {:.2f} ms ({:.0f} fps)、GPU {:.2f} ms、記録したコマ {}", frameCount, wallMs, 1000.0 / std::max(wallMs, 0.001),
                        gpuCount ? gpu / static_cast<float>(gpuCount) : -1.f, frames.size()),
            std::format("コマの間 中央 {:.2f} ms・99% {:.2f} ms・一番長い {:.2f} ms・平均の 1.5 倍を超えたコマ {}・GPU の一番長い {:.2f} ms", at(0.5), at(0.99),
                        intervals.empty() ? 0.f : intervals.back(), slow, gpuMost)};
}

std::vector<std::string> ReportBody(std::span<const Frame* const> frames) {
    std::vector<std::string> out;
    std::map<uint32_t, float> gpuParts;
    int gpuCount = 0;
    for (const Frame* f : frames) {
        if (f->gpuMs < 0) continue;
        ++gpuCount;
        for (const GpuSample& g : f->gpu) gpuParts[g.name] += g.ms;
    }
    for (const auto& [name, ms] : gpuParts) out.push_back(std::format("GPU  {}  {:.2f} ms", NameOf(name), gpuCount ? ms / static_cast<float>(gpuCount) : 0.f));
    for (std::string& line : ReportTree(BuildTree(frames), "")) out.push_back(std::move(line));
    // 起きたこと (Note): コマあたりの量と、起きたコマの数。
    {
        std::map<uint32_t, std::pair<float, int>> all;  // 名前 → (量の合計, 起きたコマの数)
        for (const Frame* f : frames) {
            for (const Happening& h : f->notes) {
                auto& [amount, seen] = all[h.name];
                amount += h.amount;
                ++seen;
            }
        }
        for (const auto& [name, v] : all) {
            out.push_back(std::format("起きたこと  {}  コマあたり {:.2f}・起きたコマ {} / {}", NameOf(name), v.first / static_cast<float>(std::max<size_t>(frames.size(), 1)),
                                      v.second, frames.size()));
        }
    }
    // 一番長いコマ (ときどき長くなるコマ: カクつき) の内訳。
    const Frame* longest = nullptr;
    for (const Frame* f : frames) {
        if (!longest || f->intervalMs > longest->intervalMs) longest = f;
    }
    if (longest) {
        out.push_back(std::format("一番長いコマ {:.1f} ms (GPU {:.2f} ms) の内訳:", longest->intervalMs, longest->gpuMs));
        for (std::string& line : ReportTree(BuildTree(*longest), "長い ")) out.push_back(std::move(line));
    }
    // 長いコマごと: どこで長くなったか (一番上の区切りと、その下の 0.5 ms 以上の物)・区切りの外の時間・その前後のコマ・起きたこと。
    for (const size_t i : SlowFrames(frames, 8)) {
        const Frame& f = *frames[i];
        const auto neighbor = [&](size_t at) { return at < frames.size() ? std::format("{:.1f}", frames[at]->intervalMs) : std::string("-"); };
        out.push_back(std::format("長いコマ {} 番目 {:.1f} ms (GPU {:.2f} ms・区切りの外 {:.2f} ms・前 {} ms・次 {} ms)", i, f.intervalMs, f.gpuMs, Unrecorded(f),
                                  i > 0 ? neighbor(i - 1) : std::string("-"), neighbor(i + 1)));
        const Tree tree = BuildTree(f);
        std::function<void(int)> line = [&](int n) {
            const Node& node = tree.nodes[static_cast<size_t>(n)];
            if (node.depth > 0 && node.ms < 0.5f) return;
            if (node.depth > 4) return;
            out.push_back(std::format("長いコマ {}   {}{}  {:.2f} ms (自分 {:.2f} ms)", i, std::string(static_cast<size_t>(node.depth) * 2, ' '), NameOf(node.name), node.ms,
                                      node.selfMs));
            for (const int ch : node.children) line(ch);
        };
        for (const int r : tree.roots) line(r);
        for (const Happening& h : f.notes) out.push_back(std::format("長いコマ {}   起きたこと {} {:.2f} ({} 回)", i, NameOf(h.name), h.amount, h.count));
        for (const GpuSample& g : f.gpu) {
            if (g.ms >= 0.5f) out.push_back(std::format("長いコマ {}   GPU {} {:.2f} ms", i, NameOf(g.name), g.ms));
        }
    }
    return out;
}

std::vector<size_t> SlowFrames(std::span<const Frame* const> frames, size_t most) {
    std::vector<float> intervals;
    for (const Frame* f : frames) intervals.push_back(f->intervalMs);
    if (intervals.empty()) return {};
    std::sort(intervals.begin(), intervals.end());
    const float median = intervals[intervals.size() / 2];
    const float limit = std::max(median * 1.5f, median + 3.f);
    std::vector<size_t> out;
    for (size_t i = 0; i < frames.size(); ++i) {
        if (frames[i]->intervalMs > limit) out.push_back(i);
    }
    std::stable_sort(out.begin(), out.end(), [&](size_t a, size_t b) { return frames[a]->intervalMs > frames[b]->intervalMs; });
    if (out.size() > most) out.resize(most);
    std::sort(out.begin(), out.end());
    return out;
}

float Unrecorded(const Frame& frame) {
    float inside = 0;
    for (const Sample& s : frame.samples) {
        if (s.parent < 0) inside += s.ms;
    }
    return std::max(0.f, frame.intervalMs - inside);
}

}  // namespace rm::profile
