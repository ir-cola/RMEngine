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
// (筆は新しい区画を作って差し替える: Brush.h)。
//
// 穴 (段階 2): 点ごと (TerrainChunk::holes)。穴の点を 1 つでも角に持つ三角形は無い (描かない・HeightAt / NormalAt /
// Raycast も当たらない)。Jolt の HeightFieldShape が cNoCollisionValue の点で三角形を消すのと同じ決まり。

#include "base/Math.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::terrain {

// 地形の大きさと高さの範囲 (TerrainFile の見出しと同じ値)。
struct TerrainSize {
    float cell = 1.f;
    int chunksX = 8, chunksZ = 8;
    float low = -100.f, high = 400.f;
};

// 1 本ずつ置いた草木 (段階 6。Foliage.h)。場所は地形の角から (m)。その場所 (x / マス, z / マス を切り捨てた点) を持つ
// 区画が持つ。
struct Plant {
    int id = 1;         // 種類の番号 (TerrainFoliage::id)
    float x = 0, z = 0;
    float yaw = 0;      // Y の回りの向き (ラジアン)
    float scale = 1;    // 種類の大きさに掛ける
    bool operator==(const Plant&) const = default;
};

// 区画 1 つが持つ点 (OwnedPoints)。
struct TerrainChunk {
    int x = 0, z = 0;           // 区画の番号
    int width = 0, depth = 0;   // 持つ点の数 (64、端の区画は 65)
    std::vector<float> heights;  // width x depth。z の小さい行から
    std::vector<uint8_t> holes;  // 同じ並びの穴 (1: 穴)。空: 穴なし (穴を全部消したら空に戻す)
    // 塗った層 (段階 4。Splat.h): 層の番号 (TerrainLayer::id) の並びと、点ごとにその数だけの重み (合計 255。点 p の k 番目は
    // weights[p x layers.size() + k]。点の順は heights と同じ)。空: 塗っていない (全部 1 つ目の層)。
    std::vector<int> layers;
    std::vector<uint8_t> weights;
    // 濃さを塗った草木 (段階 6。Foliage.h): 種類の番号の並びと、点ごとにその数だけの濃さ (0..255。点 p の k 番目は
    // density[p x foliage.size() + k])。空: 塗っていない。
    std::vector<int> foliage;
    std::vector<uint8_t> density;
    std::vector<Plant> plants;   // 1 本ずつ置いた草木
    uint64_t version = 0;        // NextChunkVersion: 中身が変わると新しい番号

    bool Hole(int i, int j) const { return !holes.empty() && holes[static_cast<size_t>(j * width + i)] != 0; }
};

// 新しい区画の版の番号 (プログラム全体で 2 度出ない。0 は出ない。どのスレッドからでもよい)。
uint64_t NextChunkVersion();
// 区画の中身の印 (番号・点の数・高さ・穴・塗った層と重み・草木の濃さ・1 本ずつの草木。版は混ぜない: 読み直しても
// 次に起動しても同じ中身なら同じ値)。ナビの「古い」の印に使う (段階 8)。
uint64_t ChunkContentHash(const TerrainChunk& c);

struct TerrainData {
    TerrainSize size;
    std::vector<TerrainLayer> layers;
    std::vector<TerrainFoliage> foliage;  // 使う草木の種類 (段階 6)
    std::vector<std::shared_ptr<const TerrainChunk>> chunks;  // z x chunksX + x の順

