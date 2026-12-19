#pragma once
// ゲーム制作 × 3D - 口 `rm_engine.game_x_3d.ground` (ランタイム): 「この (x, z) の地面の高さと向き」(docs/TERRAIN.md 3 章・5-6)。
// 答える者 (今は ゲーム制作 × 地形: 地形の区画の三角形) がいなければ「地面なし」。聞く側 (天候 × 気候: 濡れと積雪の地図の
// マスの気温を地面の高さで) は答える者を知らない。
//
//   // つなぎの runtime/Register.cpp で:
//   static const game_x_3d::GroundInfo kGround{&MyGroundAt};
//   registry.Contribute(game_x_3d::kGroundPoint, kGround);
//
// 点はまとめて聞く (濡れの地図は 1 フレームに 64 x 64 点): 答える者はシーンの中の自分の物を 1 回だけ集めてから、点ごとに
// 答える。いくつも答える者がいる・答える物が重なる (地形を 2 つ重ねた) ときは、**一番高い地面**にする。

#include "base/Math.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"

#include <cstdint>
#include <optional>
#include <span>

namespace rm::game_x_3d {

inline constexpr char kGroundPoint[] = "rm_engine.game_x_3d.ground";

struct GroundHere {
    float height = 0;      // ワールドの Y (m)
    Vec3 normal{0, 1, 0};  // 面の上向き (長さ 1)
};

struct GroundInfo {
    // ワールドの点 `xz` (x, z) ごとの地面を `out` に (同じ数)。答えの無い点は触らない。答えのある点は、`out` に前から入って
    // いる物より高いときだけ書く (一番高い地面)。`assets`: アセットを読む方法 (null: もう読んである物だけ)。
    void (*at)(const game_production::Scene& scene, const game_production::AssetAccess* assets, std::span<const Vec2> xz,
               std::span<std::optional<GroundHere>> out) = nullptr;
    // 答えの印: 同じ印のあいだは、同じ点に同じ答えを返す (地形を読んだ・変えた・動かしたら変わる)。聞く側は印が同じなら前の
    // 答えを使い回す (天候 × 気候: 64 x 64 点を毎フレーム聞かない - docs/FIX_LIST.md 1-b の 7)。null: 印を出さない (毎回聞く)。
    uint64_t (*stamp)(const game_production::Scene& scene, const game_production::AssetAccess* assets) = nullptr;
};

// 答える者がいるか (いなければ、聞く側は今までどおり: 天候 × 気候はカメラの高さ)。
bool HasGround(const RuntimeRegistry* registry);
// 答える者みんなに聞く: 点ごとの一番高い地面 (無い: nullopt)。`out` は `xz` と同じ数にする。
void GroundAt(const RuntimeRegistry* registry, const game_production::Scene& scene, const game_production::AssetAccess* assets,
              std::span<const Vec2> xz, std::span<std::optional<GroundHere>> out);
// 答える者みんなの印をまとめた物 (どれかが変われば変わる)。印を出さない答える者がいる・答える者がいない: nullopt (使い回さない)。
std::optional<uint64_t> GroundStamp(const RuntimeRegistry* registry, const game_production::Scene& scene, const game_production::AssetAccess* assets);
// 1 点だけ。
std::optional<GroundHere> GroundAt(const RuntimeRegistry* registry, const game_production::Scene& scene, const game_production::AssetAccess* assets,
                                   float x, float z);

}  // namespace rm::game_x_3d
