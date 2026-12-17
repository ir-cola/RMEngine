// 見本のスクリプト: 始めに字幕を 1 つ出し (rm::Subtitle::Show)、画面を白く光らせる (rm::Screen::Flash)。字幕の大きさ・背景・
// 名前を出すか・光の強さ (点滅・フラッシュ) は、遊ぶ人の設定 (ゲームの設定 ▸ ゲーム設定 ▸ アクセシビリティの既定の値)。
// A sample script: shows one subtitle (rm::Subtitle::Show) and flashes the screen white (rm::Screen::Flash) at the start. The
// subtitle look and the flash strength come from the player settings (Game settings > Game > Accessibility defaults).
#pragma once

#include "RM.h"
#include "RMScreen.h"
#include "RMSubtitle.h"

#include <string>

RM_SCRIPT(Label="アクセシビリティの見本")
struct AccessibilitySample {
    RM_PROPERTY(Edit, Label="字幕", Tooltip="始めに出す字幕") std::string line = "ようこそ。設定で字幕の大きさを変えられます";
    RM_PROPERTY(Edit, Label="話す人") std::string speaker = "案内";
    RM_PROPERTY(Edit, Label="秒", Min=0, Max=60) float seconds = 6;
    RM_PROPERTY(Edit, Label="光る強さ", Min=0, Max=1, Tooltip="始めの白いフラッシュ (0: 光らない)") float flash = 0.6f;

    void BeginPlay(rm::Entity self);
};
