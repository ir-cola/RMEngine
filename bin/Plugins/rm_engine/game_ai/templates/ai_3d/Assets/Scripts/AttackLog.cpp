#include "AttackLog.h"

#include "RMAI.h"

#include <format>
#include <string>

void AttackLog::OnEvent(rm::Entity self, const rm::Event& e) {
    if (e.Is("AIAttack")) {
        ++count;
        rm::Log::Info(std::format("{}: 「{}」に攻撃の合図 ({} 回目)", self.Name(), e.entity.Name(), count));
    } else if (e.Is("AIState")) {
        rm::Log::Info(std::format("{}: 状態「{}」", self.Name(), std::string(e.text)));
    }
}
