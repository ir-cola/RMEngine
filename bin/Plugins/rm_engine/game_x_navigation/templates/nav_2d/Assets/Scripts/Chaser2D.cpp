#include "Chaser2D.h"

#include "RM2D.h"
#include "RMNav.h"

#include <format>
#include <vector>

void Chaser2D::Tick(rm::Entity self, float dt) {
    const rm::Entity player = rm::FindWithTag("Player");
    if (!player.Valid()) return;
    const rm::Vec2 target = rm::Transform2D(player).WorldPosition();
    // 一度だけ、プレイヤーまでの道をコンソールに (ナビメッシュは最初の固定の刻みで読むので、それより後)。
    if (!told) {
        std::vector<rm::Vec2> path;
        if (rm::Nav2D::FindPath(rm::Transform2D(self).WorldPosition(), target, path)) {
            rm::Log::Info(std::format("敵: プレイヤーまでの道が見つかりました (角 {} 個)", path.size() > 2 ? path.size() - 2 : 0));
            told = true;
        }
    }
    timer -= dt;
    if (timer > 0) return;
    timer = interval;
    rm::NavAgent(self).SetDestination(target);
}

void Chaser2D::OnEvent(rm::Entity self, const rm::Event& e) {
    (void)self;
    if (e.Is("NavArrived")) rm::Log::Info("敵: プレイヤーに追いつきました");
}
