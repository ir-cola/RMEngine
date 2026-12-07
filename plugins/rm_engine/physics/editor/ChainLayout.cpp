#include "rm_engine/physics/editor/ChainLayout.h"

#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/physics/editor/JointEdit.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Joint.h"
#include "rm_engine/physics/runtime/Shapes.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

namespace rm::physics {

std::optional<ChainEnd> ChainEndOf(const game_production::Scene& scene, int id) {
    // 一番上の親から順に位置を重ねる (JointEdit.h の PlaceOfEntity: 関節の線・物理と同じ PlaceUnder)。
    const std::optional<EntityPlace> place = PlaceOfEntity(scene, id);
    if (!place) return std::nullopt;
    ChainEnd end;
    end.flat = place->flat;
    end.position = place->flat ? PoseOf(place->world2).position : PoseOf(place->world3).position;
    return end;
}

bool ChainEndsUsable(const game_production::Scene& scene, int a, int b) {
    if (a == b) return false;
    const auto ea = ChainEndOf(scene, a), eb = ChainEndOf(scene, b);
    return ea && eb && ea->flat == eb->flat;
}

std::optional<ChainLayout> LayOutChain(Vec3 a, Vec3 b, bool flat, const ChainOptions& options) {
    if (flat) a.z = b.z = 0;
    const Vec3 span = JointSub(b, a);
    const std::optional<Vec3> dir = JointNormalized(span);
    if (!dir) return std::nullopt;
    const int count = std::max(options.count, 1);
    const float thick = std::max(options.thickness, 0.001f);

    ChainLayout l;
    l.flat = flat;
    l.center = JointMul(JointAdd(a, b), 0.5f);
    l.length = std::sqrt(JointDot(span, span)) / static_cast<float>(count);
    l.boxSize = flat ? Vec3{thick, l.length, 0} : Vec3{thick * 4, l.length, thick};
    l.radius = std::min(thick * 0.5f, l.length * 0.5f);  // (隣の隣の輪と重ならない)
    l.capsuleHeight = l.length;
    l.axis = options.joint == ChainJoint::Ball ? Vec3{0, 1, 0} : flat ? Vec3{0, 0, 1} : Vec3{1, 0, 0};

    // 輪の向き (どの輪も同じ): y = 鎖の向き、x = 横 (3D: 水平で鎖に直角。鎖がまっすぐ上下なら世界の X)、z = x × y。
    JointFrame axes;
    axes.y = *dir;
    Vec3 rotation{0, 0, 0};
    if (flat) {
        axes.x = {dir->y, -dir->x, 0};  // (y を時計回りに 90 度)
        axes.z = {0, 0, 1};
        rotation.z = std::atan2(-dir->x, dir->y) * 180.f / std::numbers::pi_v<float>;  // (Y をこの角度だけ回すと dir)
    } else {
        const std::optional<Vec3> side = JointNormalized(JointCross({0, 1, 0}, *dir));
        axes.x = side ? *side : Vec3{1, 0, 0};
        axes.z = JointCross(axes.x, axes.y);
        space3d::Mat4 turn;
        const Vec3 cols[3] = {axes.x, axes.y, axes.z};
        for (int c = 0; c < 3; ++c) {
            turn.m[c][0] = cols[c].x;
            turn.m[c][1] = cols[c].y;
            turn.m[c][2] = cols[c].z;
        }
        rotation = space3d::EulerFromRotation(turn);
    }

    l.links.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        const Vec3 start = JointAdd(a, JointMul(span, static_cast<float>(i) / static_cast<float>(count)));
        const Vec3 end = i + 1 == count ? b : JointAdd(a, JointMul(span, static_cast<float>(i + 1) / static_cast<float>(count)));
        ChainLink link;
        link.position = JointMul(JointAdd(start, end), 0.5f);
        link.rotation = rotation;
        link.frame = axes;
        link.frame.origin = link.position;
        // つなぐ点: その端のワールドの点を、輪から見た値に (Play が関節を作るときと同じ式)。
        link.startAnchor = ToLocalPoint(link.frame, start).value_or(Vec3{0, -l.length * 0.5f, 0});
        link.endAnchor = ToLocalPoint(link.frame, end).value_or(Vec3{0, l.length * 0.5f, 0});
        l.links.push_back(link);
    }
    return l;
}

