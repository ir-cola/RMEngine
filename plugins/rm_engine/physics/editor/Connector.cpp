#include "rm_engine/physics/editor/Connector.h"

#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/DebugPanel.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/physics/editor/JointTools.h"
#include "rm_engine/physics/editor/Chain.h"
#include "rm_engine/physics/runtime/Shapes.h"
#include "rm_engine/physics/runtime/ShapeLines.h"

#include <algorithm>
#include <format>
#include <vector>

namespace rm::physics {

namespace {

namespace theme = editor::theme;
using game_production::DebugDraw;
using game_production::DebugSpace;
using game_production::Scene;
using game_production::SceneEntity;

// 物理が作る形の線 (runtime/ShapeLines.h): シーンビューはテーマの色で。
void SceneShapeLines(const Scene& scene, std::span<const int> selection, bool all, DebugDraw& out) {
    ShapeLines(scene, selection, all, {theme::SceneCollider(), theme::SceneTrigger(), theme::SceneColliderInactive()}, out);
}

// デバッグ ▸ 物理: 再生中の物体と、触れているもの。
void PhysicsLines(const game_production::DebugContext& ctx, std::vector<game_production::DebugInfoLine>& out) {
    const PhysicsWorld* w = ctx.playing && ctx.scene ? FindWorldOf(*ctx.scene) : nullptr;
    if (!w) {
        out.push_back({L"", ctx.playing ? editor::Tr(L"(このシーンに物理で動く物はありません)") : editor::Tr(L"Play 中に出ます")});
        return;
    }
    const size_t bodies = w->Bodies(), active = w->ActiveBodies();
    out.push_back({editor::Tr(L"剛体"), editor::TrF(L"{} 個 (動いている {} ・ 眠っている {})", bodies, active, bodies > active ? bodies - active : 0)});
    out.push_back({editor::Tr(L"キャラクター"), editor::TrF(L"{} 個", w->Characters())});
    out.push_back({editor::Tr(L"触れている組"), editor::TrF(L"{} 組", w->TouchingPairs())});
    out.push_back({editor::Tr(L"1 回の刻みの時間"), std::format(L"{:.3f} ms", w->LastStepMs())});
    // 速い物が薄い壁を抜けない (docs/NEXT_DESIGN.md 12 章): 重くなった理由が見えるように。
    out.push_back({editor::Tr(L"回って抜けそうな物"), editor::TrF(L"{} 個", w->SpinsAtRisk())});
    out.push_back({editor::Tr(L"当たりの細かさ"), editor::TrF(L"{} 回に分けて調べた", w->CollisionStepsUsed())});
}

// 追加 ▸ 3D オブジェクト で作った 3D オブジェクトは、その形のコライダーを持つ (2026-11-20): 箱、球、
// カプセル、円柱 (2026-11-24 から。前は囲む箱で、雪が四角く積もった)、円錐と四角錐 (2026-11-26) はそのまま;
// 平面はその下の薄い箱。大きさは FitCollider (Shapes.h) の 1 か所。形を言えないもの (ライト、カメラ): 何も付けない。
void AddCollider(Scene& scene, int entity, std::string_view made) {
    static const std::pair<std::string_view, space3d::Shape> kMade[] = {
        {"box", space3d::Shape::Box},         {"sphere", space3d::Shape::Sphere}, {"cylinder", space3d::Shape::Cylinder},
        {"capsule", space3d::Shape::Capsule}, {"plane", space3d::Shape::Plane},   {"cone", space3d::Shape::Cone},
        {"pyramid", space3d::Shape::Pyramid}};
    const auto it = std::find_if(std::begin(kMade), std::end(kMade), [&](const auto& m) { return m.first == made; });
    if (it == std::end(kMade)) return;
    Collider* c = game_production::AddComponentTo<Collider>(scene, entity);
    if (!c) return;
    FitCollider(*c, ColliderShapeFor(it->second), it->second);
}

// インスペクターでコライダーの「形」を選び直したとき: 同じエンティティのメッシュがファイル無しの形 (箱・円錐 ...)
// なら、大きさとずらしをその形に合わせる (2026-11-26)。モデルのメッシュ・メッシュの無い物はそのまま。
void FitToMesh(const Scene& scene, const game_production::GameSettings&, int entity, const reflect::FieldPath&, const void* before, void* after) {
    const Collider& was = *static_cast<const Collider*>(before);
    Collider& now = *static_cast<Collider*>(after);
    if (now.shape == was.shape) return;
    const SceneEntity* e = scene.Find(entity);
    if (!e) return;
    const MeshSource mesh = MeshOf(*e);
    if (mesh.primitive) FitCollider(now, now.shape, *mesh.primitive);
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    static const game_production::CreatedInfo kCreated{&AddCollider};
    registry.Contribute(game_production::kCreatedPoint, kCreated);
    static const game_production::ComponentLook kColliderLook{.type = &reflect::TypeOf<Collider>, .adjust = &FitToMesh};
    registry.Contribute(game_production::kComponentLookPoint, kColliderLook);
    static const game_production::SceneLinesInfo kLines{&SceneShapeLines};
    registry.Contribute(game_production::kSceneLinesPoint, kLines);
    static const game_production::DebugInfoInfo kDebug{editor::TrKey(L"物理"), 20, game_production::DebugTab::Game, &PhysicsLines};
    registry.Contribute(game_production::kDebugInfoPoint, kDebug);
    RegisterJointEditor(registry);  // 関節: シーンビューの点と線・ドラッグ・「今の位置から決める」(JointTools.h)
    RegisterChain(registry);  // 階層の右クリック: 鎖を作る… (Chain.h)
}

}  // namespace rm::physics
