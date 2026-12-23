#include "rm_engine/space3d/editor/LodInfo.h"

#include "base/Utf.h"
#include "editor/lang/Lang.h"
#include "rm_engine/space3d/editor/MeshLodCache.h"
#include "rm_engine/space3d/runtime/MeshLod.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace rm::space3d {

namespace {

namespace fs = std::filesystem;
using editor::Tr;
using editor::TrF;

fs::file_time_type TimeOf(const fs::path& file) {
    std::error_code ec;
    const auto t = fs::last_write_time(file, ec);
    return ec ? fs::file_time_type{} : t;
}

std::wstring Read(const fs::path& file) {
    std::string why;
    const auto mesh = LoadMeshWithLods(file, ModelLodCacheDir(file), &why);
    if (!mesh) return TrF(L"読めません: {}", Utf8ToWide(why));
    const size_t triangles = LodTriangles(*mesh, 0);
    if (mesh->lods.empty()) {
        return triangles < kLodMinTriangles ? TrF(L"三角形 {}  ·  LOD なし (三角形が {} より少ない)", triangles, kLodMinTriangles)
                                            : TrF(L"三角形 {}  ·  LOD なし", triangles);
    }
    std::wstring levels;
    for (int k = 1; k <= static_cast<int>(mesh->lods.size()); ++k) levels += (k > 1 ? L" / " : L"") + std::to_wstring(LodTriangles(*mesh, k));
    return TrF(L"三角形 {}  ·  LOD {}", triangles, levels);
}

class Describer {
public:
    Describer() {
        thread_ = std::jthread([this](std::stop_token stop) {
            while (!stop.stop_requested()) {
                fs::path file;
                {
                    std::unique_lock lock(m_);
                    cv_.wait(lock, stop, [&] { return !asked_.empty(); });
                    if (stop.stop_requested()) break;
                    file = std::move(asked_.front());
                    asked_.pop_front();
                }
                const std::wstring line = Read(file);
                std::vector<std::function<void()>> tell;
                {
                    std::lock_guard lock(m_);
                    Known& k = known_[file.native()];
                    k.ready = true;
                    k.line = line;
                    tell.swap(k.waiting);
                }
                for (const auto& t : tell) {
                    if (t) t();  // (ロックの外で呼ぶ: UI スレッドを起こすかもしれない)
                }
            }
        });
    }
    ~Describer() {
        thread_.request_stop();
        cv_.notify_all();
    }

    std::wstring Line(const fs::path& file, const std::function<void()>& known) {
        fs::path meta = file;
        meta += L".meta";
        const auto time = TimeOf(file), metaTime = TimeOf(meta);  // (.meta の LOD の設定を変えても数え直す)
        std::lock_guard lock(m_);
        auto [it, made] = known_.try_emplace(file.native());
        Known& k = it->second;
        if (made || k.time != time || k.metaTime != metaTime) {
            k.time = time;
            k.metaTime = metaTime;
            k.ready = false;
            k.line.clear();
            asked_.push_back(file);
            cv_.notify_all();
        }
        if (k.ready) return k.line;
        if (known && k.waiting.empty()) k.waiting.push_back(known);
        return Tr(L"三角形を数えています…");
    }

private:
    struct Known {
        fs::file_time_type time{}, metaTime{};
        bool ready = false;
        std::wstring line;
        std::vector<std::function<void()>> waiting;
    };
    std::mutex m_;
    std::condition_variable_any cv_;
    std::unordered_map<std::wstring, Known> known_;
    std::deque<fs::path> asked_;
    std::jthread thread_;  // (最後に置く: 最初に止めて join される)
};

}  // namespace

fs::path ModelLodCacheDir(const fs::path& model) {
    for (fs::path p = model.parent_path(); !p.empty() && p != p.parent_path(); p = p.parent_path()) {
        if (p.filename() == L"Assets") return p.parent_path() / L"Cache" / L"Meshes";
    }
    return {};
}

std::wstring DescribeModel(const fs::path& file, const std::function<void()>& known) {
    static Describer d;  // (初めて使うときに作る)
    return d.Line(file, known);
}

}  // namespace rm::space3d