    int PointsX() const { return size.chunksX * kChunkCells + 1; }
    int PointsZ() const { return size.chunksZ * kChunkCells + 1; }
    float Width() const { return size.cell * static_cast<float>(size.chunksX * kChunkCells); }  // X の長さ (m)
    float Depth() const { return size.cell * static_cast<float>(size.chunksZ * kChunkCells); }  // Z の長さ (m)
    const TerrainChunk& Chunk(int cx, int cz) const { return *chunks[static_cast<size_t>(cz * size.chunksX + cx)]; }
    // 点 (px, pz) の高さ (地形の外の点は一番近い端の点)。持ち主の区画から読む。
    float Point(int px, int pz) const;
    // 点 (px, pz) が穴か (地形の外の点: false)。
    bool Hole(int px, int pz) const;
    // 点 (px, pz) を持つ区画の番号 (chunks の中。地形の外の点は一番近い端の点のもの)。
    int OwnerOf(int px, int pz) const;
    // 1 つ目の層の番号 (塗っていない区画の層。層が無い: 0)。
    int FirstLayerId() const { return layers.empty() ? 0 : layers.front().id; }
    // 層の番号 -> layers の中の場所 (無い: -1)。
    int LayerIndex(int id) const;
    // 草木の種類の番号 -> foliage の中の場所 (無い: -1)。
    int FoliageIndex(int id) const;
    // 地形の中の (x, z) (m) の点を持つ区画の番号 (chunks の中。外: 一番近い端の区画)。
    int ChunkAt(float x, float z) const;
};

// 点の持ち主の区画を探す (OwnedPoints の決まり: 端の 1 列は端の区画)。
inline int OwnerChunk(int point, int chunks) { return point / kChunkCells < chunks ? point / kChunkCells : chunks - 1; }

// 16 ビットの高さと m の高さ (範囲の外は端に切り詰める)。
uint16_t Quantize(float height, float low, float high);
float Dequantize(uint16_t value, float low, float high);

// 大きさと範囲の決まり (マス 0.1〜8 m・1 辺 8192 マスまで・下 < 上)。守れていなければその理由 (日本語)。
std::optional<std::string> SizeProblem(const TerrainSize& size);

// TerrainFile -> 解いた地形。大きさが決まりの外・base64 が壊れている・高さの数が区画と合わない・区画が足りない /
// 重なる / 外にある・区画が別のファイル (chunks が空): nullopt と *error (日本語)。
std::optional<TerrainData> DecodeTerrain(const TerrainFile& file, std::string* error);
// 見出しだけ (大きさ・層・草木の種類。chunks は数だけ並べて null)。大きさが決まりの外: nullopt と *error。
std::optional<TerrainData> DecodeTerrainHeader(const TerrainFile& file, std::string* error);
// 区画 1 つ (`head` の大きさで解く。版は新しい番号)。壊れている・外にある: null と *error。
std::shared_ptr<TerrainChunk> DecodeChunk(const TerrainData& head, const TerrainChunkFile& chunk, std::string* error);
// 区画を別のファイルに分けた見出し (形式 2) と、区画 (x, z) のファイルの中身を読む `part` -> 解いた地形 (区画が中に
// ある見出しは DecodeTerrain と同じ)。区画のファイルが無い・壊れている・別の区画: nullopt と *error。
std::optional<TerrainData> DecodeSplitTerrain(const TerrainFile& head, const std::function<std::optional<std::string>(int x, int z)>& part,
                                              std::string* error);
// 区画のファイルの中身の印の並び (TerrainFile::stamps) <-> base64。数の合わない・壊れた物: 全部 0 (どれも読み直す)。
std::string EncodeStamps(std::span<const uint64_t> stamps);
std::vector<uint64_t> DecodeStamps(std::string_view text, size_t count);

// 遠くの粗い高さ (段階 10。書き出したゲームが区画を順に読む間、まだ読んでいない区画の代わりに使う): kOverviewStep 点ごとの
// 16 ビットの高さ。1 辺 区画の数 x (64 / kOverviewStep) + 1 点 (8192 マスで 513 x 513)。
inline constexpr int kOverviewStep = 16;
struct TerrainOverview {
    int width = 0, depth = 0;
    std::vector<uint16_t> heights;  // z の小さい行から
};
TerrainOverview MakeOverview(const TerrainData& t);
// 粗い高さから作る区画 (粗い点の間は 2 つの向きに直線で混ぜる。穴・層・草木は無し。版は新しい番号)。
std::shared_ptr<TerrainChunk> PlaceholderChunk(const TerrainSize& size, const TerrainOverview& overview, int cx, int cz);
// 解いた地形 -> TerrainFile (見出し・層・全部の区画)。
TerrainFile EncodeTerrain(const TerrainData& data);
// 区画 1 つ -> ファイルの形 (高さの base64・穴のランレングス)。EncodeTerrain と、変わった区画だけを作り直す置き場
// (ゲーム制作 × 地形の TerrainStore) が使う。
TerrainChunkFile EncodeChunk(const TerrainData& data, const TerrainChunk& chunk);

