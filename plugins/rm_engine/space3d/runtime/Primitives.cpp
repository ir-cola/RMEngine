#include "rm_engine/space3d/runtime/Primitives.h"

#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace rm::space3d {

namespace {

constexpr int kAround = 32;  // 丸い形を 1 周する分割数
constexpr int kArc = 8;      // 4 分の 1 円の輪の数 (球: 極から極まで 2 x kArc 個の輪)

// 箱: 6 面 x 角 4 つ (各面が自分の法線を持つ)、1 面に三角形 2 つ。
MeshData Box() {
    MeshData m;
    const float n[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int f = 0; f < 6; ++f) {
        // 面を横切る 2 つの軸。
        const int a = n[f][0] != 0 ? 1 : 0;
        const int b = n[f][2] != 0 ? 1 : 2;
        for (int k = 0; k < 4; ++k) {
            float p[3] = {n[f][0] * 0.5f, n[f][1] * 0.5f, n[f][2] * 0.5f};
            p[a] = (k == 1 || k == 2) ? 0.5f : -0.5f;
            p[b] = (k >= 2) ? 0.5f : -0.5f;
            m.vertices.push_back({{p[0], p[1], p[2]}, {n[f][0], n[f][1], n[f][2]}, {(k == 1 || k == 2) ? 1.f : 0.f, k >= 2 ? 1.f : 0.f}});
        }
        const uint32_t base = static_cast<uint32_t>(f * 4);
        for (const uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) m.indices.push_back(base + k);
    }
    return m;
}

// Y のまわりに回した形の輪 1 つ: 軸からの距離、高さ、そこでの法線 (軸から離れる向きの成分と、
// 上向きの成分)。v: 絵の V。
struct Ring {
    float r, y, nr, ny, v;
};

// 輪を上から下へ、Y のまわりに 1 周させたもの (継ぎ目は頂点を 2 回持つ: U が 0 と 1)。
// 半径 0 の輪 (極) には、面積の無い三角形はできない。
void Revolve(MeshData& m, const std::vector<Ring>& rings) {
    const uint32_t base = static_cast<uint32_t>(m.vertices.size());
    for (const Ring& ring : rings) {
        for (int j = 0; j <= kAround; ++j) {
            const float a = 2.f * std::numbers::pi_v<float> * static_cast<float>(j) / kAround;
            const float s = std::sin(a), c = std::cos(a);
            m.vertices.push_back({{ring.r * s, ring.y, ring.r * c}, {ring.nr * s, ring.ny, ring.nr * c}, {static_cast<float>(j) / kAround, ring.v}});
        }
    }
    const uint32_t row = kAround + 1;
    for (size_t i = 0; i + 1 < rings.size(); ++i) {
        for (uint32_t j = 0; j < kAround; ++j) {
            const uint32_t a = base + static_cast<uint32_t>(i) * row + j, b = a + row, c = b + 1, d = a + 1;
            if (rings[i + 1].r > 1e-6f) m.indices.insert(m.indices.end(), {a, b, c});
            if (rings[i].r > 1e-6f) m.indices.insert(m.indices.end(), {a, c, d});
        }
    }
}

// 高さ y にある、上向き (up) または下向きの平らな丸いふた。
void Lid(MeshData& m, float radius, float y, bool up) {
    const uint32_t center = static_cast<uint32_t>(m.vertices.size());
    const float ny = up ? 1.f : -1.f;
    m.vertices.push_back({{0, y, 0}, {0, ny, 0}, {0.5f, 0.5f}});
    for (int j = 0; j <= kAround; ++j) {
        const float a = 2.f * std::numbers::pi_v<float> * static_cast<float>(j) / kAround;
        const float s = std::sin(a), c = std::cos(a);
        m.vertices.push_back({{radius * s, y, radius * c}, {0, ny, 0}, {0.5f + 0.5f * s, 0.5f - 0.5f * c * ny}});
    }
    for (uint32_t j = 0; j < kAround; ++j) {
        const uint32_t p = center + 1 + j, q = p + 1;
        if (up) {
            m.indices.insert(m.indices.end(), {center, p, q});
        } else {
            m.indices.insert(m.indices.end(), {center, q, p});
        }
    }
}

// 輪でできた 4 分の 1 円: 角度 `from` から `to` まで (0 = 上の極、pi/2 = 一番広い所)、半径
// 0.5、中心は高さ `centerY`。V は v0 から v1 まで。
void Arc(std::vector<Ring>& rings, float from, float to, float centerY, float v0, float v1, bool skipFirst) {
    for (int k = skipFirst ? 1 : 0; k <= kArc; ++k) {
        const float t = static_cast<float>(k) / kArc;
        const float a = from + (to - from) * t;
        const float s = std::sin(a), c = std::cos(a);
        rings.push_back({0.5f * s, centerY + 0.5f * c, s, c, v0 + (v1 - v0) * t});
    }
}

MeshData Sphere() {
    MeshData m;
    std::vector<Ring> rings;
    const float half = std::numbers::pi_v<float> * 0.5f;
    Arc(rings, 0, half, 0, 0, 0.5f, false);
    Arc(rings, half, 2 * half, 0, 0.5f, 1, true);
    Revolve(m, rings);
    return m;
}

MeshData Cylinder() {
    MeshData m;
    Revolve(m, {{0.5f, 0.5f, 1, 0, 0}, {0.5f, -0.5f, 1, 0, 1}});
    Lid(m, 0.5f, 0.5f, true);
    Lid(m, 0.5f, -0.5f, false);
    return m;
}

MeshData Capsule() {
    MeshData m;
    std::vector<Ring> rings;
    const float half = std::numbers::pi_v<float> * 0.5f;
    // (V は高さに沿って: 両端が 4 分の 1 ずつ、まっすぐな部分が半分)
    Arc(rings, 0, half, 0.5f, 0, 0.25f, false);
    Arc(rings, half, 2 * half, -0.5f, 0.75f, 1, false);
    Revolve(m, rings);
    return m;
}

// 円錐: 先 (半径 0 の輪) から底の輪まで回し、底にふた。側面の法線は斜面に直角 (外へ 1・上へ 0.5 の割合)。
MeshData Cone() {
    MeshData m;
    const float len = std::sqrt(1.f + 0.25f);
    const float nr = 1.f / len, ny = 0.5f / len;
    Revolve(m, {{0.f, 0.5f, nr, ny, 0}, {0.5f, -0.5f, nr, ny, 1}});
    Lid(m, 0.5f, -0.5f, false);
    return m;
}

// 四角錐: 底の正方形 (2 つの三角形) と、4 つの三角の面 (面ごとに自分の法線を持つ: 平らに見える)。
MeshData Pyramid() {
    MeshData m;
    const Vec3 apex{0, 0.5f, 0};
    const Vec3 base[4] = {{-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, 0.5f}, {-0.5f, -0.5f, 0.5f}};
    for (int f = 0; f < 4; ++f) {
        const Vec3 a = base[f], b = base[(f + 1) % 4];
        const Vec3 n = Normalize(Cross(b - a, apex - a));
        const uint32_t i = static_cast<uint32_t>(m.vertices.size());
        m.vertices.push_back({a, n, {0, 0}});
        m.vertices.push_back({b, n, {1, 0}});
        m.vertices.push_back({apex, n, {0.5f, 1}});
        m.indices.insert(m.indices.end(), {i, i + 1, i + 2});
    }
    const uint32_t i = static_cast<uint32_t>(m.vertices.size());
    for (const Vec3& p : base) m.vertices.push_back({p, {0, -1, 0}, {p.x + 0.5f, p.z + 0.5f}});
    m.indices.insert(m.indices.end(), {i, i + 1, i + 2, i, i + 2, i + 3});
    return m;
}

// 正面から見たアーチの外の点と内の点 (同じ数: 右の脚の下・弧 segments + 1 点・左の脚の下)。k 番と k + 1 番の
// 外と内を結んだ四角が k 番のかけら。`normals`: その点での外の面の法線 (内の面はその逆)。
void ArchProfile(const ArchParams& p, std::vector<Vec2>& outer, std::vector<Vec2>& inner, std::vector<Vec2>* normals) {
    const float rin = 0.5f - p.thickness;
    auto add = [&](Vec2 o, Vec2 i, Vec2 n) {
        outer.push_back(o);
        inner.push_back(i);
        if (normals) normals->push_back(n);
    };
    add({0.5f, -0.5f}, {rin, -0.5f}, {1, 0});
    for (int k = 0; k <= p.segments; ++k) {
        const float a = std::numbers::pi_v<float> * static_cast<float>(k) / static_cast<float>(p.segments);
        // (端は正確に: 脚の上の点と同じ値にする。cos(pi) の誤差で脚とずれない)
        const float c = k == 0 ? 1.f : k == p.segments ? -1.f : std::cos(a);
        const float s = k == 0 || k == p.segments ? 0.f : std::sin(a);
        add({0.5f * c, 0.5f * s}, {rin * c, rin * s}, {c, s});
    }
    add({-0.5f, -0.5f}, {-rin, -0.5f}, {-1, 0});
}

// アーチ: 正面と裏はかけらの四角を平らに、外と内の面は点の法線でなめらかに (脚の平らな面と弧のつなぎ目は法線が
// 同じ)、脚の下の面。
MeshData Arch(ArchParams p) {
    p = Clamped(p);
    MeshData m;
    std::vector<Vec2> outer, inner, normals;
    ArchProfile(p, outer, inner, &normals);
    // 正面 (z = 0.5) と裏 (z = -0.5)。
    for (const ArchQuad& q : ArchPieces(p)) {
        for (const float z : {0.5f, -0.5f}) {
            const uint32_t i = static_cast<uint32_t>(m.vertices.size());
            for (const Vec2& v : q) m.vertices.push_back({{v.x, v.y, z}, {0, 0, z > 0 ? 1.f : -1.f}, {v.x + 0.5f, v.y + 0.5f}});
            m.indices.insert(m.indices.end(), {i, i + 1, i + 2, i, i + 2, i + 3});
        }
    }
    // 外と内の帯: 点ごとに手前と奥の 2 つ。面積の無い四角 (太さ 0.5 の内側) は作らない。
    const size_t n = outer.size();
    for (const bool out : {true, false}) {
        const std::vector<Vec2>& pts = out ? outer : inner;
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        for (size_t k = 0; k < n; ++k) {
            const Vec3 nrm = out ? Vec3{normals[k].x, normals[k].y, 0} : Vec3{-normals[k].x, -normals[k].y, 0};
            const float u = static_cast<float>(k) / static_cast<float>(n - 1);
            m.vertices.push_back({{pts[k].x, pts[k].y, 0.5f}, nrm, {u, 0}});
            m.vertices.push_back({{pts[k].x, pts[k].y, -0.5f}, nrm, {u, 1}});
        }
        for (size_t k = 0; k + 1 < n; ++k) {
            if (std::fabs(pts[k].x - pts[k + 1].x) + std::fabs(pts[k].y - pts[k + 1].y) < 1e-6f) continue;
            const uint32_t a = base + static_cast<uint32_t>(k) * 2;
            m.indices.insert(m.indices.end(), {a, a + 1, a + 3, a, a + 3, a + 2});
        }
    }
    // 脚の下 (外の点と内の点の間)。
    for (const size_t k : {size_t{0}, n - 1}) {
        const uint32_t i = static_cast<uint32_t>(m.vertices.size());
        for (const Vec3 v : {Vec3{outer[k].x, -0.5f, 0.5f}, Vec3{inner[k].x, -0.5f, 0.5f}, Vec3{inner[k].x, -0.5f, -0.5f}, Vec3{outer[k].x, -0.5f, -0.5f}}) {
            m.vertices.push_back({v, {0, -1, 0}, {v.x + 0.5f, v.z + 0.5f}});
        }
        m.indices.insert(m.indices.end(), {i, i + 1, i + 2, i, i + 2, i + 3});
    }
    return m;
}

MeshData Plane() {
    constexpr float s = 5.f;
    MeshData m;
    for (const auto& [x, z] : {std::pair{-s, -s}, {s, -s}, {s, s}, {-s, s}}) m.vertices.push_back({{x, 0, z}, {0, 1, 0}, {x / (2 * s) + 0.5f, z / (2 * s) + 0.5f}});
    m.indices = {0, 2, 1, 0, 3, 2};
    return m;
}

}  // namespace

