// すり抜けの矢印の純粋な計算 (plugins/rm_engine/physics/runtime/OneWayLines.h。docs/ONE_WAY.md 4 章) のテスト:
// 長さの決まり・2D の辺の真ん中 / 角 / 円の端から外へ・物と一緒に回る向き (OneWay.h)・3D の中心から外へ。

#include "Test.h"

#include "rm_engine/physics/runtime/OneWayLines.h"
#include "rm_engine/physics/runtime/OneWay.h"
#include "rm_engine/physics/runtime/Shapes.h"

#include <cmath>
#include <vector>

using namespace rm;
using namespace rm::physics;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
bool Near(const Vec3& a, const Vec3& b, float eps = 1e-3f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }

// 真ん中 `c`、幅 `w`、高さ `h` の長方形の 4 つの角 (平面 z = 0)。
std::vector<Vec3> Rect(Vec3 c, float w, float h) {
    return {{c.x - w / 2, c.y - h / 2, 0}, {c.x + w / 2, c.y - h / 2, 0}, {c.x + w / 2, c.y + h / 2, 0}, {c.x - w / 2, c.y + h / 2, 0}};
}

std::vector<Segment> Flat(const std::vector<Vec3>& points, Vec3 up) {
    std::vector<Segment> out;
    OneWayArrowFlat(points, up, out);
    return out;
}

// 矢印の形: 1 本目が軸 (`base` → 先)、残りは先から始まり、軸の向きへは戻る (外へは出ない)。
void CheckArrowShape(const std::vector<Segment>& s, size_t count, Vec3 up) {
    CHECK(s.size() == count);
    if (s.size() != count) return;
    const Vec3 tip = s[0].b;
    for (size_t i = 1; i < s.size(); ++i) {
        CHECK(Near(s[i].a, tip));
        CHECK(JointDot(JointSub(s[i].b, tip), up) < 0);
    }
}

}  // namespace

RM_TEST(OneWayLines_Length) {
    CHECK(Near(OneWayArrowLength(1), 0.4f));
    CHECK(Near(OneWayArrowLength(0.01f), kOneWayArrowMin));     // 小さい形でも見える長さ
    CHECK(Near(OneWayArrowLength(1000), kOneWayArrowMax));      // 長い床でも上限まで
    CHECK(Near(OneWayArrowLength(0), kOneWayArrowMax));         // 大きさの分からない形 (点 1 つ)
    CHECK(Near(OneWayArrowLength(std::nanf("")), kOneWayArrowMax));
}

RM_TEST(OneWayLines_FlatBoxSides) {
    const std::vector<Vec3> box = Rect({10, 5, 0}, 2, 1);  // 大きさ 2 → 外へ 0.8
    // 上: 上の辺の真ん中から上へ。
    std::vector<Segment> s = Flat(box, {0, 1, 0});
    CheckArrowShape(s, 3, {0, 1, 0});
    CHECK(Near(s[0].a, {10, 5.5f, 0}));
    CHECK(Near(s[0].b, {10, 6.3f, 0}));
    // 先の 2 本は軸の両側へ同じだけ開く。
    CHECK(Near(s[1].b.x - 10, -(s[2].b.x - 10)));
    CHECK(!Near(s[1].b.x, 10));
    // 下・右: その辺の真ん中から外へ。
    s = Flat(box, {0, -1, 0});
    CheckArrowShape(s, 3, {0, -1, 0});
    CHECK(Near(s[0].a, {10, 4.5f, 0}));
    CHECK(Near(s[0].b, {10, 3.7f, 0}));
    s = Flat(box, {1, 0, 0});
    CHECK(Near(s[0].a, {11, 5, 0}));
    CHECK(Near(s[0].b, {11.8f, 5, 0}));
    // 斜め: 一番出ている角から。
    const Vec3 diag = OneWayUpOf(Vec2{1, 1});
    s = Flat(box, diag);
    CheckArrowShape(s, 3, diag);
    CHECK(Near(s[0].a, {11, 5.5f, 0}));
    CHECK(Near(JointSub(s[0].b, s[0].a), JointMul(diag, 0.8f)));
    // 長さ 0 の向き: 上として扱う (OneWayUpOf と同じ)。
    s = Flat(box, {0, 0, 0});
    CHECK(Near(s[0].a, {10, 5.5f, 0}));
    // 原点から遠い所 (広いタイルマップの端) でも辺の真ん中。
    s = Flat(Rect({20000, -8000, 0}, 1, 1), {0, 1, 0});
    CHECK(Near(s[0].a, {20000, -7999.5f, 0}, 1e-2f));
    // 点が無い: 何も足さない。
    CHECK(Flat({}, {0, 1, 0}).empty());
}

