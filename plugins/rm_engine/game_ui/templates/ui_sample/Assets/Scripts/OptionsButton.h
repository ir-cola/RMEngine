// 見本のスクリプト: 設定の画面のボタン (◀ ▶・既定に戻す・戻る・確認の窓の 2 つ)。押すと上の「設定の画面」に頼む。
// ◀ ▶ は「設定の行」の子に置く (その行の項目が変わる)。
// A sample script: the buttons of the options screen. The arrows go under an "options row" and change that row's item.
#pragma once

#include "RM.h"

RM_ENUM(Label="設定の操作")
enum class OptionsButtonKind {
    RM_ITEM(Label="◀ 前へ") Previous,
    RM_ITEM(Label="▶ 次へ") Next,
    RM_ITEM(Label="既定に戻す") Defaults,
    RM_ITEM(Label="戻る (保存する)") Back,
    RM_ITEM(Label="このままにする (確認の窓)") Keep,
    RM_ITEM(Label="元に戻す (確認の窓)") Revert,
};

RM_SCRIPT(Label="設定の操作のボタン")
struct OptionsButton {
    RM_PROPERTY(Edit, Label="操作") OptionsButtonKind command = OptionsButtonKind::Next;

    void OnClick(rm::Entity self);
};
