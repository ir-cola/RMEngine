#include "rm_engine/game_x_3d/runtime/WorldMeshes.h"

namespace rm::game_x_3d {

void WorldMeshSet::Prepare(const WorldMeshesFrame& f, std::vector<space3d::MeshDraw>& out, std::vector<space3d::BundleDraw>& bundles,
                           std::vector<space3d::PatchDraw>& patches) {
    out.clear();
    bundles.clear();
    patches.clear();
    if (!made_) {
        made_ = true;
        if (f.registry) {
            for (const auto& c : f.registry->Contributions<WorldMeshesInfo>(kWorldMeshesPoint)) {
                if (c.item->create) meshes_.push_back(c.item->create());
            }
        }
    }
    for (const auto& m : meshes_) m->Prepare(f, out, bundles, patches);
}

}  // namespace rm::game_x_3d
