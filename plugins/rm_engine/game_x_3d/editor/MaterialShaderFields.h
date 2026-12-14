#pragma once
// ゲーム制作 × 3D - マテリアルのインスペクターの「シェーダーの欄」のブロック (editor::AssetFileType::more)。
// マテリアルの「シェーダー」(.rmshader) が param 行で宣言する欄 (色・数・絵) を、その場で作った型の表
// (reflect::TypeDesc) にしてインスペクターの欄として出す。値はマテリアルの shaderValues に名前で入り、
// 編集はマテリアルの中身の編集として Undo に積む (憲法 7)。シェーダーのファイルは 0.25 秒ごとに読み直す
// (テキストエディターで欄を足すと、すぐ欄が増える)。
// ⋮ メニュー: 新しいシェーダーを作る (見本を書いて欄に入れ、テキストエディターで開く) / シェーダーを開く。

#include "editor/assets/AssetFileType.h"

#include <functional>
#include <vector>

namespace rm::game_x_3d {

std::function<std::vector<editor::InspectBlock>()> MaterialShaderBlocks(const editor::AssetContentAccess& access);

}  // namespace rm::game_x_3d
