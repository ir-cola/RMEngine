#include "rm_engine/physics/runtime/CollisionLayers.h"

#include "rm_engine/game_production/runtime/GameSettings.h"

#include <algorithm>

namespace rm::physics {

namespace {

bool Same(const LayerPair& p, std::string_view a, std::string_view b) { return (p.a == a && p.b == b) || (p.a == b && p.b == a); }

}  // namespace

bool LayersApart(const CollisionLayers& layers, std::string_view a, std::string_view b) {
    return std::any_of(layers.apart.begin(), layers.apart.end(), [&](const LayerPair& p) { return Same(p, a, b); });
}

void SetLayersApart(CollisionLayers& layers, std::string_view a, std::string_view b, bool apart) {
    if (apart == LayersApart(layers, a, b)) return;
    if (apart) {
        layers.apart.push_back({std::string(a), std::string(b)});
    } else {
        std::erase_if(layers.apart, [&](const LayerPair& p) { return Same(p, a, b); });
    }
}

int CollisionLayerOf(const std::vector<std::string>& names, std::string_view layer) {
    const int n = game_production::LayerNumber(names, layer);
    return n > 0 && n < kMaxLayers ? n : 0;
}

CollisionTable MakeCollisionTable(const std::vector<std::string>& names, const CollisionLayers& layers) {
    CollisionTable t;
    for (const LayerPair& p : layers.apart) {
        // (今の一覧に無い名前の組は使わない: 既定の組にしてしまわない)
        const int a = game_production::LayerNumber(names, p.a), b = game_production::LayerNumber(names, p.b);
        if (a < 0 || b < 0 || a >= kMaxLayers || b >= kMaxLayers) continue;
        t.hits[static_cast<size_t>(a)] &= ~(1u << b);
        t.hits[static_cast<size_t>(b)] &= ~(1u << a);
    }
    return t;
}

}  // namespace rm::physics
