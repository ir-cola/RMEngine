#pragma once
// つなぎ 道 × 3D (docs/PATH.md 4 章): 3D の物 (Transform) の位置と向きを道の口に差し出す。エディターでは道の線と点をシーンビューに出し、点をドラッグで動かす。
// ID はここに 1 か所だけ書く (と plugin.json に)。

#include "core/PluginId.h"

namespace rm::path_x_3d {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "path_x_3d"};

}  // namespace rm::path_x_3d
