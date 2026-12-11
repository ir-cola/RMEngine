// 道に沿って動く (docs/PATH.md) のテスト: 道の計算 (PathMath: 長さ・直線と曲線・円・輪・向き・曲がる速さ)、
// 進め方 (PathWorld の純粋な StepFollower: 速さの倍率・点で待つ・イベント・端の決まり・逆走・始める所)、
// 3D と 2D の物が道の物ごと動く (つなぎ 道 × 3D・道 × 2D)・円の道は親の周りを回る、スクリプトの表 (rm::Path)、
// 剛体は道で動かす間だけキネマティック (道 × 物理)、道が使えない物は動かない。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/paths/runtime/Id.h"
#include "rm_engine/paths/runtime/PathComponents.h"
#include "rm_engine/paths/runtime/PathMath.h"
#include "rm_engine/paths/runtime/PathWorld.h"
#include "rm_engine/paths/runtime/Register.h"
#include "rm_engine/paths/runtime/sdk/RMPathAbi.h"
#include "rm_engine/path_x_2d/runtime/Id.h"
#include "rm_engine/path_x_2d/runtime/Register.h"
#include "rm_engine/path_x_3d/runtime/Id.h"
#include "rm_engine/path_x_3d/runtime/Register.h"
#include "rm_engine/path_x_physics/runtime/Id.h"
#include "rm_engine/path_x_physics/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::path;
using game_production::Scene;
using game_production::SystemRunner;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
bool Near(Vec3 a, Vec3 b, float eps = 1e-3f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }

template <class T>
T& Get(Scene& s, int id) {
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}
template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return Get<T>(s, id);
}

void Register(RuntimeRegistry& r, const PluginIdLiteral& id, void (*fn)(RuntimeRegistry&)) {
    r.BeginPlugin(id.Id());
    fn(r);
    r.EndPlugin();
}

void Runner(SystemRunner& runner, const RuntimeRegistry& registry) {
    const auto systems = game_production::RegisteredSystems(registry);
    runner.SetSystems(systems);
    runner.SetRegistry(&registry);
}

PathPoint Point(Vec3 at, float wait = 0, float speed = 1, std::string event = {}) {
    PathPoint p;
    p.position = at;
    p.wait = wait;
    p.speed = speed;
    p.event = std::move(event);
    return p;
}

// 0 → 10 → 20 の X の直線。
Path Straight(std::vector<PathPoint> points) {
    Path p;
    p.shape = PathShape::Line;
    p.smooth = false;
    p.points = std::move(points);
    return p;
}

PathFollower Follower(float speed, PathEnd end, float start = 0) {
    PathFollower f;
    f.speed = speed;
    f.end = end;
    f.start = start;
    return f;
}

std::vector<std::string> Names(const std::vector<PathArrival>& a) {
    std::vector<std::string> out;
    for (const PathArrival& x : a) out.push_back(x.event);
    return out;
}

}  // namespace

// --- 道の計算 (PathMath) ------------------------------------------------------------------------

RM_TEST(Path_MathStraightLineLengthPointsAndSegments) {
    const PathLine line = BakePath(Straight({Point({0, 0, 0}), Point({4, 0, 0}), Point({4, 0, 3})}), false);
    CHECK(line.Valid() && !line.closed && line.SegmentCount() == 2);
    CHECK(Near(line.length, 7));
    CHECK(Near(PointDistance(line, 0), 0) && Near(PointDistance(line, 1), 4) && Near(PointDistance(line, 2), 7));
    CHECK(Near(PointDistance(line, 5), 0));  // 無い点
    PathPose p = PathPoseAt(line, 2);
    CHECK(Near(p.position, {2, 0, 0}) && p.tangent && Near(*p.tangent, {1, 0, 0}));
    p = PathPoseAt(line, 5);
    CHECK(Near(p.position, {4, 0, 1}) && p.tangent && Near(*p.tangent, {0, 0, 1}));  // 直線: 角で曲がる
    CHECK(SegmentAt(line, 3.9f) == 0 && SegmentAt(line, 4.1f) == 1 && SegmentAt(line, 7) == 1);
    CHECK(Near(WrapDistance(line, -1), 0) && Near(WrapDistance(line, 100), 7));  // 線: 収める
    // 使えない道 (点 1 つ): 長さ 0、位置は最初の点。
    const PathLine one = BakePath(Straight({Point({1, 2, 3})}), false);
    CHECK(!one.Valid() && Near(PathPoseAt(one, 3).position, {1, 2, 3}) && !PathPoseAt(one, 3).tangent);
}

