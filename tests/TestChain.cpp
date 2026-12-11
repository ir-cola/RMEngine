// 「鎖を作る」の計算 (plugins/rm_engine/physics/editor/ChainLayout.h。docs/PHYSICS_JOINTS.md 5 章) のテスト:
// 輪の並び (場所・向き・つなぐ点・大きさ)、3D の横 (ヒンジの軸) と 2D の回転、選んだ物のワールドの位置、
// シーンに作る物 (親「鎖」の下の輪、剛体・コライダー・関節、端のつなぎ方)。

#include "Test.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/physics/editor/ChainLayout.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Joint.h"
#include "rm_engine/physics/runtime/JointMath.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cmath>
#include <vector>

using namespace rm;
using namespace rm::physics;
using game_production::Scene;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
bool Near(const Vec3& a, const Vec3& b, float eps = 1e-3f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }

Scene NewScene(bool jointsMany = true) {
    Scene s;
    const std::vector<const reflect::TypeDesc*> types{&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(),
                                                      &reflect::TypeOf<Rigidbody>(),         &reflect::TypeOf<Collider>(),
                                                      &reflect::TypeOf<Collider2D>(),        &reflect::TypeOf<Joint>(),
                                                      &reflect::TypeOf<game_x_3d::MeshRenderer>(), &reflect::TypeOf<game_x_2d::Sprite>()};
    s.SetComponentTypes(types, jointsMany ? std::vector<const reflect::TypeDesc*>{&reflect::TypeOf<Joint>()} : std::vector<const reflect::TypeDesc*>{});
    return s;
}

template <class T>
T* Get(Scene& s, int id, size_t nth = 0) {
    game_production::Component* c = s.Find(id)->FindComponent(reflect::TypeOf<T>().name, nth);
    return c ? static_cast<T*>(c->value.Get()) : nullptr;
}

template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return *Get<T>(s, id);
}

// 輪の向き (Transform の回転) の回転行列の列 = 枠の軸。
void CheckTurn(const ChainLink& link) {
    const space3d::Mat4 r = space3d::RotationMatrix(link.rotation);
    CHECK(Near(Vec3{r.m[0][0], r.m[0][1], r.m[0][2]}, link.frame.x));
    CHECK(Near(Vec3{r.m[1][0], r.m[1][1], r.m[1][2]}, link.frame.y));
    CHECK(Near(Vec3{r.m[2][0], r.m[2][1], r.m[2][2]}, link.frame.z));
}

}  // namespace

RM_TEST(Chain_LayOutLevel3D) {
    ChainOptions o;
    o.count = 4;
    o.shape = ChainLinkShape::Box;
    o.thickness = 0.2f;
    o.joint = ChainJoint::Hinge;
    const auto l = LayOutChain({0, 1, 0}, {4, 1, 0}, false, o);
    CHECK(l.has_value());
    if (!l) return;
    CHECK(!l->flat);
    CHECK(Near(l->center, {2, 1, 0}));
    CHECK(Near(l->length, 1));
    CHECK(l->links.size() == 4);
    // 吊り橋の板: 幅 = 太さ x 4 (横)、長さ、厚さ。ヒンジの軸は輪の X (横)。
    CHECK(Near(l->boxSize, {0.8f, 1, 0.2f}));
    CHECK(Near(l->axis, {1, 0, 0}));
    for (size_t i = 0; i < l->links.size(); ++i) {
        const ChainLink& k = l->links[i];
        CHECK(Near(k.position, {0.5f + static_cast<float>(i), 1, 0}));
        CHECK(Near(k.frame.y, {1, 0, 0}));            // 鎖の向き
        CHECK(Near(k.frame.x.y, 0) && Near(JointDot(k.frame.x, k.frame.y), 0));  // 横は水平で、鎖に直角
        CHECK(Near(k.startAnchor, {0, -0.5f, 0}));
        CHECK(Near(k.endAnchor, {0, 0.5f, 0}));
        // つなぐ点は、隣の輪の点と同じワールドの点 (Play の関節が作るときの式: JointMath)。
        CHECK(Near(ToWorldPoint(k.frame, k.startAnchor), {static_cast<float>(i), 1, 0}));
        CHECK(Near(ToWorldPoint(k.frame, k.endAnchor), {static_cast<float>(i) + 1, 1, 0}));
        CheckTurn(k);
    }
    // ヒンジの軸 (ワールド) は水平で鎖に直角。
    const auto axis = ToWorldDirection(l->links[0].frame, l->axis);
    CHECK(axis.has_value() && Near(axis->y, 0) && Near(std::fabs(axis->z), 1));
}

