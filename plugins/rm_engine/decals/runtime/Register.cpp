#include "rm_engine/decals/runtime/Register.h"

#include "rm_engine/decals/runtime/Decal.h"
#include "rm_engine/decals/runtime/DecalMeshes.h"
#include "rm_engine/decals/runtime/ScriptDecals.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/WorldMeshes.h"

namespace rm::decals {

namespace {

// スクリプトで貼った物の時間を進め、消えるまでの秒を過ぎた物を消す (Play の間・フレームごと)。
void RunStamps(game_production::SystemContext& ctx) {
    game_production::ForEachComponent(ctx.scene, reflect::TypeOf<Decal>().name, [&](game_production::SceneEntity&, game_production::Component& c) {
        auto* d = static_cast<Decal*>(c.value.Get());
        if (d && d->stamps) AgeStamps(*d->stamps, ctx.dt, d->life);
    });
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    // 部品「デカール」: 描き手が読む。1 つのエンティティに何枚でも (重ねて貼る)。
    static const game_production::ComponentInfo kDecal{.type = &reflect::TypeOf<Decal>, .multiple = true, .space = "3d", .folder = "3D"};
    registry.Contribute(game_production::kComponentPoint, kDecal);
    // 描き手: シーンビュー・ゲームビュー・書き出したゲームの絵ごとに 1 つ。
    static const game_x_3d::WorldMeshesInfo kMeshes{&CreateDecalMeshes};
    registry.Contribute(game_x_3d::kWorldMeshesPoint, kMeshes);
    // スクリプトで貼った物の時間。
    static const game_production::SystemInfo kStamps{"デカール", game_production::SystemPhase::Frame, 50, &RunStamps};
    registry.Contribute(game_production::kSystemPoint, kStamps);
    // スクリプト: rm::Decals (sdk/RMDecals.h)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptDecalsPart());
}

}  // namespace rm::decals

RM_RUNTIME_ENTRY(rm_engine, decals, rm::decals::RegisterRuntime)
