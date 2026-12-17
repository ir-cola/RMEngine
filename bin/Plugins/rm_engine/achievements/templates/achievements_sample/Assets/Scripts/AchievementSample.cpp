#include "AchievementSample.h"

#include <string>

void AchievementSample::BeginPlay(rm::Entity self) {
    (void)self;
    // 前に遊んだ記録があれば (2 回目に開いた): 隠し実績。
    if (rm::Achievements::IsUnlocked("first_clear")) {
        rm::Log::Info("実績の見本: 前の記録を読みました (コイン " + std::to_string(rm::Achievements::GetProgress("collect_100")) + " / " +
                      std::to_string(rm::Achievements::Goal("collect_100")) + ")");
        rm::Achievements::Unlock("secret_room");
    } else {
        rm::Log::Info("実績の見本: まだ何も取っていません");
    }
    rm::Achievements::Unlock("first_clear");
}

void AchievementSample::Tick(rm::Entity self, float dt) {
    (void)self, (void)dt;
    if (rm::Input::Pressed("Jump")) {
        const int now = rm::Achievements::AddProgress("collect_100", coinsPerPress);
        rm::Log::Info("実績の見本: コイン " + std::to_string(now) + " / " + std::to_string(rm::Achievements::Goal("collect_100")));
    }
}

void AchievementSample::OnEvent(rm::Entity self, const rm::Event& e) {
    (void)self;
    if (e.Is("AchievementUnlocked")) rm::Log::Info("実績の見本: 取った: " + std::string(e.text));
}
