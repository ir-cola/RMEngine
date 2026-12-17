#include "rm_engine/space3d/editor/MeshSimplify.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

#pragma warning(push, 0)
#include <meshoptimizer.h>
#pragma warning(pop)

namespace rm::space3d {

namespace {
// 前の段からこれより減らない段は作らない。
constexpr float kLodMinGain = 0.85f;
// 法線と UV の違いの効き方 (meshopt_simplifyWithAttributes の重み。MeshVertex の normal (3) と uv (2) は並んでいる)。
constexpr float kAttributeWeights[5] = {0.5f, 0.5f, 0.5f, 1.f, 1.f};
static_assert(offsetof(MeshVertex, uv) == offsetof(MeshVertex, normal) + 3 * sizeof(float));
}  // namespace

MeshLod SimplifyMesh(const MeshData& mesh, float ratio, const MeshLod* from) {
    MeshLod out;
    const float r = std::isfinite(ratio) ? std::clamp(ratio, 0.f, 1.f) : 1.f;
    const bool lockBorders = mesh.parts.size() > 1;  // (部品の縁を動かさない: 材質の間に隙間が開かない)
    std::vector<uint32_t> part, done;
    for (size_t k = 0; k < mesh.parts.size(); ++k) {
        const MeshPart& p0 = mesh.parts[k];
        const bool useFrom = from && k < from->parts.size();
        const std::vector<uint32_t>& src = useFrom ? from->indices : mesh.indices;
        const MeshPart p = useFrom ? from->parts[k] : p0;
        MeshPart made{static_cast<uint32_t>(out.indices.size()), 0, p0.material};
        const size_t first = std::min<size_t>(p.firstIndex, src.size());
        const size_t count = std::min<size_t>(p.indexCount, src.size() - first) / 3 * 3;
        part.assign(src.begin() + static_cast<std::ptrdiff_t>(first), src.begin() + static_cast<std::ptrdiff_t>(first + count));
        const size_t target = std::max<size_t>(3, static_cast<size_t>(std::floor(static_cast<double>(p0.indexCount / 3) * r)) * 3);
        if (part.size() > target && !mesh.vertices.empty()) {
            done.resize(part.size());
            const float* positions = &mesh.vertices[0].position.x;
            const float* attributes = &mesh.vertices[0].normal.x;
            // 目標の数まで減らす (誤差の上限は形の大きさそのもの: 数を優先する。粗さは画面の大きさで選ぶ)。
            const size_t n = meshopt_simplifyWithAttributes(done.data(), part.data(), part.size(), positions, mesh.vertices.size(), sizeof(MeshVertex),
                                                            attributes, sizeof(MeshVertex), kAttributeWeights, 5, nullptr, target, 1.f,
                                                            lockBorders ? meshopt_SimplifyLockBorder : 0u, nullptr);
            done.resize(n);
            if (!done.empty()) meshopt_optimizeVertexCache(done.data(), done.data(), done.size(), mesh.vertices.size());
            part.swap(done);
        }
        out.indices.insert(out.indices.end(), part.begin(), part.end());
        made.indexCount = static_cast<uint32_t>(part.size());
        out.parts.push_back(made);
    }
    return out;
}

void MakeLods(MeshData& mesh, const LodOptions& o) {
    if (!o.on || mesh.parts.empty()) {
        mesh.lods.clear();
        mesh.lodCull = o.on ? o.cull : 0.f;
        return;
    }
    if (!mesh.lods.empty() && LodsValid(mesh)) {  // (自分で作った段)
        ApplyLodScreens(mesh, o);
        return;
    }
    mesh.lods.clear();
    mesh.lodCull = o.cull;
    if (mesh.indices.size() / 3 < kLodMinTriangles) return;
    size_t before = mesh.indices.size() / 3;
    for (int k = 0; k < o.levels; ++k) {
        MeshLod lod = SimplifyMesh(mesh, o.ratio[static_cast<size_t>(k)], mesh.lods.empty() ? nullptr : &mesh.lods.back());
        const size_t now = lod.indices.size() / 3;
        if (now == 0 || static_cast<float>(now) > static_cast<float>(before) * kLodMinGain) break;
        lod.screenSize = o.screen[static_cast<size_t>(k)];
        mesh.lods.push_back(std::move(lod));
        before = now;
    }
}

}  // namespace rm::space3d
