#pragma once
// プラグイン 乗り物 の ID - ここに 1 度だけ書く (plugin.json にも書き、起動時に突き合わせる)。
// 車・バイクは Jolt の VehicleConstraint (物理の JoltAccess.h)、飛行機は剛体に力をかける (docs/VEHICLES.md)。

#include "core/PluginId.h"

namespace rm::vehicles {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "vehicles"};

}  // namespace rm::vehicles
