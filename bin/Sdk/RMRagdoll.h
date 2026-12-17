// RMRagdoll.h - スクリプトからラグドールを動かす (つなぎ アニメーション × 物理 が提供する。docs/RAGDOLL.md 7 章)。
//
// アニメーターのある物に部品「ラグドール」を付けておき:
//
//   #include "RMRagdoll.h"
//   rm::Ragdoll::Enable(self);                          // 崩れる (部品の「ラグドールにする」を入れる。次のフレームに体ができる)
//   rm::Ragdoll::AddImpulse(self, "Head", {0, 0, -30}); // 骨の体を押す (N·s。ワールド。空の骨: 全部の体に重さで分ける)
//   rm::Ragdoll::Disable(self, 0.5f);                   // 0.5 秒で、その時の姿勢からアニメーションへ戻る (負: 部品の秒数)
//   bool on = rm::Ragdoll::Active(self);                // 体が物理の中にある
//   rm::Ragdoll::SetPowered(self, 0.6f);                // 関節のモーターでアニメーションの姿勢を追う (0: 力を抜く)
//   if (rm::Ragdoll::Resting(self)) { ... }             // ほとんど止まった (起き上がる合図)
//   bool up = rm::Ragdoll::FaceUp(self);                // 仰向け (起き上がりのクリップを選ぶ)
//   rm::Vec3 head = rm::Ragdoll::BonePosition(self, "Head");  // 骨の体のワールドの位置
//
// 起き上がりは、Disable の後に rm::Animator(self).PlayClip("GetUp") などで流す (戻る秒数の間に、止め絵から移る)。
// つなぎ アニメーション × 物理 がない (または部品「ラグドール」の無い物) と何も起きず、false / 0 を返す。
#pragma once

#include "RM.h"
#include "RMRagdollAbi.h"

#include <string>

namespace rm {
namespace Ragdoll {

namespace detail {
inline const RmRagdollApi* Get() { return Part<RmRagdollApi>(RM_PART_RAGDOLL, RM_PART_RAGDOLL_VERSION); }
}  // namespace detail

// エンジンの部品 (Entity::Has など)。
inline constexpr const char* kComponentType = "rm::animation_x_physics::Ragdoll";

inline bool Enable(Entity entity) {
    const RmRagdollApi* t = detail::Get();
    return t && t->enable(Api()->ctx, entity.id, 1, -1.0f) != 0;
}
inline bool Disable(Entity entity, float fadeSeconds = -1.0f) {
    const RmRagdollApi* t = detail::Get();
    return t && t->enable(Api()->ctx, entity.id, 0, fadeSeconds) != 0;
}
inline bool Active(Entity entity) {
    const RmRagdollApi* t = detail::Get();
    return t && t->active(Api()->ctx, entity.id) != 0;
}
inline bool AddImpulse(Entity entity, const std::string& bone, Vec3 impulse) {
    const RmRagdollApi* t = detail::Get();
    return t && t->addImpulse(Api()->ctx, entity.id, bone.c_str(), impulse.x, impulse.y, impulse.z) != 0;
}
inline bool AddImpulse(Entity entity, Vec3 impulse) { return AddImpulse(entity, std::string(), impulse); }
inline bool SetPowered(Entity entity, float strength) {
    const RmRagdollApi* t = detail::Get();
    return t && t->setPowered(Api()->ctx, entity.id, strength) != 0;
}
inline bool Resting(Entity entity) {
    const RmRagdollApi* t = detail::Get();
    return t && t->resting(Api()->ctx, entity.id) != 0;
}
inline bool FaceUp(Entity entity) {
    const RmRagdollApi* t = detail::Get();
    return t && t->faceUp(Api()->ctx, entity.id) != 0;
}
inline Vec3 BonePosition(Entity entity, const std::string& bone) {
    const RmRagdollApi* t = detail::Get();
    float out[3] = {0, 0, 0};
    if (!t || t->bonePosition(Api()->ctx, entity.id, bone.c_str(), out) == 0) return {};
    return {out[0], out[1], out[2]};
}

}  // namespace Ragdoll
}  // namespace rm
