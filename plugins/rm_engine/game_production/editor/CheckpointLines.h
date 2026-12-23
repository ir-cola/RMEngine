#pragma once
// シーンビューに出すチェックポイントの箱 (通ったと見る所) と、戻すときに向く向き (Checkpoint.h)。

namespace rm::editor {
class PluginRegistry;
}

namespace rm::game_production {

void RegisterCheckpointLines(editor::PluginRegistry& registry);

}  // namespace rm::game_production
