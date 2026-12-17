// 見本のスクリプト: 実績を取る。始めると「はじめの一歩」、Space (アクション Jump) でコインが 10 枚ずつ増え 100 枚で「集める人」、
// 2 回目に開くと隠し実績「秘密の部屋」。取った記録はセーブと同じ所 (achievements.json) に残る。
// A sample script: unlocks achievements. Starting unlocks "First Step", Space (the Jump action) adds 10 coins and 100 unlocks
// "Collector", and opening the game a second time unlocks the hidden "Secret Room". The record stays next to the saves.
#pragma once

#include "RM.h"
#include "RMAchievements.h"

RM_SCRIPT(Label="実績の見本")
struct AchievementSample {
    RM_PROPERTY(Edit, Label="1 回のコイン", Tooltip="Space を 1 回押すと増えるコインの数", Min=1, Max=100) int coinsPerPress = 10;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
    void OnEvent(rm::Entity self, const rm::Event& e);
};