RM_TEST(Path_MathSmoothPassesThroughPointsWithContinuousTangent) {
    Path path = Straight({Point({0, 0, 0}), Point({4, 0, 0}), Point({4, 0, 4}), Point({8, 0, 6})});
    path.smooth = true;
    const PathLine line = BakePath(path, false);
    CHECK(line.Valid());
    for (int i = 0; i < 4; ++i) CHECK(Near(PathPoseAt(line, PointDistance(line, i)).position, path.points[static_cast<size_t>(i)].position, 2e-3f));
    // 角の点の前後で、進む向きがなめらか (直線だと 90 度飛ぶ所)。
    const float at = PointDistance(line, 1);
    const PathPose before = PathPoseAt(line, at - 0.01f), after = PathPoseAt(line, at + 0.01f);
    CHECK(before.tangent && after.tangent && Dot(*before.tangent, *after.tangent) > 0.99f);
    // 曲線は直線より長い (角を回る)・道のりで等速 (同じ道のりの差は同じ長さ)。
    CHECK(line.length > 4 + 4 + std::sqrt(20.f) - 1e-3f);
    const float step = line.length / 50;
    for (int k = 0; k < 49; ++k) {
        const float d = Length(Sub(PathPoseAt(line, step * static_cast<float>(k + 1)).position, PathPoseAt(line, step * static_cast<float>(k)).position));
        CHECK(Near(d, step, step * 0.05f));
    }
}

RM_TEST(Path_MathLoopWrapsAndCircleIsRound) {
    Path square = Straight({Point({0, 0, 0}), Point({4, 0, 0}), Point({4, 0, 4}), Point({0, 0, 4})});
    square.shape = PathShape::Loop;
    const PathLine loop = BakePath(square, false);
    CHECK(loop.closed && loop.SegmentCount() == 4 && Near(loop.length, 16));
    CHECK(Near(PointDistance(loop, 3), 12));
    CHECK(Near(PathPoseAt(loop, 14).position, {0, 0, 2}) && SegmentAt(loop, 14) == 3);  // 最後の点 → 最初の点
    CHECK(Near(WrapDistance(loop, -2), 14) && Near(WrapDistance(loop, 17), 1) && Near(WrapDistance(loop, loop.length), 0));

    Path circle;
    circle.shape = PathShape::Circle;
    circle.radius = 2;
    const PathLine c3 = BakePath(circle, false);
    const float pi = std::numbers::pi_v<float>;
    CHECK(c3.circle && c3.closed && Near(c3.length, 4 * pi));
    CHECK(Near(PathPoseAt(c3, 0).position, {2, 0, 0}) && Near(*PathPoseAt(c3, 0).tangent, {0, 0, 1}));
    CHECK(Near(PathPoseAt(c3, pi).position, {0, 0, 2}));  // 4 分の 1 (3D: X-Z の面)
    CHECK(Near(PathPoseAt(c3, c3.length + 1).position, PathPoseAt(c3, 1).position));
    const PathLine c2 = BakePath(circle, true);
    CHECK(Near(PathPoseAt(c2, pi).position, {0, 2, 0}));  // 2D: X-Y の面
    CHECK(SegmentAt(c3, 1) == -1 && Near(PointDistance(c3, 0), 0));
}

RM_TEST(Path_MathFacingAndTurnSpeedIndependentOfFrameRate) {
    const Vec3 up45 = *Normalized({1, 1, 0});
    CHECK(Near(*FacingDirection(PathFacing::Forward, {}, up45, {}, false), up45));
    CHECK(Near(*FacingDirection(PathFacing::ForwardFlat, {}, up45, {}, false), {1, 0, 0}));  // 横だけ
    CHECK(Near(*FacingDirection(PathFacing::ForwardFlat, {}, up45, {}, true), up45));       // 2D: 横だけは使わない
    CHECK(Near(*FacingDirection(PathFacing::Center, {3, 4, 0}, std::nullopt, {0, 0, 0}, false), {-0.6f, -0.8f, 0}));
    CHECK(Near(*FacingDirection(PathFacing::CenterFlat, {3, 4, 0}, std::nullopt, {0, 0, 0}, false), {-1, 0, 0}));
    CHECK(!FacingDirection(PathFacing::Keep, {}, up45, {}, false));
    CHECK(!FacingDirection(PathFacing::Forward, {}, std::nullopt, {}, false));  // 向きが分からない
    CHECK(!FacingDirection(PathFacing::Center, {}, std::nullopt, {}, false));   // 中心と重なる
    // 曲がる速さ: 0.1 秒を 1 回でも 10 回に分けても同じ向き。0: すぐ。
    const Vec3 from{1, 0, 0}, to{0, 0, 1};
    const Vec3 once = TurnToward(from, to, 5, 0.1f);
    Vec3 many = from;
    for (int i = 0; i < 10; ++i) many = TurnToward(many, to, 5, 0.01f);
    CHECK(Near(once, many, 1e-4f));
    CHECK(!Near(once, to) && !Near(once, from) && Near(Length(once), 1));
    CHECK(Near(TurnToward(from, to, 0, 0.1f), to));
    CHECK(Near(Length(TurnToward(from, {-1, 0, 0}, 5, 0.1f)), 1));  // 真反対でも長さ 1
}

