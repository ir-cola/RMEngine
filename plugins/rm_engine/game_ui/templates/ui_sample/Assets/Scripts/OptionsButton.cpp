#include "OptionsButton.h"

#include "OptionsRow.h"
#include "OptionsScreen.h"

void OptionsButton::OnClick(rm::Entity self) {
    const OptionsRow* row = nullptr;
    for (rm::Entity e = self.Parent(); e.Valid(); e = e.Parent()) {
        if (!row) row = e.Get<OptionsRow>();
        OptionsScreen* screen = e.Get<OptionsScreen>();
        if (!screen) continue;
        switch (command) {
            case OptionsButtonKind::Previous:
            case OptionsButtonKind::Next:
                if (row) screen->Change(row->item, command == OptionsButtonKind::Next ? 1 : -1, self);
                break;
            case OptionsButtonKind::Defaults: screen->Defaults(self); break;
            case OptionsButtonKind::Back: screen->Back(); break;
            case OptionsButtonKind::Keep: screen->Keep(); break;
            case OptionsButtonKind::Revert: screen->Revert(); break;
        }
        return;
    }
    rm::Log::Warn("設定の操作のボタン「" + self.Name() + "」の上に「設定の画面」のスクリプトがありません");
}
