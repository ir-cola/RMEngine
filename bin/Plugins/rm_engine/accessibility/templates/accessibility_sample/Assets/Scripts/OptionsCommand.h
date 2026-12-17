// 見本のスクリプト: 設定の画面の下のボタン (保存・既定に戻す)。このスクリプトはボタンのエンティティに付けます。
//   保存: 遊ぶ人の設定をセーブの所の options.json に書く (次に起動しても残る。rm::Options::Save)
//   既定に戻す: ゲームの設定の既定の値に戻す (rm::Options::Reset。行は "OptionsChanged" で出し直す)
// A sample script: the buttons under the settings screen (save / back to defaults). Put it on the button's entity.
#pragma once

#include "RM.h"

RM_ENUM(Label="設定の画面の操作")
enum class OptionsCommandKind {
    RM_ITEM(Label="保存") Save,
    RM_ITEM(Label="既定に戻す") Defaults,
};

RM_SCRIPT(Label="設定の画面の操作のボタン")
struct OptionsCommand {
    RM_PROPERTY(Edit, Label="操作") OptionsCommandKind command = OptionsCommandKind::Save;
    RM_PROPERTY(Edit, Label="知らせる文字", Tooltip="「保存しました」などを出す「文字 (UI)」のエンティティ") rm::EntityRef message;

    void OnClick(rm::Entity self);
};
