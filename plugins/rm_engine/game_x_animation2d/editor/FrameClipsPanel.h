#pragma once
// ゲーム制作 × 2D アニメーション - コマのクリップ集 (.rmframes) をインスペクターで編集する画面 (docs/ANIMATION.md 7-4。
// 見本 A: 画像の欄 → 画像の格子 (押す・ドラッグで選んだクリップに足す)・クリップの一覧・選んだ並びの帯 → 選んだ
// クリップの欄)。どの変更も Undo の 1 件。

#include "editor/assets/AssetFileType.h"

#include <functional>
#include <vector>

namespace rm::game_x_animation2d {

std::function<std::vector<editor::InspectBlock>()> OpenFrameClips(const editor::AssetContentAccess& access);

}  // namespace rm::game_x_animation2d
