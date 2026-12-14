#pragma once
// 地形 - GPU の地形の絵 (高さ・穴・塗り分けの重み) を区画ごとに持つ決まり (docs/TERRAIN.md 段階 10 の残り「区画ごとの絵」)。
// 前は地形全体を点ごとに 1 枚ずつ持っていた (8192 マス四方で高さ 134 MB + 重み 537 MB)。今は 2 つに分ける:
//
//   粗い絵     地形全体を stride 点おきに 1 枚 (高さ・穴・重み)。stride は 1 辺が kCoarseMaxPoints 点を超えない一番小さい 2 の
//              累乗 (2048 マスまでの地形は 1 = 全部の点: 前と同じ見た目で、区画の絵は使わない)
//   区画の絵   カメラの近くの区画だけ、区画 1 つ = kPagePoints x kPagePoints 点 (東と北のとなりの区画の端の点も持つ) の絵を
//              テクスチャの配列の 1 枚に置く。区画の表 (区画ごとに 配列の番号 + 1。0: 無い) で引く。カメラが動くと入れ替える
//   読み方     GPU (space3d の GpuTerrainMaps) は、区画の絵があればそれを、無ければ粗い絵を線形に読む。CDLOD の節は、格子の
//              1 マスが stride 点以上なら粗い絵だけを読む (頂点は stride の倍数の点なので、区画の絵と同じ高さ)
//   要る区画   格子の 1 マスが stride 点より細かい節の届く距離 (PatchRange の段 log2(stride) - 1) + 区画 1.5 個の中の区画
//              (PageRange)。近い順に、絵の数の上限まで (WantedPages)
//   版         区画の絵はその区画と東・北・北東の区画の点を読む: その 4 つの版と層の並びを混ぜた物 (PageKey) が変わったら書き直す
// 純粋 - tests/TestTerrainMaps.cpp でテストする (粗い絵の点・区画の絵の端の点・書き直す四角・要る区画の順と距離・広さごとの
// stride と GPU のバイト数)。

#include "rm_engine/terrain/runtime/Lod.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rm::terrain {

inline constexpr int kPagePoints = kChunkCells + 1;     // 区画の絵の 1 辺の点
inline constexpr int kCoarseMaxPoints = 2049;           // 粗い絵の 1 辺の点の上限 (2048 マス + 1)
inline constexpr int kMaxPages = 256;                   // 区画の絵の数の上限 (1 枚 約 46 KB: 全部で 約 12 MB)
inline constexpr float kPageMarginChunks = 1.5f;        // 要る距離に足す区画の数 (動いても間に合うように)

// 地形の絵の分け方。
struct MapLayout {
    int stride = 1;              // 粗い絵の点の間 (地形の点の数)
    int coarseX = 0, coarseZ = 0;  // 粗い絵の点の数
    bool paged = false;          // 区画の絵を使う (stride > 1)
};
MapLayout LayoutOf(const TerrainData& t);
// GPU のバイト数 (粗い絵 + 区画の絵 `pages` 枚。穴の絵は `holes` のときだけ)。
size_t MapBytes(const MapLayout& l, size_t pages, bool holes);

// 粗い絵の中身: 粗い点 (i, j) = 地形の点 (i x stride, j x stride) の 16 ビットの高さ (Quantize)・穴 (255)・重み (RGBA 2 枚)。
// `r` は粗い点の四角 (全部: {0, 0, coarseX, coarseZ})。`holes` が false なら穴の列は空。
void PackCoarse(const TerrainData& t, const MapLayout& l, PointRect r, bool holes, std::vector<uint16_t>& heights, std::vector<uint8_t>& holeBytes,
                std::vector<uint8_t>& first, std::vector<uint8_t>& second);
// 区画 `chunk` が持つ点 (ChunkPointRect) から取る粗い点の四角 (無い: 幅か奥行きが 0)。
PointRect CoarseRectOf(const TerrainData& t, const MapLayout& l, int chunk);

// 区画の絵の中身: 区画 (cx, cz) の角の点から kPagePoints x kPagePoints 点 (地形の外の点は一番近い端の点)。
void PackPage(const TerrainData& t, int cx, int cz, bool holes, std::vector<uint16_t>& heights, std::vector<uint8_t>& holeBytes,
              std::vector<uint8_t>& first, std::vector<uint8_t>& second);
// 区画の絵の印: 区画と東・北・北東の区画の版と、層の並び (重みの場所) を混ぜた物 (0 にはならない)。
uint64_t PageKey(const TerrainData& t, int cx, int cz);

// 区画の絵が要る距離 (m。地形の空間の目からの横の距離)。透視: 格子の 1 マスが stride 点より細かい節の届く距離 + 余り。
// 平行投影: `orthoHalf` (画面の半分の幅と高さの大きい方: m) + 余り。stride 1 (区画の絵を使わない): 0。
float PageRange(const TerrainData& t, const LodView& v, const MapLayout& l, float orthoHalf);
// 要る区画 (chunks の番号): 目 (地形の空間の x, z) から区画の四角までの横の距離が `range` の中の物を近い順に、`limit` まで。
std::vector<int> WantedPages(const TerrainData& t, float eyeX, float eyeZ, float range, size_t limit);

}  // namespace rm::terrain
