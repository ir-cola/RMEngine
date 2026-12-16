#pragma once
// デカール - 描き手 (ゲーム制作 × 3D の口 world_meshes: シーンビュー・ゲームビュー・カメラのプレビュー・書き出したゲームが
// 絵ごとに 1 つ作る)。部品「デカール」の箱に入る物を切り出し (DecalCut.h)、GPU に上げて RenderFrame::meshes に足す。
// 材質はいつも「半透明」(透ける物として最後に描かれる: 下の面の後・深度は書かない)。影は落とさない。
//
//   切り出す物      部品「メッシュ」(形・モデル。有効で、色のアルファが 0 でなく、骨で曲がらない物) と地面 (口 ground)
//   切り出し直す時  エディター (止まっている): 箱・欄・箱に触れる物 (その場所と形)・地面の高さが変わった時
//                   動いている (Play・ゲーム): 箱・欄が変わった時だけ (貼った後に物が動いても、跡はその物と動く)
//   一時的な物      部品が持つ DecalStamps (スクリプト)。最初に見た描き手が切り出して、その中に残す (StampCut)
//
// 読めないモデル・絵はコンソールに 1 度だけ。

#include "rm_engine/game_x_3d/runtime/WorldMeshes.h"

#include <memory>

namespace rm::decals {

std::unique_ptr<game_x_3d::WorldMeshes> CreateDecalMeshes();

}  // namespace rm::decals