// --- 進め方 (StepFollower) ----------------------------------------------------------------------

RM_TEST(Path_StepSpeedMultiplierIsPerSegment) {
    const Path path = Straight({Point({0, 0, 0}), Point({10, 0, 0}, 0, 0.5f), Point({20, 0, 0})});
    const PathLine line = BakePath(path, false);
    PathFollower f = Follower(10, PathEnd::Stop);
    BeginFollower(f, line);
    CHECK(f.started && f.playing && f.atPoint == 0 && Near(f.distance, 0));
    StepFollower(f, line, path.points, 0.5f, nullptr);
    CHECK(Near(f.distance, 5));
    StepFollower(f, line, path.points, 0.5f, nullptr);
    CHECK(Near(f.distance, 10) && f.atPoint == 1);
    StepFollower(f, line, path.points, 1.0f, nullptr);  // 点 1 → 2 は半分の速さ
    CHECK(Near(f.distance, 15) && f.atPoint == -1);
    // 1 フレームで点をまたぐ: 前の区間の残りの時間を、次の区間の速さで。
    PathFollower g = Follower(10, PathEnd::Stop);
    BeginFollower(g, line);
    StepFollower(g, line, path.points, 1.5f, nullptr);
    CHECK(Near(g.distance, 12.5f));
}

RM_TEST(Path_StepWaitsAtPointsThenSendsTheEventOnce) {
    const Path path = Straight({Point({0, 0, 0}), Point({10, 0, 0}, 1, 1, "A"), Point({20, 0, 0}, 0, 1, "End")});
    const PathLine line = BakePath(path, false);
    PathFollower f = Follower(10, PathEnd::Stop);
    BeginFollower(f, line);
    std::vector<PathArrival> got;
    StepFollower(f, line, path.points, 1.0f, &got);
    CHECK(Near(f.distance, 10) && f.atPoint == 1 && Near(f.waitLeft, 1) && got.empty());  // 着いた: まず待つ
    StepFollower(f, line, path.points, 0.5f, &got);
    CHECK(Near(f.distance, 10) && got.empty());
    StepFollower(f, line, path.points, 0.6f, &got);  // 待ち終えて (イベント) 残りの 0.1 秒で進む
    CHECK(Names(got) == std::vector<std::string>{"A"} && got[0].point == 1 && Near(f.distance, 11));
    StepFollower(f, line, path.points, 0.2f, &got);
    CHECK(got.size() == 1);  // 1 回だけ
    const bool finished = StepFollower(f, line, path.points, 5, &got);  // 終わりの点: イベントを送ってから止まる
    CHECK(finished && !f.playing && Near(f.distance, 20) && (Names(got) == std::vector<std::string>{"A", "End"}));
    CHECK(!StepFollower(f, line, path.points, 1, &got) && got.size() == 2);  // 止まったまま
    // Play の始めにいる点は済ませたことにする (待たない・送らない)。
    PathFollower g = Follower(10, PathEnd::Stop, 0.5f);
    BeginFollower(g, line);
    CHECK(g.atPoint == 1 && Near(g.distance, 10));
    std::vector<PathArrival> none;
    StepFollower(g, line, path.points, 0.5f, &none);
    CHECK(Near(g.distance, 15) && none.empty());
}

