#include "KeyConfigCommand.h"

#include "KeyConfigScreen.h"

void KeyConfigCommand::OnClick(rm::Entity self) {
    for (rm::Entity e = self.Parent(); e.Valid(); e = e.Parent()) {
        KeyConfigScreen* screen = e.Get<KeyConfigScreen>();
        if (!screen) continue;
        switch (command) {
            case KeyConfigCommandKind::Save: screen->Save(); break;
            case KeyConfigCommandKind::Defaults: screen->Defaults(); break;
            case KeyConfigCommandKind::Back: screen->Back(); break;
        }
        return;
    }
    rm::Log::Warn("キー設定の操作のボタン「" + self.Name() + "」の上に「キー設定の画面」のスクリプトがありません");
}
