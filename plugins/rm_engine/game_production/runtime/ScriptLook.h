#pragma once
// 物の見た目と、デバッグの文字 (スクリプトの rm::Object::SetColor・rm::Debug::Text / ScreenText)。
//
// 色: ゲーム制作は空間を知らないので、色を持つ部品はつなぎが口 kObjectColorPoint に差し出す (ゲーム制作 × 3D:
// メッシュの「色」、× 2D: スプライトの「色」)。読めた最初のものを使う (同じ物にメッシュとスプライトは付かない)。
// 文字: ScriptWorld::debug (線と同じ置き場。DebugDraw.h) に足す。書き出したゲームでは debug が null なので何もしない
// (デバッグコンソールの `lines script on` の間だけ置き場がある)。
// tests/TestCameraScript.cpp でテストする。

#include "base/Math.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"

namespace rm::game_production {

inline constexpr char kObjectColorPoint[] = "rm_engine.game_production.object_color";
struct ObjectColorInfo {
    const char* space = "";  // "3d" / "2d" (メッセージ用)
    // その物の色 (掛ける色と透明度)。false: この空間の色の部品が無い。
    bool (*read)(const Scene& scene, int entity, Color& out) = nullptr;
    // 色を書く (0..1 に収めたもの)。false: 色の部品が無い。
    bool (*write)(Scene& scene, int entity, Color color) = nullptr;
};

// 答えた最初のものの色。false: どれも答えない (色を持つ部品が無い・口が無い)。
bool ReadObjectColor(const RuntimeRegistry* registry, const Scene& scene, int entity, Color& out);
// 0..1 に収めて (数でない成分は 1)、色を持つ最初の部品に書く。
bool WriteObjectColor(const RuntimeRegistry* registry, Scene& scene, int entity, Color color);

// スクリプトの API の部品 (RmAbi.h の RmObjectApi / RmDebugTextApi。ApiPart が渡す)。
const void* ScriptObjectTable();
const void* ScriptDebugTextTable();

}  // namespace rm::game_production
