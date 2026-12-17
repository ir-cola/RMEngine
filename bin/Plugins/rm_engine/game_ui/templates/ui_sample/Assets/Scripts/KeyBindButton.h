// 見本のスクリプト: キー設定の画面の 1 つのボタン。行 = アクションと向き (MoveX の「左へ」は -)、列 = キー / パッド。
// 押すと、次に押したキー / パッドのボタンに変わる (待つのと、文字と赤い枠を出すのは、上の「キー設定の画面」)。
// このスクリプトはボタンのエンティティに付けます (子に「文字」と「赤枠」)。
// A sample script: one button of the key config screen. Row = an action and a direction (MoveX "left" is -),
// column = keys / pad. Pressing it waits for the next key / pad button (the "key config screen" above does the
// waiting, the label and the red frame). Put it on the button's entity (with children "文字" and "赤枠").
#pragma once

#include "RM.h"

#include <string>

RM_ENUM(Label="キー設定の向き")
enum class KeyDirection {
    RM_ITEM(Label="+ (右・上・ボタン)") Plus,
    RM_ITEM(Label="- (左・下)") Minus,
};

RM_ENUM(Label="キー設定の列")
enum class KeyColumn {
    RM_ITEM(Label="キー (キーボードとマウス)") Keys,
    RM_ITEM(Label="パッド") Pad,
};

RM_SCRIPT(Label="キー設定のボタン")
struct KeyBindButton {
    RM_PROPERTY(Edit, Label="アクション", Tooltip="ゲームの設定の「入力」のアクションの名前 (MoveX・Jump …)") std::string action = "Jump";
    RM_PROPERTY(Edit, Label="向き", Tooltip="軸のアクション (MoveX・MoveY) の左・下は -。ジャンプのようなボタンのアクションは +") KeyDirection direction = KeyDirection::Plus;
    RM_PROPERTY(Edit, Label="列") KeyColumn column = KeyColumn::Keys;

    // ボタンが押された (マウス・決定): 上の「キー設定の画面」に、次に押されたものを待たせる。
    void OnClick(rm::Entity self);
};

// 行の向き (-1 / 1) と列の機器。
inline float DirectionOf(const KeyBindButton& b) { return b.direction == KeyDirection::Minus ? -1.0f : 1.0f; }
inline rm::Input::Device DeviceOf(const KeyBindButton& b) { return b.column == KeyColumn::Pad ? rm::Input::Device::Pad : rm::Input::Device::Keys; }
