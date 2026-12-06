#pragma once
// マイカラーテーマパック (自分で色を決めるテーマ) の ID - ここに 1 回だけ書く (plugin.json にも書き、起動時に比べる)。

#include "core/PluginId.h"

namespace rm::theme_mycolor {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "theme_mycolor"};

}  // namespace rm::theme_mycolor
