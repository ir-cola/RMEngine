#include "rm_engine/decals/runtime/DecalStamps.h"

#include <algorithm>

namespace rm::decals {

uint64_t AddStamp(DecalStamps& stamps, const space3d::Mat4& box, int keep) {
    DecalStamp s;
    s.serial = stamps.next++;
    s.box = box;
    stamps.list.push_back(std::move(s));
    const size_t limit = static_cast<size_t>(std::clamp(keep, 1, kMaxStamps));
    while (stamps.list.size() > limit) stamps.list.pop_front();
    return stamps.list.back().serial;
}

void AgeStamps(DecalStamps& stamps, float dt, float life) {
    const float step = dt > 0 ? dt : 0.f;
    for (DecalStamp& s : stamps.list) s.age += step;
    if (life > 0) std::erase_if(stamps.list, [life](const DecalStamp& s) { return s.age >= life; });
}

float StampAlpha(float age, float life, float fadeOut) {
    if (!(life > 0)) return 1.f;
    const float left = life - age;
    if (left <= 0) return 0.f;
    if (!(fadeOut > 0) || left >= fadeOut) return 1.f;
    return std::clamp(left / fadeOut, 0.f, 1.f);
}

}  // namespace rm::decals
