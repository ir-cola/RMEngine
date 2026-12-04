#pragma once
// 地形 - 高さの絵 (外の地形ツールが書く 16 ビットの灰色の PNG・RAW) との行き来 (docs/TERRAIN.md 段階 9)。純粋 (ファイルも
// WIC も知らない: PNG を解くのは platform/Image.h の DecodeGray16) - tests/TestTerrainFinish.cpp。
//
//   向き       絵の上の行 = 地形の奥 (+Z の端)、左の列 = 西 (-X の端)。真上から見た地図と同じ (層の絵も上から見て裏返らない)
//   値         0 = `black` m、65535 = `white` m (地形の角からの高さ)。その間は線形
//   大きさ     絵の大きさと地形の点の数が違えば、絵を地形全体に引き伸ばす (双線形)。絵の端の画素 = 地形の端の点
//   RAW        16 ビットの符号なし・リトルエンディアン・行は上から・正方形 (1 辺 = √(バイト数 ÷ 2))。.raw / .r16

#include "rm_engine/terrain/runtime/TerrainData.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::terrain {

struct HeightImage {
    int width = 0, height = 0;
    std::vector<uint16_t> pixels;  // width x height。行は上から
};

// RAW (16 ビット・正方形) を読む。大きさが合わない: nullopt と *error (日本語)。
std::optional<HeightImage> ReadRaw16(std::string_view bytes, std::string* error);
// 地形の高さを `image` にする (高さは 16 ビットに丸め、範囲 `low`..`high` に切り詰める)。区画は全部新しい版。
TerrainData ApplyHeightImage(const TerrainData& t, const HeightImage& image, float black, float white);
// 地形の高さ -> 絵 (地形の点の数の大きさ。black..white の外は切り詰める)。
HeightImage HeightImageOf(const TerrainData& t, float black, float white);
// 絵から新しい地形の大きさ (マス `cell` m。絵の 1 画素 = 1 点。区画の数は切り上げ・1 辺の上限まで。高さの範囲は low..high)。
TerrainSize SizeForImage(const HeightImage& image, float cell, float low, float high);

}  // namespace rm::terrain
