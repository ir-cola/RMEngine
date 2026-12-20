#pragma once
// プラグイン エフェクト の ID - ここに 1 度だけ書く (plugin.json にも書き、起動時に突き合わせる)。
// Effekseer 風のエフェクト (.rmeffect: 材料を時間の帯に並べる) のデータ・計算・板と輪の描画。設計 docs/EFFECTS.md。

#include "core/PluginId.h"

namespace rm::effects {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "effects"};

}  // namespace rm::effects
