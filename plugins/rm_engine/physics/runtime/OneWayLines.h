#pragma once
// すり抜け (片側からだけ当たる) の形に出す「受け止める側」の矢印 (docs/ONE_WAY.md 4 章)。純粋: 描かず、ファイルも
// 触らない (テストは tests/TestOneWayLines.cpp)。物理の当たりの線 (ShapeLines.h: シーンビューとデバッグコンソールの lines physics) と
// タイルの当たりの線 (tilemap_x_physics の TileLines) が使う。受け止める側のワールドの向きは OneWay.h の
// OneWayUpWorld の 1 か所で作ってから渡す (ここでは向きを作らない)。
//
//   OneWayArrowFlat   2D: 形の点 (ワールド) の、受け止める側の端 (辺の真ん中・とがった所) から外へ短い矢印
//   OneWayArrow3D     3D: 形の真ん中 (点を囲む箱の真ん中) から、受け止める側の端の先へ
//   PointsOf          線 (Outline の Segment) の端の点

#include "base/Math.h"
#include "rm_engine/physics/runtime/Shapes.h"

#include <span>
#include <vector>

namespace rm::physics {

// 矢印の外に出る長さ = 形の大きさ (点を囲む箱の一番長い辺) x kOneWayArrowShare を、下限と上限の間に。
// 大きさの分からない形 (点 1 つ: メッシュのコライダー) は上限。
inline constexpr float kOneWayArrowShare = 0.4f;
inline constexpr float kOneWayArrowMin = 0.2f;
inline constexpr float kOneWayArrowMax = 1.0f;

// 外に出る長さ (上のきまり)。
float OneWayArrowLength(float shapeSize);

// 2D: `points` (形の角・輪郭の点。ワールド) のうち `up` の向きに一番出ている所 (辺なら真ん中、角・円ならその点) から
// `up` の向きへ矢印 (軸 1 本 + 先の 2 本) を `out` に足す。`up` は長さ 1 (OneWayUpWorld の答え)。点が無い: 足さない。
void OneWayArrowFlat(std::span<const Vec3> points, Vec3 up, std::vector<Segment>& out);
// 3D: 点を囲む箱の真ん中から、`up` の向きに一番出ている点の高さを越えて外へ矢印 (軸 1 本 + 先の 4 本:
// どの向きから見ても矢印に見える)。点が無い: 足さない。
void OneWayArrow3D(std::span<const Vec3> points, Vec3 up, std::vector<Segment>& out);

// 線の両端の点 (並びのまま。重なりは消さない)。
std::vector<Vec3> PointsOf(std::span<const Segment> segments);

}  // namespace rm::physics
