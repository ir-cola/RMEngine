#pragma once
// 道のエディターの、空間を知らない計算 (docs/PATH.md 6 章のエディター)。純粋: 描かず、ファイルも触らない
// (テストは tests/TestPathEditor.cpp)。シーンビューの線と点 (道 × 3D・道 × 2D の道具)・点を足す所・試し見が使う。
//
//   ShownPaths          選んでいる物から、線を出す道の物 (道そのもの・「道に沿って動く」が選んだ道)
//   PathLinks / LinkedPaths / DashedLine   分岐と合流のつなぎ (破線) と、つなぐ先の道 (薄く)
//   FrameToWorld / ToLocal   道の物の枠 (PathFrame) で、道の物から見た位置 ↔ ワールド
//   CurvePoints         曲線を線にする点 (PathPoseAt で道のりを等しく分ける: Play と同じ曲線)
//   NearestScreenPoint / NearestOnPolyline   マウスの下の点の印・線
//   InsertIndexAt / InsertedPoint            線の上に点を足すとき、どこに何を入れるか
//   StepPreview / FollowerPoseAt             試し見 (▶ で進める・その道のりでの置き場所と向き)

#include "base/Math.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/paths/runtime/PathComponents.h"
#include "rm_engine/paths/runtime/PathMath.h"
#include "rm_engine/paths/runtime/PathSpace.h"

#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace rm::path {

// エンティティの部品「道」/「道に沿って動く」(無い・使えない: null)。
const Path* PathOn(const game_production::Scene& scene, int entity);
const PathFollower* FollowerOn(const game_production::Scene& scene, int entity);
// 「道に沿って動く」が選んだ道の物 (道を持たない・無い: 0)。
int FollowedPath(const game_production::Scene& scene, const PathFollower& follower);

// 選んでいる物から、シーンビューに線を出す道の物: 道を持つ物そのものと、選んだ「道に沿って動く」の道。それぞれ 1 回、見つけた順。
std::vector<int> ShownPaths(const game_production::Scene& scene, std::span<const int> selection);

// --- 分岐と合流 (段階 ③。docs/PATH.md 8 章): シーンビューのつなぎの破線 ---------------------------------
// つなぎ 1 本: 道 `from` の点 `fromPoint` → 道 `to` の点 `toPoint`。
struct PathLink {
    bool merge = false;  // false: 枝 (点 → 枝の道の始めの点 0)、true: 合流 (線の道の終わりの点 → 合流する点)
    int from = 0;
    int fromPoint = 0;
    int to = 0;
    int toPoint = 0;
};
// 線を出す道 `shown` に関わるつなぎ (そこから出る枝と合流・そこへ来る枝と合流)。先が部品「道」を持たないものは入れない。シーンの順。
std::vector<PathLink> PathLinks(const game_production::Scene& scene, std::span<const int> shown);
// つなぎの先の道のうち `shown` に無いもの (薄く出す)。見つけた順に 1 回ずつ。
std::vector<int> LinkedPaths(std::span<const PathLink> links, std::span<const int> shown);
// 道の止まる所 `index` の、道の物から見た位置 (線・輪: 点。円: 回り始める所)。無い点: 近い方の端の点。
Vec3 StopPosition(const Path& path, const PathLine& line, int index);
// `a` → `b` の破線の、描く線 (長さ `dash` の線と同じ長さの隙間。多くても 256 本)。dash <= 0・a と b が同じ: 空。
std::vector<std::pair<Vec3, Vec3>> DashedLine(const Vec3& a, const Vec3& b, float dash);

// 道の物の枠で: 道の物から見た位置 → ワールド。向き (動かさない)。ワールド → 道の物から見た位置 (軸がつぶれている: nullopt)。
Vec3 FrameToWorld(const PathFrame& f, const Vec3& local);
Vec3 FrameDirection(const PathFrame& f, const Vec3& localDir);
std::optional<Vec3> FrameToLocal(const PathFrame& f, const Vec3& world);

// 曲線を線で描く点の数 (区間ごとに 16。円は 64。多くても 4096)。
int CurveSampleCount(const PathLine& line);
// 曲線の上の `count` + 1 個の点 (道の物から見た位置。道のりで等しく分ける。輪・円は最後が最初と同じ)。使えない道: 空。
std::vector<Vec3> CurvePoints(const PathLine& line, int count);

// 画面の点のうち `mouse` に一番近いもの (`radius` 以内。nullopt の点は飛ばす)。-1: 無い。
int NearestScreenPoint(std::span<const std::optional<Vec2>> points, Vec2 mouse, float radius);
// 画面の折れ線 (点 i → i + 1) の上で `mouse` に一番近い所 (`radius` 以内)。
struct PolylineHit {
    int index = 0;      // 線 (点 index → index + 1)
    float t = 0;        // その中の 0..1
    float distance = 0;  // 画面の距離
};
std::optional<PolylineHit> NearestOnPolyline(std::span<const std::optional<Vec2>> points, Vec2 mouse, float radius);

// 曲線の上の道のり `distance` に点を足すとき、点の並びのどこに入れるか (その区間の後ろの点の番号。輪の最後の区間は末尾)。
// 円・使えない道: -1。
int InsertIndexAt(const PathLine& line, float distance);
// `index` に足す点: 位置 `local`。速さの倍率はその区間のもの (区間を分けても進み方が変わらない)。止まる・イベントは無し。
PathPoint InsertedPoint(const Path& path, int index, const Vec3& local);

// --- 試し見 (「道に沿って動く」のインスペクターのつまみと ▶) --------------------------------------------
// ▶ の進み。道のり・進む向き (+1 / -1。折り返し)。
struct PreviewRun {
    float distance = 0;
    int dir = 1;
    bool playing = false;
};
// `dt` 秒進める: 速さ (マイナスで逆) × 区間の速さの倍率。端に着いたら「端に着いたら」のとおり (止まる: playing を外す /
// 始めに戻る / 折り返す)。点で止まる・イベントは試し見ではしない。使えない道: 止める。
void StepPreview(const PathLine& line, const Path& path, const PathFollower& follower, float dt, PreviewRun& run);
// 道のり `distance` にいるときの、動く物のワールドの位置と向けたい向きと上。Play と同じ 1 本の式
// (runtime/PathWorld.h の FollowerPoseAt) を、試し見の進む向きで呼ぶだけ。
// `moving`: 進む向き (+1 / -1。速さのマイナスと折り返しを掛けたもの)。
struct FollowerPose {
    Vec3 position{0, 0, 0};
    std::optional<Vec3> face;  // 前 (3D: +Z、2D: +X) を向けたい向き。変えない: nullopt
    Vec3 up{0, 1, 0};          // 3D の上
};
FollowerPose FollowerPoseAt(const PathLine& line, const PathFrame& frame, const PathFollower& follower, float distance, int moving,
                            bool flat2d);

}  // namespace rm::path
