#pragma once
// 音 - ミキサーのファイル (.rmmixer。docs/AUDIO_MIXER.md 2 章・5 章) をアセットの種類にする: アセットのパネルの
// 右クリック「作成 ▸ ミキサー」で新しいファイル (既定のミキサー: 全体 → BGM / 効果音) を作る。中身 (バスと効果) は
// ゲーム制作のパネル「ミキサー」で変える (インスペクターには説明だけ)。

#include "editor/plugin/Software.h"

#include <string>

namespace rm::audio {

// 新しいミキサーのファイルの中身 (既定のミキサー。バスの名前は画面の言語で)。「作成」とミキサーのパネルの
// 「ミキサーを作る」が使う (1 か所)。
std::string NewMixerFileBytes();

void RegisterMixerFileType(editor::PluginRegistry& registry);

}  // namespace rm::audio
