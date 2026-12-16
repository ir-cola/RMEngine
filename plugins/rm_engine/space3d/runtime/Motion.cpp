// 動きの純粋な計算: Motion.h を見ること。HLSL の同じもの (PostEffects.cpp の kPostHlsl3・kPostHlsl4・Velocity.cpp) と合わせる。

#include "rm_engine/space3d/runtime/Motion.h"

#include "rm_engine/space3d/runtime/PostMath.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rm::space3d {

namespace {

// Halton 列の `index` 番目 (1 から)、基数 `base`: 0..1。
float Halton(uint32_t index, uint32_t base) {
    float f = 1.f, r = 0.f;
    while (index > 0) {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(index % base);
        index /= base;
    }
    return r;
}

}  // namespace

Vec2 TaaJitter(uint32_t frame) {
    const uint32_t k = frame % kJitterCount + 1;
    return {Halton(k, 2) - 0.5f, Halton(k, 3) - 0.5f};
}

Mat4 JitterProjection(const Mat4& projection, Vec2 pixels, uint32_t width, uint32_t height) {
    if (width == 0 || height == 0) return projection;
    // クリップの x に dx * w を足すと、割り算の後の x (NDC) が dx だけ動く。NDC の 1 ピクセルは 2 / 幅 (y は上が +)。
    const float dx = 2.f * pixels.x / static_cast<float>(width);
    const float dy = -2.f * pixels.y / static_cast<float>(height);
    Mat4 out = projection;
    for (int c = 0; c < 4; ++c) {
        out.m[c][0] += dx * projection.m[c][3];
        out.m[c][1] += dy * projection.m[c][3];
    }
    return out;
}

const MotionMemory::Before* MotionMemory::Find(uint64_t id) const {
    const auto it = before_.find(id);
    return it != before_.end() ? &it->second : nullptr;
}

void MotionMemory::Remember(uint64_t id, const Mat4& world, std::span<const BoneMatrix> bones) {
    Before& b = now_[id];
    b.world = world;
    b.bones.assign(bones.begin(), bones.end());
}

void MotionMemory::NextFrame() {
    std::swap(before_, now_);
    now_.clear();
}

void MotionMemory::Forget() {
    before_.clear();
    now_.clear();
}

bool Moved(const MotionMemory::Before& before, const Mat4& world, std::span<const BoneMatrix> bones) {
    if (std::memcmp(&before.world, &world, sizeof(Mat4)) != 0) return true;
    if (before.bones.size() != bones.size()) return true;
    return !bones.empty() && std::memcmp(before.bones.data(), bones.data(), bones.size_bytes()) != 0;
}

float TaaCurrentWeight(float speedPixels) {
    const float t = std::isfinite(speedPixels) ? std::clamp(speedPixels / kTaaFastPixels, 0.f, 1.f) : 1.f;
    return kTaaStill + (kTaaMoving - kTaaStill) * t;
}

Vec3 ToYCoCg(Vec3 c) {
    return {c.x * 0.25f + c.y * 0.5f + c.z * 0.25f, c.x * 0.5f - c.z * 0.5f, -c.x * 0.25f + c.y * 0.5f - c.z * 0.25f};
}

Vec3 FromYCoCg(Vec3 c) { return {c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z}; }

Vec3 TaaCompress(Vec3 c) {
    const float k = 1.f / (1.f + std::max(Luminance(c), 0.f));
    return {c.x * k, c.y * k, c.z * k};
}

Vec3 TaaExpand(Vec3 c) {
    const float k = 1.f / std::max(1.f - Luminance(c), 1e-4f);
    return {c.x * k, c.y * k, c.z * k};
}

Vec3 ClipToBox(Vec3 history, Vec3 center, Vec3 extent) {
    const Vec3 v{history.x - center.x, history.y - center.y, history.z - center.z};
    auto part = [](float d, float e) { return std::fabs(d) / std::max(e, 1e-6f); };
    const float m = std::max({part(v.x, extent.x), part(v.y, extent.y), part(v.z, extent.z)});
    if (!(m > 1.f)) return history;
    return {center.x + v.x / m, center.y + v.y / m, center.z + v.z / m};
}

uint32_t MotionTiles(uint32_t size) { return std::max(1u, (size + kMotionTile - 1) / kMotionTile); }

}  // namespace rm::space3d