ArchParams Clamped(ArchParams p) {
    p.thickness = std::round(std::clamp(p.thickness, 0.05f, 0.5f) * 100.f) / 100.f;
    p.segments = std::clamp(p.segments, 4, 32);
    return p;
}

std::vector<ArchQuad> ArchPieces(ArchParams p) {
    p = Clamped(p);
    std::vector<Vec2> outer, inner;
    ArchProfile(p, outer, inner, nullptr);
    std::vector<ArchQuad> out;
    for (size_t k = 0; k + 1 < outer.size(); ++k) out.push_back({outer[k], outer[k + 1], inner[k + 1], inner[k]});
    return out;
}

void FaceOut(MeshData& m) {
    for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        const MeshVertex& a = m.vertices[m.indices[i]];
        const MeshVertex& b = m.vertices[m.indices[i + 1]];
        const MeshVertex& c = m.vertices[m.indices[i + 2]];
        if (Dot(Cross(b.position - a.position, c.position - a.position), a.normal + b.normal + c.normal) < 0) {
            std::swap(m.indices[i + 1], m.indices[i + 2]);
        }
    }
}

MeshData ShapeMesh(Shape shape, ArchParams arch) {
    MeshData m;
    switch (shape) {
        case Shape::Box: m = Box(); break;
        case Shape::Sphere: m = Sphere(); break;
        case Shape::Cylinder: m = Cylinder(); break;
        case Shape::Capsule: m = Capsule(); break;
        case Shape::Plane: m = Plane(); break;
        case Shape::Cone: m = Cone(); break;
        case Shape::Pyramid: m = Pyramid(); break;
        case Shape::Arch: m = Arch(arch); break;
    }
    FaceOut(m);  // (箱の角は、巻き方向で並べていない)
    ComputeBounds(m);
    // 部品は 1 つで、材質の 0 番で塗る (形は自分の材質を持たない: 描く物が 0 番を渡せばそれ、
    // 渡さなければ白 x 描画の色 - ゲーム制作 × 3D のマテリアル)。
    m.parts = {MeshPart{0, static_cast<uint32_t>(m.indices.size()), 0}};
    return m;
}

}  // namespace rm::space3d
