// 見本のスクリプト: 押すとゲームの言語を次の言語にする (ゲームの設定の「言語の一覧」の順)。選んだ言語は次に遊ぶときも残る。
// A sample script: pressing the button switches the game language to the next one in the list (it is kept for the next run).
#pragma once

#include "RM.h"

RM_SCRIPT(Label="言語を切り替えるボタン")
struct LanguageButton {
    void BeginPlay(rm::Entity self);
    void OnClick(rm::Entity self);
};
