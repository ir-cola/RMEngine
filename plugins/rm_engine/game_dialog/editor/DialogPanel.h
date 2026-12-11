#pragma once
// パネル「会話」: 会話のファイル (.rmdialog) の行を上から並べて書く (線でつながない)。文は「表示の言語」の欄を書く。
// 編集はファイルの中身を変える Undo の 1 件 (AssetContentCommand)。顔の画像は、アセットのパネルでファイルを選んだインスペクターで。

#include "rm_engine/game_production/editor/SceneView.h"

#include <memory>

namespace rm::game_dialog {

std::unique_ptr<game_production::SceneView> CreateDialogPanel();

}  // namespace rm::game_dialog
