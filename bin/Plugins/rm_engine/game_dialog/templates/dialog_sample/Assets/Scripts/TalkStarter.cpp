#include "TalkStarter.h"

#include <string>

void TalkStarter::BeginPlay(rm::Entity self) {
    time = 0;
    if (startAtBegin) OnClick(self);
}

void TalkStarter::Tick(rm::Entity self, float dt) {
    (void)self;
    if (autoNext <= 0 || !rm::Dialog::Running()) return;
    time += dt;
    if (time < autoNext) return;
    time = 0;
    if (!rm::Dialog::Choose(0)) rm::Dialog::Next();  // 選択肢なら最初の物、ほかは決定と同じ
}

void TalkStarter::OnClick(rm::Entity self) {
    if (rm::Dialog::Running()) return;
    if (rm::Dialog::Start(talk, self)) rm::Log::Info("会話の見本: 会話を始めました");
}

void TalkStarter::OnEvent(rm::Entity self, const rm::Event& e) {
    (void)self;
    if (e.Is("GotCoin")) rm::Log::Info("会話の見本: コインをもらいました (イベント GotCoin)");
    if (e.Is("DialogEnd")) {
        rm::Log::Info("会話の見本: 会話「" + std::string(e.text) + "」が終わりました (選んだ選択肢 " + std::to_string(rm::Dialog::LastChoice()) + ")");
    }
}
