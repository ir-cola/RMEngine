#pragma once
// つなぎ 乗り物 × 音 の ID - ここに 1 度だけ書く (plugin.json にも書き、起動時に突き合わせる)。

#include "core/PluginId.h"

namespace rm::vehicles_x_audio {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "vehicles_x_audio"};

}  // namespace rm::vehicles_x_audio
