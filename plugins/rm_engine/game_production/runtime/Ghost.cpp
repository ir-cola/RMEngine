#include "rm_engine/game_production/runtime/Ghost.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/runtime/Globals.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <system_error>

namespace rm::game_production {

namespace fs = std::filesystem;

namespace {

float Lerp(float a, float b, float k) { return a + (b - a) * k; }
// 角度 a から b へ、近い向きで k だけ進んだ角度 (度)。
float LerpAngle(float a, float b, float k) {
    float d = std::fmod(b - a, 360.0f);
    if (d > 180) d -= 360;
    if (d < -180) d += 360;
    return a + d * k;
}
Vec3 LerpVec(Vec3 a, Vec3 b, float k) { return {Lerp(a.x, b.x, k), Lerp(a.y, b.y, k), Lerp(a.z, b.z, k)}; }

GhostWorld& WorldOf(Scene& scene) { return scene.PlayState<GhostWorld>(kGhostState); }

// サンプル i の時刻 (最後のものは length)。
float SampleTime(const GhostTrack& t, size_t i) {
    if (i + 1 == t.samples.size()) return std::max(t.length, static_cast<float>(i) / t.rate);
    return static_cast<float>(i) / t.rate;
}

// 記録に、前のフレーム (time - dt の形 `from`) から今 (`to`) までの間の 1 / rate 秒ごとの所を足す。
void AddSamples(GhostRun& run, const GhostPose& to, float dt) {
    const float start = run.time - dt;
    const float step = 1.0f / run.track.rate;
    for (float at = static_cast<float>(run.track.samples.size()) * step; at <= run.time + 1e-6f; at = static_cast<float>(run.track.samples.size()) * step) {
        const float k = dt > 0 ? std::clamp((at - start) / dt, 0.0f, 1.0f) : 1.0f;
        run.track.samples.push_back(MixGhostPose(run.last, to, k));
    }
    run.last = to;
}

ScriptWorld& W(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }
int Id(RmEntityId e) { return e > 0 && e <= static_cast<RmEntityId>(std::numeric_limits<int>::max()) ? static_cast<int>(e) : 0; }
void Tell(ScriptWorld& w, std::string_view text) {
    if (w.log) w.log(1, text);
}
bool Ready(ScriptWorld& w) { return w.scene && w.registry; }

int ApiRecord(void* ctx, RmEntityId e) {
    ScriptWorld& w = W(ctx);
    if (!Ready(w) || !w.scene->Find(Id(e))) return 0;
    return StartGhostRecording(*w.scene, *w.registry, Id(e), [&](std::string_view t) { Tell(w, t); }) ? 1 : 0;
}
int ApiSave(void* ctx, RmEntityId e, const char* name) {
    ScriptWorld& w = W(ctx);
    if (!Ready(w)) return 0;
    const auto track = GhostRecorded(*w.scene, *w.registry, Id(e));
    if (!track) {
        Tell(w, "rm::Ghost::Save: その物は記録していません (先に rm::Ghost::Record か、部品「ゴースト」の 記録する)");
        return 0;
    }
    std::string why;
    if (!WriteGhostFile(w.saveFolder, name ? name : "", *track, &why)) {
        Tell(w, "rm::Ghost::Save: " + why);
        return 0;
    }
    return 1;
}
int ApiPlay(void* ctx, RmEntityId e, const char* name) {
    ScriptWorld& w = W(ctx);
    if (!Ready(w) || !w.scene->Find(Id(e))) return 0;
    std::string why;
    auto track = ReadGhostFile(w.saveFolder, name ? name : "", &why);
    if (!track) {
        Tell(w, "rm::Ghost::Play: " + why);
        return 0;
    }
    if (!StartGhostPlaying(*w.scene, *w.registry, Id(e), std::move(*track), false)) {
        Tell(w, "rm::Ghost::Play: その物には位置の部品 (Transform / Transform 2D) がありません");
        return 0;
    }
    return 1;
}
void ApiStop(void* ctx, RmEntityId e) {
    ScriptWorld& w = W(ctx);
    if (w.scene) WorldOf(*w.scene).runs.erase(Id(e));
}
int ApiPlaying(void* ctx, RmEntityId e) {
    ScriptWorld& w = W(ctx);
    if (!w.scene) return 0;
    const GhostWorld& g = WorldOf(*w.scene);
    const auto it = g.runs.find(Id(e));
    return it != g.runs.end() && !it->second.recording ? 1 : 0;
}
int ApiRecording(void* ctx, RmEntityId e) {
    ScriptWorld& w = W(ctx);
    if (!w.scene) return 0;
    const GhostWorld& g = WorldOf(*w.scene);
    const auto it = g.runs.find(Id(e));
    return it != g.runs.end() && it->second.recording ? 1 : 0;
}
int ApiExists(void* ctx, const char* name) {
    ScriptWorld& w = W(ctx);
    std::error_code ec;
    return !w.saveFolder.empty() && GhostNameOk(name ? name : "") && fs::is_regular_file(GhostFile(w.saveFolder, name), ec) ? 1 : 0;
}
int ApiRemove(void* ctx, const char* name) {
    ScriptWorld& w = W(ctx);
    if (w.saveFolder.empty() || !GhostNameOk(name ? name : "")) return 0;
    std::error_code ec;
    return fs::remove(GhostFile(w.saveFolder, name), ec) ? 1 : 0;
}
float ApiLength(void* ctx, const char* name) {
    ScriptWorld& w = W(ctx);
    std::string why;
    const auto track = ReadGhostFile(w.saveFolder, name ? name : "", &why);
    return track ? track->length : 0.0f;
}
constexpr RmGhostApi kGhostApi{&ApiRecord, &ApiSave, &ApiPlay, &ApiStop, &ApiPlaying, &ApiRecording, &ApiExists, &ApiRemove, &ApiLength};

}  // namespace

GhostPose MixGhostPose(const GhostPose& a, const GhostPose& b, float k) {
    GhostPose out;
    out.position = LerpVec(a.position, b.position, k);
    out.rotation = {LerpAngle(a.rotation.x, b.rotation.x, k), LerpAngle(a.rotation.y, b.rotation.y, k), LerpAngle(a.rotation.z, b.rotation.z, k)};
    out.scale = LerpVec(a.scale, b.scale, k);
    return out;
}

GhostPose SampleGhost(const GhostTrack& track, float t) {
    if (track.samples.empty()) return {};
    if (track.samples.size() == 1 || !(t > 0)) return track.samples.front();
    const size_t n = track.samples.size();
    if (t >= SampleTime(track, n - 1)) return track.samples.back();
    size_t i = std::min(n - 2, static_cast<size_t>(t * track.rate));
    while (i > 0 && SampleTime(track, i) > t) --i;  // (丸めの誤差)
    while (i + 2 < n && SampleTime(track, i + 1) <= t) ++i;
    const float a = SampleTime(track, i), b = SampleTime(track, i + 1);
    const float k = b > a ? std::clamp((t - a) / (b - a), 0.0f, 1.0f) : 1.0f;
    return MixGhostPose(track.samples[i], track.samples[i + 1], k);
}

json::Value GhostToJson(const GhostTrack& track) {
    json::Value doc = json::Value::MakeObject();
    doc.Set("kind", kGhostKind);
    doc.Set("format", kGhostFormat);
    doc.Set("rate", static_cast<double>(track.rate));
    doc.Set("length", static_cast<double>(track.length));
    json::Value samples = json::Value::MakeArray();
    for (const GhostPose& p : track.samples) {
        json::Value s = json::Value::MakeArray();
        for (const float v : {p.position.x, p.position.y, p.position.z, p.rotation.x, p.rotation.y, p.rotation.z, p.scale.x, p.scale.y, p.scale.z}) {
            s.Push(static_cast<double>(v));
        }
        samples.Push(std::move(s));
    }
    doc.Set("samples", std::move(samples));
    return doc;
}

std::optional<GhostTrack> GhostFromJson(const json::Value& doc, std::string* why) {
    auto fail = [&](std::string text) -> std::optional<GhostTrack> {
        if (why) *why = std::move(text);
        return std::nullopt;
    };
    if (doc.Get("kind").AsString() != kGhostKind) return fail("ゴーストのファイルではありません");
    if (doc.Get("format").AsInt(0) > kGhostFormat) return fail("新しい版のエンジンで書いたゴーストです");
    GhostTrack t;
    t.rate = static_cast<float>(doc.Get("rate").AsDouble(kGhostRate));
    if (!(t.rate > 0) || t.rate > 1000) t.rate = kGhostRate;
    t.length = std::max(0.0f, static_cast<float>(doc.Get("length").AsDouble(0)));
    for (const json::Value& s : doc.Get("samples").Items()) {
        if (s.Items().size() != 9) continue;
        float v[9];
        for (size_t i = 0; i < 9; ++i) v[i] = static_cast<float>(s.Items()[i].AsDouble(0));
        t.samples.push_back({{v[0], v[1], v[2]}, {v[3], v[4], v[5]}, {v[6], v[7], v[8]}});
    }
    if (t.samples.empty()) return fail("ゴーストの記録が空です");
    return t;
}

bool GhostNameOk(std::string_view name) { return IsSaveSlot(name); }  // (セーブの名前と同じ決まり)

fs::path GhostFile(const fs::path& folder, std::string_view name) { return folder / Utf8ToWide("ghost_" + std::string(name) + ".json"); }

std::optional<GhostTrack> ReadGhostFile(const fs::path& folder, std::string_view name, std::string* why) {
    if (!GhostNameOk(name)) {
        if (why) *why = std::format("ゴーストの名前「{}」は使えません (英字・数字・_・- で 64 文字まで)", name);
        return std::nullopt;
    }
    if (folder.empty()) {
        if (why) *why = "ゴーストを置くフォルダがありません";
        return std::nullopt;
    }
    const fs::path file = GhostFile(folder, name);
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        if (why) *why = std::format("ゴースト「{}」の記録はまだありません", name);
        return std::nullopt;
    }
    const auto bytes = platform::ReadFileBytes(file, why);
    const auto doc = bytes ? json::Parse(*bytes) : std::nullopt;
    if (!doc) {
        if (why && bytes) *why = std::format("ゴースト「{}」のファイルが壊れています", name);
        return std::nullopt;
    }
    return GhostFromJson(*doc, why);
}

