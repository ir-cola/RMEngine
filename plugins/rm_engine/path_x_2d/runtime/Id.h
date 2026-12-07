#pragma once
// つなぎ 道 × 2D (docs/PATH.md 4 章): 2D の物 (Transform 2D) の位置と向きを道の口に差し出す。エディターでは道の線と点をシーンビューに出し、点をドラッグで動かす。
// ID はここに 1 か所だけ書く (と plugin.json に)。

#include "core/PluginId.h"

namespace rm::path_x_2d {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "path_x_2d"};

}  // namespace rm::path_x_2d
