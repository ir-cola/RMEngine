#pragma once
// プラグイン 簡易操作 の ID - ここに 1 度だけ書く (plugin.json にも書き、起動時に突き合わせる)。
// 中身は 2D と 3D で同じ純粋な計算 (sdk/RMEasy.h) だけ。テンプレートのスクリプト (簡易移動・簡易カメラ) は
// つなぎ 簡易操作 × 3D (と、あとで × 2D) にある (docs/NEXT_DESIGN.md 6-c)。

#include "core/PluginId.h"

namespace rm::easy_controls {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "easy_controls"};

}  // namespace rm::easy_controls
