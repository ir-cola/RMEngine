// RMAI.h - スクリプト用のゲームの AI (プラグイン ゲームの AI が提供する。docs/GAME_AI.md)。
//
// 敵に部品「目と耳」(気づくタグ・見える距離・視界の角度・聞こえる距離・覚えている時間) を付けると、毎刻み気づくタグの物を見て、
// 音を聞いて、「黒板」(その AI の値の表) に書く。そのうえで:
//
//   #include "RMAI.h"
//   rm::AI ai(self);
//   bool seen   = ai.CanSee();              // 相手が今見えている
//   bool aware  = ai.IsAware();             // 気づいている (見失っても、覚えている時間の間)
//   rm::Entity t = ai.Target();             // 気づいた相手
//   rm::Vec3 p  = ai.LastKnownPosition();   // 相手の分かっている所 (見えている: 今 / 見失った: 最後に見た所)
//   float d     = ai.Value("距離");          // 黒板の値 (見えている・聞こえた・気づいている・距離・見失って … / 英語の名前も)
//   ai.SetValue("hp", 0.3f);                // 自分の値 (ルールの条件で使う)
//   rm::AI::MakeNoise(position, 1.0f, self); // 音 (大きさ 1 = 聞く側の聞こえる距離のまま。壁を越えて届く)
//
//   void Enemy::OnEvent(rm::Entity self, const rm::Event& e) {
//       if (e.Is("AINoticed")) { ... }       // 気づいた (e.entity = 相手・e.text = "sight" / "hearing" / "alert")
//       if (e.Is("AILost")) { ... }          // 忘れた (覚えている時間を過ぎた)
//   }
//
// 2D の物の点は (x, y, 使わない)。最初の固定の刻みの前は何も見ていない (取得は 0)。
#pragma once

#include "RM.h"
#include "RMAIAbi.h"

namespace rm {

class AI {
public:
    explicit AI(Entity e) : e_(e) {}

    bool CanSee() const {
        const RmAiApi* a = Get();
        return a && a->canSee(rm::Api()->ctx, e_.id) != 0;
    }
    bool IsAware() const {
        const RmAiApi* a = Get();
        return a && a->isAware(rm::Api()->ctx, e_.id) != 0;
    }
    Entity Target() const {
        const RmAiApi* a = Get();
        return Entity{a ? a->target(rm::Api()->ctx, e_.id) : 0};
    }
    Vec3 LastKnownPosition() const {
        const RmAiApi* a = Get();
        float f[3] = {0, 0, 0};
        if (a) a->lastKnown(rm::Api()->ctx, e_.id, f);
        return {f[0], f[1], f[2]};
    }
    // 黒板の値 (無い名前: `fallback`)。
    float Value(const char* name, float fallback = 0.0f) const {
        const RmAiApi* a = Get();
        float v = fallback;
        if (a) a->value(rm::Api()->ctx, e_.id, name, &v);
        return v;
    }
    bool SetValue(const char* name, float value) const {
        const RmAiApi* a = Get();
        return a && a->setValue(rm::Api()->ctx, e_.id, name, value) != 0;
    }

    // 音を出す (`maker`: 鳴らした物。気づくタグの物なら、聞いた AI はその物を相手にする)。
    static void MakeNoise(Vec3 at, float loudness = 1.0f, Entity maker = Entity{0}) {
        const RmAiApi* a = Get();
        const float f[3] = {at.x, at.y, at.z};
        if (a) a->makeNoise(rm::Api()->ctx, f, loudness, maker.id);
    }
    static void MakeNoise(Vec2 at, float loudness = 1.0f, Entity maker = Entity{0}) { MakeNoise(Vec3{at.x, at.y, 0}, loudness, maker); }

private:
    static const RmAiApi* Get() {
        static const RmAiApi* api = Part<RmAiApi>(RM_PART_AI, RM_PART_AI_VERSION);  // エンジンのもの、ずっと
        return api;
    }
    Entity e_;
};

}  // namespace rm
