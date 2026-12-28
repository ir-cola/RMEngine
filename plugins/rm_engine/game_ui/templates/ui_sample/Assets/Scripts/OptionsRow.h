// 見本のスクリプト: 設定の画面の 1 行 (名前・値・◀ ▶)。上の「設定の画面」が、子の「値」の文字に今の値を出す。
// A sample script: one row of the options screen. The "options screen" above writes the value on its child "値".
#pragma once

#include "OptionsScreen.h"

RM_SCRIPT(Label="設定の行")
struct OptionsRow {
    RM_PROPERTY(Edit, Label="項目") OptionsItem item = OptionsItem::Mode;
};
