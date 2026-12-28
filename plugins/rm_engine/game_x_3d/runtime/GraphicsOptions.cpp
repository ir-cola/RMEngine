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

GraphicsOptions GraphicsDefaultsOf(const game_production::GraphicsSettings& settings) {
    const float d = std::isfinite(settings.lodDetail) ? std::clamp(settings.lodDetail, 0.5f, 2.f) : 1.f;
    GraphicsOptions o;
    // (細かさは掛け算なので、比で近い方: 0.5 と 1 の境は √0.5、1 と 2 の境は √2)
    o.quality = d < 0.7071f ? GraphicsQuality::Low : d > 1.4142f ? GraphicsQuality::High : GraphicsQuality::Middle;
    o.renderScale = RenderScaleOf(settings, nullptr);
    return o;
}

float LodBiasOf(const game_production::GraphicsSettings& settings, const game_production::PlayerOptions* options) {
    if (settings.playerChooses && options) {
        if (const GraphicsOptions* g = options->Get<GraphicsOptions>()) return QualityDetail(g->quality);
    }
    return std::isfinite(settings.lodDetail) ? std::clamp(settings.lodDetail, 0.5f, 2.f) : 1.f;
}

GraphicsQuality GrassOf(const game_production::GraphicsSettings& settings, const game_production::PlayerOptions* options) {
    if (settings.playerChooses && options) {
        if (const GraphicsOptions* g = options->Get<GraphicsOptions>()) return g->grass;
    }
    return GraphicsQuality::Middle;
}

int RenderScaleOf(const game_production::GraphicsSettings& settings, const game_production::PlayerOptions* options) {
    const GraphicsOptions* g = options ? options->Get<GraphicsOptions>() : nullptr;
    return std::clamp(g ? g->renderScale : settings.renderScale, 50, 100);
}

uint32_t ScaledPixels(uint32_t pixels, int percent) {
    return std::max(1u, static_cast<uint32_t>(std::lround(static_cast<double>(pixels) * percent / 100.0)));
}

}  // namespace rm::game_x_3d
