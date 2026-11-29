#pragma once
// ナビゲーション - 自動のつなぎの線: 焼いたナビメッシュの外の縁から、飛び降りる段差と跳び越えるすき間を見つける
// (docs/NAVIGATION.md 17-3)。純粋。tests/TestNavigation.cpp。
//
//   飛び降り  縁の外の少し先で、下 (登れる段差より下・`maxDrop` まで) に歩ける面がある → 上から下への一方通行
//   すき間    縁の外の `maxGap` までに、ほぼ同じ高さの歩ける面があり、まっすぐは歩けない → 両方向
//
// 線の id は最上位のビットが 1 (エンティティの id と重ならない)。飛び降りは 2 番目のビットも 1。

#include "rm_engine/navigation/runtime/NavTypes.h"
#include "rm_engine/navigation/runtime/Query.h"

#include <cstdint>
#include <vector>

namespace rm::navigation {

inline constexpr uint32_t kAutoLinkBit = 0x80000000u;
inline constexpr uint32_t kAutoDropBit = 0x40000000u;

std::vector<NavLinkInput> FindAutoLinks(const NavMesh& mesh, const NavAgent& agent, float maxDrop, float maxGap);

}  // namespace rm::navigation
