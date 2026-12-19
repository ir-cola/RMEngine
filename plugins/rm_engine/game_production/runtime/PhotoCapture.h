#pragma once
// フォトモードの「撮る」(PhotoMode.h): ホストが、ゲームの絵を描いた後・ゲームの画面の上の物 (ゲーム UI …) を描く前に呼ぶ。
// 描いた所を写して PNG にし、ScriptWorld::photoFolder に書く (書き出したゲーム: ピクチャ\<ゲームの名前>、エディターの Play:
// <プロジェクト>/Library/Screenshots)。名前は撮った時刻 (2026-12-18_15-04-05.png。同じ秒は _2 …)。

#include "platform/Pixels.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <d2d1_1.h>
#include <wincodec.h>

#include <ctime>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace rm::game_production {

// 写真のファイルの名前 (純粋)。n: 同じ名前がもうあるとき 2, 3 … (1 以下: 付けない)。
std::string PhotoFileName(const std::tm& time, int n);

// dc に描いた所 (DIP。dc の今の変換で) を写す。色は RGBA (透けない: アルファは 255)。nullopt: *error に理由。
std::optional<platform::Image> CaptureDrawn(ID2D1DeviceContext* dc, float x, float y, float w, float h, std::string* error);

// 撮る頼み (world.photoAsked) があれば果たして頼みを消す: 写して書き、OnEvent("PhotoTaken"。text = 書いたファイル) を全部の物へ。
// log: (レベル 0 情報 / 1 警告, 文)。書けなかったときは警告だけ (イベントは送らない)。
void TakeAskedPhoto(ScriptWorld& world, ID2D1DeviceContext* dc, IWICImagingFactory* wic, float x, float y, float w, float h,
                    const std::function<void(int, std::string_view)>& log);

}  // namespace rm::game_production
