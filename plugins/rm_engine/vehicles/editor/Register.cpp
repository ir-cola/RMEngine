#include "rm_engine/vehicles/editor/Register.h"

#include "editor/widgets/Theme.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"
#include "rm_engine/vehicles/runtime/VehicleMath.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

namespace rm::vehicles {

namespace {

namespace theme = editor::theme;
using game_production::DebugDraw;
using game_production::DebugSpace;
using game_production::Scene;
using game_production::SceneEntity;

// タイヤの線: 乗り物から見た横 (X) の向きの輪 (タイヤの中心・半径) と、付け根から中心までのサスペンション。物理と同じく、
// 位置は Transform の大きさを掛けない (乗り物の物体の位置と向きだけ)。
void WheelLines(const Scene& scene, std::span<const int> selection, bool all, DebugDraw& out) {
    if (!all && selection.empty()) return;
    const std::string type = reflect::TypeOf<Vehicle>().name;
    for (const SceneEntity& e : scene.Entities()) {
        const int id = e.data.id;
        if (!all && std::find(selection.begin(), selection.end(), id) == selection.end()) continue;
        const game_production::Component* c = e.FindComponent(type);
        if (!c || !c->Known()) continue;
        const Vehicle& v = *static_cast<const Vehicle*>(c->value.Get());
        const space3d::WorldPlacement place = space3d::Decompose(game_x_3d::WorldMatrixOf(scene, id));
        space3d::Transform pose;
        pose.position = place.position;
        pose.rotation = place.rotation;
        const space3d::Mat4 m = space3d::LocalMatrix(pose);
        const Color wheel = theme::SceneCollider(), spring = theme::SceneMark();
        constexpr int kSides = 20;
        for (const VehicleWheel& w : v.wheels) {
            auto at = [&](float y, float z) { return space3d::TransformPoint(m, {w.position.x, w.position.y + y, w.position.z + z}); };
            for (int i = 0; i < kSides; ++i) {
                const float a0 = 2 * std::numbers::pi_v<float> * static_cast<float>(i) / kSides;
                const float a1 = 2 * std::numbers::pi_v<float> * static_cast<float>(i + 1) / kSides;
                out.Add(DebugSpace::Space3D, at(std::sin(a0) * w.radius, std::cos(a0) * w.radius), at(std::sin(a1) * w.radius, std::cos(a1) * w.radius), wheel, 0);
            }
            const Vec3 mount = MountOf(v, w);
            out.Add(DebugSpace::Space3D, at(0, 0), space3d::TransformPoint(m, mount), spring, 0);
        }
    }
}

// インスペクターで種類を変えた: 初めのままの欄 (タイヤ・エンジンなど) を、その種類の初めの値にする (1 つの Undo)。
void AdjustKind(const Scene&, const game_production::GameSettings&, int, const reflect::FieldPath&, const void* before, void* after) {
    SwitchKind(*static_cast<const Vehicle*>(before), *static_cast<Vehicle*>(after));
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    static const game_production::SceneLinesInfo kLines{&WheelLines};
    registry.Contribute(game_production::kSceneLinesPoint, kLines);
    static const game_production::ComponentLook kVehicleLook{.type = &reflect::TypeOf<Vehicle>, .adjust = &AdjustKind};
    registry.Contribute(game_production::kComponentLookPoint, kVehicleLook);
}

}  // namespace rm::vehicles
