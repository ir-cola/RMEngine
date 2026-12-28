#pragma once
// 3D 空間 - アセットのプレビュー (editor/assets/AssetView.h): 選んだ 3D モデルを、マウスで回して見る。
//
// マテリアルの球 (ゲーム制作 x 3D) も同じ舞台で見せる: 画面とレンダラーはエディターに 1 つ (PreviewStage)。
// プレビューに出る物はいつも 1 つだけなので、選び直すたびに GPU の準備をしない。

#include "editor/plugin/Software.h"
#include "rm_engine/space3d/editor/Preview3D.h"

namespace rm::space3d {

void RegisterModelView(editor::PluginRegistry& registry);

// アセットのプレビューの舞台 (UI の糸)。使う部品は、始めに Camera() を自分の向きにする。
Preview3D& PreviewStage();
// 範囲 min..max の物を、いつも同じ大きさで床の真ん中に置く行列 (大きさの違うモデルでも、格子とカメラが合う)。
Mat4 OnStage(Vec3 min, Vec3 max);
// 舞台の真ん中を、斜め前から見るカメラ。
OrbitView StageCamera();

}  // namespace rm::space3d
