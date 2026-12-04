#pragma once
// 地形 - アセット .rmterrain の中身 (docs/TERRAIN.md 4-2)。全体をこの RM_STRUCT 1 つで書く (憲法 9) 自己記述の JSON
// ({"kind": "rm_engine.terrain", "format": 2, …})。知らないキーは捨てずに書き戻す (憲法 6)。
//
//   マスの大きさ cell (m)          点と点の間。0.1〜8
//   区画の数 chunksX / chunksZ     区画 1 つ = 64 x 64 マス (決まった数)。1 辺 8192 マスまで (= 128 区画。段階 10)
//   高さの範囲 low / high (m)      16 ビットの高さが表す範囲。0 が low、65535 が high
//   層 layers                      マテリアル (.rmmat) と繰り返しの大きさ・エリアの名前。8 つまで (段階 4 から塗り分ける)
//   区画 chunks                    区画ごとの高さ (16 ビット・小さい桁が先・z の小さい行から) の base64 と、穴の点の
//                                  ランレングスと、塗った層 (layers: 層の番号の並び) と点ごとの重み (weights: 点ごとに
//                                  layers の数だけの 8 ビット。点の順は heights と同じ。合計 255) の base64。塗っていない
//                                  区画は layers が空 (全部 1 つ目の層)。インスペクターに出さない
//   草木 foliage                   使う草木の種類 (番号と .rmfoliage。段階 6)。区画は、濃さを塗った種類の番号 (foliage) と
//                                  点ごとの濃さ (density: 点ごとに foliage の数だけの 8 ビット。0 = 無し、255 = 一番濃い) の
//                                  base64 と、1 本ずつ置いた草木 (plants: 種類の番号・地形の角からの x, z (m)・向き・大きさ。
//                                  その場所の点を持つ区画が持つ) を持つ
//   区画のファイル (形式 2。段階 10) エディターが書くファイルは、区画を見出しの中に入れず、隣のフォルダー
//                                  「<ファイル>~」に区画 1 つずつのファイル「x_z.rmchunk」({"kind": "rm_engine.terrain_chunk",
//                                  "format": 1, "chunk": {…}}) として置く (大きい地形でも、変えた区画のファイルだけを書く)。
//                                  見出しの stamps は区画ごとのファイルの中身の印 (8 バイトずつの base64。z の小さい行から):
//                                  見出しだけ変わったとき (層をインスペクターで変えた) に、印の同じ区画を読み直さない。
//                                  名前の最後が「~」のフォルダーはアセットの一覧に出ない (AssetIndex の Ignored)。改名・
//                                  移動・ごみ箱はファイルと一緒に動く (AssetLibrary)。chunks のある見出し (形式 1・新しい地形・
//                                  テスト) は区画が中にある: 読めて、次に書くときに分ける
//
// 同じ点を 2 つの区画に持たない (憲法 2): 点の数は 1 辺 区画の数 x 64 + 1。区画 (i, j) は点 i x 64 〜 i x 64 + 63 を
// 持ち、一番東 (+X) と北 (+Z) の端の 1 列は、端の区画が 1 列多く持つ (OwnedPoints)。
// 解いた形 (float の高さ) は TerrainData.h。純粋 (ファイルも GPU も使わない)。tests/TestTerrain.cpp でテストする。

#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::terrain {

inline constexpr char kTerrainExtension[] = ".rmterrain";
inline constexpr char kTerrainKind[] = "rm_engine.terrain";
inline constexpr int kTerrainFormat = 2;       // 2: 区画を別のファイルに分けられる (段階 10)
inline constexpr char kChunkPartKind[] = "rm_engine.terrain_chunk";
inline constexpr char kChunkPartExtension[] = ".rmchunk";
inline constexpr int kChunkPartFormat = 1;
inline constexpr char kPartsSuffix[] = "~";      // 区画のファイルを置くフォルダー = ファイルの名前 + これ
inline constexpr int kChunkCells = 64;          // 区画 1 つの 1 辺のマスの数 (決まった数)
inline constexpr int kMaxCellsPerSide = 8192;  // 地形の 1 辺のマスの上限 (段階 10。点 6700 万・高さだけで 270 MB)
inline constexpr int kMaxChunksPerSide = kMaxCellsPerSide / kChunkCells;
inline constexpr int kMaxLayers = 8;
inline constexpr int kMaxFoliage = 32;  // 草木の種類の上限 (1 つの地形の中)
inline constexpr float kMinCell = 0.1f, kMaxCell = 8.f;

