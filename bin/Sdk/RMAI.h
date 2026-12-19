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
//   std::string s = ai.State();             // 今の状態の名前 (部品「AI」のルール .rmai の状態)
//   ai.SetState("追う");                     // ルールを待たずに移る (次の刻み)
//   rm::AI::Alert(self, t, p);              // 仲間に知らせる (部品「目と耳」の知らせる距離・チーム)
//
//   void Enemy::OnEvent(rm::Entity self, const rm::Event& e) {
//       if (e.Is("AINoticed")) { ... }       // 気づいた (e.entity = 相手・e.text = "sight" / "hearing" / "alert")
//       if (e.Is("AILost")) { ... }          // 忘れた (覚えている時間を過ぎた)
//       if (e.Is("AIState")) { ... }         // 状態が変わった (e.text = 新しい状態の名前)
//       if (e.Is("AIAttack")) { ... }        // 状態の動き「攻撃」の合図 (e.entity = 相手。ダメージ・弾はここで)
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

    // 仲間に知らせる (`self` の部品「目と耳」の「知らせる距離」の中の、同じチームの AI へ。次の刻みに届く)。`target`: 相手 (無効: 分からない)。
    static bool Alert(Entity self, Entity target, Vec3 at) {
        const RmAiApi3* a = Get3();
        const float f[3] = {at.x, at.y, at.z};
        return a && a->alert(rm::Api()->ctx, self.id, target.id, f) != 0;
    }
    static bool Alert(Entity self, Entity target, Vec2 at) { return Alert(self, target, Vec3{at.x, at.y, 0}); }

    // --- 状態 (部品「AI」のルール .rmai) ---
    // 今の状態の名前 (無い: 空)。
    std::string State() const {
        const RmAiApi2* a = Get2();
        char buf[256] = {};
        const int n = a ? a->state(rm::Api()->ctx, e_.id, buf, static_cast<int>(sizeof(buf))) : 0;
        return n > 0 ? std::string(buf) : std::string();
    }
    bool IsState(const char* name) const { return State() == name; }
    // ルールを待たずにその状態へ (次の刻み)。無い状態: false。
    bool SetState(const char* name) const {
        const RmAiApi2* a = Get2();
        return a && name && a->setState(rm::Api()->ctx, e_.id, name) != 0;
    }

private:
    static const RmAiApi* Get() {
        static const RmAiApi* api = Part<RmAiApi>(RM_PART_AI, RM_PART_AI_VERSION);  // エンジンのもの、ずっと
        return api;
    }
    static const RmAiApi2* Get2() {
        static const RmAiApi2* api = Part<RmAiApi2>(RM_PART_AI, RM_PART_AI_VERSION2);
        return api;
    }
    static const RmAiApi3* Get3() {
        static const RmAiApi3* api = Part<RmAiApi3>(RM_PART_AI, RM_PART_AI_VERSION3);
        return api;
    }
    Entity e_;
};

}  // namespace rm
