// RMDialog.h - スクリプト用の会話 (プラグイン 会話 が提供する。docs/LANGUAGE_DIALOG.md)。
//
//   #include "RMDialog.h"
//   RM_PROPERTY(Edit, Label="会話") rm::DialogRef talk;   // アセットのパネルから .rmdialog をドラッグ
//   rm::Dialog::Start(talk, self);                         // 会話を始める (相手 = self: イベントの e.entity)
//   rm::Dialog::Running();                                 // 会話の途中か
//   rm::Dialog::LastChoice();                              // 最後に選んだ選択肢 (0 から。-1: まだ)
//   rm::Dialog::Choose(1);                                 // 選択肢をスクリプトから選ぶ (自分の選択肢の画面から)
//   void OnEvent(rm::Entity self, const rm::Event& e) {
//       if (e.Is("DialogEnd")) { … }                       // 会話が終わった (e.text = 会話のファイルの名前)
//   }
//
// 会話はパネル「会話」で書く。会話の窓は「追加 ▸ UI ▸ 会話の窓」で作る (部品「会話の窓 (UI)」が名前・文・顔・選択肢の部品を名指す)。
#pragma once

#include "RM.h"
#include "RMDialogAbi.h"

namespace rm {
namespace Dialog {
namespace detail {
inline const RmDialogApi* Get() {
    static const RmDialogApi* api = Part<RmDialogApi>(RM_PART_DIALOG, RM_PART_DIALOG_VERSION);  // エンジンのもの、ずっと
    return api;
}
}  // namespace detail

// 会話を始める。`partner`: 相手 (会話のイベントの e.entity)。`window`: 会話の窓のキャンバス (空: シーンの最初の物)。
inline bool Start(const DialogRef& talk, Entity partner = Entity(), Entity window = Entity()) {
    const RmDialogApi* d = detail::Get();
    return d && d->start(Api()->ctx, talk.guid, partner.id, window.id) != 0;
}
inline bool Running() {
    const RmDialogApi* d = detail::Get();
    return d && d->running(Api()->ctx) != 0;
}
inline void Stop() {
    if (const RmDialogApi* d = detail::Get()) d->stop(Api()->ctx);
}
inline void Next() {
    if (const RmDialogApi* d = detail::Get()) d->next(Api()->ctx);
}
inline int LastChoice() {
    const RmDialogApi* d = detail::Get();
    return d ? d->lastChoice(Api()->ctx) : -1;
}
// 今出ている選択肢 `option` (ファイルの中の番号) を選ぶ。選ぶ所でない・出ていない選択肢: false。
inline bool Choose(int option) {
    const RmDialogApi* d = detail::Get();
    return d && d->choose(Api()->ctx, option) != 0;
}

}  // namespace Dialog
}  // namespace rm