RM_TEST(Path_StepEndModesOnALine) {
    // 始めに戻る: 終わりの点で待つ → 始めへ飛ぶ → 始めの点でも待つ (別の点なので 2 度待ちではない)。
    const Path path = Straight({Point({0, 0, 0}, 0.5f, 1, "Start"), Point({10, 0, 0}), Point({20, 0, 0}, 0.5f, 1, "End")});
    const PathLine line = BakePath(path, false);
    PathFollower loop = Follower(10, PathEnd::Loop);
    BeginFollower(loop, line);
    std::vector<PathArrival> got;
    StepFollower(loop, line, path.points, 2.0f, &got);
    CHECK(Near(loop.distance, 20) && Near(loop.waitLeft, 0.5f) && got.empty());
    StepFollower(loop, line, path.points, 0.5f, &got);
    CHECK(Near(loop.distance, 0) && loop.atPoint == 0 && Near(loop.waitLeft, 0.5f) && (Names(got) == std::vector<std::string>{"End"}));
    StepFollower(loop, line, path.points, 0.75f, &got);
    CHECK(Near(loop.distance, 2.5f) && loop.playing && (Names(got) == std::vector<std::string>{"End", "Start"}));

    // 引き返す: 端で向きを変える (同じ点で 2 度待たない)。
    PathFollower pong = Follower(10, PathEnd::PingPong);
    BeginFollower(pong, line);
    got.clear();
    StepFollower(pong, line, path.points, 2.0f + 0.5f + 0.5f, &got);  // 20 に着き、0.5 秒待ち、0.5 秒戻る
    CHECK(Near(pong.distance, 15) && pong.dir == -1 && TravelSign(pong) == -1 && (Names(got) == std::vector<std::string>{"End"}));
    StepFollower(pong, line, path.points, 1.5f + 0.5f + 0.2f, &got);  // 0 に着き、待ち、また前へ
    CHECK(Near(pong.distance, 2) && pong.dir == 1 && (Names(got) == std::vector<std::string>{"End", "Start"}));

    // 止まる: 終わりで止まる。
    PathFollower stop = Follower(10, PathEnd::Stop);
    BeginFollower(stop, line);
    CHECK(StepFollower(stop, line, path.points, 3.0f, nullptr) && !stop.playing && Near(stop.distance, 20));
}

RM_TEST(Path_StepEndModesOnLoopsAndCircles) {
    Path square = Straight({Point({0, 0, 0}, 0, 1, "Lap"), Point({4, 0, 0}), Point({4, 0, 4}), Point({0, 0, 4})});
    square.shape = PathShape::Loop;
    const PathLine line = BakePath(square, false);
    // 始めに戻る: 輪はそのまま回る (始めの点のイベントは 1 周に 1 回)。
    PathFollower loop = Follower(4, PathEnd::Loop);
    BeginFollower(loop, line);
    std::vector<PathArrival> got;
    StepFollower(loop, line, square.points, 5.0f, &got);
    CHECK(Near(loop.distance, 4) && loop.playing && (Names(got) == std::vector<std::string>{"Lap"}));
    StepFollower(loop, line, square.points, 4.0f, &got);
    CHECK(Near(loop.distance, 4) && got.size() == 2);
    // 止まる: 輪は 1 周して始めの所で止まる。
    PathFollower stop = Follower(4, PathEnd::Stop);
    BeginFollower(stop, line);
    CHECK(StepFollower(stop, line, square.points, 5.0f, nullptr) && !stop.playing && Near(stop.distance, 0));
    // 引き返す: 始めの所で向きを変える。
    PathFollower pong = Follower(4, PathEnd::PingPong);
    BeginFollower(pong, line);
    StepFollower(pong, line, square.points, 5.0f, nullptr);
    CHECK(Near(pong.distance, 12) && pong.dir == -1);
    // 逆に回る (始めの所から後ろへ: 長さの所から)。
    PathFollower back = Follower(-4, PathEnd::Loop);
    BeginFollower(back, line);
    StepFollower(back, line, square.points, 1.0f, nullptr);
    CHECK(Near(back.distance, 12) && TravelSign(back) == -1);
    // 円: 点が無い。始めに戻るは回り続ける。
    Path circle;
    circle.shape = PathShape::Circle;
    circle.radius = 1;
    const PathLine c = BakePath(circle, false);
    PathFollower orbit = Follower(1, PathEnd::Loop);
    BeginFollower(orbit, c);
    StepFollower(orbit, c, circle.points, 7.0f, &got);
    CHECK(Near(orbit.distance, 7 - c.length) && orbit.playing && got.size() == 2);
    // 道を 1 フレームで何周もする (とても速い): 止まらない・固まらない。
    StepFollower(orbit, c, circle.points, 1000.0f, nullptr);
    CHECK(orbit.playing && std::isfinite(orbit.distance) && orbit.distance >= 0 && orbit.distance <= c.length);
}

