// 見本のスクリプト: ゲームの中のキー設定の画面。子の「キー設定のボタン」に今の割り当てを出し、押されたボタンの
// 行と列を、次に押されたキー / パッドのボタンに変える。同じキーを複数の所で使っているボタンには赤い枠を出す
// (そのままでも使える)。変えたものはすぐ効き、「保存」で次に起動しても残る (rm::Input::SaveBindings)。
// 「戻る」は保存していない変更を捨てる (rm::Input::LoadBindings)。このスクリプトはキャンバスに付けます。
//   押されるのを待つ間: キーの列は Esc、パッドの列は Esc か START でやめる (どちらも「待つ秒」でやめる)。
//   その間の入力はゲームにも UI にも届かない (rm::Input::HoldInput): Enter やパッドの A / B も割り当てられる。
// A sample script: the in-game key config screen. Shows the bindings on the "key config buttons" below it and
// changes a button's row and column to the next key / pad button pressed. A red frame marks keys used in more
// than one place (still allowed). Changes work at once; "Save" keeps them for the next start
// (rm::Input::SaveBindings), "Back" drops unsaved ones (rm::Input::LoadBindings). Put it on the canvas.
#pragma once

#include "RM.h"

#include <string>
#include <vector>

RM_SCRIPT(Label="キー設定の画面")
struct KeyConfigScreen {
    RM_PROPERTY(Edit, Label="案内の文字", Tooltip="案内を出す「文字 (UI)」のエンティティ") rm::EntityRef hint;
    RM_PROPERTY(Edit, Label="待つ秒", Tooltip="押されるのをこの秒だけ待ちます", Min=1, Max=60) float timeout = 8;
    RM_PROPERTY(Edit, Label="戻るシーン", Tooltip="「戻る」で切り替えるシーンの名前 (.rmscene は付けない)") std::string back = "Title";
    RM_PROPERTY(Edit, Label="自動で試す", Tooltip="始めに割り当ての変え方を試して、コンソールに結果を出します (書き出しの確かめ用。保存はしない)") bool selfTest = false;
    RM_TRANSIENT() RmEntityId waiting = 0;  // 押されるのを待っているボタン (0: 待っていない)
    RM_TRANSIENT() float waited = 0;
    RM_TRANSIENT() bool changed = false;  // 保存していない変更がある
    RM_TRANSIENT() std::string message;   // 案内に出している知らせ (空: いつもの案内)
    RM_TRANSIENT() float messageTime = 0;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);

    // 「キー設定のボタン」が押された: 次に押されたものを待つ。
    void Listen(rm::Entity button);
    // 下のボタン (KeyConfigCommand)。
    void Save();
    void Defaults();
    void Back();
};
