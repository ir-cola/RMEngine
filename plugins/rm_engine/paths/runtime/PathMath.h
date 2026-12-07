#pragma once
// 道の計算 (docs/PATH.md 5 章)。純粋: シーンも空間も知らない (テストは tests/TestPath.cpp)。
//
//   BakePath(道)          → PathLine   点の並びを曲線にし、道のりの表を作る (道の物から見た値)
//   PathPoseAt(線, 道のり) → 位置と進む向き (道のりで等速: 点の間が長くても短くても同じ速さ)
//   PointDistance(線, i)  → i 番目の点までの道のり (待つ・イベント)
//   FacingDirection       → 向きの決まりから、向けたい向き (ワールド)
//   TurnToward            → 曲がる速さで、今の向きを向けたい向きへ近づける
//
// 曲線は Catmull-Rom (点を必ず通る)。進む向きは曲線の微分 (折れ線の向きではないので、角でカクカクしない)。

#include "base/Math.h"
#include "rm_engine/paths/runtime/PathComponents.h"

#include <optional>
#include <vector>

namespace rm::path {

// 小さな計算 (Vec3 に演算子が無いので、ここだけで使う)。
inline Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 Mul(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Length(Vec3 v);
// 長さ 1 に。短すぎる (1e-6 未満): nullopt。
std::optional<Vec3> Normalized(Vec3 v);

struct PathLine {
    bool closed = false;  // 輪・円: 終わりが始めにつながる
    bool circle = false;
    bool flat = false;    // 円の面: false = X-Z、true = X-Y
    float radius = 0;     // 円
    bool smooth = true;
    std::vector<Vec3> points;      // 点 (道の物から見た位置)。円は空
    std::vector<float> pointDist;  // 点ごとの道のり (points と同じ数。輪の最後の点 → 最初の点は length)
    // 道のりの表: 区間 (点 i → i+1) を細かく分けた、曲線の上の値。
    struct Sample {
        int segment = 0;  // 区間
        float t = 0;      // 区間の中の 0..1
        float dist = 0;   // 始めからの道のり
    };
    std::vector<Sample> samples;
    float length = 0;
    // 使えない道 (点が 2 つ未満・長さ 0): 位置はいつも最初の点 (無ければ 0)、向きは無い。
    bool Valid() const { return length > 1e-6f; }
    int SegmentCount() const;
};

// `flat`: 空間の口の PathSpaceInfo::flat (円の面)。`perSegment`: 区間を何個に分けて道のりを測るか。
PathLine BakePath(const Path& path, bool flat, int perSegment = 24);

struct PathPose {
    Vec3 position{0, 0, 0};
    std::optional<Vec3> tangent;  // 進む向き (長さ 1。道のりが増える向き)。分からない: nullopt
};
// 道のり `distance` の所 (輪・円は長さで回し、線は 0..length に収める)。
PathPose PathPoseAt(const PathLine& line, float distance);
// 輪・円は 0..length に回す。線は 0..length に収める。
float WrapDistance(const PathLine& line, float distance);
// i 番目の点までの道のり (無い点: 0)。
float PointDistance(const PathLine& line, int point);
// 道のり `distance` が属する区間 (点 i → i+1 の i)。円・使えない道: -1。
int SegmentAt(const PathLine& line, float distance);

// 向けたい向き (ワールド、長さ 1)。`center`: 道の物の原点 (ワールド)。`flat2d`: 2D (横だけは使わない)。
// Keep・向きが分からない・中心と重なる: nullopt (そのフレームは向きを変えない)。
std::optional<Vec3> FacingDirection(PathFacing facing, const Vec3& position, const std::optional<Vec3>& tangent, const Vec3& center,
                                    bool flat2d);
// 今の向き `now` を `want` へ近づける (1 - exp(-turnSpeed * dt) の割合で、球の上を回す)。turnSpeed <= 0: want そのもの。
Vec3 TurnToward(const Vec3& now, const Vec3& want, float turnSpeed, float dt);

}  // namespace rm::path