RM_TEST(Path_StepReverseSpeedAndStartFraction) {
    const Path path = Straight({Point({0, 0, 0}, 0, 1, "Start"), Point({10, 0, 0}), Point({20, 0, 0})});
    const PathLine line = BakePath(path, false);
    // マイナスの速さ: 線は終わりから (「始める所」も終わりから数える)。
    PathFollower back = Follower(-10, PathEnd::Stop);
    BeginFollower(back, line);
    CHECK(Near(back.distance, 20) && back.atPoint == 2 && TravelSign(back) == -1);
    std::vector<PathArrival> got;
    StepFollower(back, line, path.points, 1.0f, &got);
    CHECK(Near(back.distance, 10));
    CHECK(StepFollower(back, line, path.points, 1.5f, &got) && Near(back.distance, 0) && (Names(got) == std::vector<std::string>{"Start"}));
    PathFollower quarter = Follower(-10, PathEnd::Stop, 0.25f);
    BeginFollower(quarter, line);
    CHECK(Near(quarter.distance, 15));
    // 始める所: 長さの割合。点の上ではない所。
    PathFollower mid = Follower(10, PathEnd::Loop, 0.3f);
    BeginFollower(mid, line);
    CHECK(Near(mid.distance, 6) && mid.atPoint == -1);
    // 速さ 0: 動かない。止めている間も動かない。
    PathFollower still = Follower(0, PathEnd::Loop, 0.3f);
    BeginFollower(still, line);
    StepFollower(still, line, path.points, 1.0f, nullptr);
    CHECK(Near(still.distance, 6));
    mid.playing = false;
    StepFollower(mid, line, path.points, 1.0f, nullptr);
    CHECK(Near(mid.distance, 6));
    // 「Play で始める」を切った物は止まって始まる。
    PathFollower later = Follower(10, PathEnd::Loop);
    later.playOnStart = false;
    BeginFollower(later, line);
    CHECK(later.started && !later.playing);
    // 置く: 点の上は済ませたことにし、待つのはやめる。
    PlaceFollower(mid, line, 10);
    CHECK(mid.atPoint == 1 && Near(mid.waitLeft, 0));
    PlaceFollower(mid, line, 99);
    CHECK(Near(mid.distance, 20) && mid.atPoint == 2);
}

RM_TEST(Path_FollowerPoseAtIsPureAndFacesTheWayItMoves) {
    const Path path = Straight({Point({0, 0, 0}), Point({10, 0, 0})});
    const PathLine line = BakePath(path, false);
    PathFrame frame;  // 道の物: (1, 2, 3) にあり、X に 2 倍
    frame.origin = {1, 2, 3};
    frame.x = {2, 0, 0};
    PathFollower f = Follower(4, PathEnd::Loop);
    f.offset = {1, 1, 0};  // 道の物の軸の向き (大きさは掛けない)
    const FollowerPlacement p = FollowerPoseAt(f, line, frame, false, 2.5f);
    CHECK(Near(p.position, {1 + 5 + 1, 3, 3}) && p.face && Near(*p.face, {1, 0, 0}) && Near(p.up, {0, 1, 0}));
    CHECK(!f.faced && !f.started);  // 読むだけ
    f.speed = -4;  // 逆に進む: 向きも逆
    CHECK(Near(*FollowerPoseAt(f, line, frame, false, 2.5f).face, {-1, 0, 0}));
    f.facing = PathFacing::Keep;
    CHECK(!FollowerPoseAt(f, line, frame, false, 2.5f).face);
    // Play の置き方 (PlaceOnPath) は、曲がる速さ 0 なら同じ所・同じ向き。
    f.facing = PathFacing::Forward;
    f.distance = 2.5f;
    const FollowerPlacement q = PlaceOnPath(f, line, frame, false, 0.1f);
    CHECK(Near(q.position, {7, 3, 3}) && q.face && Near(*q.face, {-1, 0, 0}) && f.faced);
}

// --- シーンの中で (システム「道」・つなぎ) --------------------------------------------------------

