#pragma once
// ゲームの設定 ▸ シーン設定 の「当たる組み合わせ」の表 (runtime/CollisionLayers.h。docs/NEXT_DESIGN.md 20-1)。

#include "editor/plugin/Software.h"

namespace rm::physics {

void RegisterLayerTable(editor::PluginRegistry& registry);

}  // namespace rm::physics
