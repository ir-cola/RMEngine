#pragma once
// スクリプト API の 3D の見た目の部分 (sdk/RM3D.h の rm::Camera・rm::Light、RM.h の rm::Object::SetColor のメッシュ)。
// RegisterRuntime が kScriptApiPoint (カメラ・光) と kObjectColorPoint (メッシュの色) に出す。
// tests/TestCameraScript.cpp でテストする。

#include "rm_engine/game_production/runtime/ScriptLook.h"
#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_x_3d {

const game_production::ScriptApiPart& ScriptCamera3DPart();
const game_production::ScriptApiPart& ScriptLight3DPart();
const game_production::ObjectColorInfo& MeshColorInfo();

}  // namespace rm::game_x_3d
