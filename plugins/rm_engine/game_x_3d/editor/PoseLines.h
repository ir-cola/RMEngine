#pragma once
// ゲーム制作 × 3D - 骨のあるモデルの今の姿勢に合わせて、ほかのプラグインに 3D のシーンビューへ線を描かせる口 (エディターだけ)。
// IK の鎖と目標・揺れる骨の鎖と当たりの球 (つなぎ ゲーム制作 × アニメーション) が使う (2026-12-07。ROADMAP 作る順 1)。
//
// シーンの線の口 (game_production の kSceneLinesPoint) との違い: あちらはシーンだけを見るので、アニメーションで
// 動いている骨の場所が分からない。こちらはシーンビューが姿勢を決めた後 (ApplyPoses の後。プレビューの再生中も Play 中も)、
// 骨のあるモデルの物ごとに、骨のワールド行列を添えて呼ぶ。出すのは選んだ物だけ (上の帯の「形: 全部」のときは全部)。
// ゲームビューとカメラのプレビューには出ない。
//
//   // コネクターの editor/Connector.cpp で:
//   static const game_x_3d::PoseLinesInfo kPoseLines{&BoneChainLines};
//   registry.Contribute(game_x_3d::kPoseLinesPoint, kPoseLines);

#include "rm_engine/game_production/runtime/DebugDraw.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/space3d/runtime/Skeleton.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <span>

namespace rm::game_x_3d {

// PluginRegistry の口: 中身は PoseLinesInfo (static)。
inline constexpr char kPoseLinesPoint[] = "rm_engine.game_x_3d.pose_lines";

// 姿勢を決めた、骨のあるモデルの物 1 つ。
struct PosedModel {
    int entity = 0;
    const space3d::SkinData* skin = nullptr;  // null でない
    std::span<const space3d::Mat4> bones;     // 骨ごとのワールド行列 (skin->skeleton.bones と同じ並び。MeshPose.h の PosedBoneWorlds)
    bool playing = false;                     // ゲームが動いている (エディターの Play)
};

struct PoseLinesInfo {
    // `model` の線を `out` に足す (DebugSpace::Space3D、0 秒)。
    void (*lines)(const game_production::Scene& scene, const PosedModel& model, game_production::DebugDraw& out) = nullptr;
};

}  // namespace rm::game_x_3d
