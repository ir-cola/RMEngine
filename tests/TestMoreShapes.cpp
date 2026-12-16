// 形を増やすの残り (docs/NEXT_DESIGN.md 3 章。2026-12-11): 3D のアーチ (メッシュ・かけら・当たり)、楕円の円柱・円錐の当たり、
// 2D の図形 (space2d の Figure.h: 長方形・円・直角三角形・半円・台形・凸の多角形)、コライダー (2D) の新しい形と
// 「図形に合わせる」、描く部品「図形 (2D)」の置き方。

#include "Test.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_2d/runtime/Figure2D.h"
#include "rm_engine/game_x_2d/runtime/World2D.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/Shapes.h"
#include "rm_engine/space2d/runtime/Figure.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Primitives.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

using namespace rm;
using game_production::Scene;

namespace {

constexpr float kPi = std::numbers::pi_v<float>;
bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
bool NearRel(float a, float b, float rel) { return std::fabs(a - b) <= rel * std::fabs(b); }

// 閉じたメッシュの体積 (三角形ごとに原点との四面体を足す: 表が外向きなら +)。
float VolumeOf(const space3d::MeshData& m) {
    double v = 0;
    for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        const Vec3 a = m.vertices[m.indices[i]].position, b = m.vertices[m.indices[i + 1]].position, c = m.vertices[m.indices[i + 2]].position;
        v += static_cast<double>(a.x) * (b.y * c.z - b.z * c.y) - a.y * (b.x * c.z - b.z * c.x) + a.z * (b.x * c.y - b.y * c.x);
    }
    return static_cast<float>(v / 6.0);
}

// アーチの正面の面積 (脚 2 本 + 弧の四角 segments 個) の式。
float ArchArea(float t, int n) {
    const float R = 0.5f, r = 0.5f - t;
    return 2 * t * 0.5f + static_cast<float>(n) * 0.5f * std::sin(kPi / static_cast<float>(n)) * (R * R - r * r);
}

template <class T>
T& Get(Scene& s, int id) {
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}
template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return Get<T>(s, id);
}

Scene NewScene() {
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<physics::Rigidbody>(),
                         &reflect::TypeOf<physics::Collider>(), &reflect::TypeOf<physics::Collider2D>(), &reflect::TypeOf<game_x_3d::MeshRenderer>(),
                         &reflect::TypeOf<game_x_2d::Figure2D>()});
    return s;
}

}  // namespace

// --- 3D: アーチ ---------------------------------------------------------------------------------

// かけら: 数 (脚 2 + 弧)・反時計回り・隣とすき間なくつながる (同じ点)・欄の範囲。
RM_TEST(MoreShapes_ArchPiecesTouch) {
    using space3d::ArchParams;
    for (const ArchParams p : {ArchParams{}, ArchParams{0.05f, 4}, ArchParams{0.5f, 32}}) {
        const auto pieces = space3d::ArchPieces(p);
        CHECK(pieces.size() == static_cast<size_t>(p.segments) + 2);
        bool ccw = true, joined = true;
        for (size_t k = 0; k < pieces.size(); ++k) {
            ccw = ccw && space2d::SignedArea(pieces[k]) > 0;
            if (k + 1 < pieces.size()) joined = joined && pieces[k][1] == pieces[k + 1][0] && pieces[k][2] == pieces[k + 1][3];
        }
        CHECK(ccw);
        CHECK(joined);
        // 脚は床 (y = -0.5) から弧の付け根 (y = 0) まで、外の幅 1。
        CHECK(Near(pieces.front()[0].x, 0.5f) && Near(pieces.front()[0].y, -0.5f) && Near(pieces.back()[1].x, -0.5f) && Near(pieces.back()[1].y, -0.5f));
        float area = 0;
        for (const auto& q : pieces) area += space2d::SignedArea(q);
        CHECK(NearRel(area, ArchArea(space3d::Clamped(p).thickness, p.segments), 1e-3f));
    }
    const ArchParams c = space3d::Clamped({0.7f, 2});
    CHECK(Near(c.thickness, 0.5f) && c.segments == 4);
    CHECK(Near(space3d::Clamped({0.123f, 100}).thickness, 0.12f) && space3d::Clamped({0.123f, 100}).segments == 32);
}

