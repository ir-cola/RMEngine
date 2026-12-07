#pragma once
// Tween の口 (docs/TWEEN.md 2・5)。Tween の核はどの空間も物理も知らない: つなぎが差し出す。
//
//   rm_engine.tween.target  TweenTargetInfo   つまみ (位置・回転・大きさ・色) を読む / 書く
//                                             (Tween × 3D: Transform とメッシュの色、Tween × 2D: Transform 2D とスプライトの色)。
//                                             読めた最初のものを使う (同じ物に 3D と 2D の Transform は付かない)
//   rm_engine.tween.mover   TweenMoverInfo    位置か回転を動かす間のこと (Tween × 物理: その間だけ剛体をキネマティックに)
//
//   // つなぎのランタイムの部分 (runtime/Register.cpp) で:
//   static const tween::TweenTargetInfo kTarget{"3d", &Read, &Write};
//   registry.Contribute(tween::kTweenTargetPoint, kTarget);

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/tween/runtime/TweenMath.h"

namespace rm::tween {

// つまみ。番号はスクリプトの ABI (RMTweenAbi.h の RM_TWEEN_*) と同じ。
enum class TweenChannel : int { Position = 0, Rotation = 1, Scale = 2, Color = 3 };
inline constexpr int kChannelCount = 4;

inline constexpr char kTweenTargetPoint[] = "rm_engine.tween.target";
struct TweenTargetInfo {
    const char* space = "";  // "3d" / "2d" (コンソール用)
    // その物の今の値 (位置・回転 (度)・大きさは x y z。2D は位置 (x, y, 0)・回転 (0, 0, 度)・大きさ (x, y, 1)。色は r g b a)。
    // false: この空間の物ではない (Transform が無い)、またはそのつまみが無い (色の付く部品が無い)。
    bool (*read)(game_production::Scene& scene, int entity, TweenChannel channel, TweenValue& out) = nullptr;
    // 値を書く (2D は使わない成分を捨てる)。false: もう書けない (部品が外された)。
    bool (*write)(game_production::Scene& scene, int entity, TweenChannel channel, const TweenValue& value) = nullptr;
};

inline constexpr char kTweenMoverPoint[] = "rm_engine.tween.mover";
struct TweenMoverInfo {
    // その物の位置・回転を Tween で動かしてよいか (false: 動かさない。理由は答えた者がコンソールに 1 回知らせる)。null: よい。
    bool (*allow)(game_production::Scene& scene, int entity) = nullptr;
    // 位置か回転を動かす Tween がその物で動き始めた (1 つ目。待つ の後) / 全部終わった・止まった。
    // 同じフレームの中で終わって次が始まるときは、どちらも呼ばない (剛体を作り直さない)。
    void (*begin)(game_production::Scene& scene, int entity) = nullptr;
    void (*end)(game_production::Scene& scene, int entity) = nullptr;
};

}  // namespace rm::tween
