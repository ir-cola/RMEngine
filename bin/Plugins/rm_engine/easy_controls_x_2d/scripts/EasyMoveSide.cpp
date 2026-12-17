// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 簡易操作 × 2D)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "EasyMoveSide.h"

#include "RM2D.h"
#include "RMPhysics.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace rm::easy_controls {

namespace {

// 空中で触れている壁 (+1: 右、-1: 左、0: なし)。体の真ん中と、足元から 1/4 の高さから、横 (上 `up` の右と左) へ光線を
// 飛ばす (自分の体は除く)。半径より少し先までに、立った面 (法線がほぼ横) があれば壁。
int FindWall(rm::Entity self, rm::Vec2 up, rm::Vec2 right) {
    const rm::Vec2 size = rm::Character::Size(self);  // (x = 半径、y = 高さ)
    if (size.x <= 0) return 0;
    const rm::Vec2 feet = rm::Transform2D(self).WorldPosition();
    const float reach = size.x + 0.08f;
    for (const int side : {1, -1}) {
        for (const float at : {0.5f, 0.25f}) {
            rm::Physics::RayHit hit;
            const rm::Vec2 from = feet + up * (size.y * at), dir = right * static_cast<float>(side);
            if (rm::Physics::RaycastIgnoring({from.x, from.y, 0}, {dir.x, dir.y, 0}, reach, self, &hit) &&
                std::fabs(hit.normal.x * right.x + hit.normal.y * right.y) > 0.7f) {
                return side;
            }
        }
    }
    return 0;
}

}  // namespace

void EasyMoveSide::BeginPlay(rm::Entity self) {
    velocityX = 0;
    jump = {};
    rising = false;
    lockTime = 0;
    grounded = false;
    speed = 0;
    wall = 0;
    toldNoCharacter = false;
    toldGround = false;
    facing = rm::Transform2D(self).Scale().x < 0 ? -1 : 1;
}

void EasyMoveSide::Tick(rm::Entity self, float dt) {
    // 入力 (止めている間は何も押していないのと同じ: 止まり、重力と動く床はそのまま)。
    float inX = 0, inY = 0;
    bool run = false, pressed = false, held = false;
    if (enabled) {
        if (!moveXAction.empty()) inX = rm::Input::Axis(moveXAction.c_str());
        if (!moveYAction.empty()) inY = rm::Input::Axis(moveYAction.c_str());
        run = !runAction.empty() && rm::Input::Down(runAction.c_str());
        if (!jumpAction.empty()) {
            pressed = rm::Input::Pressed(jumpAction.c_str());
            held = rm::Input::Down(jumpAction.c_str());
        }
    }
    grounded = rm::Character::Grounded(self);
    lockTime = std::max(lockTime - dt, 0.0f);
    // 上と右 (重力の場の中では重力の反対へ回る。場の無いシーンは (0, 1) と (1, 0) で今までどおり)。歩きの x は物理が右へ運ぶ。
    const rm::Vec3 up3 = rm::Character::Up(self);
    const rm::Vec2 up = rm::Normalize(rm::Vec2{up3.x, up3.y}), right{up.y, -up.x};

    // 下 + ジャンプ: すり抜け床を降りる (そのジャンプでは跳ばない)。
    if (dropThrough && grounded && pressed && inY < -0.5f && rm::Physics::DropThrough(self)) pressed = false;

    // 歩く・走る (速さは物理のキャラクターに渡すだけ。位置は書かない)。壁ジャンプの直後は操作が効かない。
    const float top = run ? runSpeed : walkSpeed;
    const float control = lockTime > 0 ? 0.0f : grounded ? 1.0f : airControl;
    velocityX = rm::easy::Accelerate(rm::Vec2{velocityX, 0}, rm::Vec2{inX * top, 0}, std::max(walkSpeed, runSpeed), accelTime, decelTime, control, dt).x;
    auto walk = [&] {
        float x = velocityX;
        if (!ridePlatforms && grounded) {  // (キャラクターは足元の動きを足す: その分を引く)
            const rm::Vec3 ground = rm::Character::GroundVelocity(self);
            x -= ground.x * right.x + ground.y * right.y;
        }
        return rm::Character::Move(self, {x, 0, 0});
    };
    if (!walk()) {
        if (!toldNoCharacter) rm::Log::Warn(std::format("簡易移動 (2D 横から): 「{}」に部品「キャラクター」(物理) がありません。付けると動きます", self.Name()));
        toldNoCharacter = true;
        speed = 0;
        return;
    }
    speed = std::fabs(velocityX);
    if (grounded && !toldGround) {
        rm::Log::Info(std::format("簡易移動 (2D 横から): 「{}」が地面に立ちました", self.Name()));
        toldGround = true;
    }

    // ジャンプ (高さから速さを出す)。空中で壁に触れていれば壁ジャンプ (地面のジャンプが効く間は地面の方)。
    wall = wallJump && !grounded ? FindWall(self, up, right) : 0;
    const float gravity = rm::Length(rm::Character::Gravity(self));
    const rm::Vec3 velocity = rm::Physics::Velocity(self);
    const float rise = velocity.x * up.x + velocity.y * up.y;  // (上の向きの速さ)
    const rm::easy::JumpRules rules{coyoteTime, jumpBuffer, airJumps};
    const bool wallJumpNow = wall != 0 && pressed && jumpHeight > 0 && jump.sinceGround + dt > rules.coyoteTime;
    bool jumped = false;
    if (rm::easy::StepJump(jump, rules, grounded, pressed && !wallJumpNow && jumpHeight > 0, dt) != rm::easy::JumpKind::None) {
        rm::Character::Launch(self, rm::easy::JumpSpeed(jumpHeight, gravity));
        jumped = true;
    } else if (wallJumpNow) {
        rm::Character::Launch(self, rm::easy::JumpSpeed(jumpHeight, gravity));
        velocityX = static_cast<float>(-wall) * wallJumpPush;
        lockTime = wallJumpLock;
        jump.lock = rules.groundLock;  // (跳んだ直後: 下の「上り終わった」をまだ見ない)
        walk();
        jumped = true;
    }

    // 押す長さで高さ: 上っている途中で離したら、そこから「早く離したときの高さ」だけ上る速さに落とす。
    // (跳んだ直後のフレームは、物理がまだ跳ばせていない: 上の速さが + になってから見る)
    if (jumped) {
        rising = true;
    } else if (rising) {
        if (!held && rise > 0) {
            if (variableJump) {
                const float cut = rm::easy::CutJump(rise, minJumpHeight, gravity);
                if (cut < rise) rm::Character::SetVerticalSpeed(self, cut);
            }
            rising = false;
        } else if (jump.lock <= 0 && rise <= 0) {
            rising = false;
        }
    }

    // 壁で滑り落ちる: 空中で壁に向けて押している間は、ゆっくり落ちる。
    if (!jumped && wall != 0 && inX * static_cast<float>(wall) > 0.1f) {
        const float limited = rm::easy::LimitFall(rise, wallSlideSpeed);
        if (limited != rise) rm::Character::SetVerticalSpeed(self, limited);
    }

    // 向き: 進む向きへ、大きさ X の符号を変える (絵も子も一緒に裏返る)。
    if (faceMove) {
        facing = rm::easy::FacingOf(facing, lockTime > 0 ? 0.0f : inX, velocityX);
        rm::Transform2D body(self);
        rm::Vec2 scale = body.Scale();
        if ((scale.x < 0) != (facing < 0)) {
            scale.x = -scale.x;
            body.SetScale(scale);
        }
    }
}

}  // namespace rm::easy_controls
