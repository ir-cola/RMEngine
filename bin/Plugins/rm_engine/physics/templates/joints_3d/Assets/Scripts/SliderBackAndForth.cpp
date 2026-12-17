#include "SliderBackAndForth.h"

#include "RMPhysics.h"

void SliderBackAndForth::BeginPlay(rm::Entity self) {
    rm::Log::Info("関節の見本: 台をモーターで上下させます");
    rm::Joint::SetMotorSpeed(self, 0, speed);
}

void SliderBackAndForth::Tick(rm::Entity self, float dt) {
    (void)dt;
    const float at = rm::Joint::Position(self, 0);  // スライダーの今の位置 (Play の始めが 0)
    if (!down && at >= top) {
        down = true;
        rm::Joint::SetMotorSpeed(self, 0, -speed);
    } else if (down && at <= bottom) {
        down = false;
        rm::Joint::SetMotorSpeed(self, 0, speed);
    }
}
