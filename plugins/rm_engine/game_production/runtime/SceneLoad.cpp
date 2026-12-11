#include "rm_engine/game_production/runtime/SceneLoad.h"

#include "core/asset/AssetIndex.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace rm::game_production {

namespace {

// JSON の形のバイト列 (マテリアル・Prefab・パーティクルの効果 …: さらにアセットを指すことがある)。
bool LooksLikeJson(std::string_view bytes) {
    for (const char c : bytes) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        return c == '{';
    }
    return false;
}

}  // namespace

float LoadFraction(const LoadCounts& c, float before) {
    if (c.ready) return 1;
    // 読む物と準備する物を同じ重さで数える。準備する数は作るまで分からない: それまでは読む物と同じだけあるとみる。
    const double toPrepare = c.built ? static_cast<double>(c.toPrepare) : static_cast<double>(std::max<size_t>(c.toRead, 1));
    const double total = static_cast<double>(std::max<size_t>(c.toRead, 1)) + toPrepare;
    const double done = static_cast<double>(std::min(c.read, std::max<size_t>(c.toRead, 1))) +
                        (c.built ? static_cast<double>(std::min(c.prepared, c.toPrepare)) : 0.0);
    float now = total > 0 ? static_cast<float>(done / total) : 0.f;
    now = std::isfinite(now) ? std::clamp(now, 0.f, 0.99f) : 0.f;  // (1 は読み終わったときだけ)
    const float was = std::isfinite(before) ? std::clamp(before, 0.f, 1.f) : 0.f;
    return std::max(was, now);
}

std::vector<std::string> AssetIdsInDoc(const json::Value& v) {
    std::vector<std::string> out;
    std::unordered_set<std::string> seen;
    auto visit = [&](auto&& self, const json::Value& x) -> void {
        if (x.IsString()) {
            if (asset::IsGuid(x.AsString()) && seen.insert(x.AsString()).second) out.push_back(x.AsString());
        } else if (x.IsArray()) {
            for (const auto& i : x.Items()) self(self, i);
        } else if (x.IsObject()) {
            for (const auto& [k, i] : x.Members()) self(self, i);
        }
    };
    visit(visit, v);
    return out;
}