RM_TEST(Chain_LayOutHangingAndSlanted3D) {
    ChainOptions o;
    o.count = 5;
    o.shape = ChainLinkShape::Capsule;
    o.thickness = 0.3f;
    o.joint = ChainJoint::Ball;
    // まっすぐ下へ: 横は世界の X。
    const auto down = LayOutChain({0, 5, 0}, {0, 0, 0}, false, o);
    CHECK(down.has_value());
    if (!down) return;
    CHECK(Near(down->links[0].frame.y, {0, -1, 0}));
    CHECK(Near(down->links[0].frame.x, {1, 0, 0}));
    CHECK(Near(down->links[0].position, {0, 4.5f, 0}));
    CHECK(Near(down->axis, {0, 1, 0}));  // 玉の関節: 鎖の向き
    CHECK(Near(down->radius, 0.15f) && Near(down->capsuleHeight, 1));
    CheckTurn(down->links[0]);
    // 斜め: 最後の輪の終わりの端がちょうど B。
    const Vec3 a{1, 2, 3}, b{-2, 6, 7};
    const auto slant = LayOutChain(a, b, false, o);
    CHECK(slant.has_value());
    if (!slant) return;
    const ChainLink& last = slant->links.back();
    CHECK(Near(ToWorldPoint(last.frame, last.endAnchor), b));
    CHECK(Near(ToWorldPoint(slant->links[0].frame, slant->links[0].startAnchor), a));
    CHECK(Near(slant->links[0].frame.x.y, 0));
    CheckTurn(last);
}

RM_TEST(Chain_LayOutFlat2D) {
    ChainOptions o;
    o.count = 3;
    o.shape = ChainLinkShape::Box;
    o.thickness = 0.25f;
    o.joint = ChainJoint::Hinge;
    // z は捨てる (平面の上)。下へ 3: 輪の Y を 180 度回した向き。
    const auto l = LayOutChain({0, 0, 5}, {0, -3, -2}, true, o);
    CHECK(l.has_value());
    if (!l) return;
    CHECK(l->flat);
    CHECK(Near(l->center, {0, -1.5f, 0}));
    CHECK(Near(l->boxSize.x, 0.25f) && Near(l->boxSize.y, 1));  // 2D の箱: 厚さ、長さ
    CHECK(Near(l->axis, {0, 0, 1}));                              // 2D のヒンジ: 奥行き
    for (const ChainLink& k : l->links) {
        CHECK(Near(k.position.z, 0));
        const Vec2 y = space2d::Rotate({0, 1}, k.rotation.z);
        CHECK(Near(y.x, 0) && Near(y.y, -1));
        const Vec2 x = space2d::Rotate({1, 0}, k.rotation.z);
        CHECK(Near(x.x, k.frame.x.x) && Near(x.y, k.frame.x.y));
    }
    // 斜め: 回転は反時計回りが +。右上 45 度へ: Y を時計回りに 45 度 (-45)。
    const auto d = LayOutChain({0, 0, 0}, {1, 1, 0}, true, o);
    CHECK(d.has_value() && Near(d->links[0].rotation.z, -45));
}

RM_TEST(Chain_LayOutEdgeCases) {
    ChainOptions o;
    CHECK(!LayOutChain({1, 1, 1}, {1, 1, 1}, false, o).has_value());  // 同じ所
    CHECK(!LayOutChain({1, 1, 0}, {1, 1, 9}, true, o).has_value());   // 平面では同じ所
    o.count = 0;  // (1 つにする)
    o.thickness = 5;
    const auto l = LayOutChain({0, 0, 0}, {2, 0, 0}, false, o);
    CHECK(l.has_value() && l->links.size() == 1);
    CHECK(l && Near(l->radius, 1));  // 長さ (2) の半分まで
}

