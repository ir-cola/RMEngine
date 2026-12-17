#pragma once
// 物理が作る形 (Shapes.h: 物体と同じ大きさ、同じ位置) の線。純粋 (描かない: DebugDraw に足すだけ)。
// 使う所は 2 つ (式は 1 本):
//   エディターのシーンビュー   選んだ物 / 全部、テーマの色 (editor/Connector.cpp: SceneLinesInfo)
//   Play 中と書き出したゲーム   デバッグコンソールの「lines physics on」(全部、kGameShapeColors。Register.cpp: PlayLinesInfo)
// 切ってある (それ自身か親が) もの: inactive の色 - 切ってある間は物体が無いため。すり抜けの形 (トリガーでない) には受け止める側へ
// 矢印を、その形の線と同じ色で (docs/ONE_WAY.md 4 章。向きは OneWay.h、矢印は OneWayLines.h)。
// ★ タイルマップの当たり (tilemap_x_physics) はエディターのシーンビューだけ (ゲームの中の線はまだ)。

#include "base/Math.h"
#include "rm_engine/game_production/runtime/DebugDraw.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <span>

namespace rm::physics {

struct ShapeLineColors {
    Color collider;  // ふつうの形
    Color trigger;   // トリガー
    Color inactive;  // 切ってある物の形
};

// ゲームの中 (デバッグコンソール) で見せる色: 黒いテーマのシーンビューと同じ緑と紫 (どんな背景でも見えるよう、切ってある物も明るめ)。
inline constexpr ShapeLineColors kGameShapeColors{{0x5E / 255.f, 0xE0 / 255.f, 0x8F / 255.f, 1},
                                                  {0xC7 / 255.f, 0x9B / 255.f, 0xF2 / 255.f, 1},
                                                  {0.55f, 0.6f, 0.58f, 0.7f}};

// `scene` の、選んだエンティティ (`all`: 全部) の当たりの形を、そのフレームだけの線 (0 秒) で `out` に足す。
void ShapeLines(const game_production::Scene& scene, std::span<const int> selection, bool all, const ShapeLineColors& colors,
                game_production::DebugDraw& out);

// 重力の場 (docs/GRAVITY.md) の範囲と、重力の向きの矢印 (Gravity.h の GravityLines)。切ってある物・場の「有効」がオフの物は inactive の色。
struct GravityLineColors {
    Color range;     // 範囲の線
    Color arrow;     // 向きの矢印
    Color inactive;  // 切ってある場
};
// ゲームの中の色: 黒いテーマのシーンビューの「エリア」と同じ青。
inline constexpr GravityLineColors kGameGravityColors{{0x7D / 255.f, 0xB8 / 255.f, 0xFF / 255.f, 1},
                                                      {0xFF / 255.f, 0xD2 / 255.f, 0x6E / 255.f, 1},
                                                      {0.55f, 0.6f, 0.58f, 0.7f}};
void GravityFieldLines(const game_production::Scene& scene, std::span<const int> selection, bool all, const GravityLineColors& colors,
                       game_production::DebugDraw& out);

}  // namespace rm::physics
