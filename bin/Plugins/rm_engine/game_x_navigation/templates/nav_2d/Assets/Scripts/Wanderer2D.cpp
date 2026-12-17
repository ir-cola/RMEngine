#include "Wanderer2D.h"

#include "RM2D.h"
#include "RMNav.h"

void Wanderer2D::Tick(rm::Entity self, float dt) {
    timer -= dt;
    if (timer > 0) return;
    timer = 6;  // (着けない行き先でも、そのうち選び直す)
    rm::NavAgent(self).SetDestination(rm::Nav2D::RandomPoint(rm::Transform2D(self).WorldPosition(), radius));
}

void Wanderer2D::OnEvent(rm::Entity self, const rm::Event& e) {
    (void)self;
    if (e.Is("NavArrived")) timer = 0.5f;
}
