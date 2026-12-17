#include "rm_engine/space3d/runtime/MeshLod.h"

#include "core/asset/ImportSettings.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace rm::space3d {

LodOptions LodOptionsOf(const asset::ModelImport& imp) {
    LodOptions o;
    o.on = imp.lod;
    o.levels = std::clamp(imp.lodLevels, 1, kMaxLods);
    o.ratio = {imp.lodRatio1, imp.lodRatio2, imp.lodRatio3};
    o.screen = {imp.lodScreen1, imp.lodScreen2, imp.lodScreen3};
    for (float& r : o.ratio) r = std::isfinite(r) ? std::clamp(r, 0.01f, 1.f) : 1.f;
    for (float& s : o.screen) s = std::isfinite(s) ? std::clamp(s, 0.f, 1.f) : 0.f;
    o.cull = std::isfinite(imp.lodCull) ? std::clamp(imp.lodCull, 0.f, 1.f) : 0.f;
    return o;
}

bool LodsValid(const MeshData& mesh) {
    if (mesh.lods.size() > static_cast<size_t>(kMaxLods)) return false;
    for (const MeshLod& l : mesh.lods) {
        if (l.parts.size() != mesh.parts.size() || l.indices.size() % 3 != 0) return false;
        for (const uint32_t i : l.indices) {
            if (i >= mesh.vertices.size()) return false;
        }
        for (size_t k = 0; k < l.parts.size(); ++k) {
            const MeshPart& p = l.parts[k];
            if (static_cast<uint64_t>(p.firstIndex) + p.indexCount > l.indices.size() || p.material != mesh.parts[k].material) return false;
        }
    }
    return true;
}

size_t LodTriangles(const MeshData& mesh, int lod) {
    if (lod == 0) return mesh.indices.size() / 3;
    if (lod < 0 || static_cast<size_t>(lod) > mesh.lods.size()) return 0;
    return mesh.lods[static_cast<size_t>(lod - 1)].indices.size() / 3;
}

void ApplyLodScreens(MeshData& mesh, const LodOptions& o) {
    if (mesh.lods.size() > static_cast<size_t>(o.levels)) mesh.lods.resize(static_cast<size_t>(o.levels));
    for (size_t k = 0; k < mesh.lods.size(); ++k) mesh.lods[k].screenSize = o.screen[k];
    mesh.lodCull = o.cull;
}

int SelectLod(float size, std::span<const float> screens, float bias, float cull, int current) {
    if (!std::isfinite(size)) return 0;
    const float b = std::isfinite(bias) ? std::clamp(bias, kLodBiasMin, kLodBiasMax) : 1.f;
    const float s = size * b;
    // 段 k (1..) にする: 大きさが段 k の境目より小さい。今より細かい段へは、境目より少し大きくなってから。
    const int cur = current == -1 ? static_cast<int>(screens.size()) + 1 : current;  // (描かない: どの段より粗い)
    auto below = [&](float edge, int level) { return s < (cur >= level ? edge * kLodHysteresis : edge); };
    if (cull > 0 && below(cull, static_cast<int>(screens.size()) + 1)) return -1;
    int lod = 0;
    for (size_t k = 0; k < screens.size(); ++k) {
        if (!below(screens[k], static_cast<int>(k) + 1)) break;
        lod = static_cast<int>(k) + 1;
    }
    return lod;
}

void StepLodFade(LodFade& f, int target, float dt, float seconds) {
    if (f.shown == -2) {  // (最初: 混ぜない)
        f.shown = target;
        f.from = -2;
        f.t = 1;
        return;
    }
    if (target != f.shown) {
        if (f.Fading() && target == f.from) {  // (混ぜている途中で前の段へ戻る: 今の混ぜ具合から逆に)
            std::swap(f.shown, f.from);
            f.t = 1 - f.t;
        } else {
            f.from = f.shown;
            f.shown = target;
            f.t = 0;
        }
    }
    if (f.from == -2) return;
    f.t += seconds > 0 && std::isfinite(dt) ? std::max(dt, 0.f) / seconds : 1.f;
    if (f.t >= 1) {
        f.t = 1;
        f.from = -2;
    }
}

float DitherValue(bool incoming, float t) {
    const float c = std::isfinite(t) ? std::clamp(t, 0.f, 1.f) : 1.f;
    return incoming ? 1 + c : -(1 + c);
}

bool DitherKeeps(float value, float d) {
    if (value == 0) return true;
    const float t = std::fabs(value) - 1;
    return value > 0 ? d < t : d >= t;
}

float DitherAt(uint32_t x, uint32_t y) {
    static constexpr uint32_t kBayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    return (static_cast<float>(kBayer[(y & 3) * 4 + (x & 3)]) + 0.5f) / 16.f;
}

namespace {
struct Fnv {
    uint64_t h = 1469598103934665603ull;
    void Bytes(const void* p, size_t n) {
        const auto* b = static_cast<const unsigned char*>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    }
    template <class T>
    void Value(const T& v) {
        Bytes(&v, sizeof(v));
    }
};
}  // namespace

uint64_t LodCacheKey(const MeshData& mesh, const LodOptions& o) {
    Fnv f;
    f.Value(kLodBuildVersion);
    f.Value(static_cast<uint64_t>(mesh.vertices.size()));
    if (!mesh.vertices.empty()) f.Bytes(mesh.vertices.data(), mesh.vertices.size() * sizeof(MeshVertex));
    f.Value(static_cast<uint64_t>(mesh.indices.size()));
    if (!mesh.indices.empty()) f.Bytes(mesh.indices.data(), mesh.indices.size() * sizeof(uint32_t));
    for (const MeshPart& p : mesh.parts) {
        f.Value(p.firstIndex);
        f.Value(p.indexCount);
        f.Value(p.material);
    }
    f.Value(o.on);
    f.Value(o.levels);
    for (const float r : o.ratio) f.Value(r);
    return f.h;  // (画面の大きさと消す大きさは鍵に入れない: 読んだ後に ApplyLodScreens でかける)
}

}  // namespace rm::space3d
