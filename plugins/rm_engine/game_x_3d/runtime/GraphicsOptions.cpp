#include "rm_engine/game_x_3d/runtime/GraphicsOptions.h"

#include "rm_engine/game_production/runtime/PlayerOptions.h"

#include <algorithm>
#include <cmath>

namespace rm::game_x_3d {

float QualityDetail(GraphicsQuality q) {
    switch (q) {
        case GraphicsQuality::Low: return 0.5f;
        case GraphicsQuality::High: return 2.f;
        default: return 1.f;
    }
}

float LodBiasOf(const game_production::GraphicsSettings& settings, const game_production::PlayerOptions* options) {
    if (settings.playerChooses && options && options->Has(kGraphicsOptionGroup)) {
        return QualityDetail(options->Get<GraphicsOptions>(kGraphicsOptionGroup).quality);
    }
    return std::isfinite(settings.lodDetail) ? std::clamp(settings.lodDetail, 0.5f, 2.f) : 1.f;
}

}  // namespace rm::game_x_3d
