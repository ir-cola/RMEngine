#pragma once
// スクリプト API の 2D のカメラの部分 (sdk/RM2D.h の rm::Camera2D): 見える大きさと、今のゲーム画面の形で見える範囲
// (簡易カメラ (2D) の「動ける範囲」と、簡易移動 (2D 上から) の「画面の中に留める」が使う)。RegisterRuntime が
// kScriptApiPoint に出す。

#include "rm_engine/game_production/runtime/ScriptLook.h"
#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_x_2d {

const game_production::ScriptApiPart& ScriptCamera2DPart();
// 版 2 (RmCamera2DApi2): 版 1 と、背景・揺らす・ゲームの画面との行き来。
const game_production::ScriptApiPart& ScriptCamera2DPart2();
// スプライトの色 (rm::Object::SetColor: ゲーム制作の kObjectColorPoint に出す)。
const game_production::ObjectColorInfo& SpriteColorInfo();

}  // namespace rm::game_x_2d