RM_TEST(Path_3DFollowerMovesWithThePathObjectFacesForwardAndGetsEvents) {
    RuntimeRegistry registry;
    Register(registry, path::kPluginId, &path::RegisterRuntime);
    Register(registry, path_x_3d::kPluginId, &path_x_3d::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<Path>(), &reflect::TypeOf<PathFollower>()});
    const int rail = s.Create("rail");
    space3d::Transform& railT = Add<space3d::Transform>(s, rail);
    railT.position = {10, 1, 0};
    railT.rotation = {0, 90, 0};
    Add<Path>(s, rail) = Straight({Point({0, 0, 0}), Point({4, 0, 0}, 0, 1, "End")});
    const int cart = s.Create("cart");
    Add<space3d::Transform>(s, cart);
    PathFollower& f = Add<PathFollower>(s, cart);
    f.path.id = static_cast<uint64_t>(rail);
    f.speed = 2;
    f.end = PathEnd::Stop;
    f.offset = {0, 0.5f, 0};

    SystemRunner runner;
    Runner(runner, registry);
    runner.Advance(s, 1.0, 0);
    const space3d::Mat4 railM = space3d::LocalMatrix(railT);
    const Vec3 want = space3d::TransformPoint(railM, {2, 0.5f, 0});
    const space3d::Mat4 cartM = game_x_3d::WorldMatrixOf(s, cart);
    CHECK(Near(space3d::TransformPoint(cartM, {0, 0, 0}), want));
    // 前 (+Z) が道の進む向き (道の物の +X をワールドへ)。
    const Vec3 forward = space3d::Normalize(space3d::TransformDirection(railM, {1, 0, 0}));
    CHECK(Near(space3d::Normalize(space3d::TransformDirection(cartM, {0, 0, 1})), forward));
    CHECK(runner.Events().empty());
    runner.Advance(s, 1.5, 0);  // 終わりの点: イベントを送って止まる
    CHECK(Near(space3d::TransformPoint(game_x_3d::WorldMatrixOf(s, cart), {0, 0, 0}), space3d::TransformPoint(railM, {4, 0.5f, 0})));
    CHECK(runner.Events().size() == 1);
    if (!runner.Events().empty()) {
        const game_production::SystemEvent& e = runner.Events()[0];
        CHECK(e.target == cart && e.name == "End" && e.number == 1 && e.entity == rail);
    }
    CHECK(!Get<PathFollower>(s, cart).playing);
    // 道の物を動かすと道ごと動く (止まっている物は、Play で始めから)。
    Get<space3d::Transform>(s, rail).position = {0, 0, 0};
    CHECK(PathWorldOf(s).Play(s, &registry, cart));
    runner.Advance(s, 0.5, 0);
    CHECK(Near(space3d::TransformPoint(game_x_3d::WorldMatrixOf(s, cart), {0, 0, 0}),
               space3d::TransformPoint(space3d::LocalMatrix(Get<space3d::Transform>(s, rail)), {1, 0.5f, 0})));
}

RM_TEST(Path_CirclePathOrbitsItsParentAndFollowsIt) {
    RuntimeRegistry registry;
    Register(registry, path::kPluginId, &path::RegisterRuntime);
    Register(registry, path_x_3d::kPluginId, &path_x_3d::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<Path>(), &reflect::TypeOf<PathFollower>()});
    const int sun = s.Create("sun");
    Add<space3d::Transform>(s, sun).position = {5, 0, 0};
    const int orbit = s.Create("orbit", sun);
    Add<space3d::Transform>(s, orbit);
    Path& circle = Add<Path>(s, orbit);
    circle.shape = PathShape::Circle;
    circle.radius = 2;
    const int moon = s.Create("moon");
    Add<space3d::Transform>(s, moon);
    PathFollower& f = Add<PathFollower>(s, moon);
    f.path.id = static_cast<uint64_t>(orbit);
    f.speed = 1;
    f.facing = PathFacing::Center;
    SystemRunner runner;
    Runner(runner, registry);
    runner.Advance(s, 0, 0);  // 始めの所
    CHECK(Near(Get<space3d::Transform>(s, moon).position, {7, 0, 0}));
    Get<space3d::Transform>(s, sun).position = {5, 0, 5};
    for (int i = 0; i < 10; ++i) {
        runner.Advance(s, 0.3, 0);
        const space3d::Mat4 m = game_x_3d::WorldMatrixOf(s, moon);
        const Vec3 at = space3d::TransformPoint(m, {0, 0, 0});
        CHECK(Near(space3d::Length(space3d::operator-(at, Vec3{5, 0, 5})), 2));  // 親の周りを回る
        // 道の中心を向く。
        CHECK(Near(space3d::Normalize(space3d::TransformDirection(m, {0, 0, 1})), space3d::Normalize(space3d::operator-(Vec3{5, 0, 5}, at))));
    }
}

RM_TEST(Path_2DFollowerUsesXYAndTurnsAroundZ) {
    RuntimeRegistry registry;
    Register(registry, path::kPluginId, &path::RegisterRuntime);
    Register(registry, path_x_3d::kPluginId, &path_x_3d::RegisterRuntime);  // (両方あってよい: 答えた方を使う)
    Register(registry, path_x_2d::kPluginId, &path_x_2d::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<Path>(), &reflect::TypeOf<PathFollower>()});
    const int rail = s.Create("rail");
    Add<space2d::Transform2D>(s, rail).position = {1, 1};
    Add<Path>(s, rail) = Straight({Point({0, 0, 0}), Point({0, 4, 0})});
    const int bird = s.Create("bird");
    space2d::Transform2D& t = Add<space2d::Transform2D>(s, bird);
    t.order = 7;
    PathFollower& f = Add<PathFollower>(s, bird);
    f.path.id = static_cast<uint64_t>(rail);
    f.speed = 2;
    f.offset = {1, 0, 0};
    f.facingOffset = {0, 0, -90};  // 正面が上 (+Y) の絵
    SystemRunner runner;
    Runner(runner, registry);
    runner.Advance(s, 1.0, 0);
    CHECK(Near(t.position.x, 2) && Near(t.position.y, 3));
    CHECK(Near(t.rotation, 0) && t.order == 7);  // 上へ進む (90 度) - 向きのずれ 90 度
    f.facingOffset = {};
    runner.Advance(s, 0.5, 0);
    CHECK(Near(t.position.y, 4) && Near(t.rotation, 90));
}

