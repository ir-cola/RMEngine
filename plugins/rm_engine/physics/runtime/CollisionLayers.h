#pragma once
// 当たる相手を選ぶ (衝突のレイヤー。docs/NEXT_DESIGN.md 20-1): 物の「レイヤー」(ゲームの設定の「レイヤー」の名前) の組ごとに、
// 当たるか通り抜けるか。表はゲームの設定に持つ (GameSettingParts。ゲームの設定の窓の「シーン設定」のタブ)。
//
//   書くのは「当たらない組」だけ (空 = 全部当たる = 表の無かったころと同じ)。名前で持つ: 一覧を並べ替えても変わらない。
//   A と B は B と A と同じ。A と A (同じレイヤーどうし) も選べる。
//
// 番号は rm::LayerIndex と同じ (0: 既定、一覧の上から 1, 2, 3 …: game_production の LayerNumber)。表も光線の印も 32 bit なので、
// 当たりに使えるのは 0 〜 31 番 (32 番からは既定と同じに扱い、コンソールに 1 度知らせる)。
// 純粋 (Jolt を知らない)。物理ワールド (PhysicsWorld::SetLayers) がこれを Jolt の決まりにする。

#include "core/reflect/Reflect.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rm::physics {

RM_STRUCT(Label="当たらない組")
struct LayerPair {
    RM_PROPERTY(Edit, Label="レイヤー A", Tooltip="ゲームの設定の「レイヤー」の名前。空: 既定") std::string a;
    RM_PROPERTY(Edit, Label="レイヤー B", Tooltip="ゲームの設定の「レイヤー」の名前。空: 既定") std::string b;
};

RM_STRUCT(Label="当たる組み合わせ")
struct CollisionLayers {
    RM_PROPERTY(Edit, Label="当たらない組", Tooltip="この 2 つのレイヤーの物どうしは、物理で当たりません (通り抜けます)") std::vector<LayerPair> apart;
};

inline constexpr int kMaxLayers = 32;            // 既定 (0) も数える
inline constexpr uint32_t kAllLayers = ~0u;      // 光線の印: 全部のレイヤー

// この 2 つのレイヤー (名前。空: 既定) は当たらないか。
bool LayersApart(const CollisionLayers& layers, std::string_view a, std::string_view b);
// 当たる / 当たらないを決める (同じ組が 2 つにならない)。
void SetLayersApart(CollisionLayers& layers, std::string_view a, std::string_view b, bool apart);

// 物の「レイヤー」の番号 (0 〜 31)。一覧に無い名前と、32 番からは 0 (既定)。
int CollisionLayerOf(const std::vector<std::string>& names, std::string_view layer);

// 引く表: hits[a] の bit b = a と b は当たる。
struct CollisionTable {
    std::array<uint32_t, kMaxLayers> hits;
    CollisionTable() { hits.fill(kAllLayers); }
    bool Collides(int a, int b) const { return (hits[static_cast<size_t>(a)] >> b & 1u) != 0; }
    bool operator==(const CollisionTable&) const = default;
};
CollisionTable MakeCollisionTable(const std::vector<std::string>& names, const CollisionLayers& layers);

}  // namespace rm::physics
