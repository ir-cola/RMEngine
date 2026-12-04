#pragma once
// 地形 - 書き出したゲーム用に「焼いた」地形 (docs/TERRAIN.md 7)。.rmterrain の JSON (base64) をやめて、キー付きの
// チャンクのバイナリ (base/ByteChunks.h。3D 空間の .rmmesh と同じ作り) にする。区画のメッシュはゲームが読むときに
// 作る (エディターと同じ ChunkMesh)。純粋 - tests/TestTerrain.cpp でテストする (往復・知らないチャンクを飛ばす)。
//
//   "RMTERR\0\0"  format u32                                    その後にチャンク
//   TERR  見出し: cell (float)、chunksX、chunksZ (u32)、low、high (float)、層の数 u32、層ごとに
//         id (i32)・name・マテリアルのアセット ID・tile (float)・area (形式 2 から)・triplanar (u32。形式 3 から)
//   HGHT  区画の数 u32、区画ごとに x、z、width、depth (u32) と width x depth 個の 16 ビットの高さ (z の小さい行から)
//   HOLE  (穴のある区画だけ。段階 2) 区画の数 u32、区画ごとに x、z (u32) と穴の点のランレングスの文字 (.rmterrain の
//         holes と同じ)。HGHT の後
//   SPLT  (塗った区画だけ。段階 4) 区画の数 u32、区画ごとに x、z、層の数 (u32)、層の番号 (i32 ずつ) と重みのバイト列
//         (Str: 点ごとに層の数だけ。.rmterrain の weights と同じ並び)。HGHT の後
//   FOLK  (草木の種類のある地形だけ。段階 6) 種類の数 u32、種類ごとに id (i32)・.rmfoliage のアセット ID
//   DENS  (草木の濃さを塗った区画だけ) 区画の数 u32、区画ごとに x、z、種類の数 (u32)、種類の番号 (i32 ずつ) と濃さのバイト列
//         (Str: 点ごとに種類の数だけ。.rmterrain の density と同じ並び)。HGHT の後
//   PLNT  (1 本ずつの草木のある区画だけ) 区画の数 u32、区画ごとに x、z、本数 (u32)、1 本ずつ id (i32)・x・z・yaw・scale
//         (float)。HGHT の後
// 前の版のゲームは FOLK・DENS・PLNT を知らないタグとして飛ばす (草木なしで描く)。

#include "rm_engine/terrain/runtime/TerrainData.h"

#include <optional>
#include <string>
#include <string_view>

namespace rm::terrain {

inline constexpr uint32_t kBakedTerrainFormat = 3;  // 2: 層のエリアの名前 (段階 4)。3: 崖で伸ばさない (段階 9)

std::string WriteBakedTerrain(const TerrainData& data);
// 焼いた地形の始まり ("RMTERR\0\0") があるか。
bool IsBakedTerrain(std::string_view bytes);
// 焼いた地形 -> 解いた地形。焼いた地形でない・新しい形式・壊れている・区画が合わない: nullopt と *error (日本語)。
std::optional<TerrainData> ReadBakedTerrain(std::string_view bytes, std::string* error);

}  // namespace rm::terrain
