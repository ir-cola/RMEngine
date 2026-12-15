#pragma once
// プラグイン デカール の ID - ここに 1 度だけ書く (plugin.json にも書き、起動時に突き合わせる)。
// 箱に入る面を切り出して絵を貼る (弾の跡・影の印。docs/DECALS.md)。

#include "core/PluginId.h"

namespace rm::decals {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "decals"};

}  // namespace rm::decals