RM_STRUCT(Label="地形の層")
struct TerrainLayer {
    RM_PROPERTY() int id = 1;  // 層の番号 (並べ替えても消しても、ほかの層の番号は変わらない。画面では変えない)
    RM_PROPERTY(Edit, Label="名前", Tooltip="層の名前 (土・草地・岩 など)") std::string name;
    RM_PROPERTY(Edit, Label="マテリアル", Tooltip="この層の見た目 (.rmmat)。空なら灰色で描きます", AssetKind=".rmmat")
    AssetRef material;
    RM_PROPERTY(Edit, Label="繰り返しの大きさ (m)", Tooltip="マテリアルの絵 1 枚が地面の何 m 四方になるか", Min=0.01, Max=10000, Step=0.1)
    float tile = 4.f;
    RM_PROPERTY(Edit, Label="エリアの名前", Tooltip="ナビ (歩ける所の地図) が使う名前 (水・溶岩 など)。空: ふつうの地面")
    std::string area;
    RM_PROPERTY(Edit, Label="崖で伸ばさない", Tooltip="急な坂 (崖) では、絵を横からも貼って、縦に伸びないようにします (少し重いので、岩場の層などだけに)")
    bool triplanar = false;
};

// 地形が使う草木の種類 (段階 6)。種類の中身は別のアセット .rmfoliage (Foliage.h: いくつもの地形で使い回す)。
RM_STRUCT(Label="地形の草木")
struct TerrainFoliage {
    RM_PROPERTY() int id = 1;  // 種類の番号 (並べ替えても消しても、ほかの種類の番号は変わらない。画面では変えない)
    RM_PROPERTY(Edit, Label="種類", Tooltip="草木の種類 (.rmfoliage)。形・モデル・大きさ・当たりはそのアセットで", AssetKind=".rmfoliage")
    AssetRef kind;
};

// 1 本ずつ置いた草木 (ファイルの形。段階 6)。
RM_STRUCT()
struct TerrainPlantFile {
    RM_PROPERTY() int id = 1;        // 種類の番号 (TerrainFoliage::id)
    RM_PROPERTY() float x = 0;       // 地形の角から (m)
    RM_PROPERTY() float z = 0;
    RM_PROPERTY() float yaw = 0;     // Y の回りの向き (ラジアン)
    RM_PROPERTY() float scale = 1;   // 大きさ (種類の大きさに掛ける)
};

// 区画 1 つ (ファイルの形)。
RM_STRUCT()
struct TerrainChunkFile {
    RM_PROPERTY() int x = 0;
    RM_PROPERTY() int z = 0;
    RM_PROPERTY() std::string heights;  // 16 ビットの高さを並べたバイト列の base64
    // 穴の点 (1: 穴、0: 地面) を heights と同じ順に並べたランレングス ("0*120,1*4,0*3972": core/paint/Runs.h)。
    // 空: 穴なし (段階 2 から。前の版のファイルには無い)。
    RM_PROPERTY() std::string holes;
    // 塗った層の番号 (TerrainLayer::id) と、点ごとにその数だけの重み (8 ビット・合計 255) の base64。空: 塗っていない
    // (全部 1 つ目の層。段階 4 から。前の版のファイルには無い)。
    RM_PROPERTY() std::vector<int> layers;
    RM_PROPERTY() std::string weights;
    // 濃さを塗った草木の番号 (TerrainFoliage::id) と、点ごとにその数だけの濃さ (8 ビット) の base64。空: 塗っていない (段階 6)。
    RM_PROPERTY() std::vector<int> foliage;
    RM_PROPERTY() std::string density;
    RM_PROPERTY() std::vector<TerrainPlantFile> plants;  // 1 本ずつ置いた草木 (段階 6)
};

