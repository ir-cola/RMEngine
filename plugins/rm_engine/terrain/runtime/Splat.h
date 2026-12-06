#pragma once
// 地形 - 層の塗り分け (docs/TERRAIN.md 5 の Splat・5-1 の「塗る」・5-4 の混ぜ方の絵・5-5 のマスの材質)。純粋 (ファイルも
// GPU も使わない)。tests/TestTerrain.cpp でテストする。
//
//   重み       点ごと・層ごとに 8 ビット (0..255)。1 つの点の重みの合計はいつも 255 (kFullWeight)
//   区画       塗った層だけを持つ (TerrainChunk::layers の番号と weights)。塗っていない区画 (layers が空) は全部
//              1 つ目の層 (TerrainData::layers の先頭) が 255。知らない番号 (消えた層) の重みは 1 つ目の層のものとして読む
//   層の場所   描く・物理・スクリプトは「層の場所」(TerrainData::layers の中の番号 0..7) で数える。ファイルと区画は層の
//              番号 (id) で持つ: 並べ替えても消しても、ほかの層の塗りは変わらない
//   塗る       選んだ層の重みを 量 (0..1) x 255 だけ増やし、ほかの層を今の重みの割合で減らす (AddWeight。合計は 255 の
//              まま。端数は余りの大きい順に 1 ずつ)。負の量は減らし、減らした分はほかの層へ (ほかが全部 0 なら 1 つ目の層へ)
//   GPU の形   RGBA 8 ビットの絵 2 枚 (1 枚目の rgba = 層の場所 0..3、2 枚目 = 4..7)。地形全体で 1 組 (点ごとに 1 テクセル:
//              PointsX x PointsZ)。区画ごとに、その区画が持つ点の四角だけを作れる (PackChunkWeights: 筆で変わった区画だけ
//              GPU に書き直すため)
//   マスの層   マス (点 (x, z) - (x + 1, z + 1)) の一番濃い層 = 4 隅の重みの和が一番大きい層 (同じなら場所の小さい方)。物理の
//              マスの材質 (当たった所の層: 足音) とスクリプトの LayerAt
//   (x, z) の重み  4 隅の点の重みを線形に混ぜたもの (GPU の絵の読み方 - 線形のフィルタ - と同じ)

#include "rm_engine/terrain/runtime/TerrainData.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace rm::terrain {

inline constexpr int kFullWeight = 255;

// 1 つの点の重み (層の場所 0..7 ごと)。
using PointWeights = std::array<uint8_t, kMaxLayers>;

// 重み `w` (合計 255) の `k` 番に `amount` (-1..1) x 255 を丸めた分を足し、ほかを今の重みの割合で減らす / 増やす (合計は
// 255 のまま)。減らした分を受けるほかの層が全部 0: `fallback` 番へ (既定: 0 番。k が 0 なら 1 番)。何も変わらない: false。
bool AddWeight(std::span<uint8_t> w, size_t k, float amount, size_t fallback = static_cast<size_t>(-1));
// 合計を 255 にそろえる (割合のまま。全部 0: 0 番が 255)。
void NormalizeWeights(std::span<uint8_t> w);

// 区画の中の層の番号 `id` の場所 (layers の中。無い: -1)。
int ChunkLayerSlot(const TerrainChunk& c, int id);
// 区画に層 `id` を持たせる (塗っていない区画は先に 1 つ目の層 `firstId` を 255 で持たせる。足した層の重みは 0)。その場所。
int EnsureChunkLayer(TerrainChunk& c, int id, int firstId);
// 区画の重みを決まった形に: 合計を 255 にそろえ、どの点でも 0 の層を外し、`firstId` だけが残って全部 255 なら塗っていない
// 区画 (layers・weights が空) にする。
void TidyWeights(TerrainChunk& c, int firstId);

// 点 (px, pz) の重み (層の場所ごと。地形の外の点は一番近い端の点)。
PointWeights WeightsAt(const TerrainData& t, int px, int pz);
// 区画の点 `k` (heights の並び) の重み (層の場所ごと)。`slots`: 区画の層ごとの場所 (ChunkSlots)。
PointWeights ChunkPointWeights(const TerrainChunk& c, std::span<const int> slots, size_t k);
// 区画の層ごとの「層の場所」(知らない番号: 0)。
std::vector<int> ChunkSlots(const TerrainData& t, const TerrainChunk& c);

// GPU の形 (RGBA 8 ビット 2 枚): 区画 `chunk` (TerrainData::chunks の番号) が持つ点の四角 (ChunkPointRect) の重み。
// first / second は width x depth x 4 バイト (行ごと。z の小さい行から)。
struct PointRect {
    int x = 0, z = 0, width = 0, depth = 0;
};
PointRect ChunkPointRect(const TerrainData& t, int chunk);
void PackChunkWeights(const TerrainData& t, int chunk, std::vector<uint8_t>& first, std::vector<uint8_t>& second);
// 地形全体 (PointsX x PointsZ 点) の GPU の形。
void PackWeights(const TerrainData& t, std::vector<uint8_t>& first, std::vector<uint8_t>& second);

// マス (cellX, cellZ) の一番濃い層の場所 (0..7)。
int DominantLayer(const TerrainData& t, int cellX, int cellZ);
// 地形の中の (x, z) (m) の層の重み (0..1、層の場所ごと。合計 1)。地形の外: nullopt。
std::optional<std::array<float, kMaxLayers>> LayerWeightsAt(const TerrainData& t, float x, float z);

// 層を足す (新しい番号: 今の一番大きい番号 + 1。マテリアル無し・繰り返し 4 m)。8 つある: nullopt。
std::optional<int> AddLayer(TerrainData& t, const std::string& name);
// 層を消す: どの区画でも、その層の重みをほかの層へ今の割合で配る (ほかが無い点は 1 つ目の層へ。1 つ目の層を消すと、
// 塗っていない区画は新しい 1 つ目の層になる)。変わった区画は新しい写し (版)。層が 1 つしかない・無い番号: false。
bool RemoveLayer(TerrainData& t, int id);

}  // namespace rm::terrain
