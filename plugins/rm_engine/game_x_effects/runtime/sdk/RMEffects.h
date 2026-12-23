// RMEffects.h - スクリプト用のエフェクト (ゲーム制作 × エフェクト が提供する。docs/EFFECTS.md)。
// エフェクトはタブ「エフェクト」で作り (.rmeffect)、物に部品「エフェクト」を付けて出すか、スクリプトでその場に出す。
//
//   #include "RMEffects.h"
//   rm::Effects::Play(self);                       // 部品「エフェクト」を始めから出す
//   rm::Effects::Stop(self);                       // やめる (出た粒は寿命まで残る)
//   bool on = rm::Effects::Playing(self);
//   float t = rm::Effects::Time(self);
//   RM_PROPERTY(Edit, Label="爆発") rm::EffectRef boom;   // アセットのパネルから .rmeffect をドラッグ
//   rm::Effects::Spawn(boom, hitPoint);                    // その場に出す (終わったら消える)
//   rm::Effects::Spawn(boom, hitPoint, hitNormal);         // 上 (+Y) を当たった面の向きに
//   rm::Effects::SpawnOn(boom, self);                      // 物に付けて出す (付いていく)
//
// くり返さないエフェクトが終わったら、部品を持つ物のスクリプトの OnEvent に届く (Stop したもの・その場に出したものは届かない):
//   void OnEvent(rm::Entity self, const rm::Event& e) {
//       if (e.Is(rm::Effects::kDone)) { ... }     // e.text: エフェクトのファイルの名前 ("Explosion")
//   }
// 頼みが当たるのは、このフレームのシステムの番 (スクリプトの Tick の後)。プラグインがない・部品が無いと何も起きず false。
#pragma once

#include "RM.h"
#include "RMEffectsAbi.h"

namespace rm {
namespace Effects {

inline constexpr const char* kDone = "EffectDone";

namespace detail {
inline const RmEffectsApi* Get() {
    static const RmEffectsApi* api = Part<RmEffectsApi>(RM_PART_EFFECTS, RM_PART_EFFECTS_VERSION);  // エンジンのもの、ずっと
    return api;
}
inline bool Command(Entity e, int command) {
    const RmEffectsApi* t = Get();
    return t && t->command(Api()->ctx, e.id, command) != 0;
}
inline float Query(Entity e, int what) {
    const RmEffectsApi* t = Get();
    return t ? t->query(Api()->ctx, e.id, what) : 0.f;
}
}  // namespace detail

inline bool Play(Entity e) { return detail::Command(e, RM_EFFECTS_PLAY); }
inline bool Stop(Entity e) { return detail::Command(e, RM_EFFECTS_STOP); }
inline bool Playing(Entity e) { return detail::Query(e, RM_EFFECTS_PLAYING) != 0.f; }
inline float Time(Entity e) { return detail::Query(e, RM_EFFECTS_TIME); }
// その場に出す (`up`: エフェクトの +Y を向ける向き。0 0 0: そのまま)。作った物 (出せない: Entity() で id 0)。
inline Entity Spawn(const EffectRef& effect, Vec3 position, Vec3 up = {}) {
    const RmEffectsApi* t = detail::Get();
    return Entity(t ? t->spawn(Api()->ctx, effect.guid, position.x, position.y, position.z, up.x, up.y, up.z, 0) : 0);
}
// `parent` に付けて出す (`offset`: その物から見た位置)。
inline Entity SpawnOn(const EffectRef& effect, Entity parent, Vec3 offset = {}) {
    const RmEffectsApi* t = detail::Get();
    return Entity(t ? t->spawn(Api()->ctx, effect.guid, offset.x, offset.y, offset.z, 0, 0, 0, parent.id) : 0);
}

}  // namespace Effects
}  // namespace rm
