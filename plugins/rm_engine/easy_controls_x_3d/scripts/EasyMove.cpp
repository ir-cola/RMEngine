// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 簡易操作 × 3D)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "EasyMove.h"

#include "RM3D.h"
#include "RMPhysics.h"

#include <algorithm>
#include <format>

namespace rm::easy_controls {

void EasyMove::BeginPlay(rm::Entity) {
    velocity = {};
    jump = {};
    firstPersonLink = {};
    grounded = false;
    speed = 0;
    toldNoCharacter = false;
    toldGround = false;
}

void EasyMove::OnEvent(rm::Entity, const rm::Event& e) {
    rm::easy::HearFirstPerson(firstPersonLink, e.name, e.number, e.sender.id);
}

void EasyMove::Tick(rm::Entity self, float dt) {
    // 入力 (止めている間は何も押していないのと同じ: 止まり、重力と動く床はそのまま)。
    float inX = 0, inY = 0;
    bool run = false, pressed = false;
    if (enabled) {
        if (!moveXAction.empty()) inX = rm::Input::Axis(moveXAction.c_str());
        if (!moveYAction.empty()) inY = rm::Input::Axis(moveYAction.c_str());
        run = !runAction.empty() && rm::Input::Down(runAction.c_str());
        pressed = !jumpAction.empty() && rm::Input::Pressed(jumpAction.c_str());
    }

    // 前の向き: 今のゲームのカメラ (水平だけ)。一人称のカメラが自分を追っている (イベントで知らせてきた: RMEasy.h の
    // 約束。簡易カメラでも、写して名前を変えたものでも) なら、体はその向きを向く。
    float cameraYaw = 0;
    const rm::Entity camera = rm::Game::Camera();
    if (camera.Valid() && cameraRelative) cameraYaw = rm::Transform3D(camera).WorldRotation().y;
    float firstPersonYaw = 0;
    const bool firstPerson = rm::easy::TakeFirstPerson(firstPersonLink, camera.Valid() ? camera.id : 0, &firstPersonYaw);
    if (firstPerson) cameraYaw = firstPersonYaw;
    const rm::Vec2 dir = rm::easy::CameraRelative(inX, inY, cameraRelative ? cameraYaw : 0.0f);

    // 歩く・走る (速さは物理のキャラクターに渡すだけ。位置は書かない)。
    grounded = rm::Character::Grounded(self);
    const float top = run ? runSpeed : walkSpeed;
    velocity = rm::easy::Accelerate(velocity, dir * top, std::max(walkSpeed, runSpeed), accelTime, decelTime, grounded ? 1.0f : airControl, dt);
    rm::Vec3 move{velocity.x, 0, velocity.y};
    if (!ridePlatforms && grounded) {
        const rm::Vec3 floor = rm::Character::GroundVelocity(self);  // (キャラクターは足元の動きを足す: その分を引く)
        move.x -= floor.x;
        move.z -= floor.z;
    }
    if (!rm::Character::Move(self, move)) {
        // (入力で動かさない間は言わない: 乗り物に乗っている間は、乗り物がキャラクターを預かっている)
        if (!toldNoCharacter && enabled) {
            rm::Log::Warn(std::format("簡易移動: 「{}」に部品「キャラクター」(物理) がありません。付けると動きます", self.Name()));
            toldNoCharacter = true;
        }
        speed = 0;
        return;
    }
    speed = rm::Length(velocity);
    if (grounded && !toldGround) {
        rm::Log::Info(std::format("簡易移動: 「{}」が地面に立ちました", self.Name()));
        toldGround = true;
    }

    // ジャンプ (高さから速さを出す。地面にいなくても跳ばせる: コヨーテタイム・空中ジャンプ)。
    const rm::easy::JumpRules rules{coyoteTime, jumpBuffer, airJumps};
    if (rm::easy::StepJump(jump, rules, grounded, pressed && jumpHeight > 0, dt) != rm::easy::JumpKind::None) {
        rm::Character::Launch(self, rm::easy::JumpSpeed(jumpHeight, rm::Length(rm::Character::Gravity(self))));
    }

    // 向き: FPS はカメラと同じ向き、ほかは進む向きへ回る。
    rm::Transform3D body(self);
    rm::Vec3 r = body.Rotation();
    if (firstPerson) {
        r.y = cameraYaw;
        body.SetRotation(r);
    } else if (turnSpeed > 0 && rm::Length(dir) > 0.05f) {
        r.y = rm::Math::MoveTowardsAngle(r.y, rm::easy::YawOf(dir.x, dir.y), turnSpeed * dt);
        body.SetRotation(r);
    }
}

}  // namespace rm::easy_controls
