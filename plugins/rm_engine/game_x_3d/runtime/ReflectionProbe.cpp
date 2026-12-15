#include "rm_engine/game_x_3d/runtime/ReflectionProbe.h"

#include <algorithm>
#include <cmath>

namespace rm::game_x_3d {

uint32_t ProbePixels(ProbeResolution r) {
    switch (r) {
        case ProbeResolution::Low: return 64;
        case ProbeResolution::High: return 256;
        case ProbeResolution::Middle: break;
    }
    return 128;
}

space3d::ProbeDraw ToProbeDraw(const ReflectionProbe& probe, const space3d::Mat4& world, int id) {
    space3d::ProbeDraw d;
    d.id = static_cast<uint64_t>(static_cast<uint32_t>(id));
    d.position = space3d::TransformPoint(world, {0, 0, 0});
    d.size = {std::fabs(probe.size.x), std::fabs(probe.size.y), std::fabs(probe.size.z)};
    d.blend = std::max(probe.blend, 0.f);
    d.boxProjection = probe.boxProjection;
    d.intensity = std::max(probe.intensity, 0.f);
    d.importance = probe.importance;
    d.resolution = ProbePixels(probe.resolution);
    d.update = probe.bake == ProbeBake::EveryFrame ? space3d::ProbeUpdate::EveryFrame
               : probe.bake == ProbeBake::File      ? space3d::ProbeUpdate::File
                                                    : space3d::ProbeUpdate::Once;  // (File の絵 baked は呼ぶ側が読む)
    return d;
}

}  // namespace rm::game_x_3d