RM_TEST(Path_ScriptTablePlaysStopsAndAnswersWhereItIs) {
    RuntimeRegistry registry;
    Register(registry, path::kPluginId, &path::RegisterRuntime);
    Register(registry, path_x_3d::kPluginId, &path_x_3d::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<Path>(), &reflect::TypeOf<PathFollower>()});
    const int rail = s.Create("rail");
    Add<space3d::Transform>(s, rail).position = {0, 2, 0};
    Add<Path>(s, rail) = Straight({Point({0, 0, 0}), Point({10, 0, 0})});
    const int lift = s.Create("lift");
    Add<space3d::Transform>(s, lift).position = {-5, -5, -5};
    PathFollower& f = Add<PathFollower>(s, lift);
    f.path.id = static_cast<uint64_t>(rail);
    f.speed = 5;
    f.playOnStart = false;
    f.facing = PathFacing::Keep;
    const auto parts = game_production::ScriptApiParts(registry);
    const auto* api = static_cast<const RmPathApi*>(game_production::FindScriptApiPart(parts, RM_PART_PATH, RM_PART_PATH_VERSION));
    CHECK(api != nullptr);
    if (!api) return;
    game_production::ScriptWorld w;
    w.scene = &s;
    w.registry = &registry;
    std::vector<std::string> told;
    w.log = [&](int, std::string_view text) { told.emplace_back(text); };
    const uint64_t id = static_cast<uint64_t>(lift), railId = static_cast<uint64_t>(rail);
    SystemRunner runner;
    Runner(runner, registry);
    runner.Advance(s, 1.0, 0);  // Play で始めない: 始める所に置くだけ
    CHECK(Near(Get<space3d::Transform>(s, lift).position, {0, 2, 0}));
    CHECK(api->playing(&w, id) == 0 && Near(api->distance(&w, id), 0));
    CHECK(api->play(&w, id) == 1 && api->playing(&w, id) == 1);
    runner.Advance(s, 1.0, 0);
    CHECK(Near(api->distance(&w, id), 5) && Near(api->progress(&w, id), 0.5f));
    CHECK(Near(Get<space3d::Transform>(s, lift).position, {5, 2, 0}));
    CHECK(api->stop(&w, id) == 1 && api->playing(&w, id) == 0);
    runner.Advance(s, 1.0, 0);
    CHECK(Near(api->distance(&w, id), 5));
    CHECK(api->setProgress(&w, id, 0.2f) == 1);
    runner.Advance(s, 0.1, 0);  // 止まっていても置く
    CHECK(Near(Get<space3d::Transform>(s, lift).position, {2, 2, 0}));
    CHECK(api->setSpeed(&w, id, -2) == 1 && Near(api->speed(&w, id), -2) && api->play(&w, id) == 1);
    runner.Advance(s, 0.5, 0);
    CHECK(Near(api->distance(&w, id), 1));
    CHECK(Near(api->length(&w, railId), 10));
    float p[3] = {};
    CHECK(api->pointAt(&w, railId, 0.75f, p) == 1 && Near(Vec3{p[0], p[1], p[2]}, {7.5f, 2, 0}));
    // 使えないもの: 0 と、コンソールに 1 回だけ。
    CHECK(api->play(&w, railId) == 0 && api->play(&w, 999) == 0 && api->play(&w, 0) == 0);
    const size_t before = told.size();
    CHECK(api->play(&w, railId) == 0 && told.size() == before && !told.empty());
    CHECK(Near(api->length(&w, id), 0) && api->pointAt(&w, id, 0.5f, p) == 0);  // 動く物は道ではない
    // スクリプトのヘッダーを口に出す (部品を使わずスクリプトだけで使っても、書き出したゲームに入る)。
    const auto headers = registry.Contributions<game_production::ScriptHeaderInfo>(game_production::kScriptHeaderPoint);
    CHECK(headers.size() == 1 && std::string(headers[0].item->header) == "RMPath.h" && headers[0].plugin == path::kPluginId.Id());
}