std::vector<std::string> PreloadFilesOf(const RuntimeRegistry& registry, std::string_view bytes) {
    std::vector<std::string> out;
    for (const auto& c : registry.Contributions<PreloadFilesInfo>(kPreloadFilesPoint)) {
        if (!c.item->files) continue;
        std::vector<std::string> some;
        c.item->files(bytes, some);
        for (std::string& p : some) {
            if (!p.empty() && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(std::move(p));
        }
    }
    return out;
}

void SceneLoader::SetHost(SceneLoadHost host) {
    Clear();
    host_ = std::move(host);
}

SceneLoader::Job* SceneLoader::Find(size_t index) const {
    for (const auto& j : jobs_) {
        if (j->index == index) return j.get();
    }
    return nullptr;
}

void SceneLoader::Request(size_t index) {
    if (!HasHost() || Find(index)) return;
    auto job = std::make_unique<Job>();
    job->index = index;
    if (host_.ready) job->preset = host_.ready(index);
    jobs_.push_back(std::move(job));
    StartNext();
}

SceneReady SceneLoader::Status(size_t index) const {
    const Job* j = Find(index);
    if (!j) return SceneReady::None;
    const int stage = j->stage.load(std::memory_order_acquire);
    return stage == 4 ? SceneReady::Ready : stage == 5 ? SceneReady::Failed : SceneReady::Waiting;
}

void SceneLoader::StartNext() {
    for (const auto& j : jobs_) {
        if (j->stage.load(std::memory_order_acquire) == 1) return;  // (1 度に 1 つ)
    }
    for (const auto& j : jobs_) {
        if (j->stage.load(std::memory_order_acquire) != 0) continue;
        j->stage.store(1, std::memory_order_release);
        Job& job = *j;
        const SceneLoadHost& host = host_;
        job.thread = std::jthread([&job, &host](std::stop_token stop) { Work(stop, job, host); });
        return;
    }
}

void SceneLoader::Work(std::stop_token stop, Job& job, const SceneLoadHost& host) {
    std::optional<json::Value> doc = std::move(job.preset);
    if (!doc) {
        if (host.read) doc = host.read(job.index, &job.error, job.warnings);
        if (!doc && job.error.empty()) job.error = "シーンのファイルを読めません";
    }
    job.read.store(1, std::memory_order_relaxed);
    if (doc && host.asset) {
        // シーンが指すアセットと、その先 (マテリアルの絵・Prefab の中のモデル・焼いたモデルの絵) のバイト列。
        std::vector<std::string> ids = AssetIdsInDoc(*doc);
        std::unordered_set<std::string> seen(ids.begin(), ids.end());
        std::unordered_set<std::string> seenFiles;
        job.toRead.store(1 + ids.size(), std::memory_order_relaxed);
        for (size_t i = 0; i < ids.size() && !stop.stop_requested(); ++i) {
            std::optional<std::string> bytes = host.asset(AssetRef{ids[i]});
            if (bytes) {
                std::vector<std::string> more;
                if (LooksLikeJson(*bytes)) {
                    if (const auto inner = json::Parse(*bytes)) {
                        for (std::string& id : AssetIdsInDoc(*inner)) {
                            if (seen.insert(id).second) ids.push_back(std::move(id));
                        }
                    }
                }
                std::vector<std::string> paths;
                if (host.deps && host.file) host.deps(*bytes, paths);
                job.toRead.store(1 + ids.size() + seenFiles.size() + paths.size(), std::memory_order_relaxed);
                {
                    const std::lock_guard lock(job.mutex);
                    job.assets.emplace(ids[i], std::move(*bytes));
                }
                for (const std::string& p : paths) {
                    if (stop.stop_requested()) break;
                    if (!seenFiles.insert(p).second) continue;
                    if (std::optional<std::string> file = host.file(p)) {
                        const std::lock_guard lock(job.mutex);
                        job.files.emplace(p, std::move(*file));
                    }
                    job.read.fetch_add(1, std::memory_order_relaxed);
                }
            }
            job.read.fetch_add(1, std::memory_order_relaxed);
            job.toRead.store(std::max(job.toRead.load(std::memory_order_relaxed), 1 + ids.size() + seenFiles.size()), std::memory_order_relaxed);
        }
    }
    job.doc = std::move(doc);
    job.stage.store(2, std::memory_order_release);  // (表が Pump で受け取る)
}

void SceneLoader::Pump() {
    for (const auto& j : jobs_) {
        if (j->stage.load(std::memory_order_acquire) != 2) continue;
        if (j->thread.joinable()) j->thread.join();
        if (host_.log) {
            for (const std::string& w : j->warnings) host_.log(1, "シーン: " + w);
        }
        j->warnings.clear();
        bool ok = false;
        if (j->doc) {
            std::string why;
            ok = host_.build && host_.build(j->index, *j->doc, j->scene, &why);
            if (!ok) j->error = why.empty() ? std::string("シーンを作れません") : why;
        }
        j->doc.reset();
        j->stage.store(ok ? 3 : 5, std::memory_order_release);
    }
    StartNext();
}

void SceneLoader::Prepare(const std::function<PrepareCount(const Scene& scene, double until)>& prepare, double budget) {
    for (const auto& j : jobs_) {
        if (j->stage.load(std::memory_order_acquire) != 3) continue;
        // (1 度に 1 つ: 頼んだ順)
        if (prepare) {
            const PrepareCount now = prepare(j->scene, LoadClock() + std::max(budget, 0.0));
            j->prepared = now;
            j->prepareKnown = true;
            if (!now.Done()) return;
        }
        j->stage.store(4, std::memory_order_release);
        return;
    }
}

bool SceneLoader::Take(size_t index, Scene& into, std::string* error) {
    const auto it = std::find_if(jobs_.begin(), jobs_.end(), [&](const auto& j) { return j->index == index; });
    if (it == jobs_.end()) return false;
    const int stage = (*it)->stage.load(std::memory_order_acquire);
    if (stage != 4 && stage != 5) return false;
    const bool ok = stage == 4;
    if (ok) {
        into = std::move((*it)->scene);
    } else if (error) {
        *error = (*it)->error;
    }
    jobs_.erase(it);
    StartNext();
    return ok;
}

bool SceneLoader::LoadNow(size_t index, Scene& into, std::string* error) {
    Drop(index);
    std::optional<json::Value> doc = host_.ready ? host_.ready(index) : std::nullopt;
    std::string why;
    std::vector<std::string> warnings;
    if (!doc && host_.read) doc = host_.read(index, &why, warnings);
    if (host_.log) {
        for (const std::string& w : warnings) host_.log(1, "シーン: " + w);
    }
    if (doc && host_.build && host_.build(index, *doc, into, &why)) return true;
    if (error) *error = why.empty() ? std::string("シーンを読めません") : why;
    return false;
}

void SceneLoader::Drop(size_t index) {
    const auto it = std::find_if(jobs_.begin(), jobs_.end(), [&](const auto& j) { return j->index == index; });
    if (it == jobs_.end()) return;
    (*it)->thread.request_stop();
    if ((*it)->thread.joinable()) (*it)->thread.join();
    jobs_.erase(it);
    StartNext();
}

void SceneLoader::DropOthers(size_t index) {
    std::vector<size_t> others;
    for (const auto& j : jobs_) {
        if (j->index != index) others.push_back(j->index);
    }
    for (const size_t i : others) Drop(i);
}

void SceneLoader::Clear() {
    for (const auto& j : jobs_) j->thread.request_stop();
    for (const auto& j : jobs_) {
        if (j->thread.joinable()) j->thread.join();
    }
    jobs_.clear();
}

std::optional<std::string> SceneLoader::CachedAsset(const std::string& guid) const {
    for (const auto& j : jobs_) {
        const std::lock_guard lock(j->mutex);
        if (const auto it = j->assets.find(guid); it != j->assets.end()) return it->second;
    }
    return std::nullopt;
}

std::optional<std::string> SceneLoader::CachedFile(std::string_view path) const {
    for (const auto& j : jobs_) {
        const std::lock_guard lock(j->mutex);
        if (const auto it = j->files.find(std::string(path)); it != j->files.end()) return it->second;
    }
    return std::nullopt;
}

float SceneLoader::Progress(size_t index) const {
    const Job* j = Find(index);
    if (!j) return 1;
    LoadCounts c;
    const int stage = j->stage.load(std::memory_order_acquire);
    c.read = j->read.load(std::memory_order_relaxed);
    c.toRead = j->toRead.load(std::memory_order_relaxed);
    if (stage >= 3 && stage != 5) c.read = c.toRead = std::max(c.read, c.toRead);  // (裏は読み終えた)
    c.built = stage >= 3 && stage != 5 && j->prepareKnown;  // (準備する数が分かるまでは、読む物と同じだけあるとみる)
    if (c.built) {
        c.prepared = j->prepared.done;
        c.toPrepare = j->prepared.total;
    }
    c.ready = stage == 4;
    j->shown = LoadFraction(c, j->shown);
    return j->shown;
}

std::optional<size_t> SceneLoader::FirstWaiting() const {
    for (const auto& j : jobs_) {
        const int stage = j->stage.load(std::memory_order_acquire);
        if (stage != 4 && stage != 5) return j->index;
    }
    return std::nullopt;
}

}  // namespace rm::game_production
