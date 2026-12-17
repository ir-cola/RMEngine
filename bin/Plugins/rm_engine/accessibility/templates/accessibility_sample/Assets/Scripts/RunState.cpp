#include "RunState.h"

#include "RMUI.h"

void RunState::Tick(rm::Entity self, float dt) {
    (void)dt;
    const int now = rm::Input::Down("Run") ? 1 : 0;
    if (now == shown) return;
    shown = now;
    rm::UI::SetText(self, now ? "走る (Shift): オン" : "走る (Shift): オフ");
    if (rm::Input::Pressed("Run")) rm::Log::Info("設定の画面の見本: 走るがオンになりました");
}
