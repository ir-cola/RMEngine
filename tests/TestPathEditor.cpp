// 道のエディターの純粋な計算 (plugins/rm_engine/paths/editor/PathEdit.h。docs/PATH.md 6 章) のテスト:
// 線を出す道の物・枠の行き来・曲線の点・マウスの下の点と線・点を足す所・試し見の進み・置き場所と向き。

#include "Test.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/paths/editor/PathEdit.h"
#include "rm_engine/paths/runtime/PathComponents.h"
#include "rm_engine/paths/runtime/PathMath.h"

#include <cmath>
#include <optional>
#include <vector>

using namespace rm;
using namespace rm::path;
using game_production::Scene;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
bool Near(const Vec3& a, const Vec3& b, float eps = 1e-3f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }

template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}

Path Straight(std::vector<Vec3> at, PathShape shape = PathShape::Line, bool smooth = false) {
    Path p;
    p.shape = shape;
    p.smooth = smooth;
    p.points.clear();
    for (const Vec3& v : at) {
        PathPoint pt;
        pt.position = v;
        p.points.push_back(pt);
    }
    return p;
}

}  // namespace

RM_TEST(PathEditor_ShownPaths) {
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<Path>(), &reflect::TypeOf<PathFollower>()});
    const int road = s.Create("道");
    const int other = s.Create("別の道");
    const int walker = s.Create("歩く物");
    const int lost = s.Create("道の無い物");
    Add<Path>(s, road);
    Add<Path>(s, other);
    Add<PathFollower>(s, walker).path.id = static_cast<uint64_t>(road);
    Add<PathFollower>(s, lost).path.id = static_cast<uint64_t>(walker);  // (道を持たない物を指す)
    // 道そのもの・動く物の道。同じ道は 1 回、見つけた順。
    CHECK((ShownPaths(s, std::vector<int>{walker, road}) == std::vector<int>{road}));
    CHECK((ShownPaths(s, std::vector<int>{other, walker}) == std::vector<int>{other, road}));
    CHECK(ShownPaths(s, std::vector<int>{lost}).empty());
    CHECK(FollowedPath(s, *FollowerOn(s, lost)) == 0);
    CHECK(PathOn(s, walker) == nullptr);
}

RM_TEST(PathEditor_FrameRoundTrip) {
    // 回して大きさを変えた枠: ワールド → 道の物から見た位置 → ワールド が元に戻る。
    PathFrame f;
    f.origin = {1, 2, 3};
    f.x = {0, 0, -2};  // (Y のまわりに 90 度・大きさ 2)
    f.y = {0, 2, 0};
    f.z = {2, 0, 0};
    const Vec3 local{1, 0.5f, -1};
    const Vec3 world = FrameToWorld(f, local);
    CHECK(Near(world, {1 - 2, 2 + 1, 3 - 2}));
    const auto back = FrameToLocal(f, world);
    CHECK(back && Near(*back, local));
    // つぶれた枠 (大きさ 0) は戻せない。
    PathFrame flat = f;
    flat.z = {0, 0, 0};
    CHECK(!FrameToLocal(flat, world));
}

RM_TEST(PathEditor_CurvePoints) {
    // 線: 始めから終わりまで、道のりで等しく分ける。
    const PathLine line = BakePath(Straight({{0, 0, 0}, {4, 0, 0}}), false);
    const std::vector<Vec3> pts = CurvePoints(line, 4);
    CHECK(pts.size() == 5);
    CHECK(Near(pts.front(), {0, 0, 0}) && Near(pts[1], {1, 0, 0}) && Near(pts.back(), {4, 0, 0}));
    // 輪: 最後は最初と同じ所 (閉じた線)。
    const PathLine loop = BakePath(Straight({{0, 0, 0}, {2, 0, 0}, {2, 0, 2}}, PathShape::Loop), false);
    const std::vector<Vec3> lp = CurvePoints(loop, CurveSampleCount(loop));
    CHECK(CurveSampleCount(loop) == 48);
    CHECK(Near(lp.front(), lp.back()));
    // 円 (3D: X-Z の面)。
    Path circle;
    circle.shape = PathShape::Circle;
    circle.radius = 2;
    const PathLine c = BakePath(circle, false);
    const std::vector<Vec3> cp = CurvePoints(c, CurveSampleCount(c));
    CHECK(cp.size() == 65);
    for (const Vec3& v : cp) CHECK(Near(std::hypot(v.x, v.z), 2.f) && Near(v.y, 0.f));
    // 使えない道 (点が 1 つ): 空。
    CHECK(CurvePoints(BakePath(Straight({{1, 1, 1}}), false), 8).empty());
}

RM_TEST(PathEditor_ScreenHits) {
    const std::vector<std::optional<Vec2>> pts{Vec2{0, 0}, std::nullopt, Vec2{10, 0}, Vec2{10, 10}};
    CHECK(NearestScreenPoint(pts, {9, 1}, 5) == 2);
    CHECK(NearestScreenPoint(pts, {30, 30}, 5) == -1);
    // 折れ線: 目の後ろの点 (nullopt) をはさむ線は飛ばす。
    const auto hit = NearestOnPolyline(pts, {12, 4}, 5);
    CHECK(hit && hit->index == 2 && Near(hit->t, 0.4f) && Near(hit->distance, 2.f));
    CHECK(!NearestOnPolyline(pts, {4, 1}, 5));  // (0 → 1 と 1 → 2 は点が無い)
}

