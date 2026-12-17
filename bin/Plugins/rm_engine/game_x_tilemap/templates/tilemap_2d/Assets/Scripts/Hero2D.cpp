#include "Hero2D.h"

#include "RM2D.h"
#include "RMPhysics.h"
#include "RMTilemap.h"

void Hero2D::Tick(rm::Entity self, float dt) {
    (void)dt;
    rm::Character::Move(self, {rm::Input::Axis("MoveX") * speed, 0, 0});
    if (rm::Input::Pressed("Jump")) rm::Character::Jump(self, jump);
    if (rm::Input::Pressed("Fire")) {
        // 足元 (少し下) のマスを空にする。当たりも次の刻みで消える。
        rm::Tilemap ground(rm::Find("地面"));
        const rm::Vec2 feet = rm::Transform2D(self).WorldPosition();
        ground.Erase(ground.CellAt({feet.x, feet.y - 0.1f}));
    }
}