RM_TEST(Path_UnusablePathDoesNotMoveTheFollower) {
    RuntimeRegistry registry;
    Register(registry, path::kPluginId, &path::RegisterRuntime);
    Register(registry, path_x_3d::kPluginId, &path_x_3d::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<Path>(), &reflect::TypeOf<PathFollower>()});
    const int one = s.Create("one point");
    Add<space3d::Transform>(s, one);
    Add<Path>(s, one) = Straight({Point({3, 0, 0})});
    const int none = s.Create("no path");
    Add<space3d::Transform>(s, none).position = {1, 2, 3};
    Add<PathFollower>(s, none);  // 道を選んでいない
    const int bad = s.Create("bad path");
    Add<space3d::Transform>(s, bad).position = {4, 5, 6};
    Add<PathFollower>(s, bad).path.id = static_cast<uint64_t>(one);
    SystemRunner runner;
    Runner(runner, registry);
    for (int i = 0; i < 3; ++i) runner.Advance(s, 0.5, 0);
    CHECK(Near(Get<space3d::Transform>(s, none).position, {1, 2, 3}) && Near(Get<space3d::Transform>(s, bad).position, {4, 5, 6}));
    CHECK(!Get<PathFollower>(s, none).started && !Get<PathFollower>(s, bad).started);
    std::string why;
    CHECK(!PathWorldOf(s).ResolvePath(s, &registry, one, &why) && !why.empty());
}

RM_TEST(Path_RigidbodyIsKinematicWhileDrivenAndCharacterIsNotMoved) {
    RuntimeRegistry registry;
    Register(registry, physics::kPluginId, &physics::RegisterRuntime);
    Register(registry, path::kPluginId, &path::RegisterRuntime);
    Register(registry, path_x_3d::kPluginId, &path_x_3d::RegisterRuntime);
    Register(registry, path_x_physics::kPluginId, &path_x_physics::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<physics::Rigidbody>(), &reflect::TypeOf<physics::Collider>(),
                         &reflect::TypeOf<physics::Character>(), &reflect::TypeOf<Path>(), &reflect::TypeOf<PathFollower>()});
    s.SetSettingTypes({&reflect::TypeOf<physics::PhysicsSettings>()});
    const int rail = s.Create("rail");
    Add<space3d::Transform>(s, rail).position = {0, 1, 0};
    Add<Path>(s, rail) = Straight({Point({0, 0, 0}), Point({6, 0, 0})});
    const int floor = s.Create("floor");  // コライダーだけ (動かない物)
    Add<space3d::Transform>(s, floor).position = {0, 1, 0};
    Add<physics::Collider>(s, floor).size = {2, 0.2f, 2};
    PathFollower& ff = Add<PathFollower>(s, floor);
    ff.path.id = static_cast<uint64_t>(rail);
    ff.speed = 1;
    ff.facing = PathFacing::Keep;
    const int box = s.Create("box");
    Add<space3d::Transform>(s, box);
    Add<physics::Collider>(s, box);
    Add<physics::Rigidbody>(s, box).motion = physics::Motion::Dynamic;
    Add<PathFollower>(s, box).path.id = static_cast<uint64_t>(rail);
    const int hero = s.Create("hero");
    Add<space3d::Transform>(s, hero).position = {9, 9, 9};
    Add<physics::Character>(s, hero);
    Add<PathFollower>(s, hero).path.id = static_cast<uint64_t>(rail);

    SystemRunner runner;
    Runner(runner, registry);
    constexpr float kStep = 1.f / 60;
    for (int i = 0; i < 10; ++i) runner.Advance(s, kStep, kStep);
    CHECK(s.Find(floor)->FindComponent(reflect::TypeOf<physics::Rigidbody>().name) != nullptr);  // コライダーだけの物: 剛体を足した
    CHECK(Get<physics::Rigidbody>(s, floor).motion == physics::Motion::Kinematic);
    CHECK(Get<physics::Rigidbody>(s, box).motion == physics::Motion::Kinematic);
    const Vec3 heroAt = Get<space3d::Transform>(s, hero).position;  // キャラクターは動かさない (重力で落ちるだけ)
    CHECK(Near(heroAt.x, 9) && Near(heroAt.z, 9) && !Get<PathFollower>(s, hero).started);
    CHECK(Get<space3d::Transform>(s, floor).position.x > 0.1f);
    // 部品を外す: 元の動き方に戻す。
    s.RemoveComponent(floor, reflect::TypeOf<PathFollower>().name);
    s.RemoveComponent(box, reflect::TypeOf<PathFollower>().name);
    runner.Advance(s, kStep, kStep);
    CHECK(s.Find(floor)->FindComponent(reflect::TypeOf<physics::Rigidbody>().name) == nullptr);
    CHECK(Get<physics::Rigidbody>(s, box).motion == physics::Motion::Dynamic);
}
