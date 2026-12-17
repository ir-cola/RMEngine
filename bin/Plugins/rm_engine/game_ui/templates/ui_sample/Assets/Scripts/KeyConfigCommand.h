// 見本のスクリプト: キー設定の画面の下のボタン (保存・既定に戻す・戻る)。押すと上の「キー設定の画面」に頼む。
// このスクリプトはボタンのエンティティに付けます。
// A sample script: the buttons under the key config screen (save / defaults / back). Pressing one asks the
// "key config screen" above. Put it on the button's entity.
#pragma once

#include "RM.h"

RM_ENUM(Label="キー設定の操作")
enum class KeyConfigCommandKind {
    RM_ITEM(Label="保存") Save,
    RM_ITEM(Label="既定に戻す") Defaults,
    RM_ITEM(Label="戻る (保存していない変更は捨てる)") Back,
};

RM_SCRIPT(Label="キー設定の操作のボタン")
struct KeyConfigCommand {
    RM_PROPERTY(Edit, Label="操作") KeyConfigCommandKind command = KeyConfigCommandKind::Save;

    void OnClick(rm::Entity self);
};