bool WriteGhostFile(const fs::path& folder, std::string_view name, const GhostTrack& track, std::string* why) {
    if (!GhostNameOk(name)) {
        if (why) *why = std::format("ゴーストの名前「{}」は使えません (英字・数字・_・- で 64 文字まで)", name);
        return false;
    }
    if (folder.empty()) {
        if (why) *why = "ゴーストを置くフォルダがありません";
        return false;
    }
    std::error_code ec;
    fs::create_directories(folder, ec);
    return platform::WriteFileAtomic(GhostFile(folder, name), json::Write(GhostToJson(track), false), why);
}

bool StartGhostRecording(Scene& scene, const RuntimeRegistry& registry, int entity, const std::function<void(std::string_view)>& log) {
    GhostPose now;
    if (!ReadGhostPose(registry, scene, entity, now)) {
        if (log) log("ゴースト: その物には位置の部品 (Transform / Transform 2D) がないので記録できません");
        return false;
    }
    GhostRun run;
    run.recording = true;
    run.track.samples.push_back(now);
    run.last = now;
    WorldOf(scene).runs[entity] = std::move(run);
    return true;
}

bool StartGhostPlaying(Scene& scene, const RuntimeRegistry& registry, int entity, GhostTrack track, bool loop) {
    if (track.samples.empty()) return false;
    const GhostPose first = SampleGhost(track, 0);
    if (!WriteGhostPose(registry, scene, entity, first)) return false;
    GhostRun run;
    run.recording = false;
    run.track = std::move(track);
    run.loop = loop;
    WorldOf(scene).runs[entity] = std::move(run);
    return true;
}

