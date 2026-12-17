#pragma once
// 実績のエディターの部分: ファイルの種類「実績の一覧」(作成 ▸ 実績の一覧)・書き出し (一覧があればプラグインを入れる)
// (docs/ACHIEVEMENTS.md)。

#include "editor/plugin/Software.h"

namespace rm::achievements {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::achievements
