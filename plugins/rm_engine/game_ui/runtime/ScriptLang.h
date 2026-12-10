#pragma once
// スクリプトの API (sdk/RMLang.h) のうち、ゲームの言語と文字の表 (docs/LANGUAGE_DIALOG.md 5 章)。ゲーム制作の kScriptApiPoint で提供する。
// 今の言語と表は UI のサービス (UiService::Language) が持つ。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_ui {

const game_production::ScriptApiPart& ScriptLangPart();

}  // namespace rm::game_ui
