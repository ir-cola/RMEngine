#pragma once
// 道の口 (docs/PATH.md 4 章)。道の核はどの空間も物理も知らない: つなぎが差し出す。
//
//   rm_engine.path.space  PathSpaceInfo   物のワールドの枠を読む・物をワールドの位置と向きに置く
//                                         (道 × 3D: Transform、道 × 2D: Transform 2D)。答えられた最初のものを使う
//   rm_engine.path.mover  PathMoverInfo   道で動かす間のこと (道 × 物理: その間だけ剛体をキネマティックに。動く床に乗せる)
//
//   // つなぎのランタイムの部分 (runtime/Register.cpp) で:
//   static const path::PathSpaceInfo kSpace{"3d", false, &Frame, &Place};
//   registry.Contribute(path::kPathSpacePoint, kSpace);

#include "base/Math.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/paths/runtime/PathComponents.h"

namespace rm::path {

// 物の、ワールドから見た原点と 3 本の軸 (大きさを含む: 道の点 = origin + x*p.x + y*p.y + z*p.z)。
struct PathFrame {
    Vec3 origin{0, 0, 0};
    Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
};

inline constexpr char kPathSpacePoint[] = "rm_engine.path.space";
struct PathSpaceInfo {
    const char* space = "";  // "3d" / "2d" (コンソール用)
    // 円を描く面: false = 道の物の X-Z (3D)、true = X-Y (2D)。「横だけ」の向きの上も、3D は +Y、2D は使わない。
    bool flat = false;
    // その物のワールドの枠 (親も含む)。false: この空間の物ではない (Transform が無い)。
    bool (*frame)(game_production::Scene& scene, int entity, PathFrame& out) = nullptr;
    // 物をワールドの `position` に置く。`face` が null でなければ、前 (3D: +Z、2D: +X) をワールドの向き *face にし、
    // そのあと `offsetDeg` (その物の軸で X Y Z の度。2D は Z だけ) を足す。`up`: 3D の上の向き (ワールド)。
    // 親があれば親から見た値にして書く。false: もう置けない (部品が外された)。
    bool (*place)(game_production::Scene& scene, int entity, const Vec3& position, const Vec3* face, const Vec3& up, const Vec3& offsetDeg) = nullptr;
};

inline constexpr char kPathMoverPoint[] = "rm_engine.path.mover";
struct PathMoverInfo {
    // その物を道で動かしてよいか (false: 動かさない。理由は答えた者がコンソールに 1 回知らせる)。null: よい。
    bool (*allow)(game_production::Scene& scene, int entity) = nullptr;
    // 道で動き始めた / 止まった (部品が外れた・■)。物理はこの間だけ剛体をキネマティックにする。
    void (*begin)(game_production::Scene& scene, int entity) = nullptr;
    void (*end)(game_production::Scene& scene, int entity) = nullptr;
    // 道が物を置いた (毎フレーム。待っている間も): 置く前と後のワールドの枠 (`from` → `to`) と、その物の「乗せる」。
    // 物理: 上に乗った物の運び方を決め、「しっかり」なら乗った物を同じだけ動かす (docs/PATH.md 7 章)。
    void (*moved)(game_production::Scene& scene, int entity, PathCarry carry, const PathFrame& from, const PathFrame& to) = nullptr;
};

}  // namespace rm::path
