// つなぎ パーティクル × 2D (plugins/rm_engine/particles_x_2d) のテスト: 平面の物を 3D の粒の世界に置く形、
// 2D のカメラから粒のシェーダーのカメラ、スプライトとの前後、コライダー (2D) が粒の当たる形になること
// (particles_x_physics)。

#include "Test.h"

#include "rm_engine/game_x_2d/runtime/World2D.h"
#include "rm_engine/game_x_particles/runtime/CollisionShapes.h"
#include "rm_engine/game_x_particles/runtime/ParticleSystem.h"
#include "rm_engine/particles_x_2d/runtime/ParticleView2D.h"
#include "rm_engine/particles_x_physics/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space2d/runtime/View2D.h"

#include <cmath>
#include <map>
#include <vector>

using namespace rm;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

// 粒のシェーダーと同じ掛け方 (mul(ViewProj, v): 列優先) で、点をクリップ座標に。
Vec3 Clip(const particles::ViewConstants& v, Vec3 p) {
    float out[4] = {};
    const float in[4] = {p.x, p.y, p.z, 1};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) out[r] += v.viewProj[c * 4 + r] * in[c];
    }
    return {out[0] / out[3], out[1] / out[3], out[2] / out[3]};
}

}  // namespace

RM_TEST(Particles2D_PlaneWorldKeepsXYAndDepth) {
    // 動かし、回し、拡大した平面の行列: X と Y の列と位置はそのまま、Z は (0, 0, 1)。
    const space2d::Mat3 w = space2d::Translation(Vec2{3, -2}) * space2d::Rotation(90) * space2d::Scaling(Vec2{2, 1});
    const space3d::Mat4 m = particles_x_2d::PlaneWorld(w);
    const Vec3 p = space3d::TransformPoint(m, {1, 0, 0});
    const Vec2 q = space2d::TransformPoint(w, {1, 0});
    CHECK(Near(p.x, q.x) && Near(p.y, q.y) && Near(p.z, 0));
    const Vec3 deep = space3d::TransformPoint(m, {0, 0, 5});
    CHECK(Near(deep.x, 3) && Near(deep.y, -2) && Near(deep.z, 5));
}

RM_TEST(Particles2D_ViewMatchesTheSpriteScreen) {
    // 粒のカメラは、スプライトと同じ画面の式 (View2D の ToScreen) に合う: 画面の点 -> クリップの点。
    const space2d::ScreenRect r{100, 50, 400, 200};
    for (const float rotation : {0.f, 30.f, -90.f}) {
        space2d::Camera2D cam;
        cam.center = {2, 1};
        cam.zoom = 40;
        cam.rotation = rotation;
        const particles::ViewConstants v = particles_x_2d::ParticleView2D(cam, r);
        for (const Vec2 world : {Vec2{2, 1}, Vec2{5, -1}, Vec2{-3, 4}}) {
            const Vec2 s = space2d::ToScreen(cam, r, world);
            const Vec3 c = Clip(v, {world.x, world.y, 0});
            CHECK(Near(c.x, (s.x - r.x) / r.w * 2 - 1));
            CHECK(Near(c.y, 1 - (s.y - r.y) / r.h * 2));
            CHECK(Near(c.z, 0.5f));
        }
        // 奥行きに散った粒も描く幅の中 (0 .. 1)。
        CHECK(Clip(v, {0, 0, particles_x_2d::kDepthRange * 0.99f}).z < 1 && Clip(v, {0, 0, -particles_x_2d::kDepthRange * 0.99f}).z > 0);
        // 右と上は、画面の右と上のワールドでの向き (長さ 1)。
        const Vec2 o = space2d::ToScreen(cam, r, cam.center);
        const Vec2 right = space2d::ToScreen(cam, r, {cam.center.x + v.right[0], cam.center.y + v.right[1]});
        const Vec2 up = space2d::ToScreen(cam, r, {cam.center.x + v.up[0], cam.center.y + v.up[1]});
        CHECK(Near(right.x - o.x, cam.zoom, 1e-2f) && Near(right.y, o.y, 1e-2f));
        CHECK(Near(up.y - o.y, -cam.zoom, 1e-2f) && Near(up.x, o.x, 1e-2f));
        CHECK(v.right[2] == 0 && v.up[2] == 0 && v.eye[2] > particles_x_2d::kDepthRange);
    }
}

