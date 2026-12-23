#include "rm_engine/game_production/editor/CheckpointLines.h"

#include "editor/plugin/Software.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_production/runtime/Checkpoint.h"
#include "rm_engine/game_production/runtime/DebugDraw.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <algorithm>
#include <array>
#include <span>
#include <string>

namespace rm::game_production {

namespace {

namespace theme = editor::theme;

// 箱の 12 本の辺 (2D は前の面の 4 本) と、3D は戻すときに向く向き (前への矢印)。
void Lines(editor::SoftwareHost& host, const Scene& scene, std::span<const int> selection, bool all, DebugDraw& out) {
    if (!all && selection.empty()) return;
    const std::string type = reflect::TypeOf<Checkpoint>().name;
    const Color color = theme::SceneMark();
    for (const SceneEntity& e : scene.Entities()) {
        const int id = e.data.id;
        if (!all && std::find(selection.begin(), selection.end(), id) == selection.end()) continue;
        for (size_t i = 0;; ++i) {
            const Component* c = e.FindComponent(type, i);
            if (!c) break;
            if (!c->Known()) continue;
            const Checkpoint& cp = *static_cast<const Checkpoint*>(c->value.Get());
            std::string space;
            const auto box = CheckpointBoxOf(host.Registry(), scene, id, cp.size, &space);
            if (!box) continue;
            const bool flat = space == "2d";
            const DebugSpace where = flat ? DebugSpace::Space2D : DebugSpace::Space3D;
            auto at = [&](float x, float y, float z) {
                const float k[3] = {x * box->half.x, y * box->half.y, flat ? 0.0f : z * box->half.z};
                Vec3 p = box->center;
                for (int a = 0; a < 3; ++a) {
                    p.x += box->axis[a].x * k[a];
                    p.y += box->axis[a].y * k[a];
                    p.z += box->axis[a].z * k[a];
                }
                return p;
            };
            const std::array<Vec3, 8> p{at(-1, -1, -1), at(1, -1, -1), at(1, 1, -1), at(-1, 1, -1),
                                        at(-1, -1, 1),  at(1, -1, 1),  at(1, 1, 1),  at(-1, 1, 1)};
            for (int k = 0; k < 4; ++k) {
                out.Add(where, p[k], p[(k + 1) % 4], color, 0);
                if (flat) continue;
                out.Add(where, p[4 + k], p[4 + (k + 1) % 4], color, 0);
                out.Add(where, p[k], p[4 + k], color, 0);
            }
            if (!flat && cp.face) {
                const Vec3 from = at(0, -1, 0), to = at(0, -1, 1.6f);
                out.Add(where, from, to, color, 0);
                out.Add(where, to, at(0.3f, -1, 1.2f), color, 0);
                out.Add(where, to, at(-0.3f, -1, 1.2f), color, 0);
            }
        }
    }
}

}  // namespace

void RegisterCheckpointLines(editor::PluginRegistry& registry) {
    static const SceneLinesInfo kLines{nullptr, &Lines};
    registry.Contribute(kSceneLinesPoint, kLines);
}

}  // namespace rm::game_production
