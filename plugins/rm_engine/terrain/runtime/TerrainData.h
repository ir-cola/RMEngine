#pragma once
// 地形 - 解いた地形 (docs/TERRAIN.md 4-2 / 5): 区画ごとの float の高さ。.rmterrain (TerrainFile.h) との往復、
// 高さと向きの計算、新しい地形の見本の起伏。純粋 (ファイルも GPU も使わない)。tests/TestTerrain.cpp でテストする。
//
// 座標は地形の角 (点 0, 0) を原点にした m: x が +X (東)、z が +Z (北)、高さが +Y。地形を置く部品は、その
// エンティティの位置にこの原点を置く (回転と大きさは使わない)。
//
// 三角形の分け方 (描く三角形・HeightAt・NormalAt・あとで物理の高さの格子で同じ): マス (x, z) を、点 (x, z) と
// (x + 1, z + 1) を結ぶ対角線で 2 つに分ける (Jolt の HeightFieldShape と同じ向き)。
//   東南の三角形 (fx >= fz): 点 (x, z)・(x + 1, z + 1)・(x + 1, z)
//   北西の三角形 (fx <  fz): 点 (x, z)・(x, z + 1)・(x + 1, z + 1)
// 区画は「版ごとの変えない写し」(shared_ptr<const TerrainChunk>) で持つ: 描く側は版の上がった区画だけを作り直す
// (段階 2 の筆は新しい区画を作って差し替える)。

#include "base/Math.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rm::terrain {

// 地形の大きさと高さの範囲 (TerrainFile の見出しと同じ値)。
struct TerrainSize {
    float cell = 1.f;
    int chunksX = 8, chunksZ = 8;
    float low = -100.f, high = 400.f;
};

// 区画 1 つが持つ点 (OwnedPoints)。
struct TerrainChunk {
    int x = 0, z = 0;           // 区画の番号
    int width = 0, depth = 0;   // 持つ点の数 (64、端の区画は 65)
    std::vector<float> heights;  // width x depth。z の小さい行から
    uint64_t version = 0;        // NextChunkVersion: 中身が変わると新しい番号
};

// 新しい区画の版の番号 (プログラム全体で 2 度出ない。0 は出ない。どのスレッドからでもよい)。
uint64_t NextChunkVersion();

struct TerrainData {
    TerrainSize size;
    std::vector<TerrainLayer> layers;
    std::vector<std::shared_ptr<const TerrainChunk>> chunks;  // z x chunksX + x の順

    int PointsX() const { return size.chunksX * kChunkCells + 1; }
    int PointsZ() const { return size.chunksZ * kChunkCells + 1; }
    float Width() const { return size.cell * static_cast<float>(size.chunksX * kChunkCells); }  // X の長さ (m)
    float Depth() const { return size.cell * static_cast<float>(size.chunksZ * kChunkCells); }  // Z の長さ (m)
    const TerrainChunk& Chunk(int cx, int cz) const { return *chunks[static_cast<size_t>(cz * size.chunksX + cx)]; }
    // 点 (px, pz) の高さ (地形の外の点は一番近い端の点)。持ち主の区画から読む。
    float Point(int px, int pz) const;
};

// 16 ビットの高さと m の高さ (範囲の外は端に切り詰める)。
uint16_t Quantize(float height, float low, float high);
float Dequantize(uint16_t value, float low, float high);

// 大きさと範囲の決まり (マス 0.1〜8 m・1 辺 2048 マスまで・下 < 上)。守れていなければその理由 (日本語)。
std::optional<std::string> SizeProblem(const TerrainSize& size);

// TerrainFile -> 解いた地形。大きさが決まりの外・base64 が壊れている・高さの数が区画と合わない・区画が足りない /
// 重なる / 外にある: nullopt と *error (日本語)。
std::optional<TerrainData> DecodeTerrain(const TerrainFile& file, std::string* error);
// 解いた地形 -> TerrainFile (見出し・層・全部の区画)。
TerrainFile EncodeTerrain(const TerrainData& data);
// バイト列 (.rmterrain の JSON か、書き出しで焼いた形: TerrainBake.h) -> 解いた地形。
std::optional<TerrainData> ReadTerrain(std::string_view bytes, std::string* error);

// 新しい地形: `size` の大きさで、見本の起伏 (なだらかな丘と谷。決まった式なので何度作っても同じ) と層 1 つ
// (名前 `layerName`、マテリアル無し)。
TerrainData NewTerrain(const TerrainSize& size, const std::string& layerName);
// 見本の起伏の高さ (m)。u, v = 地形の中の場所 (0..1)、width = 地形の X の長さ (m。小さい地形は低くする)。
float SampleHeight(float u, float v, float width);

// 地形の中の (x, z) (m、地形の角から) の地面の高さ。描く三角形と同じ分け方で、その三角形の面の上の高さ。
// 地形の外: nullopt。
std::optional<float> HeightAt(const TerrainData& t, float x, float z);
// 同じ所の三角形の面の向き (上向き、長さ 1)。地形の外: nullopt。
std::optional<Vec3> NormalAt(const TerrainData& t, float x, float z);

}  // namespace rm::terrain
