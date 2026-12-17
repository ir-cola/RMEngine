#pragma once
// プラグイン「ドット絵」(docs/NEXT_DESIGN.md 8-b): ドット絵のゲーム向けに、ほかの機能の見え方を変える。
// これ自身はどの機能も知らない純粋な計算 (PixelMath.h) だけを持ち、変えるのはつなぎ (ドット絵 × 2D …) が
// 元の機能の口を使って行う。ID はここに 1 か所だけ書く (と plugin.json に)。

#include "core/PluginId.h"

namespace rm::pixel_art {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "pixel_art"};

}  // namespace rm::pixel_art
