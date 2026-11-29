#pragma once
// ゲーム制作 × 2D アニメーション のエディターの部分: 「作成 ▸ コマのクリップ集」(.rmframes) とその画面
// (FrameClipsPanel)・部品「スプライトのアニメーター」の「クリップ」の欄を、コマのクリップ集の名前から選ぶ ▾ に。

#include "editor/plugin/Software.h"

#include <string>
#include <vector>

namespace rm::game_x_animation2d {

void RegisterEditor(editor::PluginRegistry& registry);
// コマのクリップ集 `ref` のクリップの名前 (書いていない編集を含む。読めない・無い: 空)。
std::vector<std::string> FrameClipNames(editor::SoftwareHost& host, const AssetRef& ref);

}  // namespace rm::game_x_animation2d
