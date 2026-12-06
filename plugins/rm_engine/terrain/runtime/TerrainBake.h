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
//   OVRV  (区画を別に焼いた地形だけ。段階 10) 粗い高さ (TerrainOverview): 幅・奥行き (u32) と 16 ビットの高さ
//   PART  (同じ) 区画は別のファイル (WriteBakedChunk: "RMTCHNK\0" format u32 と PackChunk のチャンク)。HGHT などは無い
// 前の版のゲームは FOLK・DENS・PLNT を知らないタグとして飛ばす (草木なしで描く)。
// 区画を別に焼くのは大きい地形だけ (StreamWhenBaked: 1 辺 2048 マスの 32 x 32 区画より多い)。ゲームは粗い高さで始め、
// カメラに近い区画から順に読む (ゲーム制作 × 地形の TerrainStore::Stream)。

#include "rm_engine/terrain/runtime/TerrainData.h"

#include <optional>
#include <string>
#include <string_view>

namespace rm::terrain {

inline constexpr uint32_t kBakedTerrainFormat = 4;  // 2: 層のエリアの名前 (段階 4)。3: 崖で伸ばさない (段階 9)。4: 区画を別に (段階 10)
inline constexpr int kStreamChunks = 32 * 32;       // これより区画の多い地形は区画を別に焼く

// 区画を別に焼く大きさか。
bool StreamWhenBaked(const TerrainSize& size);
std::string WriteBakedTerrain(const TerrainData& data);
// 区画を別に焼く地形の見出し (TERR・FOLK・OVRV・PART)。
std::string WriteBakedTerrainHeader(const TerrainData& data);
// 区画 1 つ (区画を別に焼く地形)。
std::string WriteBakedChunk(const TerrainData& data, const TerrainChunk& chunk);
// その逆。焼いた区画でない・新しい形式・大きさが合わない: null。版は新しい番号。
std::shared_ptr<TerrainChunk> ReadBakedChunk(std::string_view bytes, const TerrainSize& size, int cx, int cz);
// 焼いた地形の始まり ("RMTERR\0\0") があるか。
bool IsBakedTerrain(std::string_view bytes);
// 焼いた地形 -> 解いた地形。焼いた地形でない・新しい形式・壊れている・区画が合わない: nullopt と *error (日本語)。
// 区画を別に焼いた見出し: 区画は粗い高さの代わりの物で、*parts = true (区画は ReadBakedChunk で読んで差し替える)。
std::optional<TerrainData> ReadBakedTerrain(std::string_view bytes, std::string* error, bool* parts = nullptr);

}  // namespace rm::terrain
