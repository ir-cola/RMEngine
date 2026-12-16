#include "rm_engine/game_x_3d/runtime/MadeMeshes.h"

#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"

#include <unordered_set>

namespace rm::game_x_3d {

int MadeMeshes::Add(space3d::MeshData mesh, MadeMesh info) {
    const int id = next_++;
    info.mesh = std::make_shared<const space3d::MeshData>(std::move(mesh));
    info.physics.reset();
    map_[id] = std::move(info);
    return id;
}

MadeMesh* MadeMeshes::Find(int id) {
    const auto it = map_.find(id);
    return it != map_.end() ? &it->second : nullptr;
}

const MadeMesh* MadeMeshes::Find(int id) const {
    const auto it = map_.find(id);
    return it != map_.end() ? &it->second : nullptr;
}

size_t MadeMeshes::Sweep(const game_production::Scene& scene) {
    if (map_.empty()) return 0;
    std::unordered_set<int> used;
    const std::string type = reflect::TypeOf<MeshRenderer>().name;
    for (const game_production::SceneEntity& e : scene.Entities()) {
        for (const game_production::Component& c : e.components) {
            if (c.type == type && c.Known()) used.insert(static_cast<const MeshRenderer*>(c.value.Get())->made);
        }
    }
    return std::erase_if(map_, [&](const auto& item) { return !used.contains(item.first); });
}

MadeMeshes& MadeMeshesOf(game_production::Scene& scene) { return scene.PlayState<MadeMeshes>(MadeMeshes::kKey); }

MadeMeshes* FindMadeMeshes(game_production::Scene& scene) { return scene.FindPlayState<MadeMeshes>(MadeMeshes::kKey); }

const MadeMeshes* FindMadeMeshes(const game_production::Scene& scene) { return scene.FindPlayState<MadeMeshes>(MadeMeshes::kKey); }

const MadeMesh* MadeMeshOf(const game_production::Scene& scene, int id) {
    if (id == 0) return nullptr;
    const MadeMeshes* m = FindMadeMeshes(scene);
    return m ? m->Find(id) : nullptr;
}

}  // namespace rm::game_x_3d
