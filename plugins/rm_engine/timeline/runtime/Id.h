#pragma once
// プラグイン タイムライン の ID - ここに 1 度だけ書く (plugin.json にも書き、起動時に突き合わせる)。
// 物の値を読む・書くのは Tween の口 (rm_engine.tween.target) のつなぎ。設計 docs/TIMELINE.md。

#include "core/PluginId.h"

namespace rm::timeline {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "timeline"};

}  // namespace rm::timeline
