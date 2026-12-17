#include "JointBreakLog.h"

#include "RMPhysics.h"

#include <format>
#include <string>

void JointBreakLog::OnEvent(rm::Entity self, const rm::Event& e) {
    if (!e.Is("OnJointBreak")) return;
    // e.number: 関節の番号 (その関節を持つ物の何番目か)、e.entity: 相手 (世界なら無効)、e.text: "self" / "other"。
    const std::string other = e.entity.Valid() ? e.entity.Name() : std::string("世界");
    if (e.text == "self") {
        rm::Log::Info(std::format("関節の見本: 「{}」の関節 (番号 {}) が壊れました (相手: 「{}」)", self.Name(), e.number, other));
    } else {
        rm::Log::Info(std::format("関節の見本: 「{}」とつないでいた「{}」の関節が壊れました", self.Name(), other));
    }
}
