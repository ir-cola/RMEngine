// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 簡易操作 × 2D)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "EasyCamera2D.h"

#include "RM2D.h"
#include "RMPhysics.h"

#include <format>

namespace rm::easy_controls {

void EasyCamera2D::BeginPlay(rm::Entity self) {
    const rm::Entity follow = target.id != 0 ? rm::Entity(target) : self.Parent();
    following = kind == EasyCamera2DKind::Follow && follow.Valid() ? follow.id : 0;
    placed = false;
    lead = {0, 0};
    leadSign = {1, 0};  // (最初は右の先を見る。縦は動いてから)
    // 追う間は親から外れる (親 - 追う物 - が左右反転してもカメラが一緒に裏返らない)。ワールドでの場所はそのまま。
    if (kind == EasyCamera2DKind::Follow && self.Parent().Valid()) self.SetParent(rm::Entity(), true);
    start = rm::Transform2D(self).WorldPosition();
    startAngle = rm::Transform2D(self).WorldRotation();
    angle = 0;
    if (following != 0) {
        rm::Log::Info(std::format("簡易カメラ (2D): 「{}」を追います", rm::Entity(following).Name()));
    } else if (kind == EasyCamera2DKind::Follow) {
        rm::Log::Warn(std::format("簡易カメラ (2D): 「{}」に追う物がありません (欄「追う物」で選ぶか、追う物の子にします)", self.Name()));
    }
}

void EasyCamera2D::Tick(rm::Entity self, float dt) {
    const rm::Entity follow(following);
    if (kind == EasyCamera2DKind::Fixed || following == 0 || !follow.Valid()) return;  // (固定: 動かない)
    rm::Transform2D me(self);
    const rm::Transform2D body(follow);
    const rm::Vec2 feet = body.WorldPosition();
    // 重力の場 (2D): 追う物が 点・線・面・外へ の場にいる間は、その物の回転へ遅れて回る (ほかは 0: 今までどおり)。
    const float wantAngle = rm::Physics::GravityAt2D(feet).Curved() ? body.WorldRotation() : 0.0f;
    angle = placed ? rm::easy::TurnAngleWithin(angle, wantAngle, dt, upTime, maxUpAngle) : wantAngle;
    // ずらし・遊び・先読みはカメラの向きで (回っていなければ今までと同じ式)。
    const rm::Vec2 at = feet + rm::Rotate(offset, angle);
    if (!placed) {
        focus = at;  // (Play の始めは追う物にぴったり)
        lastTarget = at;
    }

    // 先読み: 追う物が進む向きの先を多く映す (向きが変わると lookAheadTime かけて反対へ移る)。
    const rm::Vec2 moved = rm::Rotate(at - lastTarget, -angle);
    lastTarget = at;
    leadSign.x = rm::easy::LeadSign(leadSign.x, moved.x, dt, 0.5f);
    leadSign.y = rm::easy::LeadSign(leadSign.y, moved.y, dt, 0.5f);
    const rm::Vec2 wantLead{leadSign.x * lookAhead.x, leadSign.y * lookAhead.y};
    lead = placed ? rm::Lerp(lead, wantLead, rm::easy::SmoothFactor(dt, lookAheadTime)) : wantLead;

    // 遊びの外へ出た分だけ寄せ、なめらかに追う。追わない軸は Play の始めのまま。
    focus = focus + rm::Rotate(rm::easy::FollowDeadZone({0, 0}, rm::Rotate(at - focus, -angle), deadZone), angle);
    const rm::Vec2 goal = focus + rm::Rotate(lead, angle);
    center = placed ? rm::Lerp(center, goal, rm::easy::SmoothFactor(dt, smoothing)) : goal;
    if (!followX) center.x = start.x;
    if (!followY) center.y = start.y;

    // 動ける範囲: 画面の端が四角の外を映さない (見える範囲はカメラ (2D) の見える大きさと、今のゲーム画面の形から)。
    if (useBounds) {
        const rm::Camera2D view(self);
        if (view.Valid()) center = rm::easy::ConfineCenter(center, view.HalfExtent(), boundsMin, boundsMax);
    }
    me.SetWorldPosition(center);
    if (angle != 0 || me.WorldRotation() != startAngle) me.SetWorldRotation(startAngle + angle);
    placed = true;
}

}  // namespace rm::easy_controls
