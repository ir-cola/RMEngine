#include "rm_engine/space3d/runtime/Morph.h"

#include <algorithm>
#include <cmath>

namespace rm::space3d {

void MorphVertex(uint32_t index, Vec3& position, Vec3& normal, std::span<const float> weights, std::span<const MorphTarget> targets) {
    Vec3 n = normal;
    bool bent = false;
    for (size_t k = 0; k < targets.size() && k < weights.size(); ++k) {
        const float w = weights[k];
        if (w == 0 || !std::isfinite(w)) continue;
        const MorphTarget& t = targets[k];
        const auto it = std::lower_bound(t.vertices.begin(), t.vertices.end(), index);
        if (it == t.vertices.end() || *it != index) continue;
        const size_t i = static_cast<size_t>(it - t.vertices.begin());
        if (i < t.position.size()) position = {position.x + t.position[i].x * w, position.y + t.position[i].y * w, position.z + t.position[i].z * w};
        if (i < t.normal.size()) {
            n = {n.x + t.normal[i].x * w, n.y + t.normal[i].y * w, n.z + t.normal[i].z * w};
            bent = true;
        }
    }
    if (bent) {
        const float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        if (len > 1e-12f) normal = {n.x / len, n.y / len, n.z / len};
    }
}

float MorphReach(const MorphTarget& target) {
    float best = 0;
    for (const Vec3& d : target.position) best = std::max(best, std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z));
    return best;
}

void SortMorph(MorphTarget& target, size_t vertexCount) {
    const size_t n = std::min(target.vertices.size(), target.position.size());
    const bool normals = !target.normal.empty();
    bool sorted = target.vertices.size() == n && target.position.size() == n && (!normals || target.normal.size() == n);
    for (size_t i = 0; sorted && i < n; ++i) {
        sorted = target.vertices[i] < vertexCount && (i == 0 || target.vertices[i - 1] < target.vertices[i]);
    }
    if (sorted) return;
    std::vector<size_t> order;
    order.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        if (target.vertices[i] < vertexCount) order.push_back(i);
    }
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return target.vertices[a] < target.vertices[b]; });
    MorphTarget out;
    out.vertices.reserve(order.size());
    out.position.reserve(order.size());
    if (normals) out.normal.reserve(order.size());
    for (const size_t i : order) {
        const Vec3 p = target.position[i];
        const Vec3 e = i < target.normal.size() ? target.normal[i] : Vec3{};
        if (!out.vertices.empty() && out.vertices.back() == target.vertices[i]) {
            Vec3& q = out.position.back();
            q = {q.x + p.x, q.y + p.y, q.z + p.z};
            if (normals) {
                Vec3& f = out.normal.back();
                f = {f.x + e.x, f.y + e.y, f.z + e.z};
            }
            continue;
        }
        out.vertices.push_back(target.vertices[i]);
        out.position.push_back(p);
        if (normals) out.normal.push_back(e);
    }
    target.vertices = std::move(out.vertices);
    target.position = std::move(out.position);
    target.normal = std::move(out.normal);
}

int FindMorph(std::span<const MorphTarget> targets, std::string_view name) {
    for (size_t i = 0; i < targets.size(); ++i) {
        if (targets[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

}  // namespace rm::space3d