RM_TEST(OneWayLines_FlatPolygonAndCircle) {
    // 三角形 (タイルの坂): 一番出ている角か、辺ならその真ん中から。
    const std::vector<Vec3> tri = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}};
    std::vector<Segment> s = Flat(tri, {0, 1, 0});
    CHECK(Near(s[0].a, {1, 1, 0}));
    s = Flat(tri, {1, 0, 0});  // 縦の辺 (1, 0)-(1, 1) の真ん中
    CHECK(Near(s[0].a, {1, 0.5f, 0}));
    s = Flat(tri, {0, -1, 0});  // 下の辺の真ん中
    CHECK(Near(s[0].a, {0.5f, 0, 0}));
    // 円 (物理の線と同じ Outline の点): 上へは真上の端から、斜めへはその向きの端の近くから。
    Collider2D c;
    c.shape = Shape2D::Circle;
    c.radius = 2;
    Pose pose;
    pose.position = {3, 4, 0};
    std::vector<Segment> outline;
    Outline(DimsOf(c, {1, 1, 1}), pose, true, outline);
    s = Flat(PointsOf(outline), {0, 1, 0});
    CheckArrowShape(s, 3, {0, 1, 0});
    CHECK(Near(s[0].a, {3, 6, 0}));
    CHECK(Near(JointSub(s[0].b, s[0].a), {0, kOneWayArrowMax, 0}));  // 大きさ 4 → 上限
    const Vec3 diag = OneWayUpOf(Vec2{-1, 1});
    s = Flat(PointsOf(outline), diag);
    CHECK(Near(s[0].a, JointAdd({3, 4, 0}, JointMul(diag, 2)), 0.05f));
}

RM_TEST(OneWayLines_TurnsWithTheObject) {
    // 物が 90 度 (反時計回り) 回っている: この物の「上」はワールドの左。矢印も左の辺から左へ (向きは OneWay.h の 1 か所)。
    JointFrame frame;
    frame.origin = {0, 0, 0};
    frame.x = {0, 2, 0};   // (大きさ 2 でも向きは同じ)
    frame.y = {-2, 0, 0};
    const Vec3 up = OneWayUpWorld(frame, Vec2{0, 1});
    CHECK(Near(up, {-1, 0, 0}));
    const std::vector<Segment> s = Flat(Rect({0, 0, 0}, 2, 4), up);
    CHECK(Near(s[0].a, {-1, 0, 0}));
    CHECK(s[0].b.x < -1);
}

RM_TEST(OneWayLines_Arrow3D) {
    // 1 x 2 x 1 の箱 (真ん中 (1, 1, 1)): 真ん中から、上の面 (高さ 1) を越えて 0.8 外へ。
    std::vector<Vec3> box;
    for (int i = 0; i < 8; ++i) box.push_back({(i & 1) ? 1.5f : 0.5f, (i & 2) ? 2.f : 0.f, (i & 4) ? 1.5f : 0.5f});
    std::vector<Segment> s;
    OneWayArrow3D(box, {0, 1, 0}, s);
    CheckArrowShape(s, 5, {0, 1, 0});
    CHECK(Near(s[0].a, {1, 1, 1}));
    CHECK(Near(s[0].b, {1, 2.8f, 1}));
    // 横向き: 横の面 (0.5) を越えて。
    s.clear();
    OneWayArrow3D(box, {0, 0, -1}, s);
    CHECK(Near(s[0].b, {1, 1, 1 - 0.5f - 0.8f}));
    // 点 1 つ (メッシュ): そこから上限の長さ。
    s.clear();
    OneWayArrow3D(std::vector<Vec3>{{5, 5, 5}}, {1, 0, 0}, s);
    CheckArrowShape(s, 5, {1, 0, 0});
    CHECK(Near(s[0].b, {5 + kOneWayArrowMax, 5, 5}));
    // 点が無い: 何も足さない。
    s.clear();
    OneWayArrow3D({}, {0, 1, 0}, s);
    CHECK(s.empty());
}

RM_TEST(OneWayLines_PointsOf) {
    const std::vector<Segment> segs = {{{0, 0, 0}, {1, 0, 0}}, {{1, 0, 0}, {1, 1, 0}}};
    const std::vector<Vec3> p = PointsOf(segs);
    CHECK(p.size() == 4);
    CHECK(Near(p[1], {1, 0, 0}) && Near(p[3], {1, 1, 0}));
}