RM_STRUCT(Label="地形")
struct TerrainFile {
    RM_PROPERTY() std::string kind = kTerrainKind;  // ファイルの種類 (インスペクターには出ない)
    RM_PROPERTY() int format = kTerrainFormat;
    RM_PROPERTY(ReadOnly, Label="マスの大きさ (m)", Tooltip="高さの点と点の間", Min=0.1, Max=8) float cell = 1.f;
    RM_PROPERTY(ReadOnly, Label="区画の数 (X)", Tooltip="区画 1 つは 64 x 64 マス", Min=1, Max=128) int chunksX = 8;
    RM_PROPERTY(ReadOnly, Label="区画の数 (Z)", Tooltip="区画 1 つは 64 x 64 マス", Min=1, Max=128) int chunksZ = 8;
    RM_PROPERTY(ReadOnly, Label="高さの下 (m)", Tooltip="一番低くできる高さ") float low = -100.f;
    RM_PROPERTY(ReadOnly, Label="高さの上 (m)", Tooltip="一番高くできる高さ") float high = 400.f;
    RM_PROPERTY(Edit, Label="層", Tooltip="地面の見た目 (マテリアルと繰り返しの大きさ)。8 つまで。塗り分けは「地形」タブの「塗る」で")
    std::vector<TerrainLayer> layers;
    RM_PROPERTY(Edit, Label="草木", Tooltip="使う草木の種類 (.rmfoliage)。32 まで。塗る・置くのは「地形」タブの「草木」と「1 本ずつ」で")
    std::vector<TerrainFoliage> foliage;
    RM_PROPERTY() std::vector<TerrainChunkFile> chunks;  // 空: 区画は別のファイル (形式 2)
    RM_PROPERTY() std::string stamps;  // 区画のファイルの中身の印 (u64 ずつ・小さい桁が先の base64。区画が中にあるときは空)
};

// 区画 1 つのファイル「<地形のファイル>~/x_z.rmchunk」(段階 10)。
RM_STRUCT()
struct TerrainChunkPart {
    RM_PROPERTY() std::string kind = kChunkPartKind;
    RM_PROPERTY() int format = kChunkPartFormat;
    RM_PROPERTY() TerrainChunkFile chunk;
};

// 区画 (x, z) のファイルの名前 (拡張子なし: "3_5")。エディターのファイルは + kChunkPartExtension、書き出した
// ゲームの中は焼いた形 (TerrainBake.h)。
std::string ChunkPartName(int x, int z);
// 区画のファイルの中身 -> 区画 (ファイルの形)。JSON でない・区画のファイルでない・新しい形式: nullopt と *error。
std::optional<TerrainChunkFile> ReadChunkPart(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns = nullptr);
std::string WriteChunkPart(const TerrainChunkFile& chunk, const reflect::Unknowns* unknowns = nullptr);

// 端の区画は 1 列多く持つ: 区画 `chunk` (0 〜 chunks - 1) が 1 辺に持つ点の数。
inline int OwnedPoints(int chunk, int chunks) { return kChunkCells + (chunk == chunks - 1 ? 1 : 0); }

// .rmterrain の中身 -> TerrainFile。JSON でない・地形のファイルでない・新しい形式: nullopt と *error (日本語)。
// この版の知らないキーは `unknowns` に (WriteTerrainFile が書き戻す)。数は型の Min / Max に丸める (reflect)。
std::optional<TerrainFile> ReadTerrainFile(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns = nullptr);
std::string WriteTerrainFile(const TerrainFile& file, const reflect::Unknowns* unknowns = nullptr);

}  // namespace rm::terrain
