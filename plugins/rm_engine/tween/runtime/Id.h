#pragma once
// プラグイン Tween の ID - ここに 1 度だけ書く (plugin.json にも書き、起動時に突き合わせる)。
// 核はどの空間も知らない: 位置・回転・大きさ・色を読む / 書くのは、つなぎ Tween × 3D・Tween × 2D が口
// rm_engine.tween.target に差し出したもの (runtime/TweenTarget.h。設計 docs/TWEEN.md)。

#include "core/PluginId.h"

namespace rm::tween {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "tween"};

}  // namespace rm::tween