RM_TEST(Chain_EndsInTheWorld) {
    Scene s = NewScene();
    const int holder = s.Create("台");
    auto& ht = Add<space3d::Transform>(s, holder);
    ht.position = {10, 0, 0};
    ht.scale = {2, 2, 2};
    const int child = s.Create("吊る所", holder);
    Add<space3d::Transform>(s, child).position = {1, 1, 0};
    const auto end = ChainEndOf(s, child);
    CHECK(end.has_value() && !end->flat && Near(end->position, {12, 2, 0}));
    const int flat = s.Create("平面の物");
    Add<space2d::Transform2D>(s, flat).position = {3, 4};
    const auto fe = ChainEndOf(s, flat);
    CHECK(fe.has_value() && fe->flat && Near(fe->position, {3, 4, 0}));
    const int nowhere = s.Create("位置の無い物");
    CHECK(!ChainEndOf(s, nowhere).has_value());
    CHECK(!ChainEndOf(s, 9999).has_value());
    CHECK(ChainEndsUsable(s, holder, child));
    CHECK(!ChainEndsUsable(s, child, flat));     // 3D と 2D
    CHECK(!ChainEndsUsable(s, child, nowhere));  // 位置が無い
    CHECK(!ChainEndsUsable(s, child, child));
}

RM_TEST(Chain_MakeInScene3D) {
    Scene s = NewScene();
    const int a = s.Create("天井");
    Add<space3d::Transform>(s, a).position = {0, 4, 0};
    Add<Rigidbody>(s, a).motion = Motion::Static;
    const int b = s.Create("おもり");
    Add<space3d::Transform>(s, b).position = {0, 1, 0};  // (剛体なし: 世界に留める)
    ChainOptions o;
    o.count = 3;
    o.shape = ChainLinkShape::Capsule;
    o.thickness = 0.2f;
    o.joint = ChainJoint::Ball;
    o.mass = 2.5f;
    const int chain = MakeChain(s, a, b, o, "鎖", "輪", "見た目");
    CHECK(chain != 0);
    if (!chain) return;
    CHECK(s.Find(chain)->data.name == "鎖" && s.Find(chain)->data.parent == 0);
    CHECK(Near(Get<space3d::Transform>(s, chain)->position, {0, 2.5f, 0}));
    const std::vector<int> links = s.Children(chain);
    CHECK(links.size() == 3);
    if (links.size() != 3) return;
    CHECK(s.Find(links[0])->data.name == "輪 1" && s.Find(links[2])->data.name == "輪 3");
    for (size_t i = 0; i < links.size(); ++i) {
        const int id = links[i];
        // 親から見た位置 (親は真ん中): ワールドは 4 → 1 を 3 つに分けた真ん中。
        CHECK(Near(Get<space3d::Transform>(s, id)->position, {0, 1.f - static_cast<float>(i), 0}));
        CHECK(Get<space2d::Transform2D>(s, id) == nullptr);
        CHECK(Near(Get<Rigidbody>(s, id)->mass, 2.5f) && Get<Rigidbody>(s, id)->motion == Motion::Dynamic);
        const Collider* c = Get<Collider>(s, id);
        CHECK(c && c->shape == Shape::Capsule && Near(c->radius, 0.1f) && Near(c->height, 1));
        const Joint* j = Get<Joint>(s, id);
        CHECK(j && j->kind == JointKind::Ball && Near(j->anchor, {0, -0.5f, 0}));
        // 輪 0 は A (剛体あり) へ、ほかは前の輪へ。
        CHECK(j && j->other.id == static_cast<uint64_t>(i == 0 ? a : links[i - 1]));
    }
    CHECK(s.Find(links[0])->CountComponents(reflect::TypeOf<Joint>().name) == 1);
    // 最後の輪: もう 1 つの関節で B へ。B は剛体を持たないので相手は空 (世界に留める)。
    CHECK(s.Find(links[2])->CountComponents(reflect::TypeOf<Joint>().name) == 2);
    const Joint* toB = Get<Joint>(s, links[2], 1);
    CHECK(toB && toB->other.Empty() && Near(toB->anchor, {0, 0.5f, 0}));
    // 見た目: 輪の子にコライダーと同じ大きさのカプセルのメッシュ (大きさ 1・高さ 2 の形を伸ばす)。
    const std::vector<int> looks = s.Children(links[0]);
    CHECK(looks.size() == 1);
    if (looks.size() != 1) return;
    CHECK(s.Find(looks[0])->data.name == "見た目" && Get<Rigidbody>(s, looks[0]) == nullptr);
    const game_x_3d::MeshRenderer* m = Get<game_x_3d::MeshRenderer>(s, looks[0]);
    CHECK(m && m->shape == game_x_3d::MeshShape::Capsule);
    CHECK(Near(Get<space3d::Transform>(s, looks[0])->scale, {0.2f, 0.5f, 0.2f}));
}