RM_TEST(PathEditor_InsertPoint) {
    Path p = Straight({{0, 0, 0}, {4, 0, 0}, {4, 0, 4}});
    p.points[1].speed = 0.5f;
    p.points[1].wait = 2;
    const PathLine line = BakePath(p, false);
    // 2 つ目の区間の真ん中: 点 2 の前に入る。速さの倍率は区間のもの、止まるはしない。
    CHECK(InsertIndexAt(line, 6) == 2);
    CHECK(InsertIndexAt(line, 1) == 1);
    const PathPoint added = InsertedPoint(p, 2, {4, 0, 2});
    CHECK(Near(added.speed, 0.5f) && added.wait == 0 && added.event.empty() && Near(added.position, {4, 0, 2}));
    // 輪の最後の区間 (最後の点 → 最初の点): 末尾に入る。
    const PathLine loop = BakePath(Straight({{0, 0, 0}, {4, 0, 0}, {4, 0, 4}}, PathShape::Loop), false);
    CHECK(InsertIndexAt(loop, loop.length - 0.5f) == 3);
    // 円には点が無い。
    Path circle;
    circle.shape = PathShape::Circle;
    CHECK(InsertIndexAt(BakePath(circle, false), 1) == -1);
}

RM_TEST(PathEditor_StepPreview) {
    Path p = Straight({{0, 0, 0}, {4, 0, 0}, {8, 0, 0}});
    p.points[1].speed = 0.5f;  // 2 つ目の区間は半分の速さ
    const PathLine line = BakePath(p, false);
    PathFollower f;
    f.speed = 2;
    f.end = PathEnd::Stop;
    PreviewRun run;
    run.playing = true;
    StepPreview(line, p, f, 1, run);
    CHECK(Near(run.distance, 2) && run.playing);
    run.distance = 5;
    StepPreview(line, p, f, 1, run);  // (5 → 6: 倍率 0.5)
    CHECK(Near(run.distance, 6));
    StepPreview(line, p, f, 10, run);  // 端で止まる
    CHECK(Near(run.distance, 8) && !run.playing);
    // 始めに戻る。
    f.end = PathEnd::Loop;
    run = {7, 1, true};
    StepPreview(line, p, f, 4, run);  // 7 + 2 * 4 * 0.5 = 11 → 3
    CHECK(Near(run.distance, 3) && run.playing);
    // 折り返す: 行き過ぎた分だけ戻り、向きが変わる。
    f.end = PathEnd::PingPong;
    run = {7, 1, true};
    StepPreview(line, p, f, 4, run);  // 7 + 4 = 11 → 8 - 3 = 5
    CHECK(Near(run.distance, 5) && run.dir == -1 && run.playing);
    // マイナスの速さは逆に進む。
    f.speed = -2;
    f.end = PathEnd::Stop;
    run = {1, 1, true};
    StepPreview(line, p, f, 1, run);
    CHECK(Near(run.distance, 0) && !run.playing);
    // 使えない道・止まっている: 進まない。
    run = {0, 1, true};
    StepPreview(BakePath(Straight({{0, 0, 0}}), false), p, f, 1, run);
    CHECK(!run.playing);
}

RM_TEST(PathEditor_FollowerPose) {
    const Path p = Straight({{0, 0, 0}, {4, 0, 0}});
    const PathLine line = BakePath(p, false);
    PathFrame frame;
    frame.origin = {10, 0, 0};
    frame.x = {0, 0, 2};  // (Y のまわりに -90 度・大きさ 2: 道の +X はワールドの +Z)
    frame.y = {0, 2, 0};
    frame.z = {-2, 0, 0};
    PathFollower f;
    f.facing = PathFacing::Forward;
    f.offset = {0, 1, 0};  // (道の物の向きで。大きさは掛けない)
    const FollowerPose pose = FollowerPoseAt(line, frame, f, 2, 1, false);
    CHECK(Near(pose.position, {10, 1, 4}));
    CHECK(pose.face && Near(*pose.face, {0, 0, 1}));
    // 逆に進むときは後ろを向く。
    const FollowerPose back = FollowerPoseAt(line, frame, f, 2, -1, false);
    CHECK(back.face && Near(*back.face, {0, 0, -1}));
    // 向きを変えない: 向きは無い。中心を向く: 道の物の原点へ。
    f.facing = PathFacing::Keep;
    CHECK(!FollowerPoseAt(line, frame, f, 2, 1, false).face);
    f.facing = PathFacing::CenterFlat;
    const FollowerPose center = FollowerPoseAt(line, frame, f, 2, 1, false);
    CHECK(center.face && Near(*center.face, {0, 0, -1}));
}
