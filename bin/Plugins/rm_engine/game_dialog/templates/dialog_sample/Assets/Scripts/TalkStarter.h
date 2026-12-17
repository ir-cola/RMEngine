// 見本のスクリプト: 会話を始める (始めたとき・このボタンを押したとき)。会話の終わりとイベントをコンソールに出す。
// A sample script: starts a dialog (at the start and when this button is pressed) and logs its events.
#pragma once

#include "RM.h"
#include "RMDialog.h"

RM_SCRIPT(Label="会話を始める")
struct TalkStarter {
    RM_PROPERTY(Edit, Label="会話", Tooltip="アセットのパネルから .rmdialog をドラッグします") rm::DialogRef talk;
    RM_PROPERTY(Edit, Label="始めたときに話す") bool startAtBegin = true;
    RM_PROPERTY(Edit, Label="自動で進む (秒)", Tooltip="0 なら決定を押したときだけ。書き出しの確かめ用 (選択肢は最初の物を選びます)", Min=0) float autoNext = 0;
    RM_TRANSIENT() float time = 0;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
    void OnClick(rm::Entity self);
    void OnEvent(rm::Entity self, const rm::Event& e);
};