// メッシュ: 頂点と三角形の数・大きさ・表が外・体積 (= 正面の面積 x 奥行き 1)。欄で形が変わる。
RM_TEST(MoreShapes_ArchMesh) {
    using space3d::Shape;
    const space3d::MeshData m = space3d::ShapeMesh(Shape::Arch);
    const size_t n = 12;
    CHECK(m.vertices.size() == (n + 2) * 8 + (n + 3) * 4 + 8);
    CHECK(m.indices.size() == (n + 2) * 12 + (n + 2) * 12 + 12);
    CHECK(space3d::IndicesInRange(m, nullptr));
    CHECK(Near(m.min.x, -0.5f) && Near(m.max.x, 0.5f) && Near(m.min.y, -0.5f) && Near(m.max.y, 0.5f) && Near(m.min.z, -0.5f) && Near(m.max.z, 0.5f));
    CHECK(NearRel(VolumeOf(m), ArchArea(0.2f, 12), 1e-3f));
    const space3d::MeshData thick = space3d::ShapeMesh(Shape::Arch, {0.4f, 6});
    CHECK(NearRel(VolumeOf(thick), ArchArea(0.4f, 6), 1e-3f));
    // 太さ 0.5: 内の弧は 1 点に縮む (面積の無い三角形は作らない)。体積は正しい。
    const space3d::MeshData full = space3d::ShapeMesh(Shape::Arch, {0.5f, 8});
    CHECK(NearRel(VolumeOf(full), ArchArea(0.5f, 8), 1e-3f));
    CHECK(game_x_3d::ShapeOf(game_x_3d::MeshShape::Arch) == Shape::Arch);
    game_x_3d::MeshRenderer mr;
    mr.archThickness = 0.9f;
    mr.archSegments = 3;
    CHECK(game_x_3d::ArchOf(mr) == (space3d::ArchParams{0.5f, 4}));
}

// Jolt の形: かけらの寄せ集めの体積はメッシュと同じ。メッシュの部品の欄を名前で読む。アーチはメッシュのコライダー。
RM_TEST(MoreShapes_ArchCollider) {
    CHECK(NearRel(physics::ArchVolume(0.2f, 12), ArchArea(0.2f, 12), 0.01f));
    CHECK(NearRel(physics::ArchVolume(0.35f, 20), ArchArea(0.35f, 20), 0.01f));
    CHECK(physics::ColliderShapeFor(space3d::Shape::Arch) == physics::Shape::Mesh);
    CHECK(physics::PrimitiveNamed("Arch") == space3d::Shape::Arch);
    Scene s = NewScene();
    const int id = s.Create("arch");
    auto& mr = Add<game_x_3d::MeshRenderer>(s, id);
    mr.shape = game_x_3d::MeshShape::Arch;
    mr.archThickness = 0.3f;
    mr.archSegments = 16;
    const physics::MeshSource src = physics::MeshOf(*s.Find(id));
    CHECK(src.primitive == space3d::Shape::Arch && Near(src.arch.thickness, 0.3f) && src.arch.segments == 16);
}

// 世界: アーチ (4 倍) の門の中は光線が通り抜け、脚には当たる。動くアーチも (寄せ集めのまま) 床に立つ。
RM_TEST(MoreShapes_ArchInTheWorld) {
    Scene s = NewScene();
    const int floor = s.Create("floor");
    Add<space3d::Transform>(s, floor).position = {0, -0.5f, 0};
    Add<physics::Collider>(s, floor).size = {40, 1, 40};
    auto arch = [&](Vec3 at, bool moves) {
        const int id = s.Create("arch");
        auto& t = Add<space3d::Transform>(s, id);
        t.position = at;
        t.scale = {4, 4, 1};
        Add<game_x_3d::MeshRenderer>(s, id).shape = game_x_3d::MeshShape::Arch;
        physics::FitCollider(Add<physics::Collider>(s, id), physics::Shape::Mesh, space3d::Shape::Arch);
        if (moves) Add<physics::Rigidbody>(s, id).motion = physics::Motion::Dynamic;
        return id;
    };
    const int gate = arch({0, 2, 0}, false);
    const int falling = arch({12, 4, 0}, true);
    physics::PhysicsWorld w;
    for (int i = 0; i < 180; ++i) w.Step(s, 1.f / 60.f, {0, -9.81f, 0}, nullptr, nullptr);
    // 門 (外の幅 4・内の半径 4 x 0.3 = 1.2): 真ん中の高さ 1 は通る、脚 (x = 1.6) と弧の上は当たる。
    const auto through = w.Raycast({0, 1, -5}, {0, 0, 1}, 10);
    CHECK(!through || through->entity != gate);
    const auto leg = w.Raycast({1.6f, 1, -5}, {0, 0, 1}, 10);
    CHECK(leg && leg->entity == gate && Near(leg->distance, 4.5f, 0.05f));
    const auto top = w.Raycast({0, 10, 0}, {0, -1, 0}, 20);
    CHECK(top && top->entity == gate && Near(top->point.y, 4, 0.05f));
    // 動くアーチ: 脚で床に立つ (中心の高さ = 大きさ 4 の半分)。
    CHECK(Near(Get<space3d::Transform>(s, falling).position.y, 2, 0.08f));
}

