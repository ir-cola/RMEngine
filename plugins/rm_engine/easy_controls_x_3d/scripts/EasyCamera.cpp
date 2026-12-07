// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 簡易操作 × 3D)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "EasyCamera.h"

#include "RM3D.h"
#include "RMPhysics.h"

#include <format>

namespace rm::easy_controls {

namespace {
const char* KindName(EasyCameraKind k) {
    return k == EasyCameraKind::FirstPerson ? "FPS" : k == EasyCameraKind::ThirdPerson ? "TPS" : "固定";
}
}  // namespace

void EasyCamera::BeginPlay(rm::Entity self) {
    rm::Entity follow = target.id != 0 ? rm::Entity(target) : self.Parent();
    following = follow.Valid() ? follow.id : 0;
    placed = false;
    rm::Transform3D me(self);
    // Play の間は親から外れる (親 - 追う物 - が回ってもカメラが一緒に揺れない)。ワールドでの場所はそのまま。
    if (kind != EasyCameraKind::Fixed && self.Parent().Valid()) self.SetParent(rm::Entity(), true);
    const rm::Vec3 r = me.WorldRotation();
    yaw = rm::Math::DeltaAngle(0.0f, r.y);
    pitch = rm::easy::ClampPitch(rm::Math::DeltaAngle(0.0f, r.x), lookUp, lookDown);
    if (kind != EasyCameraKind::Fixed && lockCursor) rm::Mouse::SetLocked(true);
    if (following != 0) {
        rm::Log::Info(std::format("簡易カメラ: {} で「{}」を追います", KindName(kind), rm::Entity(following).Name()));
    } else if (kind != EasyCameraKind::Fixed || fixedLooksAt) {
        rm::Log::Warn(std::format("簡易カメラ: 「{}」に追う物がありません (欄「追う物」で選ぶか、追う物の子にします)", self.Name()));
    }
}

void EasyCamera::EndPlay(rm::Entity) {
    if (kind != EasyCameraKind::Fixed && lockCursor) rm::Mouse::SetLocked(false);
}

void EasyCamera::Tick(rm::Entity self, float dt) {
    rm::Transform3D me(self);
    const rm::Entity follow(following);
    const bool hasTarget = following != 0 && follow.Valid();
    const rm::Vec3 base = hasTarget ? rm::Transform3D(follow).WorldPosition() + rm::Vec3{0, height, 0} : me.WorldPosition();
    if (!placed) pivot = base;
    placed = true;

    if (kind == EasyCameraKind::Fixed) {
        pivot = rm::Lerp(pivot, base, rm::easy::SmoothFactor(dt, smoothing));
        if (fixedLooksAt && hasTarget) me.LookAt(pivot);
        return;
    }

    // 見回す: マウス (閉じ込めている間。固定しないなら右ボタンを押している間) と、右スティック。
    if (lockCursor && !rm::Mouse::Locked() && rm::Mouse::Pressed(0)) rm::Mouse::SetLocked(true);  // (Esc で放した後: クリックで戻る)
    const bool mouseLook = lockCursor ? rm::Mouse::Locked() : rm::Mouse::Down(1);
    const rm::Vec2 mouse = mouseLook ? rm::Mouse::Delta() : rm::Vec2{0, 0};
    const float stickX = lookXAction.empty() ? 0.0f : rm::Input::Axis(lookXAction.c_str());
    const float stickY = lookYAction.empty() ? 0.0f : rm::Input::Axis(lookYAction.c_str());
    yaw = rm::Math::DeltaAngle(0.0f, yaw + rm::easy::LookDelta(mouse.x, stickX, sensitivity, stickSpeed, dt));
    // (ピッチは + で下を向く: マウスを上へ = 画面の y が減る = 見上げる。スティックは上が +)
    const float down = rm::easy::LookDelta(mouse.y, -stickY, sensitivity, stickSpeed, dt);
    pitch = rm::easy::ClampPitch(pitch + (invertY ? -down : down), lookUp, lookDown);
    me.SetWorldRotation({pitch, yaw, 0});

    if (kind == EasyCameraKind::FirstPerson) {
        pivot = base;  // (目は体にぴったり)
        me.SetWorldPosition(pivot);
        // 体にカメラの向きを知らせる (簡易移動はこれでカメラと同じ向きを向く。RMEasy.h の約束: 型の名前は見ない)。
        if (hasTarget) rm::Events::SendTo(follow, rm::easy::kFirstPersonEvent, yaw);
        return;
    }
    // TPS: 見る点の後ろ。壁があればその手前 (自分の追う物の体は除く)。
    pivot = rm::Lerp(pivot, base, rm::easy::SmoothFactor(dt, smoothing));
    const rm::Vec3 forward = rm::easy::Forward(yaw, pitch);
    float reach = distance;
    if (avoidWalls && distance > 0) {
        rm::Physics::RayHit hit;
        const bool blocked = rm::Physics::SphereCast(pivot, -forward, 0.2f, distance, follow, &hit);
        reach = rm::easy::PullIn(distance, blocked, hit.distance, 0.2f);
    }
    me.SetWorldPosition(pivot - forward * reach);
}

}  // namespace rm::easy_controls
