#pragma once
// 気候 - 口 `rm_engine.climate.ground` (docs/TERRAIN.md 段階 7・CLIMATE.md): 気候の地図の点の地面の高さ。気候のタブが「気温」を
// 地面の高さで見せるときに聞く (山のどこに雪の線 0 ℃ があるか)。気候は 3D の地面を知らないので、答えるのはつなぎ
// (気候 × 3D: ゲーム制作 × 3D の口 ground に聞く)。答える者がいなければ「地面なし」(タブは基準の高さだけ)。

#include "base/Math.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"

#include <optional>
#include <span>

namespace rm::climate {

inline constexpr char kClimateGroundPoint[] = "rm_engine.climate.ground";

struct ClimateGroundInfo {
    // ワールドの点 `xz` (x, z) ごとの地面の高さ (ワールドの Y) を `out` に (同じ数)。答えの無い点は触らない。答えのある点は、
    // `out` に前から入っている物より高いときだけ書く (一番高い地面)。`registry`: 答える者がさらに聞く口。`assets`: アセットを
    // 読む方法 (null: もう読んである物だけ)。
    void (*at)(const RuntimeRegistry* registry, const game_production::Scene& scene, const game_production::AssetAccess* assets,
               std::span<const Vec2> xz, std::span<std::optional<float>> out) = nullptr;
};

// 答える者がいるか。
inline bool HasClimateGround(const RuntimeRegistry* registry) {
    if (!registry) return false;
    for (const auto& c : registry->Contributions<ClimateGroundInfo>(kClimateGroundPoint)) {
        if (c.item->at) return true;
    }
    return false;
}

// 答える者みんなに聞く: 点ごとの一番高い地面 (無い: nullopt)。`out` は `xz` と同じ数にする。
inline void ClimateGroundAt(const RuntimeRegistry* registry, const game_production::Scene& scene, const game_production::AssetAccess* assets,
                            std::span<const Vec2> xz, std::span<std::optional<float>> out) {
    for (auto& o : out) o.reset();
    if (!registry) return;
    for (const auto& c : registry->Contributions<ClimateGroundInfo>(kClimateGroundPoint)) {
        if (c.item->at) c.item->at(registry, scene, assets, xz, out);
    }
}

}  // namespace rm::climate
