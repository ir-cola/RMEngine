#include "OptionsCommand.h"

#include "RMOptions.h"
#include "RMUI.h"

void OptionsCommand::OnClick(rm::Entity self) {
    (void)self;
    std::string text;
    if (command == OptionsCommandKind::Save) {
        text = rm::Options::Save() ? "保存しました (次に起動しても残ります)" : "保存できませんでした";
    } else {
        rm::Options::Reset("accessibility");
        text = "既定に戻しました (保存すると残ります)";
    }
    rm::Log::Info("設定の画面の見本: " + text);
    if (const rm::Entity m(message); m.Valid()) rm::UI::SetText(m, text);
}