namespace {

// エンティティ `id` に新しく足した型 T の部品 (同じ型の何番目でも: 関節の 2 つ目)。足せない: null。
template <class T>
T* AddNew(game_production::Scene& scene, int id) {
    const reflect::TypeDesc& type = reflect::TypeOf<T>();
    const game_production::SceneEntity* before = scene.Find(id);
    const size_t nth = before ? before->CountComponents(type.name) : 0;
    if (!scene.AddComponent(id, type)) return nullptr;
    game_production::SceneEntity* e = scene.Find(id);
    game_production::Component* c = e ? e->FindComponent(type.name, nth) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

// 関節の相手にできる (剛体を持つ) 物。持たない端は世界に留める (関節の「つなぐ相手」が空)。
EntityRef BodyRef(const game_production::Scene& scene, int id) {
    const game_production::SceneEntity* e = scene.Find(id);
    return e && e->FindComponent(reflect::TypeOf<Rigidbody>().name) ? EntityRef{static_cast<uint64_t>(id)} : EntityRef{};
}

}  // namespace

int MakeChain(game_production::Scene& scene, int a, int b, const ChainOptions& options, const std::string& chainName, const std::string& linkName,
              const std::string& lookName) {
    const auto ea = ChainEndOf(scene, a), eb = ChainEndOf(scene, b);
    if (a == b || !ea || !eb || ea->flat != eb->flat) return 0;
    const std::optional<ChainLayout> layout = LayOutChain(ea->position, eb->position, ea->flat, options);
    if (!layout || !scene.AllowsMultiple(reflect::TypeOf<Joint>().name)) return 0;  // (最後の輪は関節を 2 つ持つ)
    const bool flat = layout->flat;

    // 置く: 親は 2 つの真ん中 (回さない)、輪はそこから見た位置 (= ワールド - 真ん中)。
    auto place = [&](int id, Vec3 position, Vec3 rotation) {
        if (flat) {
            if (space2d::Transform2D* t = AddNew<space2d::Transform2D>(scene, id)) {
                t->position = {position.x, position.y};
                t->rotation = rotation.z;
            }
        } else if (space3d::Transform* t = AddNew<space3d::Transform>(scene, id)) {
            t->position = position;
            t->rotation = rotation;
        }
    };
    const int parent = scene.Create(chainName);
    place(parent, layout->center, {0, 0, 0});

    const JointKind kind = options.joint == ChainJoint::Hinge ? JointKind::Hinge : JointKind::Ball;
    int previous = 0;
    for (size_t i = 0; i < layout->links.size(); ++i) {
        const ChainLink& link = layout->links[i];
        const int id = scene.Create(std::format("{} {}", linkName, i + 1), parent);
        place(id, JointSub(link.position, layout->center), link.rotation);
        if (Rigidbody* body = AddNew<Rigidbody>(scene, id)) body->mass = std::max(options.mass, 0.001f);
        if (flat) {
            if (Collider2D* c = AddNew<Collider2D>(scene, id)) {
                c->shape = options.shape == ChainLinkShape::Box ? Shape2D::Box : options.shape == ChainLinkShape::Sphere ? Shape2D::Circle : Shape2D::Capsule;
                c->size = {layout->boxSize.x, layout->boxSize.y};
                c->radius = layout->radius;
                c->height = layout->capsuleHeight;
            }
        } else if (Collider* c = AddNew<Collider>(scene, id)) {
            c->shape = options.shape == ChainLinkShape::Box ? Shape::Box : options.shape == ChainLinkShape::Sphere ? Shape::Sphere : Shape::Capsule;
            c->size = layout->boxSize;
            c->radius = layout->radius;
            c->height = layout->capsuleHeight;
        }
        // 見た目: 輪の子に、コライダーと同じ大きさの形 (3D: メッシュの形は大きさ 1・カプセルは高さ 2。
        // 2D: スプライトの色の四角 = 形を囲む四角)。子は剛体を持たないので輪と一緒に動く。
        const int look = scene.Create(lookName, id);
        const float d = layout->radius * 2;
        if (flat) {
            if (space2d::Transform2D* t = AddNew<space2d::Transform2D>(scene, look)) {
                t->scale = options.shape == ChainLinkShape::Box      ? Vec2{layout->boxSize.x, layout->boxSize.y}
                           : options.shape == ChainLinkShape::Sphere ? Vec2{d, d}
                                                                     : Vec2{d, std::max(layout->capsuleHeight, d)};
            }
            AddNew<game_x_2d::Sprite>(scene, look);
        } else {
            if (space3d::Transform* t = AddNew<space3d::Transform>(scene, look)) {
                t->scale = options.shape == ChainLinkShape::Box      ? layout->boxSize
                           : options.shape == ChainLinkShape::Sphere ? Vec3{d, d, d}
                                                                     : Vec3{d, std::max(layout->capsuleHeight, d) * 0.5f, d};
            }
            if (game_x_3d::MeshRenderer* m = AddNew<game_x_3d::MeshRenderer>(scene, look)) {
                m->shape = options.shape == ChainLinkShape::Box      ? game_x_3d::MeshShape::Box
                           : options.shape == ChainLinkShape::Sphere ? game_x_3d::MeshShape::Sphere
                                                                     : game_x_3d::MeshShape::Capsule;
            }
        }
        auto join = [&](EntityRef other, Vec3 anchor) {
            if (Joint* j = AddNew<Joint>(scene, id)) {
                j->kind = kind;
                j->other = other;
                j->anchor = anchor;
                j->axis = layout->axis;
            }
        };
        join(i == 0 ? BodyRef(scene, a) : EntityRef{static_cast<uint64_t>(previous)}, link.startAnchor);
        if (i + 1 == layout->links.size()) join(BodyRef(scene, b), link.endAnchor);
        previous = id;
    }
    return parent;
}

}  // namespace rm::physics
