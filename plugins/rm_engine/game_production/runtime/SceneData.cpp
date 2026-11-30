#include "rm_engine/game_production/runtime/SceneData.h"

#include <algorithm>
#include <format>

namespace rm::game_production {

std::string SceneDataFolderOf(std::string_view sceneId) { return std::format("{}/{}", kSceneDataFolder, sceneId); }

void SplitSceneData(json::Value& doc, const RuntimeRegistry& registry, std::string_view sceneId, std::vector<SceneDataFile>& out) {
    const std::string folder = SceneDataFolderOf(sceneId);
    for (const auto& c : registry.Contributions<SceneDataInfo>(kSceneDataPoint)) {
        if (c.item->split) c.item->split(doc, folder, out);
    }
}

void JoinSceneData(json::Value& doc, const RuntimeRegistry& registry, const SceneDataRead& read, std::vector<std::string>& warnings) {
    for (const auto& c : registry.Contributions<SceneDataInfo>(kSceneDataPoint)) {
        if (c.item->join) c.item->join(doc, read, warnings);
    }
}

std::vector<std::string> SceneDataPaths(const json::Value& doc, const RuntimeRegistry& registry) {
    std::vector<std::string> out;
    for (const auto& c : registry.Contributions<SceneDataInfo>(kSceneDataPoint)) {
        if (c.item->list) c.item->list(doc, out);
    }
    // (外に出さないパスは入れない: .rmpak とプロジェクトの中だけ)
    std::erase_if(out, [](const std::string& p) { return !p.starts_with(std::string(kSceneDataFolder) + "/") || p.find("..") != std::string::npos; });
    return out;
}

}  // namespace rm::game_production