// --- 3D: 楕円の円柱・円錐 -----------------------------------------------------------------------

// 横の大きさが X と Z で違うときは楕円 (24 角) の凸包: はみ出さない。そろっていれば今までの円。
RM_TEST(MoreShapes_EllipseCylinderAndCone) {
    using physics::ShapeDims;
    physics::Collider c;
    c.shape = physics::Shape::Cylinder;
    c.radius = 0.5f;
    c.height = 1;
    ShapeDims d = physics::DimsOf(c, {2, 1, 1});
    CHECK(d.kind == ShapeDims::Kind::Cylinder && d.ellipse && Near(d.half.x, 1) && Near(d.half.z, 0.5f) && Near(d.radius, 1));
    CHECK(physics::EllipsePoints(d).size() == static_cast<size_t>(physics::kEllipseSides) * 2);
    // 24 角の楕円の面積 x 高さ (真の楕円 pi x 1 x 0.5 の 99% 以上・大きい方の円 pi の半分ほど)。
    const float polygonArea = 0.5f * physics::kEllipseSides * std::sin(2 * kPi / physics::kEllipseSides) * 1.f * 0.5f;
    const float v = physics::ShapeVolume(d);
    CHECK(NearRel(v, polygonArea, 0.01f));
    CHECK(v < kPi * 0.5f * 1.001f && v > kPi * 0.5f * 0.98f);
    // 線: 輪は X に 1、Z に 0.5 まで。
    std::vector<physics::Segment> lines;
    physics::Outline(d, physics::Pose{}, false, lines);
    float maxX = 0, maxZ = 0;
    for (const physics::Segment& l : lines) maxX = std::max(maxX, std::fabs(l.a.x)), maxZ = std::max(maxZ, std::fabs(l.a.z));
    CHECK(Near(maxX, 1) && Near(maxZ, 0.5f));
    // 円錐: 底の 24 点と先。体積は柱の 3 分の 1。
    c.shape = physics::Shape::Cone;
    d = physics::DimsOf(c, {1, 2, 3});
    CHECK(d.kind == ShapeDims::Kind::Cone && d.ellipse && Near(d.half.x, 0.5f) && Near(d.half.z, 1.5f));
    CHECK(physics::EllipsePoints(d).size() == static_cast<size_t>(physics::kEllipseSides) + 1);
    const float coneBase = 0.5f * physics::kEllipseSides * std::sin(2 * kPi / physics::kEllipseSides) * 0.5f * 1.5f;
    CHECK(NearRel(physics::ShapeVolume(d), coneBase * 2 / 3, 0.02f));
    // そろった大きさ: 楕円にしない (Jolt の円柱そのもの)。
    c.shape = physics::Shape::Cylinder;
    d = physics::DimsOf(c, {2, 1, 2});
    CHECK(!d.ellipse && Near(d.radius, 1));
    CHECK(NearRel(physics::ShapeVolume(d), kPi * 1 * 1 * 1, 0.01f));
}

// --- 2D: 図形の点 -------------------------------------------------------------------------------

