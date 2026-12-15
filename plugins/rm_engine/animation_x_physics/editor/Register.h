#pragma once
// アニメーション × 物理 のエディター部分 (plugins/BuiltinPlugins.cpp に並べる): 部品「ラグドール」の骨の欄を、同じ物のモデルの
// 骨の木から選ぶドロップダウンにし (ComponentLook::choices)、欄の上の「直す」に「骨から作る」(一覧に自動の体を入れる。Undo 1 回)
// を出す。選んだ物の体 (カプセル) と関節を、3D のシーンビューに今の姿勢で線で描く (ゲーム制作 × 3D の口 pose_lines)。
// 部品・システム・スクリプト向けの部分はランタイム部分 (runtime/Register.cpp) のもの。docs/RAGDOLL.md 3 章。

#include "editor/plugin/Software.h"

namespace rm::animation_x_physics {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::animation_x_physics
