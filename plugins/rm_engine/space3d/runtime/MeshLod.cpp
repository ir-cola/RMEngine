#include "rm_engine/space3d/runtime/MeshLod.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace rm::space3d {

int LodOfName(std::string_view name) {
    // 後ろの ".001" (Blender が同じ名前に付ける番号) は見ない。
    if (const size_t dot = name.rfind('.'); dot != std::string_view::npos && dot + 1 < name.size() &&
                                            std::all_of(name.begin() + static_cast<std::ptrdiff_t>(dot) + 1, name.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        name = name.substr(0, dot);
    }
    if (name.size() < 5) return 0;
    const char d = name.back();
    const std::string_view tag = name.substr(name.size() - 5, 4);
    auto up = [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; };
    if (d < '0' || d > '9' || tag[0] != '_' || up(tag[1]) != 'L' || up(tag[2]) != 'O' || up(tag[3]) != 'D') return 0;
    return d - '0';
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