// 点の数・面積・反時計回り・直角の位置 (負の大きさで鏡に映すと右下)・へこんだ点。
RM_TEST(MoreShapes_FigureOutlines) {
    using space2d::FigureKind;
    space2d::FigureParams p;
    p.size = {2, 1};
    auto ccw = [](const std::vector<Vec2>& pts) { return space2d::SignedArea(pts) > 0; };
    std::vector<Vec2> o = space2d::FigureOutline(FigureKind::Rect, p);
    CHECK(o.size() == 4 && Near(space2d::SignedArea(o), 2) && ccw(o));
    o = space2d::FigureOutline(FigureKind::RightTriangle, p);
    CHECK(o.size() == 3 && Near(space2d::SignedArea(o), 1) && ccw(o));
    CHECK(std::find(o.begin(), o.end(), Vec2{-1, -0.5f}) != o.end());  // 直角は左下
    o = space2d::FigureOutline(FigureKind::RightTriangle, p, {-1, 1});
    CHECK(o.size() == 3 && ccw(o) && std::find(o.begin(), o.end(), Vec2{1, -0.5f}) != o.end());  // 鏡: 直角は右下
    o = space2d::FigureOutline(FigureKind::RightTriangle, p, {1, -1});
    CHECK(ccw(o) && std::find(o.begin(), o.end(), Vec2{-1, 0.5f}) != o.end());  // 上下の鏡: 左上
    // 円 (48 点)・半円 (25 点。平らな辺が下、囲む箱の中心が原点)。
    p.size = {1, 1};
    o = space2d::FigureOutline(FigureKind::Circle, p);
    CHECK(o.size() == 48 && ccw(o) && NearRel(space2d::SignedArea(o), kPi * 0.25f, 0.01f));
    o = space2d::FigureOutline(FigureKind::SemiCircle, p);
    CHECK(o.size() == 25 && ccw(o) && NearRel(space2d::SignedArea(o), kPi * 0.125f, 0.01f));
    float lo = 1, hi = -1;
    for (const Vec2& q : o) lo = std::min(lo, q.y), hi = std::max(hi, q.y);
    CHECK(Near(lo, -0.25f) && Near(hi, 0.25f));
    // 台形: (下 + 上) / 2 x 高さ。上の辺 0 は三角形、ずれは上の辺だけを動かす。
    p.topRatio = 0.5f;
    o = space2d::FigureOutline(FigureKind::Trapezoid, p);
    CHECK(o.size() == 4 && Near(space2d::SignedArea(o), 0.75f) && ccw(o));
    p.topRatio = 0;
    p.topShift = 0.5f;
    o = space2d::FigureOutline(FigureKind::Trapezoid, p);
    CHECK(o.size() == 3 && Near(space2d::SignedArea(o), 0.5f) && std::find(o.begin(), o.end(), Vec2{0.5f, 0.5f}) != o.end());
    // 凸の多角形: へこんだ点 (0, 0.2) は除く。時計回りに並べても反時計回りになる。
    const std::vector<Vec2> pts{{-1, 1}, {1, 1}, {0, 0.2f}, {1, -1}, {-1, -1}};
    p.points = pts;
    bool dropped = false;
    o = space2d::FigureOutline(FigureKind::Polygon, p, {1, 1}, &dropped);
    CHECK(dropped && o.size() == 4 && Near(space2d::SignedArea(o), 4));
    const std::vector<Vec2> line{{0, 0}, {1, 1}, {2, 2}};
    p.points = line;
    CHECK(space2d::FigureOutline(FigureKind::Polygon, p, {1, 1}, &dropped).empty());
    CHECK(space2d::ConvexHull({{0, 0}, {1, 0}}).empty());
}

// --- 2D: コライダー -----------------------------------------------------------------------------

