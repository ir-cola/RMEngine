#pragma once
// ゲーム制作 × 地形 - シーンに置いた地形 (有効な部品「地形」) と、その地面の高さと向き (docs/TERRAIN.md 5-6・8 章)。
// 口 `rm_engine.game_x_3d.ground` の答え (AnswerGround)・スクリプトの RMTerrain.h (ScriptTerrain.cpp)・地形 × 物理の高さの
// 格子 (terrain_x_physics) が、ここの同じ集め方で地形を見る (描く TerrainDraw と同じ置き場 Terrains() の地形)。
//
//   置く場所   エンティティのワールドの位置 = 地形の角 (点 0, 0)。回転と大きさは使わない (TerrainRenderer.h)
//   地面       地形の三角形 (描く三角形と同じ分け方: terrain::HeightAt / NormalAt)。地形の外・穴: 無い
//   重なり     いくつもの地形が同じ (x, z) に答えるときは、一番高い地面 (口 ground の決まりと同じ)
//   層         その一番高い地面の地形の、(x, z) の層の重み (terrain::LayerWeightsAt: 描く絵と同じ混ぜ方)
//   変える     スクリプトの rm::Terrain::Raise など (段階 10。ShapeTerrainAt): その所の地面が一番高い地形 (地面が無い - 穴 -
//              なら、筆がかかる最初の地形) を筆の式で。Play の間だけ (置き場が変える前を覚え、Play を止めると戻す)。
//              変えた区画は置き場の editedAt に印を付ける (ゲームの中のナビが、そこだけを焼き直す)
// 置き場はエディターのビューが読んだ物をそのまま使う (読み直さない: recheck = false)。まだ無ければ `read` で読む。
// UI のスレッドだけ (置き場と同じ)。

#include "base/Math.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/Ground.h"
#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/terrain/runtime/Brush.h"

#include <array>
#include <string_view>
#include <optional>
#include <span>
#include <vector>

namespace rm::game_x_terrain {

struct PlacedTerrain {
    int entity = 0;
    Vec3 origin{0, 0, 0};                // 地形の角 (点 0, 0) のワールドの場所
    const StoredTerrain* stored = nullptr;  // 置き場の地形 (次に置き場を使うまで)
};

// アセットを読む方法 -> 置き場の読み方 (書き出したゲーム: .rmpak のバイト列。エディターの Play: ファイル)。読めない
// (null): 空の読み方。
TerrainStore::Reader ReaderOf(const game_production::AssetAccess* assets);
// シーンの有効な部品「地形」(Transform のある物) と、その地形。読めない地形は入れない。`read` が空: 置き場に読んである物だけ。
std::vector<PlacedTerrain> PlacedTerrains(const game_production::Scene& scene, const TerrainStore::Reader& read);
// ワールドの (x, z) の地面 (一番高い物)。どれにも無い: nullopt。
std::optional<game_x_3d::GroundHere> TerrainGroundAt(std::span<const PlacedTerrain> terrains, float x, float z);
// ワールドの (x, z) の地面 (一番高い物) の地形と、その所の層の重み (層の場所ごと 0..1)。どれにも無い: nullopt。
struct LayersHere {
    const terrain::TerrainData* data = nullptr;
    std::array<float, terrain::kMaxLayers> weights{};
    // 一番濃い層 (同じなら場所の小さい方)。層が無い: null。
    const terrain::TerrainLayer* Dominant() const;
    // 名前 `name` の層の濃さ (同じ名前の層がいくつもあれば足す)。無い: 0。
    float Weight(std::string_view name) const;
};
std::optional<LayersHere> TerrainLayersAt(std::span<const PlacedTerrain> terrains, float x, float z);
// 口 ground の答え (GroundInfo::at)。
void AnswerGround(const game_production::Scene& scene, const game_production::AssetAccess* assets, std::span<const Vec2> xz,
                  std::span<std::optional<game_x_3d::GroundHere>> out);
// 口 ground の答えの印 (GroundInfo::stamp): 置いてある地形 (エンティティ・角の場所)・読んだ番号 (loads は置き場で 1 つずつ増える)・
// 区画の写し (変えると差し替わる)。
uint64_t GroundAnswerStamp(const game_production::Scene& scene, const game_production::AssetAccess* assets);

// スクリプトが地形を変える (上の「変える」)。`at`: ワールドの点 (x と z)、`radius`: m、`amount`: terrain::ShapeTerrain と同じ
// (上げる / 下げる: m、ならす / 平ら: 強さ)、`height`: 平らにする高さ (ワールドの Y)。何か変わった: true。
bool ShapeTerrainAt(const game_production::Scene& scene, const TerrainStore::Reader& read, terrain::BrushTool tool, Vec3 at, float radius, float amount,
                    float height, bool invert);

}  // namespace rm::game_x_terrain