RM_TEST(Particles2D_DrawsBetweenSpritesByOrder) {
    // スプライトと同じ鍵: Transform 2D の並び順、部品の並び順、階層の順。
    game_x_2d::Placed2D back, mid, front;
    back.order = 0, back.subOrder = 0, back.tree = 0;
    mid.order = 0, mid.tree = 1;
    front.order = 0, front.subOrder = 5, front.tree = 2;
    game_x_particles::ParticleSystem smoke;
    smoke.order = 3;  // 奥の絵 (0) と手前の絵 (5) の間
    const std::vector<space2d::DrawKey> keys = {game_x_2d::DrawKeyOf(front), particles_x_2d::ParticleDrawKey(mid, smoke), game_x_2d::DrawKeyOf(back)};
    const std::vector<size_t> order = space2d::DrawOrder(keys);
    CHECK(order.size() == 3 && order[0] == 2 && order[1] == 1 && order[2] == 0);
    // Transform 2D の並び順が大きい物は、部品の並び順より先に効く。
    game_x_2d::Placed2D top;
    top.order = 1, top.tree = 1;
    smoke.order = -100;
    const std::vector<space2d::DrawKey> keys2 = {particles_x_2d::ParticleDrawKey(top, smoke), game_x_2d::DrawKeyOf(front)};
    const std::vector<size_t> order2 = space2d::DrawOrder(keys2);
    CHECK(order2.size() == 2 && order2[0] == 1 && order2[1] == 0);
}

RM_TEST(Particles2D_FlatCollidersBecomeDeepShapes) {
    // コライダー (2D): 箱は奥へ伸びた箱、円は奥への長いカプセル、カプセルは箱と 2 つの円、多角形は囲む箱。トリガーは除く。
    game_production::Scene scene;
    scene.SetComponentTypes({&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<physics::Collider2D>()});
    auto add = [&](const char* name, Vec2 pos, physics::Shape2D shape, bool trigger) {
        const int id = scene.Create(name);
        scene.AddComponent(id, reflect::TypeOf<space2d::Transform2D>());
        scene.AddComponent(id, reflect::TypeOf<physics::Collider2D>());
        auto* e = scene.Find(id);
        static_cast<space2d::Transform2D*>(e->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get())->position = pos;
        auto* c = static_cast<physics::Collider2D*>(e->FindComponent(reflect::TypeOf<physics::Collider2D>().name)->value.Get());
        c->shape = shape;
        c->trigger = trigger;
        return id;
    };
    add("箱", {1, 2}, physics::Shape2D::Box, false);
    add("円", {-3, 0}, physics::Shape2D::Circle, false);
    add("カプセル", {0, 5}, physics::Shape2D::Capsule, false);
    add("三角", {4, 4}, physics::Shape2D::RightTriangle, false);
    add("トリガー", {0, 0}, physics::Shape2D::Box, true);
    std::map<int, space3d::Mat4> worlds;
    for (const auto& e : scene.Entities()) {
        const auto* t = static_cast<const space2d::Transform2D*>(e.FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get());
        worlds[e.data.id] = particles_x_2d::PlaneWorld(space2d::WorldMatrix(space2d::Mat3{}, *t));
    }
    std::vector<particles::CollisionShape> shapes;
    particles_x_physics::GatherShapes(scene, [&](int id) -> const space3d::Mat4* { return worlds.count(id) ? &worlds[id] : nullptr; }, shapes);
    CHECK(shapes.size() == 6);  // 箱 1・円 1・カプセル 3・三角 1
    if (shapes.size() != 6) return;
    const float deep = game_x_particles::kFlatDepth;
    CHECK(shapes[0].type == particles::CollisionType::Box && Near(shapes[0].center[0], 1) && Near(shapes[0].center[1], 2) && shapes[0].center[2] == 0);
    CHECK(Near(shapes[0].sizeX, 0.5f) && Near(shapes[0].sizeY, 0.5f) && shapes[0].sizeZ == deep);
    CHECK(shapes[1].type == particles::CollisionType::Capsule && Near(shapes[1].center[0], -3) && shapes[1].axisY[2] == 1 && shapes[1].sizeY == deep);
    CHECK(shapes[2].type == particles::CollisionType::Box && shapes[3].type == particles::CollisionType::Capsule &&
          shapes[4].type == particles::CollisionType::Capsule);
    CHECK(shapes[3].center[1] > shapes[2].center[1] && shapes[4].center[1] < shapes[2].center[1]);  // 上と下の円
    CHECK(shapes[5].type == particles::CollisionType::Box && shapes[5].sizeZ == deep);
    // 3D の絵 (平面の物に場所が無い): 何もない。
    std::vector<particles::CollisionShape> none;
    particles_x_physics::GatherShapes(scene, [](int) -> const space3d::Mat4* { return nullptr; }, none);
    CHECK(none.empty());
}
