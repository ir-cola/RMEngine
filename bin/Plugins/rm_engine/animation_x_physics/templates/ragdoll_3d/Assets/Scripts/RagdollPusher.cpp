#include "RagdollPusher.h"

#include "RM3D.h"
#include "RMRagdoll.h"

void RagdollPusher::Tick(rm::Entity self, float dt) {
    if (!action.empty() && rm::Input::Pressed(action.c_str())) {
        still = 0;
        if (rm::Ragdoll::Active(self)) {
            rm::Ragdoll::Disable(self);
            rm::Log::Info("ラグドールの見本: 起き上がります");
        } else {
            rm::Ragdoll::Enable(self);
            // (体は次のフレームにできる: それまでの押しは取っておいて、できたときに効く)
            const rm::Vec3 back = rm::Transform3D(self).Forward() * -push;
            rm::Ragdoll::AddImpulse(self, bone, {back.x, push * 0.2f, back.z});
            rm::Log::Info("ラグドールの見本: 押しました");
        }
        return;
    }
    // 崩れて止まったら、少し待って起き上がる。
    if (getUpAfter <= 0 || !rm::Ragdoll::Active(self)) return;
    still = rm::Ragdoll::Resting(self) ? still + dt : 0;
    if (still >= getUpAfter) {
        still = 0;
        const bool up = rm::Ragdoll::FaceUp(self);  // (起き上がりのクリップがあれば、ここで選ぶ)
        rm::Ragdoll::Disable(self);
        rm::Log::Info(up ? "ラグドールの見本: 仰向けから起き上がります" : "ラグドールの見本: うつ伏せから起き上がります");
    }
}
