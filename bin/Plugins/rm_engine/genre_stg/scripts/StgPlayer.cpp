// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "StgPlayer.h"

#include "StgBullet.h"
#include "StgCommon.h"

#include <format>

namespace rm::stg {

void StgPlayer::BeginPlay(rm::Entity self) {
    self.SetTag("Player");
    cooldown = 0;
    invincible = 0;
    blinkTime = 0;
    shown = true;
    rm::Log::Info(std::format("STG の自機: 「{}」(パワー {})", self.Name(), power));
}

void StgPlayer::Tick(rm::Entity self, float dt) {
    // 動ける所に収める (動かすのは 簡易移動 (2D 上から)。名前の順で先に動く)。
    rm::Transform2D t(self);
    const rm::Vec2 p = ClampInside(t.WorldPosition(), areaMin, areaMax);
    t.SetWorldPosition(p);

    // 撃つ (押している間、間をあけて)。
    cooldown -= dt;
    if (!fireAction.empty() && rm::Input::Down(fireAction.c_str()) && cooldown <= 0 && !shot.Empty()) {
        cooldown = shotInterval;
        for (const Shot& s : PlayerShots(power)) {
            const rm::Entity b = SpawnAt(shot, p + rm::Vec2{s.x, 0.3f});
            if (auto* bullet = b.GetScript<StgBullet>()) bullet->velocity = FromDegrees(s.angle, shotSpeed);
        }
    }

    // 無敵の間は点滅。
    bool show = true;
    if (invincible > 0) {
        invincible -= dt;
        blinkTime += dt;
        show = invincible <= 0 || BlinkVisible(blinkTime, blinkRate);
    } else {
        blinkTime = 0;
    }
    if (body.id != 0 && show != shown) {
        rm::Entity(body).SetActive(show);
        shown = show;
    }
}

}  // namespace rm::stg