RM_TEST(Chain_MakeInScene2D) {
    Scene s = NewScene();
    const int a = s.Create("左");
    Add<space2d::Transform2D>(s, a).position = {-2, 0};
    Add<Rigidbody>(s, a).motion = Motion::Static;
    const int b = s.Create("右");
    Add<space2d::Transform2D>(s, b).position = {2, 0};
    Add<Rigidbody>(s, b).motion = Motion::Static;
    ChainOptions o;
    o.count = 4;
    o.shape = ChainLinkShape::Sphere;
    o.thickness = 0.4f;
    o.joint = ChainJoint::Hinge;
    const int chain = MakeChain(s, a, b, o, "鎖", "輪", "見た目");
    CHECK(chain != 0);
    if (!chain) return;
    CHECK(Get<space3d::Transform>(s, chain) == nullptr && Get<space2d::Transform2D>(s, chain) != nullptr);
    const std::vector<int> links = s.Children(chain);
    CHECK(links.size() == 4);
    if (links.size() != 4) return;
    const space2d::Transform2D* t = Get<space2d::Transform2D>(s, links[0]);
    CHECK(t && Near(t->position.x, -1.5f) && Near(t->position.y, 0) && Near(t->rotation, -90));  // (Y を右へ)
    const Collider2D* c = Get<Collider2D>(s, links[0]);
    CHECK(c && c->shape == Shape2D::Circle && Near(c->radius, 0.2f));
    CHECK(Get<Collider>(s, links[0]) == nullptr);
    const Joint* j = Get<Joint>(s, links[0]);
    CHECK(j && j->kind == JointKind::Hinge && Near(j->axis, {0, 0, 1}) && j->other.id == static_cast<uint64_t>(a));
    const Joint* toB = Get<Joint>(s, links[3], 1);
    CHECK(toB && toB->other.id == static_cast<uint64_t>(b));
    // 見た目: 2D はスプライトの四角 (球: 直径 x 直径)。
    const std::vector<int> looks = s.Children(links[0]);
    CHECK(looks.size() == 1 && Get<game_x_2d::Sprite>(s, looks[0]) != nullptr);
    if (looks.size() == 1) CHECK(Near(Get<space2d::Transform2D>(s, looks[0])->scale.x, 0.4f));
}

RM_TEST(Chain_MakeRefusesWithoutChangingTheScene) {
    Scene s = NewScene(false);  // (関節を 2 つ持てないシーン)
    const int a = s.Create("A");
    Add<space3d::Transform>(s, a);
    const int b = s.Create("B");
    Add<space3d::Transform>(s, b).position = {0, -2, 0};
    const size_t before = s.TreeOrder().size();
    CHECK(MakeChain(s, a, b, ChainOptions{}, "鎖", "輪", "見た目") == 0);
    Scene t = NewScene();
    const int c = t.Create("C");
    Add<space3d::Transform>(t, c);
    const int d = t.Create("D");
    Add<space2d::Transform2D>(t, d);
    CHECK(MakeChain(t, c, d, ChainOptions{}, "鎖", "輪", "見た目") == 0);  // 3D と 2D
    const int e = t.Create("E");
    Add<space3d::Transform>(t, e);
    CHECK(MakeChain(t, c, e, ChainOptions{}, "鎖", "輪", "見た目") == 0);  // 同じ所
    CHECK(s.TreeOrder().size() == before && t.TreeOrder().size() == 3);
}