std::optional<GhostTrack> GhostRecorded(Scene& scene, const RuntimeRegistry& registry, int entity) {
    GhostWorld& g = WorldOf(scene);
    const auto it = g.runs.find(entity);
    if (it == g.runs.end() || !it->second.recording) return std::nullopt;
    GhostTrack out = it->second.track;
    out.length = it->second.time;
    // 最後の形 (今): 1 / rate 秒の切れ目と今の間を埋める。
    GhostPose now = it->second.last;
    ReadGhostPose(registry, scene, entity, now);
    if (out.samples.empty() || static_cast<float>(out.samples.size() - 1) / out.rate < out.length - 1e-6f) out.samples.push_back(now);
    return out;
}

void StepGhosts(Scene& scene, const RuntimeRegistry& registry, const fs::path& saveFolder, float dt,
                const std::function<void(int level, std::string_view text)>& log) {
    GhostWorld& g = WorldOf(scene);
    // 記録と再生を進める。
    for (auto it = g.runs.begin(); it != g.runs.end();) {
        const int id = it->first;
        GhostRun& run = it->second;
        if (!scene.Find(id)) {
            it = g.runs.erase(it);  // (消えた物)
            continue;
        }
        run.time += std::max(0.0f, dt);
        if (run.recording) {
            GhostPose now = run.last;
            ReadGhostPose(registry, scene, id, now);
            AddSamples(run, now, dt);
            ++it;
            continue;
        }
        const float length = SampleTime(run.track, run.track.samples.size() - 1);
        if (run.loop && length > 0 && run.time > length) run.time = std::fmod(run.time, length);
        WriteGhostPose(registry, scene, id, SampleGhost(run.track, run.time));
        if (!run.loop && run.time >= length) {
            it = g.runs.erase(it);  // (終わり: 最後の所で止まる)
            continue;
        }
        ++it;
    }
    // 自動で始める (その物を初めて見たとき)。
    // (進めた後で: 始めたフレームの形が時刻 0)
    std::vector<std::pair<int, Ghost>> start;
    ForEachComponent(scene, reflect::TypeOf<Ghost>().name, [&](SceneEntity& e, Component& c) {
        if (!g.autoDone.insert(e.data.id).second) return;  // (1 つの物に 1 回: 2 つ目の部品は使わない)
        const Ghost& settings = *static_cast<const Ghost*>(c.value.Get());
        if (settings.autoStart) start.push_back({e.data.id, settings});
    });
    for (const auto& [id, settings] : start) {
        if (settings.mode == GhostMode::Record) {
            StartGhostRecording(scene, registry, id, [&](std::string_view text) {
                if (log) log(1, text);
            });
            continue;
        }
        std::string why;
        auto track = ReadGhostFile(saveFolder, settings.name, &why);
        if (!track || !StartGhostPlaying(scene, registry, id, std::move(*track), settings.loop)) {
            SceneEntity* e = scene.Find(id);
            if (settings.hideWithout && e) e->data.active = false;  // (初めて遊ぶとき: 前の走りが無い)
            if (log && track) log(1, std::format("ゴースト「{}」: 位置の部品 (Transform / Transform 2D) が無いので再生できません", e ? e->data.name : ""));
            if (log && !track && !settings.hideWithout) log(0, std::format("ゴースト: {}", why));
        }
    }
}

void RunGhostSystem(SystemContext& ctx) {
    if (!ctx.registry) return;
    static const fs::path kNone;
    StepGhosts(ctx.scene, *ctx.registry, ctx.saveFolder ? *ctx.saveFolder : kNone, ctx.dt, [](int level, std::string_view text) {
        if (level >= 1) {
            log::Warn("{}", text);
        } else {
            log::Info("{}", text);
        }
    });
}

const RmGhostApi& GhostApi() { return kGhostApi; }

}  // namespace rm::game_production
