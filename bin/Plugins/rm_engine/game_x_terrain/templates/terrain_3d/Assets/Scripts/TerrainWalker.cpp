#include "TerrainWalker.h"

#include "RM3D.h"
#include "RMPhysics.h"
#include "RMTerrain.h"

#include <format>

void TerrainWalker::BeginPlay(rm::Entity self) {
    // 足元を地面に置く (地形の外・穴なら、そのまま落ちる)。
    const rm::Transform3D t(self);
    const rm::Vec3 p = t.WorldPosition();
    float ground = 0;
    if (rm::Terrain::GroundAt(p, &ground)) {
        t.SetWorldPosition({p.x, ground, p.z});
        rm::Log::Info(std::format("地形: 足元の地面の高さは {:.2f} m です", ground));
        // 足元の層 (一番濃い層の名前。足音や砂ぼこりを層で変えるときに使う)。
        rm::Log::Info(std::format("地形: 足元の層は「{}」です (濃さ {:.2f})", rm::Terrain::LayerAt(p), rm::Terrain::LayerWeight(p, rm::Terrain::LayerAt(p))));
    }
}

void TerrainWalker::Tick(rm::Entity self, float dt) {
    (void)dt;
    const rm::Vec3 p = rm::Transform3D(self).WorldPosition();
    // 一度だけ: 地面に立った・光線が地面に当たった (物理の当たりは最初の固定の刻みで作るので、それより後)。
    if (!stood && rm::Character::Grounded(self)) {
        rm::Log::Info(std::format("地形: キャラクターが地面に立ちました (高さ {:.2f} m)", p.y));
        stood = true;
    }
    rm::Physics::RayHit hit;
    if (!probed && rm::Physics::Raycast({p.x + 3, p.y + 50, p.z}, {0, -1, 0}, 200.0f, &hit)) {
        rm::Log::Info(std::format("地形: 光線が地面に当たりました (高さ {:.2f} m)", hit.point.y));
        probed = true;
    }
    rm::Vec3 dir{0, 0, 0};
    if (rm::Input::Down(rm::Key::Left) || rm::Input::Down(rm::Key::A)) dir.x -= 1;
    if (rm::Input::Down(rm::Key::Right) || rm::Input::Down(rm::Key::D)) dir.x += 1;
    if (rm::Input::Down(rm::Key::Up) || rm::Input::Down(rm::Key::W)) dir.z += 1;
    if (rm::Input::Down(rm::Key::Down) || rm::Input::Down(rm::Key::S)) dir.z -= 1;
    const rm::Vec3 walk = dir.x == 0 && dir.z == 0 ? rm::Vec3{0, 0, 0} : rm::Normalize(dir) * speed;
    rm::Character::Move(self, walk);
    if (rm::Input::Pressed(rm::Key::Space)) rm::Character::Jump(self, jump);
}