// 区画 1 つの中身を詰めたバイト列 (Undo が持つ「前と後」。キー付きのチャンク: base/ByteChunks.h。HGHT 16 ビットの高さ・
// HOLE 穴 (点ごとに 1 バイト)・SPLT 塗った層 (数・番号・重み)・FOLI 草木の濃さ (数・番号・濃さ)・PLNT 1 本ずつの草木)。
std::string PackChunk(const TerrainChunk& chunk, const TerrainSize& size);
// その逆。区画 (cx, cz) の大きさ (OwnedPoints) と合わない: null。版は新しい番号。
std::shared_ptr<TerrainChunk> UnpackChunk(std::string_view bytes, const TerrainSize& size, int cx, int cz);

// 区画を足した地形 (「区画を足す」)。west / east は -X / +X の側、south / north は -Z / +Z の側に足す列の数。
// 前からある点は同じ場所の高さ・穴のまま (west / south に足すと、点の番号は足した分ずれる)。新しい点は一番近い
// 前の端の点の高さ (穴ではない)。1 辺 kMaxChunksPerSide 区画を超える: nullopt。
std::optional<TerrainData> GrowTerrain(const TerrainData& t, int west, int east, int south, int north);
// 高さの範囲を変えた地形: 高さは m のまま新しい範囲に切り詰め、16 ビットに丸め直す。範囲が決まりの外: nullopt。
std::optional<TerrainData> ChangeHeightRange(const TerrainData& t, float low, float high);
// バイト列 (.rmterrain の JSON か、書き出しで焼いた形: TerrainBake.h) -> 解いた地形。
std::optional<TerrainData> ReadTerrain(std::string_view bytes, std::string* error);

// 新しい地形: `size` の大きさで、見本の起伏 (なだらかな丘と谷。決まった式なので何度作っても同じ) と層 1 つ
// (名前 `layerName`、マテリアル無し)。
TerrainData NewTerrain(const TerrainSize& size, const std::string& layerName);
// 見本の起伏の高さ (m)。u, v = 地形の中の場所 (0..1)、width = 地形の X の長さ (m。小さい地形は低くする)。
float SampleHeight(float u, float v, float width);

// 地形の中の (x, z) (m、地形の角から) の地面の高さ。描く三角形と同じ分け方で、その三角形の面の上の高さ。
// 地形の外・穴: nullopt。
std::optional<float> HeightAt(const TerrainData& t, float x, float z);
// 同じ所の三角形の面の向き (上向き、長さ 1)。地形の外・穴: nullopt。
std::optional<Vec3> NormalAt(const TerrainData& t, float x, float z);

struct TerrainHit {
    float distance = 0;  // 光線の始まりから (dir の長さ 1 の m)
    Vec3 point;          // 当たった所 (地形の角から)
    Vec3 normal;         // その三角形の面の上向き
};
// 光線 (地形の角を原点にした m。`dir` は長さ 0 でなければよい) と地形の三角形 (描く三角形と同じ分け方。穴は通る)。
// 光線が通るマスを順に見て、マスの 2 つの三角形と当たりを調べる (筆の場所。物理を使わない: エディターは Play の外)。
// 当たらない・`maxDistance` より遠い: nullopt。
std::optional<TerrainHit> Raycast(const TerrainData& t, Vec3 origin, Vec3 dir, float maxDistance = 1e30f);

}  // namespace rm::terrain