// 新しい形は多角形 (点に符号付きの大きさを掛ける)。図形に合わせる: 長方形は箱、丸い円は円、ほかは多角形、図形が無いと形なし。
RM_TEST(MoreShapes_Collider2DShapes) {
    using physics::Shape2D;
    using physics::ShapeDims;
    physics::Collider2D c;
    c.shape = Shape2D::RightTriangle;
    c.size = {2, 1};
    ShapeDims d = physics::DimsOf(c, {-1, 2, 1});
    CHECK(d.kind == ShapeDims::Kind::Polygon && d.polygon.size() == 3 && space2d::SignedArea(d.polygon) > 0);
    CHECK(std::find(d.polygon.begin(), d.polygon.end(), Vec2{1, -1}) != d.polygon.end());  // 鏡: 直角は右下
    CHECK(NearRel(physics::ShapeVolume(d), 2.f * physics::kPlaneHalfDepth * 2, 0.01f));  // 面積 2 x 厚さ 1
    c.shape = Shape2D::SemiCircle;
    c.radius = 1;
    d = physics::DimsOf(c, {1, 1, 1});
    CHECK(d.polygon.size() == 25 && NearRel(space2d::SignedArea(d.polygon), kPi * 0.5f, 0.01f));
    c.shape = Shape2D::Trapezoid;
    c.size = {1, 1};
    d = physics::DimsOf(c, {1, 1, 1});
    CHECK(d.polygon.size() == 4 && Near(space2d::SignedArea(d.polygon), 0.75f));
    c.shape = Shape2D::Polygon;
    d = physics::DimsOf(c, {1, 1, 1});
    CHECK(d.polygon.size() == 5 && !physics::NoShape(d));
    std::vector<physics::Segment> lines;
    physics::Outline(d, physics::Pose{}, true, lines);
    CHECK(lines.size() == 5);
    // 図形に合わせる。
    Scene s = NewScene();
    const int id = s.Create("figure");
    c.shape = Shape2D::Figure;
    CHECK(physics::NoShape(physics::DimsOf(c, {1, 1, 1}, s.Find(id))));  // 図形 (2D) が無い
    auto& f = Add<game_x_2d::Figure2D>(s, id);
    f.size = {2, 3};
    d = physics::DimsOf(c, {1, 1, 1}, s.Find(id));
    CHECK(d.kind == ShapeDims::Kind::Box && Near(d.half.x, 1) && Near(d.half.y, 1.5f));
    f.shape = game_x_2d::FigureShape::Circle;
    f.size = {2, 2};
    d = physics::DimsOf(c, {1, 1, 1}, s.Find(id));
    CHECK(d.kind == ShapeDims::Kind::Sphere && Near(d.radius, 1));
    d = physics::DimsOf(c, {2, 1, 1}, s.Find(id));  // 横に伸ばした円: 楕円の多角形
    CHECK(d.kind == ShapeDims::Kind::Polygon && d.polygon.size() == 48);
    f.shape = game_x_2d::FigureShape::RightTriangle;
    d = physics::DimsOf(c, {1, -1, 1}, s.Find(id));
    CHECK(d.kind == ShapeDims::Kind::Polygon && d.polygon == game_x_2d::OutlineOf(f, {1, -1}));
}

// 世界: 動く直角三角形 (2D) が床に落ちて、平らな辺で止まる (重心ではなく辺で: 底は床の上)。
RM_TEST(MoreShapes_TriangleFallsIn2D) {
    Scene s = NewScene();
    const int floor = s.Create("floor");
    Add<space2d::Transform2D>(s, floor).position = {0, -0.5f};
    Add<physics::Collider2D>(s, floor).size = {40, 1};
    const int tri = s.Create("tri");
    Add<space2d::Transform2D>(s, tri).position = {0, 3};
    auto& c = Add<physics::Collider2D>(s, tri);
    c.shape = physics::Shape2D::RightTriangle;
    c.size = {1, 1};
    Add<physics::Rigidbody>(s, tri).motion = physics::Motion::Dynamic;
    physics::PhysicsWorld w;
    for (int i = 0; i < 180; ++i) w.Step(s, 1.f / 60.f, {0, -9.81f, 0}, nullptr, nullptr);
    const auto& t = Get<space2d::Transform2D>(s, tri);
    CHECK(Near(t.position.y, 0.5f, 0.05f) && Near(std::remainder(t.rotation, 360.f), 0, 2));
}

// --- 2D: 描く部品 -------------------------------------------------------------------------------

// 図形 (2D) はスプライトと同じ並びに入る: 多角形・色・縁・囲む箱・並び順。面積の無い形は描かない。
RM_TEST(MoreShapes_FigurePlaced) {
    Scene s = NewScene();
    const int id = s.Create("figure");
    Add<space2d::Transform2D>(s, id);
    auto& f = Add<game_x_2d::Figure2D>(s, id);
    f.shape = game_x_2d::FigureShape::SemiCircle;
    f.size = {2, 2};
    f.color = {1, 0, 0, 1};
    f.edgeWidth = 0.1f;
    f.order = 3;
    std::vector<game_x_2d::Placed2D> placed = game_x_2d::PlaceScene(s, {});
    const game_x_2d::Placed2D* p = game_x_2d::FindPlaced(placed, id);
    CHECK(p && p->sprite && p->subOrder == 3 && p->draw.polygon.size() == 25 && p->draw.color == (Color{1, 0, 0, 1}) && Near(p->draw.edgeWidth, 0.1f));
    CHECK(p && Near(p->draw.size.x, 2.1f) && Near(p->draw.size.y, 1.1f));  // 半円の囲む箱 (2 x 1) と縁
    f.shape = game_x_2d::FigureShape::Polygon;
    f.points = {{0, 0}, {1, 1}};
    placed = game_x_2d::PlaceScene(s, {});
    p = game_x_2d::FindPlaced(placed, id);
    CHECK(p && !p->sprite);
}
