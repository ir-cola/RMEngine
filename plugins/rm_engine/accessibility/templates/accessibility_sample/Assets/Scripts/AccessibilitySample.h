// 見本のスクリプト: 始めに字幕を 1 つ出す (rm::Subtitle::Show)。字幕の大きさ・背景・名前を出すかは、遊ぶ人の設定
// (ゲームの設定 ▸ ゲーム設定 ▸ アクセシビリティの既定の値)。
// A sample script: shows one subtitle at the start (rm::Subtitle::Show). Its size, background and speaker name come from the
// player settings (Game settings > Game > Accessibility defaults).
#pragma once

#include "RM.h"
#include "RMSubtitle.h"

#include <string>

RM_SCRIPT(Label="アクセシビリティの見本")
struct AccessibilitySample {
    RM_PROPERTY(Edit, Label="字幕", Tooltip="始めに出す字幕") std::string line = "ようこそ。設定で字幕の大きさを変えられます";
    RM_PROPERTY(Edit, Label="話す人") std::string speaker = "案内";
    RM_PROPERTY(Edit, Label="秒", Min=0, Max=60) float seconds = 6;

    void BeginPlay(rm::Entity self);
};
