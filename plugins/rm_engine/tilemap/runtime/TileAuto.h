#pragma once
// タイルマップ - オートタイル: まわりを見て絵を選ぶ (設計図 4-3)。純粋 - tests/TestTilemap.cpp。
//
// 「種類」(草・水 …) で塗ると、まわりのマスの種類を見て、つながる絵を自動で選んで置く。保存するのは選んだ
// タイルなので、ゲームは規則を解かない (14 章の 6)。タイルの印 (TileInfo の autoSet / autoKind / peering):
//
//   3x3 (ブロブ)   マスの種類 (中) と、まわり 8 つ。斜めは隣り合う 2 辺が同じ種類のときだけ数える (47 通り)
//   2x2 の角       4 つの角の種類 (角を共有するマスどうしが合う)。塗ったマスは 4 つの角とも、その種類
//   辺だけ         上下左右の 4 つ (16 通り)
//
// 選び方: 印が一番よく合うタイル (辺は角より重く、ぴったり > 「0 = 同じでない」)。ぴったりが無くても一番
// 合うものを置くので穴にならない。同じくらい合うものが何枚もあれば、重み (ランダムの重み) で、マスの場所から
// 決まる乱数で選ぶ (同じ所は同じ結果)。

#include "rm_engine/tilemap/runtime/TileGeometry.h"
#include "rm_engine/tilemap/runtime/TilePaint.h"
#include "rm_engine/tilemap/runtime/Tileset.h"

#include <array>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace rm::tilemap {

// まわりの 8 つの向き (上から時計回り)。peering の並びもこの順。
enum AutoDir : int { kDirN, kDirNE, kDirE, kDirSE, kDirS, kDirSW, kDirW, kDirNW, kDirCount };
using AutoBits = std::array<int, kDirCount>;
Cell AutoOffset(int dir);  // マス目の 1 歩 (Y は上)
inline bool IsCornerDir(int dir) { return dir % 2 == 1; }

class AutoTable {
public:
    AutoTable() = default;
    explicit AutoTable(const Tileset& set);
    // 塗るマス目の形 (まわりの数え方)。六角は見方によらず 6 つの隣を同じ重さで見る。
    GridShape shape = GridShape::Square;
    struct Info {
        int set = 0;
        int kind = 0;  // 中の種類 (角の見方では、4 つの角が同じならその種類、違えば 0)
        AutoBits bits{};
    };
    // タイル (反転は見ない) の印。オートタイルのタイルでなければ null。
    const Info* InfoOf(TileValue v) const;
    // 組の見方 (無い組: nullopt)。
    std::optional<AutoMode> ModeOf(int setId) const;
    // 組 `setId` の種類 `kind` (角の見方では無視) で、まわりが `want` のマス `at` に置くタイル (無い: 0)。
    TileValue Pick(int setId, int kind, const AutoBits& want, Cell at) const;
    // その種類の「全部同じ」のタイル (置く前の絵の見本。無い: 0)。
    TileValue SampleOf(int setId, int kind) const;
    bool HasTiles(int setId, int kind) const;

private:
    struct Candidate {
        TileValue value = 0;
        int kind = 0;
        AutoBits bits{};
        float weight = 1;
    };
    struct SetTiles {
        AutoMode mode = AutoMode::Blob;
        std::vector<Candidate> tiles;
    };
    std::unordered_map<int, SetTiles> sets_;
    std::unordered_map<uint32_t, Info> info_;  // (絵の元・行・列) -> 印
};

// `cells` を組 `setId` の種類 `kind` で塗る (まわりの同じ組のマスも選び直す)。その種類のタイルが無い: 何もせず false。
bool PaintAuto(TileStore& store, std::span<const Cell> cells, int setId, int kind, const AutoTable& table, ChunkSet& touched);
// `cells` を空にして、消したオートタイルの組のまわりを選び直す。
bool EraseWithAuto(TileStore& store, std::span<const Cell> cells, const AutoTable& table, ChunkSet& touched);
// オートタイルのタイル全部を、今の規則で選び直す (規則を変えた後)。
bool RepaintAuto(TileStore& store, const AutoTable& table, ChunkSet& touched);

// 決まった並び (タイルセットの「並びから一括」): 左上を (0, 0) とした列 dx・行 dy (下へ) のタイルの印。
//   3x3     8 列 x 6 行。辺と角の数 (上=1・右上=2・右=4・右下=8・下=16・左下=32・左=64・左上=128) の小さい順に 47 枚
//   角      4 列 x 4 行。右上=1・右下=2・左下=4・左上=8 の数の順
//   辺だけ  4 列 x 4 行。上=1・右=2・下=4・左=8 の数の順
// 印の立った向きは `kind`、立たない向きは `other` (0: 同じでない)。
struct PresetTile {
    int dx = 0, dy = 0;
    AutoBits bits{};
};
std::vector<PresetTile> PresetLayout(AutoMode mode, int kind, int other = 0);
Cell PresetSize(AutoMode mode);  // {列, 行}

}  // namespace rm::tilemap
