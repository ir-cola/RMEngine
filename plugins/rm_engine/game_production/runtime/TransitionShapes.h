#pragma once
// シーンの切り替えの演出の形 (docs/SCENE_TRANSITION.md 5 章)。純粋: 画面 (幅 w × 高さ h、左上が 0, 0、y は下向き) の中の
// 多角形と数だけを作る。描く道 (TransitionDraw) はこれを D2D の形にするだけ。tests/TestSceneTransition.cpp。

#include "base/Math.h"
#include "rm_engine/game_production/runtime/Transition.h"

#include <cstdint>
#include <vector>

namespace rm::game_production {

using Polygon = std::vector<Vec2>;

// 半平面 dot(p, n) <= d の側だけを残す (Sutherland-Hodgman。凹んだ多角形も切れる)。
Polygon ClipHalfPlane(const Polygon& poly, Vec2 n, float d);
// 画面 [0, w] × [0, h] の中だけを残す。
Polygon ClipToScreen(const Polygon& poly, float w, float h);
// 面積 (向きによらず正)。
float PolygonArea(const Polygon& poly);

// ワイプ: 帯が進む向き (angleDeg: 0 = 左から右、90 = 上から下) に画面をなぞったとき、その道のりの lo..hi (0..1) の所。
// 単色の幕: 前半 [0, cover]、後半 [1 - cover, 1] (同じ向きへ流れ続ける)。のぞく: 前の画面が残る所 [amount, 1]。
Polygon WipeBand(float w, float h, float angleDeg, float lo, float hi);

// アイリス: 画面の真ん中の穴。scale 1 で画面をちょうど全部含み (丸は角まで、星は谷まで)、0 で点。
Polygon IrisHole(float w, float h, IrisShape shape, float scale);
// 穴の外 (幕・前の画面) が画面のうち隠す割合 (0..1)。
float IrisCover(float w, float h, IrisShape shape, float scale);

// スライド: 前の画面のずれ (次のシーンはそこから画面 1 枚ぶん後ろ: SlideNextOffset)。amount 0..1。
Vec2 SlideOldOffset(SlideDirection d, float w, float h, float amount);
Vec2 SlideNextOffset(SlideDirection d, float w, float h, float amount);

// モザイク: マス目の一辺 (1 = そのまま)。cover 0..1、biggest = 一番粗いときの一辺。
float MosaicCell(float biggest, float cover);

// 絵で切る: 絵の明るさ L (0..1) の所の前の画面の濃さ = clamp(L * scale + offset, 0, 1)。暗い所から先に消える。
struct RuleCut {
    float scale = 1, offset = 0;
};
RuleCut RuleThreshold(float amount, float softness);
float RuleAlpha(const RuleCut& cut, float luminance);

// 画面割れ: 当たった点からの放射の格子 (スポーク × リング)。隣り合う破片は同じ点を使い、画面の 4 隅の向きを必ず含み、
// 一番外のリングは画面の枠の上 (はみ出さない: 隙間も重なりもなく画面をちょうど覆う)。多くても kMaxShards 個。
inline constexpr int kMaxShards = 256;
struct Shard {
    Polygon points;   // 画面の座標 (割れる前)
    Vec2 centre;      // 回す中心
    float extent = 0; // 中心から一番遠い点までの距離
    Vec2 drift;       // 横へ流れる量 (画面の単位。終わりで)
    float spin = 0;   // 回る量 (ラジアン。終わりで)
    float delay = 0;  // 落ち始める時 (0..0.35。当たった点に近いほど早い)
};
std::vector<Shard> CrackShards(float w, float h, float shardSize, uint32_t seed);
// 破片の今の動き: 中心のまわりに angle 回し、offset ずらす。t は 0..1 (演出の進み)。t = 1 で全部が画面の下へ出ている。
struct ShardPose {
    Vec2 offset;
    float angle = 0;
};
ShardPose PoseOf(const Shard& shard, float t, float h);
// 破片の点を今の動きで動かしたもの (テスト・描く道の確かめ用)。
Polygon PosedPoints(const Shard& shard, const ShardPose& pose);

}  // namespace rm::game_production
