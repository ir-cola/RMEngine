// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 簡易操作 × 2D)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "EasyMoveTop.h"

#include "RM2D.h"
#include "RMPhysics.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace rm::easy_controls {

void EasyMoveTop::BeginPlay(rm::Entity) {
    velocity = {};
    slow = false;
    how = -1;
    toldCharacter = false;
    markerShown = false;
    if (slowMarker.id != 0) rm::Entity(slowMarker).SetActive(false);  // (低速の間だけ見せる)
}

void EasyMoveTop::Tick(rm::Entity self, float dt) {
    // 入力 (止めている間は何も押していないのと同じ: 止まる)。
    float inX = 0, inY = 0;
    bool slowHeld = false;
    if (enabled) {
        if (!moveXAction.empty()) inX = rm::Input::Axis(moveXAction.c_str());
        if (!moveYAction.empty()) inY = rm::Input::Axis(moveYAction.c_str());
        slowHeld = slowMode && !slowAction.empty() && rm::Input::Down(slowAction.c_str());
    }
    slow = slowHeld;
    if (slowMarker.id != 0 && markerShown != slow) {
        rm::Entity(slowMarker).SetActive(slow);
        markerShown = slow;
    }

    // 速さ: 向き (自由 / 8 / 4 方向) × 速さ (低速の間は低速の速さ) へ、速くなる・止まるの時間をかけて。
    const int ways = directions == EasyDirections2D::Four ? 4 : directions == EasyDirections2D::Eight ? 8 : 0;
    const rm::Vec2 dir = rm::easy::TopDownDirection(inX, inY, ways);
    const float top = slow ? slowSpeed : moveSpeed;
    velocity = rm::easy::Accelerate(velocity, dir * top, std::max(moveSpeed, slowSpeed), accelTime, decelTime, 1.0f, dt);

    // 画面の中に留める: 今のゲームのカメラ (2D) に映る範囲 (余白の分だけ内側) から出ない速さにする。
    rm::Transform2D body(self);
    const rm::Vec2 pos = body.WorldPosition();
    if (keepOnScreen) {
        const rm::Entity camera = rm::Game::Camera();
        const rm::Camera2D view(camera);
        if (view.Valid()) {
            const rm::Vec2 center = rm::Transform2D(camera).WorldPosition();
            const rm::Vec2 half = view.HalfExtent();
            const rm::Vec2 margin{screenMargin, screenMargin};
            velocity = rm::easy::StayInside(pos, velocity, center - half + margin, center + half - margin, dt);
        }
    }

    // 動かす: 剛体があればその速さ (壁で止まる)、無ければ Transform 2D の位置。最初のフレームに決める。
    if (how < 0) {
        if (rm::Character::Size(self).x > 0) {
            if (!toldCharacter) rm::Log::Warn(std::format("簡易移動 (2D 上から): 「{}」の部品「キャラクター」は横にしか歩けません。キャラクターを外して剛体 (重力の倍率 0) を付けると、壁で止まって上下にも動きます", self.Name()));
            toldCharacter = true;
            how = 1;
        } else {
            how = rm::Physics::SetVelocity(self, {velocity.x, velocity.y, 0}) ? 0 : 1;
        }
        rm::Log::Info(how == 0 ? std::format("簡易移動 (2D 上から): 「{}」を剛体の速さで動かします", self.Name())
                               : std::format("簡易移動 (2D 上から): 「{}」を Transform 2D で動かします (壁は通り抜けます)", self.Name()));
    }
    if (how == 0 && !rm::Physics::SetVelocity(self, {velocity.x, velocity.y, 0})) how = 1;  // (剛体を外した)
    if (how == 1) body.SetWorldPosition(pos + velocity * dt);

    // 向き: 入力を倒している向きへ。
    if (rm::Length(dir) > 0.05f) {
        if (facing == EasyFacing2D::FlipX && std::fabs(dir.x) > 0.1f) {
            rm::Vec2 scale = body.Scale();
            if ((scale.x < 0) != (dir.x < 0)) {
                scale.x = -scale.x;
                body.SetScale(scale);
            }
        } else if (facing == EasyFacing2D::Rotate) {
            body.SetWorldRotation(std::atan2(dir.y, dir.x) * rm::Math::Rad2Deg);
        }
    }
}

}  // namespace rm::easy_controls
