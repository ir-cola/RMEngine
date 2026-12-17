#include "rm_engine/game_production/runtime/Replay.h"

#include "base/Utf.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <algorithm>
#include <cstdio>
#include <format>
#include <map>

namespace rm::game_production {

namespace {

// --- 入力の差分 ------------------------------------------------------------------------------------
// `from` から `to` に変わった所だけを `o` に書く ("k" キー・"p" 全パッド・"q" パッドごと・"c" つないでいるか・"t" 種類・
// "w" ホイール・"cf" 決定ボタン)。
void WriteInputDiff(json::Value& o, const InputFrame& from, const InputFrame& to) {
    json::Value keys = json::Value::MakeArray();
    for (size_t i = 0; i < to.keys.size(); ++i) {
        if (to.keys[i] == from.keys[i]) continue;
        json::Value kv = json::Value::MakeArray();
        kv.Push(static_cast<int>(i));
        kv.Push(static_cast<int>(to.keys[i]));
        keys.Push(std::move(kv));
    }
    if (!keys.Items().empty()) o.Set("k", std::move(keys));
    json::Value pad = json::Value::MakeArray();
    for (size_t i = 0; i < to.pad.size(); ++i) {
        if (to.pad[i] == from.pad[i]) continue;
        json::Value kv = json::Value::MakeArray();
        kv.Push(static_cast<int>(i));
        kv.Push(static_cast<double>(to.pad[i]));
        pad.Push(std::move(kv));
    }
    if (!pad.Items().empty()) o.Set("p", std::move(pad));
    json::Value pads = json::Value::MakeArray();
    for (size_t s = 0; s < to.pads.size(); ++s) {
        for (size_t i = 0; i < to.pads[s].size(); ++i) {
            if (to.pads[s][i] == from.pads[s][i]) continue;
            json::Value kv = json::Value::MakeArray();
            kv.Push(static_cast<int>(s));
            kv.Push(static_cast<int>(i));
            kv.Push(static_cast<double>(to.pads[s][i]));
            pads.Push(std::move(kv));
        }
    }
    if (!pads.Items().empty()) o.Set("q", std::move(pads));
    if (to.padConnected != from.padConnected) {
        json::Value a = json::Value::MakeArray();
        for (const uint8_t c : to.padConnected) a.Push(static_cast<int>(c));
        o.Set("c", std::move(a));
    }
    if (to.padKind != from.padKind) {
        json::Value a = json::Value::MakeArray();
        for (const PadKind k : to.padKind) a.Push(static_cast<int>(k));
        o.Set("t", std::move(a));
    }
    if (to.wheel != from.wheel) o.Set("w", static_cast<double>(to.wheel));
    if (to.confirm != from.confirm) o.Set("cf", static_cast<int>(to.confirm));
}

// `base` に `o` の差分を当てたもの。
InputFrame ReadInputDiff(const json::Value& o, const InputFrame& base) {
    InputFrame f = base;
    for (const json::Value& kv : o.Get("k").Items()) {
        const int64_t i = kv.Items().size() == 2 ? kv.Items()[0].AsInt(-1) : -1;
        if (i >= 0 && static_cast<size_t>(i) < f.keys.size()) f.keys[static_cast<size_t>(i)] = static_cast<uint8_t>(kv.Items()[1].AsInt(0));
    }
    for (const json::Value& kv : o.Get("p").Items()) {
        const int64_t i = kv.Items().size() == 2 ? kv.Items()[0].AsInt(-1) : -1;
        if (i >= 0 && static_cast<size_t>(i) < f.pad.size()) f.pad[static_cast<size_t>(i)] = static_cast<float>(kv.Items()[1].AsDouble(0));
    }
    for (const json::Value& kv : o.Get("q").Items()) {
        if (kv.Items().size() != 3) continue;
        const int64_t s = kv.Items()[0].AsInt(-1), i = kv.Items()[1].AsInt(-1);
        if (s < 0 || static_cast<size_t>(s) >= f.pads.size() || i < 0 || static_cast<size_t>(i) >= f.pads[0].size()) continue;
        f.pads[static_cast<size_t>(s)][static_cast<size_t>(i)] = static_cast<float>(kv.Items()[2].AsDouble(0));
    }
    if (const json::Value* c = o.Find("c"); c && c->Items().size() == f.padConnected.size()) {
        for (size_t s = 0; s < f.padConnected.size(); ++s) f.padConnected[s] = static_cast<uint8_t>(c->Items()[s].AsInt(0));
    }
    if (const json::Value* t = o.Find("t"); t && t->Items().size() == f.padKind.size()) {
        for (size_t s = 0; s < f.padKind.size(); ++s) f.padKind[s] = static_cast<PadKind>(std::clamp<int64_t>(t->Items()[s].AsInt(0), 0, 4));
    }
    if (const json::Value* w = o.Find("w")) f.wheel = static_cast<float>(w->AsDouble(0));
    if (const json::Value* cf = o.Find("cf")) f.confirm = static_cast<ConfirmButton>(cf->AsInt(0));
    return f;
}

json::Value Pair(Vec2 v) {
    json::Value a = json::Value::MakeArray();
    a.Push(static_cast<double>(v.x));
    a.Push(static_cast<double>(v.y));
    return a;
}
std::optional<Vec2> ReadPair(const json::Value* v) {
    if (!v || v->Items().size() != 2) return std::nullopt;
    return Vec2{static_cast<float>(v->Items()[0].AsDouble(0)), static_cast<float>(v->Items()[1].AsDouble(0))};
}

// 64 ビットの数は JSON の数 (double を通る読み手もある) にせず、16 進の文字で書く。
std::string Hex(uint64_t v) { return std::format("{:016x}", v); }
uint64_t FromHex(const json::Value& v) {
    const std::string s = v.AsString();
    uint64_t out = 0;
    for (const char c : s) {
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return 0;
        out = out * 16 + static_cast<uint64_t>(d);
    }
    return out;
}

uint32_t Fold(uint64_t h) { return static_cast<uint32_t>(h ^ (h >> 32)); }

// 物の名前 (ずれを知らせる)。
std::string NameOf(const Scene& scene, int id) {
    const SceneEntity* e = scene.Find(id);
    return e ? std::format("「{}」(id {})", e->data.name, id) : std::format("id {} (今は無い)", id);
}

}  // namespace

double ReplayFile::Seconds() const {
    double s = 0;
    for (const ReplayFrame& f : frames) s += f.dt;
    return s;
}

json::Value ReplayToJson(const ReplayFile& file) {
    json::Value doc = json::Value::MakeObject();
    doc.Set("kind", kReplayKind);
    doc.Set("format", kReplayFormat);
    doc.Set("scene", file.scene);
    doc.Set("sceneName", file.sceneName);
    doc.Set("engine", file.engine);
    doc.Set("created", file.created);
    doc.Set("seed", Hex(file.seed));
    doc.Set("start", Hex(file.start));
    doc.Set("seconds", file.Seconds());
    json::Value frames = json::Value::MakeArray();
    InputFrame prevNow;
    std::optional<Vec2> prevPointer;
    Vec2 prevScreen{1280, 720};
    std::wstring prevComposition;
    int prevCursor = 0;
    for (const ReplayFrame& f : file.frames) {
        json::Value o = json::Value::MakeObject();
        o.Set("d", f.dt);
        if (!(f.before == prevNow)) {
            json::Value b = json::Value::MakeObject();
            WriteInputDiff(b, prevNow, f.before);
            o.Set("b", std::move(b));
        }
        WriteInputDiff(o, f.before, f.now);
        if (f.pointer != prevPointer) {
            if (f.pointer) {
                o.Set("m", Pair(*f.pointer));
            } else {
                o.Set("mo", 1);
            }
        }
        if (f.lockedDelta) o.Set("l", Pair(*f.lockedDelta));
        if (!(f.screen == prevScreen)) o.Set("s", Pair(f.screen));
        if (f.pointerDown) o.Set("pd", 1);
        if (f.pointerUp) o.Set("pu", 1);
        if (!f.typed.chars.empty()) o.Set("tc", WideToUtf8(f.typed.chars));
        if (!f.typed.keys.empty()) {
            json::Value keys = json::Value::MakeArray();
            for (const ui::KeyEvent& k : f.typed.keys) {
                json::Value kv = json::Value::MakeArray();
                kv.Push(static_cast<int>(k.key));
                kv.Push((k.ctrl ? 1 : 0) | (k.shift ? 2 : 0) | (k.alt ? 4 : 0));
                keys.Push(std::move(kv));
            }
            o.Set("tk", std::move(keys));
        }
        if (!f.typed.imeResult.empty()) o.Set("tr", WideToUtf8(f.typed.imeResult));
        if (f.typed.imeComposition != prevComposition) o.Set("tm", WideToUtf8(f.typed.imeComposition));
        if (f.typed.imeCursor != prevCursor) o.Set("ti", f.typed.imeCursor);
        frames.Push(std::move(o));
        prevNow = f.now;
        prevPointer = f.pointer;
        prevScreen = f.screen;
        prevComposition = f.typed.imeComposition;
        prevCursor = f.typed.imeCursor;
    }
    doc.Set("frames", std::move(frames));
    json::Value checks = json::Value::MakeArray();
    for (const ReplayCheck& c : file.checks) {
        json::Value o = json::Value::MakeObject();
        o.Set("f", static_cast<int64_t>(c.frame));
        o.Set("h", Hex(c.total));
        json::Value each = json::Value::MakeArray();
        for (const auto& [id, h] : c.each) {
            json::Value kv = json::Value::MakeArray();
            kv.Push(id);
            kv.Push(static_cast<int64_t>(h));
            each.Push(std::move(kv));
        }
        o.Set("e", std::move(each));
        checks.Push(std::move(o));
    }
    doc.Set("checks", std::move(checks));
    json::Value loads = json::Value::MakeArray();
    for (const ReplayLoad& l : file.loads) {
        json::Value o = json::Value::MakeObject();
        o.Set("f", static_cast<int64_t>(l.frame));
        o.Set("i", l.index);
        o.Set("ok", l.ok);
        loads.Push(std::move(o));
    }
    doc.Set("loads", std::move(loads));
    return doc;
}

std::optional<ReplayFile> ReplayFromJson(const json::Value& doc, std::string* why) {
    auto fail = [&](std::string text) -> std::optional<ReplayFile> {
        if (why) *why = std::move(text);
        return std::nullopt;
    };
    if (doc.Get("kind").AsString() != kReplayKind) return fail("リプレイのファイルではありません");
    const int64_t format = doc.Get("format").AsInt(0);
    if (format < 1) return fail("リプレイのファイルの形が分かりません");
    if (format > kReplayFormat) return fail(std::format("新しい版のエンジンで記録したリプレイです (形 {})", format));
    ReplayFile file;
    file.scene = doc.Get("scene").AsString();
    file.sceneName = doc.Get("sceneName").AsString();
    file.engine = doc.Get("engine").AsString();
    file.created = doc.Get("created").AsString();
    file.seed = FromHex(doc.Get("seed"));
    file.start = FromHex(doc.Get("start"));
    InputFrame prevNow;
    std::optional<Vec2> prevPointer;
    Vec2 prevScreen{1280, 720};
    std::wstring prevComposition;
    int prevCursor = 0;
    for (const json::Value& o : doc.Get("frames").Items()) {
        ReplayFrame f;
        f.dt = std::max(0.0, o.Get("d").AsDouble(0));
        const json::Value* b = o.Find("b");
        f.before = b ? ReadInputDiff(*b, prevNow) : prevNow;
        f.now = ReadInputDiff(o, f.before);
        f.pointer = o.Find("mo") ? std::nullopt : o.Find("m") ? ReadPair(o.Find("m")) : prevPointer;
        f.lockedDelta = ReadPair(o.Find("l"));
        f.screen = ReadPair(o.Find("s")).value_or(prevScreen);
        f.pointerDown = o.Get("pd").AsInt(0) != 0;
        f.pointerUp = o.Get("pu").AsInt(0) != 0;
        f.typed.chars = Utf8ToWide(o.Get("tc").AsString());
        for (const json::Value& kv : o.Get("tk").Items()) {
            if (kv.Items().size() != 2) continue;
            const int64_t flags = kv.Items()[1].AsInt(0);
            f.typed.keys.push_back({static_cast<ui::Key>(kv.Items()[0].AsInt(0)), (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0});
        }
        f.typed.imeResult = Utf8ToWide(o.Get("tr").AsString());
        f.typed.imeComposition = o.Find("tm") ? Utf8ToWide(o.Get("tm").AsString()) : prevComposition;
        f.typed.imeCursor = o.Find("ti") ? static_cast<int>(o.Get("ti").AsInt(0)) : prevCursor;
        prevNow = f.now;
        prevPointer = f.pointer;
        prevScreen = f.screen;
        prevComposition = f.typed.imeComposition;
        prevCursor = f.typed.imeCursor;
        file.frames.push_back(std::move(f));
    }
    for (const json::Value& o : doc.Get("checks").Items()) {
        ReplayCheck c;
        c.frame = static_cast<uint64_t>(std::max<int64_t>(0, o.Get("f").AsInt(0)));
        c.total = FromHex(o.Get("h"));
        for (const json::Value& kv : o.Get("e").Items()) {
            if (kv.Items().size() != 2) continue;
            c.each.push_back({static_cast<int>(kv.Items()[0].AsInt(0)), static_cast<uint32_t>(kv.Items()[1].AsInt(0))});
        }
        file.checks.push_back(std::move(c));
    }
    for (const json::Value& o : doc.Get("loads").Items()) {
        ReplayLoad l;
        l.frame = static_cast<uint64_t>(std::max<int64_t>(0, o.Get("f").AsInt(0)));
        l.index = static_cast<int>(o.Get("i").AsInt(0));
        l.ok = o.Get("ok").AsBool(true);
        file.loads.push_back(l);
    }
    return file;
}

uint64_t HashText(std::string_view text, uint64_t seed) {
    uint64_t h = seed;
    for (const char c : text) {
        h ^= static_cast<uint8_t>(c);
        h *= 1099511628211ull;
    }
    return h;
}

WorldPrint PrintWorld(const Scene& scene, std::span<const std::string> placement) {
    WorldPrint out;
    uint64_t total = HashText("rm_engine.replay.world");
    for (const SceneEntity& e : scene.Entities()) {
        std::string text = std::format("{}|{}|{}", e.data.id, e.data.active ? 1 : 0, e.data.parent);
        for (const Component& c : e.components) {
            if (std::find(placement.begin(), placement.end(), c.type) == placement.end()) continue;
            text += '|';
            json::Value saved = Scene::SaveComponent(c);
            saved.Erase("key");  // (部品の変わらない番号は状態ではない: 前の版で録ったものと合う)
            text += json::Write(saved, false);
        }
        const uint32_t h = std::max<uint32_t>(1, Fold(HashText(text)));  // (0 は「消えた」の印)
        out.each[e.data.id] = h;
        total = HashText(std::format("{}:{};", e.data.id, h), total);
    }
    out.total = total;
    return out;
}

// --- シーンの裏読みの門 --------------------------------------------------------------------------
void ReplayLoads::StartRecording() {
    playing_ = false;
    frame_ = 0;
    events_.clear();
    used_.clear();
    seen_.clear();
}

void ReplayLoads::StartPlaying(std::vector<ReplayLoad> loads) {
    playing_ = true;
    frame_ = 0;
    events_ = std::move(loads);
    used_.assign(events_.size(), false);
    seen_.clear();
}

SceneReady ReplayLoads::Gate(size_t index, SceneReady actual) {
    if (actual == SceneReady::None || actual == SceneReady::Waiting) {
        seen_[index] = false;  // (新しい頼み: 次に読み終わったのは新しい「読み終わった」)
        return actual;
    }
    bool& seen = seen_[index];
    if (seen) return actual;
    if (!playing_) {
        events_.push_back({frame_, static_cast<int>(index), actual == SceneReady::Ready});
        seen = true;
        return actual;
    }
    // 再生: その頼みの、まだ見せていない最初の記録。そのフレームになるまでは「読んでいる」。
    for (size_t i = 0; i < events_.size(); ++i) {
        if (used_[i] || events_[i].index != static_cast<int>(index)) continue;
        if (events_[i].frame > frame_) return SceneReady::Waiting;
        used_[i] = true;
        seen = true;
        return actual;
    }
    return SceneReady::Waiting;  // (記録では読み終わらなかった: 再生でも読み終わらない)
}

SceneReady ReplayLoads::Peek(size_t index, SceneReady actual) const {
    if (actual == SceneReady::None || actual == SceneReady::Waiting || !playing_) return actual;
    if (const auto it = seen_.find(index); it != seen_.end() && it->second) return actual;
    for (size_t i = 0; i < events_.size(); ++i) {
        if (used_[i] || events_[i].index != static_cast<int>(index)) continue;
        return events_[i].frame > frame_ ? SceneReady::Waiting : actual;
    }
    return SceneReady::Waiting;
}

bool ReplayLoads::MustWait(uint64_t frame, const std::function<SceneReady(size_t)>& status) const {
    if (!playing_ || !status) return false;
    std::vector<int> looked;
    for (size_t i = 0; i < events_.size(); ++i) {
        if (used_[i]) continue;
        const ReplayLoad& e = events_[i];
        if (std::find(looked.begin(), looked.end(), e.index) != looked.end()) continue;
        looked.push_back(e.index);  // (その頼みの最初の物だけ)
        if (e.frame <= frame && status(static_cast<size_t>(e.index)) == SceneReady::Waiting) return true;
    }
    return false;
}

// --- 1 回の記録 / 再生 -------------------------------------------------------------------------------
void ReplayRun::StartRecording(ReplayFile header) {
    mode_ = ReplayMode::Record;
    file_ = std::move(header);
    file_.frames.clear();
    file_.checks.clear();
    file_.loads.clear();
    next_ = 0;
    nextCheck_ = 0;
    sinceCheck_ = 0;
    each_.clear();
    diverged_ = false;
    loads_.StartRecording();
}

void ReplayRun::StartPlaying(ReplayFile file) {
    mode_ = ReplayMode::Play;
    file_ = std::move(file);
    next_ = 0;
    nextCheck_ = 0;
    sinceCheck_ = 0;
    each_.clear();
    diverged_ = false;
    loads_.StartPlaying(file_.loads);
}

void ReplayRun::Stop() {
    mode_ = ReplayMode::Off;
    loads_.StartRecording();  // (空に)
}

ReplayFile ReplayRun::Finish() {
    ReplayFile out = std::move(file_);
    out.loads = loads_.Recorded();
    file_ = {};
    Stop();
    return out;
}

bool ReplayRun::BeginFrame(ReplayFrame& in) {
    loads_.SetFrame(next_);
    if (mode_ == ReplayMode::Record) {
        file_.frames.push_back(in);
        ++next_;
        return true;
    }
    if (mode_ == ReplayMode::Play) {
        if (next_ >= file_.frames.size()) return false;
        in = file_.frames[static_cast<size_t>(next_)];
        ++next_;
        return true;
    }
    return true;
}

void ReplayRun::NoteInput(const InputFrame& before, const InputFrame& now) {
    if (mode_ != ReplayMode::Record || file_.frames.empty()) return;
    file_.frames.back().before = before;
    file_.frames.back().now = now;
}

std::optional<std::string> ReplayRun::EndFrame(const Scene& scene, std::span<const std::string> placement) {
    if (mode_ == ReplayMode::Record) {
        if (file_.frames.empty()) return std::nullopt;
        sinceCheck_ += file_.frames.back().dt;
        if (sinceCheck_ < kReplayCheckSeconds && file_.frames.size() > 1) return std::nullopt;  // (最初のフレームはいつも)
        sinceCheck_ = 0;
        const WorldPrint p = PrintWorld(scene, std::span<const std::string>(placement));
        ReplayCheck c;
        c.frame = next_ - 1;
        c.total = p.total;
        for (const auto& [id, h] : p.each) {
            const auto it = each_.find(id);
            if (it == each_.end() || it->second != h) c.each.push_back({id, h});
        }
        for (const auto& [id, h] : each_) {
            if (!p.each.contains(id)) c.each.push_back({id, 0});
        }
        std::sort(c.each.begin(), c.each.end());
        each_ = p.each;
        file_.checks.push_back(std::move(c));
        return std::nullopt;
    }
    if (mode_ != ReplayMode::Play || nextCheck_ >= file_.checks.size()) return std::nullopt;
    const ReplayCheck& c = file_.checks[nextCheck_];
    if (c.frame != next_ - 1) return std::nullopt;
    ++nextCheck_;
    // 記録のときの物ごとのハッシュ (差分を足していく。ずれた後も続ける: 次のずれの名前のため)。
    for (const auto& [id, h] : c.each) {
        if (h == 0) {
            each_.erase(id);
        } else {
            each_[id] = h;
        }
    }
    const WorldPrint p = PrintWorld(scene, std::span<const std::string>(placement));
    if (p.total == c.total || diverged_) return std::nullopt;
    diverged_ = true;
    std::vector<std::string> names;
    size_t more = 0;
    auto add = [&](int id) {
        if (names.size() < 5) {
            names.push_back(NameOf(scene, id));
        } else {
            ++more;
        }
    };
    std::map<int, int> ids;  // (id の順に)
    for (const auto& [id, h] : each_) ids[id] = 0;
    for (const auto& [id, h] : p.each) ids[id] = 0;
    for (const auto& [id, unused] : ids) {
        const auto a = each_.find(id);
        const auto b = p.each.find(id);
        if (a == each_.end() || b == p.each.end() || a->second != b->second) add(id);
    }
    std::string list;
    for (const std::string& n : names) list += (list.empty() ? "" : "、") + n;
    if (more > 0) list += std::format(" ほか {} 個", more);
    if (list.empty()) list = "(物の並びの順)";
    return std::format("リプレイがずれました ({} フレーム目・{:.2f} 秒): 記録の時と位置か有効が違う物: {}。スクリプトが本当の時計・rm::Random 以外の乱数・"
                       "PC ごとに違うファイルを使っていないか見てください",
                       c.frame, [&] {
                           double s = 0;
                           for (size_t i = 0; i <= c.frame && i < file_.frames.size(); ++i) s += file_.frames[i].dt;
                           return s;
                       }(),
                       list);
}

}  // namespace rm::game_production
