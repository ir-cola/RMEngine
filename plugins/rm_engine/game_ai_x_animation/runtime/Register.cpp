#include "rm_engine/game_ai_x_animation/runtime/Register.h"

#include "rm_engine/game_ai/runtime/AiPorts.h"
#include "rm_engine/game_ai/runtime/AiWorld.h"
#include "rm_engine/game_x_animation/runtime/Animator.h"
#include "rm_engine/game_x_animation/runtime/AnimatorRun.h"
#include "rm_engine/game_x_animation/runtime/ParamFeed.h"

namespace rm::game_ai_x_animation {

namespace {

using game_production::Scene;

const game_ai::AiWorld::Agent* AgentOf(Scene& scene, int entity) {
    const game_ai::AiWorld* w = game_ai::FindAiWorld(scene);
    return w ? w->Find(entity) : nullptr;
}

}  // namespace

float StateNumber(Scene& scene, int entity) {
    const auto* a = AgentOf(scene, entity);
    return a ? static_cast<float>(a->board.state) : -1.f;
}
float Seen(Scene& scene, int entity) {
    const auto* a = AgentOf(scene, entity);
    return a && a->board.seen ? 1.f : 0.f;
}
float Aware(Scene& scene, int entity) {
    const auto* a = AgentOf(scene, entity);
    return a && a->board.aware ? 1.f : 0.f;
}
float TargetDistance(Scene& scene, int entity) {
    const auto* a = AgentOf(scene, entity);
    if (!a) return 0.f;
    const auto d = game_ai::BoardValue(a->board, a->eye.position, "distance");
    return d ? static_cast<float>(*d) : 0.f;
}
float Arrived(Scene& scene, int entity) {
    const auto* a = AgentOf(scene, entity);
    return a && a->board.arrived ? 1.f : 0.f;
}

void SendTrigger(Scene& scene, int entity, std::string_view trigger) {
    game_production::SceneEntity* e = scene.Find(entity);
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<game_x_animation::Animator>().name) : nullptr;
    if (!c || !c->Known() || trigger.empty()) return;
    auto* animator = static_cast<game_x_animation::Animator*>(c->value.Get());
    game_x_animation::SetRuleParam(game_x_animation::RunOf(*animator, entity), trigger, 1.f, true);
}

void RegisterRuntime(RuntimeRegistry& registry) {
    // AI の値 → アニメーターのパラメーター (部品「アニメーター」の「パラメーターの送り手」で選ぶ)。
    static const game_x_animation::ParamFeedInfo kFeeds[] = {
        {"rm_engine.game_ai_x_animation.state", "AI: 状態の番号 (0 から。無い: -1)", &StateNumber},
        {"rm_engine.game_ai_x_animation.seen", "AI: 見えている (1 / 0)", &Seen},
        {"rm_engine.game_ai_x_animation.aware", "AI: 気づいている (1 / 0)", &Aware},
        {"rm_engine.game_ai_x_animation.distance", "AI: 相手までの距離", &TargetDistance},
        {"rm_engine.game_ai_x_animation.arrived", "AI: 着いた (1 / 0)", &Arrived},
    };
    for (const auto& f : kFeeds) registry.Contribute(game_x_animation::kParamFeedPoint, f);
    // 攻撃の合図 → アニメーターのトリガー。
    static const game_ai::AttackSignalInfo kSignal{&SendTrigger};
    registry.Contribute(game_ai::kAttackSignalPoint, kSignal);
}

}  // namespace rm::game_ai_x_animation

RM_RUNTIME_ENTRY(rm_engine, game_ai_x_animation, rm::game_ai_x_animation::RegisterRuntime)
