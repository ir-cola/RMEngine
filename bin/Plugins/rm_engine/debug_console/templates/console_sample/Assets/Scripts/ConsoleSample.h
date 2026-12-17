// 見本のスクリプト: デバッグコンソールにコマンド「hello」(別名「あいさつ」) を足す。Play 中に ` キー (日本語のキーボードは @) で
// コンソールを開き、hello や hello 名前 と打つ。足したコマンドは、このスクリプトが終わると一緒に消える。
// A sample script: adds the command "hello" (alias "あいさつ") to the debug console. Open it with the ` key during Play and type
// hello or hello <name>. The command goes away together with this script.
#pragma once

#include "RM.h"
#include "RMConsole.h"

#include <string>

RM_SCRIPT(Label="コンソールの見本")
struct ConsoleSample {
    RM_PROPERTY(Edit, Label="あいさつ", Tooltip="hello コマンドが返す言葉") std::string greeting = "こんにちは";
    RM_TRANSIENT() int count = 0;

    void BeginPlay(rm::Entity self);
};
