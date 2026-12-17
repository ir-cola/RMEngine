#include "KeyBindButton.h"

#include "KeyConfigScreen.h"

void KeyBindButton::OnClick(rm::Entity self) {
    // 親をたどって「キー設定の画面」を探す (キャンバスに付いている)。
    for (rm::Entity e = self.Parent(); e.Valid(); e = e.Parent()) {
        if (KeyConfigScreen* screen = e.Get<KeyConfigScreen>()) {
            screen->Listen(self);
            return;
        }
    }
    rm::Log::Warn("キー設定のボタン「" + self.Name() + "」の上に「キー設定の画面」のスクリプトがありません");
}
