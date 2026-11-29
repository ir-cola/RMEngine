#pragma once
// タイルマップ - 動くタイル (水・溶岩・旗。設計図 4-4)。純粋 - tests/TestTilemap.cpp。
//
// タイルの「動き」(TileInfo::motion) は space2d::FrameClip (コマ送りと同じ型)。frames は同じ絵の元の中の
// タイルの場所 (PackFrame: 列 | 行 << 8)。画像を右や下に広げてもずれない。
// マスの値は元のタイルのまま (当たり・ナビ・セーブに効かない)。描くときだけ、今のコマのタイルに差し替える。
// 時刻はゲームの時間で、同じタイルは全部同じコマ (水面がそろって揺れる)。

#include "rm_engine/tilemap/runtime/TileCell.h"
#include "rm_engine/tilemap/runtime/Tileset.h"

#include <unordered_map>

namespace rm::tilemap {

constexpr int PackFrame(int column, int row) { return (column & 0xFF) | ((row & 0xFF) << 8); }
constexpr int FrameColumn(int frame) { return frame & 0xFF; }
constexpr int FrameRow(int frame) { return (frame >> 8) & 0xFF; }

// タイルセット 1 つ分の、動くタイルの表。
class TileMotion {
public:
    TileMotion() = default;
    explicit TileMotion(const Tileset& set);
    bool Empty() const { return clips_.empty(); }
    // `v` (反転は見ない) が動くタイルか (コマが 2 枚以上で、速さが 0 より大きい)。
    bool Moves(TileValue v) const;
    // 時刻 `time` (秒) に見せるタイル (反転は `v` のまま)。動かないタイルは `v`。
    TileValue At(TileValue v, double time) const;

private:
    std::unordered_map<TileValue, space2d::FrameClip> clips_;  // 反転なしの値ごと
};

// 絵の元 `source` の、左上 (column, row) から width x height のタイルを、行の順 (左から右・上から下) のコマに。
std::vector<int> FramesOfRect(int column, int row, int width, int height);

}  // namespace rm::tilemap
