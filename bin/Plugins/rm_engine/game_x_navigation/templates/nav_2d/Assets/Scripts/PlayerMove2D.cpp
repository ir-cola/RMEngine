#include "PlayerMove2D.h"

#include "RM2D.h"
#include "RMNav.h"

#include <cmath>

void PlayerMove2D::Tick(rm::Entity self, float dt) {
    rm::Vec2 dir{0, 0};
    if (rm::Input::Down(rm::Key::Left) || rm::Input::Down(rm::Key::A)) dir.x -= 1;
    if (rm::Input::Down(rm::Key::Right) || rm::Input::Down(rm::Key::D)) dir.x += 1;
    if (rm::Input::Down(rm::Key::Up) || rm::Input::Down(rm::Key::W)) dir.y += 1;
    if (rm::Input::Down(rm::Key::Down) || rm::Input::Down(rm::Key::S)) dir.y -= 1;
    if (dir.x == 0 && dir.y == 0) return;
    const float length = std::sqrt(dir.x * dir.x + dir.y * dir.y);
    const rm::Transform2D t(self);
    const rm::Vec2 p = t.WorldPosition();
    const rm::Vec2 next{p.x + dir.x / length * speed * dt, p.y + dir.y / length * speed * dt};
    t.SetWorldPosition(rm::Nav2D::ClosestPoint(next));  // (ナビメッシュの外へは出ない)
}
