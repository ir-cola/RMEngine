#include "rm_engine/physics/editor/Connector.h"

#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/DebugPanel.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/physics/editor/JointTools.h"
#include "rm_engine/physics/editor/Chain.h"
#include "rm_engine/physics/editor/OneWayLines.h"
#include "rm_engine/physics/runtime/OneWay.h"
#include "rm_engine/physics/runtime/Shapes.h"

#include <algorithm>
#include <format>
#include <unordered_map>
#include <vector>

namespace rm::physics {

namespace {

namespace theme = editor::theme;
using game_production::DebugDraw;
using game_production::DebugSpace;
using game_production::Scene;
using game_production::SceneEntity;

template <class T>
const T* Find(const SceneEntity& e) {
    const game_production::Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

// 物理が作る形 (Shapes.h: 物体と同じ大きさ、同じ位置) を線で描く: 選んだエンティティのもの、または
// すべて。切ってある (それ自身か親が) もの: 薄く - 切ってある間は物体が無いため。すり抜けの形 (トリガーでない) には
// 受け止める側へ矢印を、その形の線と同じ色で (docs/ONE_WAY.md 4 章。向きは OneWay.h、矢印は OneWayLines.h)。
void ShapeLines(const Scene& scene, std::span<const int> selection, bool all, DebugDraw& out) {
    if (!all && selection.empty()) return;
    std::unordered_map<int, EntityPlace> places;
    std::vector<Segment> segments;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const SceneEntity& e = *t.entity;
        const auto parent = places.find(e.data.parent);
        EntityPlace p;
        const bool placed = PlaceUnder(e, parent != places.end() ? &parent->second : nullptr, p);
        places[e.data.id] = p;
        if (!placed) continue;
        if (!all && std::find(selection.begin(), selection.end(), e.data.id) == selection.end()) continue;
        const DebugSpace space = p.flat ? DebugSpace::Space2D : DebugSpace::Space3D;
        auto draw = [&](bool trigger) {
            const Color color = !t.activeInHierarchy ? theme::SceneColliderInactive() : trigger ? theme::SceneTrigger() : theme::SceneCollider();
            for (const Segment& s : segments) out.Add(space, s.a, s.b, color, 0);
            segments.clear();
        };
        if (p.flat) {
            const Pose pose = PoseOf(p.world2);
            if (const Collider2D* c = Find<Collider2D>(e)) {
                Outline(DimsOf(*c, pose.scale), pose, true, segments);
                if (c->oneWay && !c->trigger) OneWayArrowFlat(PointsOf(segments), OneWayUpWorld(JointFrameOf(p), c->oneWayUp), segments);
                draw(c->trigger);
            }
            if (const Character* c = Find<Character>(e)) {  // (2D のキャラクター: 立っている)
                Pose upright;
                upright.position = pose.position;
                Outline(DimsOf(*c), upright, true, segments);
                draw(false);
            }
            continue;
        }
        const Pose pose = PoseOf(p.world3);
        if (const Collider* c = Find<Collider>(e)) {
            const ShapeDims dims = DimsOf(*c, pose.scale);
            Outline(dims, pose, false, segments);
            if (c->oneWay && !c->trigger) {
                std::vector<Vec3> points = PointsOf(segments);
                // (メッシュの形は線を持たない: 形の中心から、長さの上限で。turn は回転だけ: 点として回してよい)
                if (points.empty()) points.push_back(JointAdd(pose.position, space3d::TransformPoint(pose.turn, dims.offset)));
                OneWayArrow3D(points, OneWayUpWorld(JointFrameOf(p), c->oneWayUp), segments);
            }
            draw(c->trigger);
        }
        if (const Character* c = Find<Character>(e)) {
            Pose upright;  // キャラクターは回転に関係なく立っている (拡縮もしない)
            upright.position = pose.position;
            Outline(DimsOf(*c), upright, false, segments);
            draw(false);
        }
    }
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
    static const game_production::SceneLinesInfo kLines{&ShapeLines};
    registry.Contribute(game_production::kSceneLinesPoint, kLines);
    static const game_production::DebugInfoInfo kDebug{editor::TrKey(L"物理"), 20, game_production::DebugTab::Game, &PhysicsLines};
    registry.Contribute(game_production::kDebugInfoPoint, kDebug);
    RegisterJointEditor(registry);  // 関節: シーンビューの点と線・ドラッグ・「今の位置から決める」(JointTools.h)
    RegisterChain(registry);  // 階層の右クリック: 鎖を作る… (Chain.h)
}

}  // namespace rm::physics
