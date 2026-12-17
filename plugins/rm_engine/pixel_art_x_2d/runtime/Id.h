#pragma once
// つなぎ ドット絵 × 2D: ゲームの設定に「ドットの画面」を足し、2D のゲームの絵を小さな画面に描いて整数倍で広げる
// (ゲーム制作 × 2D の口 kPixelView2DPoint)。ID はここに 1 か所だけ書く (と plugin.json に)。

#include "core/PluginId.h"

namespace rm::pixel_art_x_2d {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "pixel_art_x_2d"};

}  // namespace rm::pixel_art_x_2d
