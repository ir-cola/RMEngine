#pragma once
// 地形 - 遠くまで描く CDLOD (docs/TERRAIN.md 段階 10。Strugar「Continuous Distance-Dependent Level of Detail」の作り)。
// 地形を四分木の「節」に分け、カメラからの距離で節の細かさ (段) を選ぶ。節はどれも同じ 32 x 32 マスの格子 1 つで描く
// (GPU が高さの絵を読んで持ち上げる: space3d の PatchDraw)。描く数は地形の広さによらず、だいたい段の数 x 数十。
//
//   段 L       格子の 1 マス = 点 2^L 個 (段 0 = 点 1 つ = 地形のマスと同じ)。節の 1 辺 = 32 x 2^L マス。一番上の段は
//              地形全体を覆う段 (8192 マスで段 8)
//   範囲       段 L の節を使ってよい距離 r_L = 格子の 1 マスの長さ x 1 m 先の 1 m のピクセル数 ÷ (細かさ x 4)。
//              (格子の 1 マスが画面で 細かさ x 4 ピクセルより大きくならない)。r_L = r_0 x 2^L。r_0 は節の対角線の 2 倍より
//              短くしない (となりの節の段の違いが 1 までになるように)
//   選び方     一番上の段の節から: その節が r_(L-1) の球にかからなければその段で描く。かかれば 4 つの子を見る (子が自分の
//              範囲の外: 子の場所を親の段で描く = 半分の節)。画面の外の節は描かない (高さの箱: 段ごとの低い・高い)
//   寄せ       段 L の節の頂点は、距離が r_L の 7 割から r_L までの間に、1 つ粗い段の格子へ寄っていく (奇数の格子点が
//              となりの偶数の点へ)。r_L で 1 つ粗い段の節とぴったり同じ形になる: 段が変わっても跳ばない・すき間が無い
//   三角形     格子のマスは点 (x, z) と (x + 1, z + 1) を結ぶ対角線で分ける (段 0 は TerrainData.h と同じ三角形)
//   平行投影   距離によらない: 全部を 1 つの段で (格子の 1 マスが 細かさ x 4 ピクセルを超えない一番粗い段)。寄せない
// 純粋 - tests/TestTerrainLarge.cpp でテストする (近いほど細かい・段の違いは 1 まで・地形を隙間なく覆う・画面の外・平行投影)。

#include "base/Math.h"
#include "rm_engine/space3d/runtime/View.h"
#include "rm_engine/terrain/runtime/Lod.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <cstdint>
#include <vector>

namespace rm::terrain {

inline constexpr int kPatchQuads = 32;          // 節の 1 辺の格子のマスの数
inline constexpr float kPatchEdgePixels = 4.f;   // 格子の 1 マスが画面で 細かさ x これ ピクセルまで
inline constexpr float kPatchMorphFrom = 0.7f;   // 範囲のこの割合から寄せ始める
static_assert(kChunkCells == kPatchQuads * 2, "段 1 の節 1 つ = 区画 1 つ (草木の区画の高さの箱に使う)");

// 段ごと・節ごとの高さの箱 (地形の空間の m)。
struct PatchBounds {
    int levels = 0;  // 段の数 (一番上の段 = levels - 1)
    struct Level {
        int nodesX = 0, nodesZ = 0;
        std::vector<float> low, high;  // nodesX x nodesZ (z の小さい行から)
    };
    std::vector<Level> level;
};
PatchBounds BuildPatchBounds(const TerrainData& t);
// 区画 `chunk` (chunks の中) の中身が変わった: その点にかかる節の箱を作り直す (上の段へも)。
void UpdatePatchBounds(PatchBounds& b, const TerrainData& t, int chunk);

// 描く節 1 つ (点の番号で)。quads: 32 (節 1 つ) か 16 (子の場所を親の段で: 半分の節)。
struct PatchPick {
    int x = 0, z = 0;    // 節の角の点
    int step = 1;        // 格子の 1 マスの点の数 (2^段)
    int quads = kPatchQuads;
    int level = 0;
    float morphStart = 0, morphEnd = 0;  // 頂点を寄せる距離 (m。ワールド)
};
// 段 L の範囲 r_L (m)。平行投影・分からない: 無限。
float PatchRange(const TerrainData& t, const LodView& v, int level);
// 描く節を選ぶ。`origin`: 地形の角のワールドの場所。`frustum`: カメラ (画面の外の節は入れない)。
std::vector<PatchPick> SelectPatches(const PatchBounds& b, const TerrainData& t, Vec3 origin, const LodView& v, const space3d::Frustum& frustum);

// 高さの絵 (space3d の GpuHeightField) の中身: 点ごとの 16 ビットの高さ (Quantize: size.low..high) と穴 (255: 穴)。
// `holes` が false なら穴の列は空。全部 (PointsX x PointsZ) か、区画 1 つが持つ点の四角 (ChunkPointRect) だけ。
bool AnyHoles(const TerrainData& t);
void PackHeights(const TerrainData& t, bool holes, std::vector<uint16_t>& heights, std::vector<uint8_t>& holeBytes);
void PackChunkHeights(const TerrainData& t, int chunk, bool holes, std::vector<uint16_t>& heights, std::vector<uint8_t>& holeBytes);

// 地形の空間の点 (x, z) (m) から `radius` (m) の中にかかる区画の四角 (番号 x0..x1, z0..z1。両端を含む)。かからない: false。
bool ChunksNear(const TerrainData& t, float x, float z, float radius, int& x0, int& z0, int& x1, int& z1);

}  // namespace rm::terrain
