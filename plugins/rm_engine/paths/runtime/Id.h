#pragma once
// プラグイン「道」の ID - ここに 1 度だけ書く (plugin.json にも書き、起動時に突き合わせる)。
// 核はどの空間も物理も知らない: 物の位置と向きを読む / 書くのは、つなぎ 道 × 3D・道 × 2D が口
// rm_engine.path.space に差し出したもの (runtime/PathSpace.h。設計 docs/PATH.md)。

#include "core/PluginId.h"

namespace rm::path {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "paths"};

}  // namespace rm::path
