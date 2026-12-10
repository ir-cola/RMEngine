#include "rm_engine/game_x_navigation/editor/NavPreview.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "platform/Shell.h"

#include <chrono>
#include <map>
#include <system_error>

namespace rm::game_x_navigation {

namespace {

struct Entry {
    std::filesystem::path file;
    std::filesystem::file_time_type time{};
    std::unique_ptr<NavPreview> preview;
};

std::map<std::string, Entry>& Cache() {
    static std::map<std::string, Entry> cache;
    return cache;
}

std::filesystem::file_time_type TimeOf(const std::filesystem::path& file) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(file, ec);
    return ec ? std::filesystem::file_time_type{} : t;
}

void Fill(NavPreview& p, const navigation::NavData& data, const navigation::NavFileHead& head) {
    p.head = head;
    p.info = data;
    p.info.tiles.clear();
    std::string err;
    p.ok = p.mesh.Load(data, &err);
    p.error = err;
    p.edges.clear();
    p.polygons.clear();
    p.blocked.reset();
    if (!p.ok) return;
    p.mesh.Edges(p.edges);
    p.mesh.PolygonsOf(p.polygons);
    p.polygonCount = p.mesh.Polygons();
}

}  // namespace

const navigation::SideGraph* FindSidePreview(editor::SoftwareHost& host, const game_production::Scene& scene, const Worlds& worlds, const SideVolume& v) {
    struct Side {
        uint64_t print = 0;
        std::chrono::steady_clock::time_point at{};
        std::unique_ptr<navigation::SideGraph> graph;
    };
    static std::map<std::pair<const game_production::Scene*, int>, Side> cache;
    const auto now = std::chrono::steady_clock::now();
    // しばらく見ていない物 (Play のたびのシーンのコピー・消した範囲) は捨てる (増え続けない)。
    std::erase_if(cache, [&now](const auto& kv) { return now - kv.second.at > std::chrono::seconds(10); });
    Side& s = cache[{&scene, v.entity}];
    if (s.graph && now - s.at < std::chrono::milliseconds(300)) return s.graph.get();
    s.at = now;
    const NavSettings* settings = scene.Setting<NavSettings>();
    if (!settings) return nullptr;
    std::vector<const NavSourceInfo*> sources;
    for (const auto& c : host.Registry().Contributions<NavSourceInfo>(kNavSourcePoint)) sources.push_back(c.item);
    game_production::AssetAccess assets;
    assets.file = [&host](const AssetRef& ref) { return host.AssetFile(ref); };
    const uint64_t print = SideFingerprint(scene, worlds, v, *settings, sources, &assets);
    if (!s.graph || print != s.print) {
        s.print = print;
        s.graph = std::make_unique<navigation::SideGraph>(
            navigation::SideGraph::Build(SideInputOf(scene, worlds, v, sources, &assets), v.min, v.max, SideParamsOf(v, *settings)));
    }
    return s.graph.get();
}

NavPreview* FindPreview(editor::SoftwareHost& host, const AssetRef& ref) {
    if (ref.Empty()) return nullptr;
    const std::filesystem::path file = host.AssetFile(ref);
    if (file.empty()) return nullptr;
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return nullptr;
    const auto time = TimeOf(file);
    Entry& e = Cache()[ref.guid];
    if (e.preview && e.file == file && e.time == time) return e.preview.get();
    e.file = file;
    e.time = time;
    e.preview = std::make_unique<NavPreview>();
    std::string why;
    const auto bytes = platform::ReadFileBytes(file, &why);
    if (!bytes) {
        e.preview->error = why;
        return e.preview.get();
    }
    navigation::NavFileHead head;
    const auto data = navigation::ReadNavFile(*bytes, &head, &why);
    if (!data) {
        e.preview->error = why;
        log::Warn("ナビ: 焼いたナビメッシュを読めません ({}): {}", PathToUtf8(file.filename()), why);
        return e.preview.get();
    }
    Fill(*e.preview, *data, head);
    return e.preview.get();
}

void RememberPreview(const AssetRef& ref, const std::filesystem::path& file, const navigation::NavData& data, const navigation::NavFileHead& head) {
    if (ref.Empty()) return;
    Entry& e = Cache()[ref.guid];
    e.file = file;
    e.time = TimeOf(file);
    e.preview = std::make_unique<NavPreview>();
    Fill(*e.preview, data, head);
}

}  // namespace rm::game_x_navigation
