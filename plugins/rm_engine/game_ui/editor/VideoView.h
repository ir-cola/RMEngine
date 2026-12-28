#pragma once
// ゲーム UI - 動画のアセットのプレビュー (editor/assets/AssetView.h)。ゲームの動画と同じ VideoPlayer で流す。

#include "editor/plugin/Software.h"

namespace rm::game_ui {

void RegisterVideoView(editor::PluginRegistry& registry);

}  // namespace rm::game_ui
