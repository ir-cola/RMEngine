#include "rm_engine/decals/runtime/DecalCut.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rm::decals {

using space3d::operator+;
using space3d::operator-;
using space3d::operator*;

namespace {

using space3d::Mat4;
using space3d::MeshVertex;

// 切っている途中の点: 箱の中の場所・ワールドの場所・向き。
struct Corner {
    Vec3 local;
    Vec3 world;
    Vec3 normal;
};

Corner Mix(const Corner& a, const Corner& b, float t) {
    auto lerp = [t](Vec3 p, Vec3 q) { return Vec3{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.z + (q.z - p.z) * t}; };
    return {lerp(a.local, b.local), lerp(a.world, b.world), lerp(a.normal, b.normal)};
}

float Axis(Vec3 v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

// 多角形 `in` を、軸 `axis` の `sign` x 値 <= 0.5 の側に切る (Sutherland-Hodgman)。
void ClipPlane(const std::vector<Corner>& in, int axis, float sign, std::vector<Corner>& out) {
    out.clear();
    const size_t n = in.size();
    for (size_t i = 0; i < n; ++i) {
        const Corner& a = in[i];
        const Corner& b = in[(i + 1) % n];
        const float da = 0.5f - sign * Axis(a.local, axis);  // >= 0: 中
        const float db = 0.5f - sign * Axis(b.local, axis);
        if (da >= 0) out.push_back(a);
        if ((da >= 0) != (db >= 0)) out.push_back(Mix(a, b, da / (da - db)));
    }
}

// 行列の左上 3 x 3 の行列式 (鏡に映す行列なら負)。
float Determinant3(const Mat4& m) {
    const Vec3 x{m.m[0][0], m.m[0][1], m.m[0][2]}, y{m.m[1][0], m.m[1][1], m.m[1][2]}, z{m.m[2][0], m.m[2][1], m.m[2][2]};
    return space3d::Dot(space3d::Cross(x, y), z);
}

// 向きを `inverse` (位置の行列の逆) の転置で回す (大きさが軸ごとに違っても面に直角のまま)。
Vec3 NormalBy(const Mat4& inverse, Vec3 n) {
    return {inverse.m[0][0] * n.x + inverse.m[0][1] * n.y + inverse.m[0][2] * n.z, inverse.m[1][0] * n.x + inverse.m[1][1] * n.y + inverse.m[1][2] * n.z,
            inverse.m[2][0] * n.x + inverse.m[2][1] * n.y + inverse.m[2][2] * n.z};
}

// ワールドの三角形 1 つ (face: 面の向き、長さ 1) を切って `out` に足す。足した: true。
bool CutTriangle(const PreparedBox& box, const Corner (&tri)[3], Vec3 face, DecalPiece& out, std::vector<Corner>& a, std::vector<Corner>& b) {
    const std::optional<uint32_t> band = BandOf(space3d::Dot(face, box.up), box.cosStart, box.cosEnd);
    if (!band) return false;
    // 先に、箱の 1 つの面の外に 3 つとも出ていれば捨てる (ほとんどの三角形はここで終わる)。
    for (int axis = 0; axis < 3; ++axis) {
        bool allLow = true, allHigh = true;
        for (const Corner& c : tri) {
            const float v = Axis(c.local, axis);
            allLow = allLow && v < -0.5f;
            allHigh = allHigh && v > 0.5f;
        }
        if (allLow || allHigh) return false;
    }
    a.assign(std::begin(tri), std::end(tri));
    for (int axis = 0; axis < 3 && !a.empty(); ++axis) {
        ClipPlane(a, axis, 1.f, b);
        ClipPlane(b, axis, -1.f, a);
    }
    if (a.size() < 3) return false;
    const uint32_t first = static_cast<uint32_t>(out.vertices.size());
    for (const Corner& c : a) {
        MeshVertex v;
        v.position = c.world + face * box.lift;
        const Vec3 n = space3d::Normalize(c.normal);
        v.normal = space3d::Length(n) > 0.5f ? n : face;
        v.uv = {c.local.x + 0.5f, 0.5f - c.local.z};
        out.vertices.push_back(v);
    }
    std::vector<uint32_t>& list = out.bands[*band];
    for (uint32_t i = 1; i + 1 < a.size(); ++i) {
        list.push_back(first);
        list.push_back(first + i);
        list.push_back(first + i + 1);
    }
    return true;
}

}  // namespace

std::optional<PreparedBox> Prepare(const DecalBox& box) {
    const std::optional<Mat4> inv = space3d::Inverse(box.world);
    if (!inv) return std::nullopt;
    PreparedBox p;
    p.toBox = *inv;
    // 箱の上の面の向き: 箱の中の y が増える向き (ワールド) = 逆行列の 2 行目。
    p.up = space3d::Normalize({inv->m[0][1], inv->m[1][1], inv->m[2][1]});
    if (space3d::Length(p.up) < 0.5f) return std::nullopt;
    const float start = std::clamp(box.fadeStart, 0.f, kMaxFadeAngle);
    const float end = std::clamp(std::max(box.fadeEnd, start), start, kMaxFadeAngle);
    constexpr float kToRadians = std::numbers::pi_v<float> / 180.f;
    p.cosStart = std::cos(start * kToRadians);
    p.cosEnd = std::cos(end * kToRadians);
    p.lift = std::max(box.lift, 0.f);
    p.bounds = space3d::WorldBounds(box.world, {-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
    return p;
}

size_t DecalPiece::Triangles() const {
    size_t n = 0;
    for (const auto& b : bands) n += b.size() / 3;
    return n;
}

std::optional<uint32_t> BandOf(float cosine, float cosStart, float cosEnd) {
    if (!(cosine > 0) || cosine < cosEnd) return std::nullopt;
    if (cosine >= cosStart || cosStart <= cosEnd) return kFadeBands - 1;
    const float t = (cosine - cosEnd) / (cosStart - cosEnd);  // 0 (消える) .. 1 (濃い)
    const int band = static_cast<int>(std::ceil(t * static_cast<float>(kFadeBands))) - 1;
    return static_cast<uint32_t>(std::clamp(band, 0, static_cast<int>(kFadeBands) - 1));
}

float BandAlpha(uint32_t band) { return static_cast<float>(std::min(band, kFadeBands - 1) + 1) / static_cast<float>(kFadeBands); }

size_t CutMesh(const PreparedBox& box, std::span<const Vec3> positions, std::span<const Vec3> normals, std::span<const uint32_t> indices,
               const Mat4& meshToWorld, Vec3 min, Vec3 max, DecalPiece& out) {
    const space3d::Bounds placed = space3d::WorldBounds(meshToWorld, min, max);
    if (placed.max.x < box.bounds.min.x || placed.min.x > box.bounds.max.x || placed.max.y < box.bounds.min.y || placed.min.y > box.bounds.max.y ||
        placed.max.z < box.bounds.min.z || placed.min.z > box.bounds.max.z) {
        return 0;
    }
    const std::optional<Mat4> inv = space3d::Inverse(meshToWorld);
    if (!inv) return 0;
    const bool mirrored = Determinant3(meshToWorld) < 0;
    const bool hasNormals = normals.size() == positions.size();
    // メッシュの空間 -> 箱の空間 (1 回の行列で)。
    const Mat4 meshToBox = box.toBox * meshToWorld;
    std::vector<Corner> a, b;
    size_t added = 0;
    for (size_t t = 0; t + 2 < indices.size(); t += 3) {
        Corner tri[3];
        bool ok = true;
        for (int k = 0; k < 3; ++k) {
            const uint32_t i = indices[t + k];
            if (i >= positions.size()) {
                ok = false;
                break;
            }
            tri[k].local = space3d::TransformPoint(meshToBox, positions[i]);
            tri[k].world = space3d::TransformPoint(meshToWorld, positions[i]);
            tri[k].normal = hasNormals ? space3d::Normalize(NormalBy(*inv, normals[i])) : Vec3{};
        }
        if (!ok) continue;
        Vec3 face = space3d::Normalize(space3d::Cross(tri[1].world - tri[0].world, tri[2].world - tri[0].world));
        if (space3d::Length(face) < 0.5f) continue;  // (つぶれた三角形)
        if (mirrored) face = face * -1.f;
        if (CutTriangle(box, tri, face, out, a, b)) ++added;
    }
    return added;
}

Vec2 GroundGrid::Point(uint32_t i, uint32_t j) const {
    const float n = static_cast<float>(std::max(cells, 1u));
    return {min.x + (max.x - min.x) * static_cast<float>(i) / n, min.z + (max.z - min.z) * static_cast<float>(j) / n};
}

GroundGrid GroundGridOf(const PreparedBox& box, float step, uint32_t maxCells) {
    GroundGrid g;
    g.min = box.bounds.min;
    g.max = box.bounds.max;
    const float extent = std::max(g.max.x - g.min.x, g.max.z - g.min.z);
    const float cells = std::ceil(extent / std::max(step, 1e-3f));
    g.cells = static_cast<uint32_t>(std::clamp(cells, 1.f, static_cast<float>(std::max(maxCells, 1u))));
    return g;
}

size_t CutGround(const PreparedBox& box, const GroundGrid& grid, std::span<const float> heights, std::span<const Vec3> normals,
                 std::span<const uint8_t> has, DecalPiece& out) {
    const uint32_t n = grid.cells + 1;
    const size_t count = static_cast<size_t>(n) * n;
    if (grid.cells == 0 || heights.size() != count || normals.size() != count || has.size() != count) return 0;
    auto at = [&](uint32_t i, uint32_t j) { return static_cast<size_t>(j) * n + i; };
    std::vector<Corner> a, b;
    size_t added = 0;
    auto corner = [&](uint32_t i, uint32_t j) {
        const Vec2 xz = grid.Point(i, j);
        Corner c;
        c.world = {xz.x, heights[at(i, j)], xz.y};
        c.local = space3d::TransformPoint(box.toBox, c.world);
        c.normal = normals[at(i, j)];
        return c;
    };
    for (uint32_t j = 0; j < grid.cells; ++j) {
        for (uint32_t i = 0; i < grid.cells; ++i) {
            const uint32_t quad[4][2] = {{i, j}, {i + 1, j}, {i + 1, j + 1}, {i, j + 1}};
            bool all = true;
            for (const auto& q : quad) all = all && has[at(q[0], q[1])] != 0;
            if (!all) continue;
            const Corner c[4] = {corner(i, j), corner(i + 1, j), corner(i + 1, j + 1), corner(i, j + 1)};
            // 上から見て時計回り (= Cross(b - a, c - a) が上を向く。メッシュの表の向きと同じ)。
            for (const auto& idx : {std::array<int, 3>{0, 2, 1}, std::array<int, 3>{0, 3, 2}}) {
                const Corner tri[3] = {c[idx[0]], c[idx[1]], c[idx[2]]};
                Vec3 face = space3d::Normalize(space3d::Cross(tri[1].world - tri[0].world, tri[2].world - tri[0].world));
                if (face.y < 0) face = face * -1.f;  // 地面はいつも上を向く
                if (space3d::Length(face) < 0.5f) continue;
                if (CutTriangle(box, tri, face, out, a, b)) ++added;
            }
        }
    }
    return added;
}

space3d::MeshData ToMeshData(const DecalPiece& piece, const Mat4* worldToTarget) {
    space3d::MeshData m;
    std::optional<Mat4> back;  // 位置の行列の逆 (向きを回す)
    if (worldToTarget) back = space3d::Inverse(*worldToTarget);
    m.vertices.reserve(piece.vertices.size());
    for (const MeshVertex& v : piece.vertices) {
        MeshVertex w = v;
        if (worldToTarget) {
            w.position = space3d::TransformPoint(*worldToTarget, v.position);
            if (back) w.normal = space3d::Normalize(NormalBy(*back, v.normal));
        }
        m.vertices.push_back(w);
    }
    for (uint32_t k = 0; k < kFadeBands; ++k) {
        const auto& list = piece.bands[k];
        if (list.empty()) continue;
        space3d::MeshPart part;
        part.firstIndex = static_cast<uint32_t>(m.indices.size());
        part.indexCount = static_cast<uint32_t>(list.size());
        part.material = static_cast<int>(k);
        m.indices.insert(m.indices.end(), list.begin(), list.end());
        m.parts.push_back(part);
    }
    if (!m.vertices.empty()) {
        m.min = m.max = m.vertices.front().position;
        for (const MeshVertex& v : m.vertices) {
            m.min = {std::min(m.min.x, v.position.x), std::min(m.min.y, v.position.y), std::min(m.min.z, v.position.z)};
            m.max = {std::max(m.max.x, v.position.x), std::max(m.max.y, v.position.y), std::max(m.max.z, v.position.z)};
        }
    }
    return m;
}

Mat4 StampMatrix(Vec3 at, Vec3 normal, float spin, Vec3 size) {
    Vec3 y = space3d::Normalize(normal);
    if (space3d::Length(y) < 0.5f) y = {0, 1, 0};
    // 絵の上 (+Z) は、壁なら世界の上、床・天井なら世界の奥。
    const Vec3 ref = std::abs(y.y) < 0.99f ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
    Vec3 z = space3d::Normalize(ref - y * space3d::Dot(ref, y));
    Vec3 x = space3d::Cross(y, z);
    const float r = spin * std::numbers::pi_v<float> / 180.f, c = std::cos(r), s = std::sin(r);
    const Vec3 x2 = x * c + z * s, z2 = z * c - x * s;
    x = x2, z = z2;
    Mat4 m;
    m.m[0][0] = x.x * size.x, m.m[0][1] = x.y * size.x, m.m[0][2] = x.z * size.x;
    m.m[1][0] = y.x * size.y, m.m[1][1] = y.y * size.y, m.m[1][2] = y.z * size.y;
    m.m[2][0] = z.x * size.z, m.m[2][1] = z.y * size.z, m.m[2][2] = z.z * size.z;
    m.m[3][0] = at.x, m.m[3][1] = at.y, m.m[3][2] = at.z;
    return m;
}

}  // namespace rm::decals
