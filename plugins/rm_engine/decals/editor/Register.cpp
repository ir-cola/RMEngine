#include "rm_engine/decals/editor/Register.h"

#include "editor/widgets/Theme.h"
#include "rm_engine/decals/runtime/Decal.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <array>
#include <span>

namespace rm::decals {

namespace {

namespace theme = editor::theme;
using game_production::DebugDraw;
using game_production::DebugSpace;
using game_production::Scene;
using game_production::SceneEntity;

// デカールの箱 (12 本の辺) と、貼る向き (箱の上の真ん中から下の真ん中への矢印)。置いた場所に貼らない見本は薄く。
void BoxLines(const Scene& scene, std::span<const int> selection, bool all, DebugDraw& out) {
    if (!all && selection.empty()) return;
    const std::string type = reflect::TypeOf<Decal>().name;
    for (const SceneEntity& e : scene.Entities()) {
        const int id = e.data.id;
        if (!all && std::find(selection.begin(), selection.end(), id) == selection.end()) continue;
        const space3d::Mat4 world = game_x_3d::WorldMatrixOf(scene, id);
        for (size_t i = 0;; ++i) {
            const game_production::Component* c = e.FindComponent(type, i);
            if (!c) break;
            if (!c->Known()) continue;
            const Decal& d = *static_cast<const Decal*>(c->value.Get());
            const Color color = d.placed ? theme::SceneMark() : theme::SceneMark().Alpha(0.35f);
            auto at = [&](float x, float y, float z) { return space3d::TransformPoint(world, {x * d.size.x, y * d.size.y, z * d.size.z}); };
            const std::array<Vec3, 8> p{at(-0.5f, -0.5f, -0.5f), at(0.5f, -0.5f, -0.5f), at(0.5f, -0.5f, 0.5f), at(-0.5f, -0.5f, 0.5f),
                                        at(-0.5f, 0.5f, -0.5f),  at(0.5f, 0.5f, -0.5f),  at(0.5f, 0.5f, 0.5f),  at(-0.5f, 0.5f, 0.5f)};
            for (int k = 0; k < 4; ++k) {
                out.Add(DebugSpace::Space3D, p[k], p[(k + 1) % 4], color, 0);          // 下の面
                out.Add(DebugSpace::Space3D, p[4 + k], p[4 + (k + 1) % 4], color, 0);  // 上の面
                out.Add(DebugSpace::Space3D, p[k], p[4 + k], color, 0);                // 縦
            }
            // 貼る向き: 上から下へ。先に小さな矢じり。絵の上 (+Z) の側に短い線 (絵の向き)。
            const Vec3 top = at(0, 0.5f, 0), bottom = at(0, -0.5f, 0);
            out.Add(DebugSpace::Space3D, top, bottom, color, 0);
            out.Add(DebugSpace::Space3D, bottom, at(0.1f, -0.3f, 0), color, 0);
            out.Add(DebugSpace::Space3D, bottom, at(-0.1f, -0.3f, 0), color, 0);
            out.Add(DebugSpace::Space3D, at(0, -0.5f, 0.35f), at(0, -0.5f, 0.5f), color, 0);
        }
    }
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    static const game_production::SceneLinesInfo kLines{&BoxLines};
    registry.Contribute(game_production::kSceneLinesPoint, kLines);
    static const game_production::ComponentLook kDecalLook{.type = &reflect::TypeOf<Decal>, .icon = "image"};
    registry.Contribute(game_production::kComponentLookPoint, kDecalLook);
}

}  // namespace rm::decals
