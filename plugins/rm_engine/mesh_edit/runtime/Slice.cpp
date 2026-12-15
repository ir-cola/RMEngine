#include "rm_engine/mesh_edit/runtime/Slice.h"

#include "rm_engine/mesh_edit/runtime/Polygon.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <numbers>
#include <unordered_map>

namespace rm::mesh_edit {

namespace {

using space3d::MeshData;
using space3d::MeshVertex;

Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Mul(Vec3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Length(Vec3 a) { return std::sqrt(Dot(a, a)); }
Vec3 Normalized(Vec3 a, Vec3 fallback) {
    const float l = Length(a);
    return l > 1e-20f && std::isfinite(l) ? Mul(a, 1.f / l) : fallback;
}
bool Finite(Vec3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }
// 位置の小さい方 (辺の新しい頂点を、どちらの三角形から作っても同じビットにする)。
bool Less(Vec3 a, Vec3 b) {
    if (a.x != b.x) return a.x < b.x;
    if (a.y != b.y) return a.y < b.y;
    return a.z < b.z;
}

// 刃の枠 (正規直交)。
struct Frame {
    Vec3 origin, u, v, w;
};
Frame FrameOf(const Blade& b) {
    Frame f;
    f.origin = Finite(b.origin) ? b.origin : Vec3{};
    f.u = Normalized(b.across, {1, 0, 0});
    Vec3 n = Finite(b.normal) ? b.normal : Vec3{0, 1, 0};
    n = Sub(n, Mul(f.u, Dot(n, f.u)));
    // (表の向きが線の向きと同じ: 線に直交するどれか)
    const Vec3 other = std::fabs(f.u.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    f.v = Normalized(n, Normalized(Sub(other, Mul(f.u, Dot(other, f.u))), {0, 0, 1}));
    f.w = Cross(f.u, f.v);
    return f;
}

// 刃の線 v = f(u) (折れ線。両端の外はまっすぐ伸ばす)。s: 線に沿った長さ (広げた 2D の横)。
struct Line {
    std::vector<Vec2> pts;   // 2 点以上、u は増える順
    std::vector<float> s;    // 各点での s
    std::vector<float> slope, stretch;  // 区間ごと: dv/du と ds/du

    explicit Line(const std::vector<Vec2>& in) {
        for (const Vec2& p : in) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y)) continue;
            if (!pts.empty() && !(p.x > pts.back().x + 1e-7f * std::max(1.f, std::fabs(p.x)))) continue;
            pts.push_back(p);
        }
        if (pts.size() < 2) pts = {{-1, 0}, {1, 0}};
        s.push_back(0);
        for (size_t j = 0; j + 1 < pts.size(); ++j) {
            const float du = pts[j + 1].x - pts[j].x, dv = pts[j + 1].y - pts[j].y;
            slope.push_back(dv / du);
            stretch.push_back(std::sqrt(1 + slope.back() * slope.back()));
            s.push_back(s.back() + std::sqrt(du * du + dv * dv));
        }
    }
    size_t Slabs() const { return pts.size() - 1; }
    // u のある区間 (内側の折れ目で分ける。外は端の区間)。
    size_t SlabOf(float u) const {
        size_t j = 0;
        while (j + 1 < Slabs() && u >= pts[j + 1].x) ++j;
        return j;
    }
    size_t SlabOfS(float sv) const {
        size_t j = 0;
        while (j + 1 < Slabs() && sv >= s[j + 1]) ++j;
        return j;
    }
    float F(float u) const {
        const size_t j = SlabOf(u);
        return pts[j].y + slope[j] * (u - pts[j].x);
    }
    float S(float u) const {
        const size_t j = SlabOf(u);
        return s[j] + (u - pts[j].x) * stretch[j];
    }
};

MeshVertex Mix(const MeshVertex& a, const MeshVertex& b, float t) {
    MeshVertex m;
    m.position = Add(a.position, Mul(Sub(b.position, a.position), t));
    m.normal = Normalized(Add(Mul(a.normal, 1 - t), Mul(b.normal, t)), a.normal);
    m.uv = {a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t};
    return m;
}

// 斬る途中の形。三角形ごとにマテリアル。
struct Work {
    std::vector<MeshVertex> vertices;
    std::vector<std::array<uint32_t, 3>> tris;
    std::vector<int> material;
};

// 値 `d` (頂点ごと。0 は無い) の符号が違う辺に頂点を足して、三角形をどちらか一方の側だけにする。side: 三角形ごとに
// 表 (d > 0) か。`cuts` (null 可): 新しい頂点 (d = 0) の、表のふたの向きの線分 (表の多角形の切り口の辺の逆)。
void SplitBy(Work& w, std::vector<float>& d, std::vector<bool>& side, std::vector<std::pair<uint32_t, uint32_t>>* cuts) {
    std::unordered_map<uint64_t, uint32_t> made;
    auto cutPoint = [&](uint32_t i, uint32_t j) {
        const uint64_t key = (static_cast<uint64_t>(std::min(i, j)) << 32) | std::max(i, j);
        if (const auto it = made.find(key); it != made.end()) return it->second;
        uint32_t a = i, b = j;
        const Vec3 pa = w.vertices[a].position, pb = w.vertices[b].position;
        if (Less(pb, pa) || (pa == pb && b < a)) std::swap(a, b);
        const float t = d[a] / (d[a] - d[b]);
        const MeshVertex v = Mix(w.vertices[a], w.vertices[b], t);
        const uint32_t n = static_cast<uint32_t>(w.vertices.size());
        w.vertices.push_back(v);
        d.push_back(0);
        made.emplace(key, n);
        return n;
    };
    const size_t count = w.tris.size();
    side.assign(count, true);
    std::vector<std::array<uint32_t, 3>> addTris;
    std::vector<int> addMat;
    std::vector<bool> addSide;
    for (size_t t = 0; t < count; ++t) {
        const std::array<uint32_t, 3> tri = w.tris[t];
        const bool f0 = d[tri[0]] > 0, f1 = d[tri[1]] > 0, f2 = d[tri[2]] > 0;
        if (f0 == f1 && f1 == f2) {
            side[t] = f0;
            continue;
        }
        // 辺を順に歩き、頂点をその側へ、交わる所は両側へ。
        uint32_t front[4], back[4];
        bool cutF[4] = {}, cutB[4] = {};
        int nf = 0, nb = 0;
        for (int k = 0; k < 3; ++k) {
            const uint32_t a = tri[static_cast<size_t>(k)], b = tri[static_cast<size_t>((k + 1) % 3)];
            const bool fa = d[a] > 0, fb = d[b] > 0;
            if (fa) front[nf++] = a;
            else back[nb++] = a;
            if (fa != fb) {
                const uint32_t c = cutPoint(a, b);
                cutF[nf] = true;
                front[nf++] = c;
                cutB[nb] = true;
                back[nb++] = c;
            }
        }
        if (cuts) {
            for (int k = 0; k < nf; ++k) {
                const int n = (k + 1) % nf;
                if (cutF[k] && cutF[n]) cuts->emplace_back(front[n], front[k]);
            }
        }
        // 表と裏の多角形 (3 か 4 点の凸) を扇に。最初のものは元の三角形の場所へ。
        bool placed = false;
        auto put = [&](const uint32_t* poly, int n, bool f) {
            for (int k = 1; k + 1 < n; ++k) {
                const std::array<uint32_t, 3> nt{poly[0], poly[k], poly[k + 1]};
                if (!placed) {
                    w.tris[t] = nt;
                    side[t] = f;
                    placed = true;
                } else {
                    addTris.push_back(nt);
                    addMat.push_back(w.material[t]);
                    addSide.push_back(f);
                }
            }
        };
        put(front, nf, true);
        put(back, nb, false);
    }
    w.tris.insert(w.tris.end(), addTris.begin(), addTris.end());
    w.material.insert(w.material.end(), addMat.begin(), addMat.end());
    side.insert(side.end(), addSide.begin(), addSide.end());
}

// 位置のビット (同じ位置の頂点を 1 つと見る)。
struct PosKey {
    uint32_t x, y, z;
    bool operator<(const PosKey& o) const { return x != o.x ? x < o.x : y != o.y ? y < o.y : z < o.z; }
};
PosKey KeyOf(Vec3 p) {
    // (-0 と 0 を同じに)
    return {std::bit_cast<uint32_t>(p.x + 0.f), std::bit_cast<uint32_t>(p.y + 0.f), std::bit_cast<uint32_t>(p.z + 0.f)};
}

// 2D の凸多角形 (ふたの三角形) を、縦の線 s = s[lo] / s = s[hi] (折れ目) の間に切る。id: 元の輪の点 (-1: 新しい点)。
// 新しい点はいつも元の三角形の辺 (ea, eb) と折れ目 fold の交わり: 同じ辺と折れ目からは、となりの三角形でも、となりの
// 区間でも、同じ式でちょうど同じ点を作る (少しでもずれると、ふたに割れ目ができる)。
struct CapPoint {
    Vec2 p;
    int id = -1;
    int ea = -1, eb = -1, fold = -1;
};
std::vector<CapPoint> ClipStrip(std::vector<CapPoint> poly, const std::vector<float>& s, size_t lo, size_t hi) {
    auto clip = [](const std::vector<CapPoint>& in, float x, int fold, bool keepAbove) {
        std::vector<CapPoint> out;
        for (size_t i = 0; i < in.size(); ++i) {
            const CapPoint& a = in[i];
            const CapPoint& b = in[(i + 1) % in.size()];
            const float da = a.p.x - x, db = b.p.x - x;
            if (keepAbove ? da >= 0 : da <= 0) out.push_back(a);
            // 線にちょうど乗った点は、その点が境 (新しい点を作らない)。
            if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
                CapPoint c;
                c.fold = fold;
                // 元の辺: 新しい点 (前の線で切った点) はその辺の上にある。
                if (a.id >= 0 && b.id >= 0) c.ea = a.id, c.eb = b.id;
                else if (a.id < 0) c.ea = a.ea, c.eb = a.eb;
                else c.ea = b.ea, c.eb = b.eb;
                const float t = da / (da - db);
                c.p = {x, a.p.y + (b.p.y - a.p.y) * t};
                out.push_back(c);
            }
        }
        return out;
    };
    if (lo != SIZE_MAX) poly = clip(poly, s[lo], static_cast<int>(lo), true);
    if (hi != SIZE_MAX && !poly.empty()) poly = clip(poly, s[hi], static_cast<int>(hi), false);
    return poly;
}

struct Piece {
    MeshData mesh;
    std::vector<int> material;  // 三角形ごと
};

}  // namespace

float SideOf(const Blade& blade, Vec3 p) {
    const Frame f = FrameOf(blade);
    const Line line(blade.line);
    const Vec3 d = Sub(p, f.origin);
    return Dot(d, f.v) - line.F(Dot(d, f.u));
}

std::vector<Vec2> BladeLine(const BladeParams& p) {
    const float len = std::isfinite(p.length) && p.length > 1e-6f ? p.length : 1.f;
    const float h = len * 0.5f;
    switch (p.shape) {
        case BladeShape::Straight: break;
        case BladeShape::Bent: {
            // 曲がる所から両側へ、表の側に開く V (くの字)。腕は半分ずつ傾く。
            const float angle = std::clamp(std::isfinite(p.bendAngle) ? p.bendAngle : 0.f, -160.f, 160.f);
            const float at = -h + std::clamp(std::isfinite(p.bendAt) ? p.bendAt : 0.5f, 0.05f, 0.95f) * len;
            const float k = std::tan(angle * 0.5f * std::numbers::pi_v<float> / 180.f);
            return {{-h, (at + h) * k}, {at, 0}, {h, (h - at) * k}};
        }
        case BladeShape::Wave: {
            const int waves = std::clamp(p.waves, 1, 32), seg = std::clamp(p.segments, 2, 64);
            const float amp = (std::isfinite(p.height) ? p.height : 0.f) * 0.5f;
            const int n = waves * seg;
            std::vector<Vec2> out;
            for (int i = 0; i <= n; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(n);
                out.push_back({-h + t * len, amp * std::cos(2 * std::numbers::pi_v<float> * static_cast<float>(waves) * t)});
            }
            return out;
        }
        case BladeShape::Arc: {
            const float bulge = std::clamp(std::isfinite(p.height) ? p.height : 0.f, -h, h);
            if (std::fabs(bulge) < 1e-6f * len) break;
            const int seg = std::clamp(p.segments, 2, 64);
            const float r = (h * h + bulge * bulge) / (2 * std::fabs(bulge));
            const float sign = bulge > 0 ? 1.f : -1.f;
            const float cy = bulge - sign * r;
            std::vector<Vec2> out;
            for (int i = 0; i <= seg; ++i) {
                const float u = -h + len * static_cast<float>(i) / static_cast<float>(seg);
                out.push_back({u, cy + sign * std::sqrt(std::max(r * r - u * u, 0.f))});
            }
            return out;
        }
    }
    return {{-h, 0}, {h, 0}};
}

SliceResult Slice(const MeshData& mesh, const Blade& blade, const SliceOptions& options) {
    SliceResult result;
    const size_t triCount = mesh.indices.size() / 3;
    if (triCount == 0 || mesh.vertices.empty()) return result;
    std::string bad;
    if (!space3d::IndicesInRange(mesh, &bad)) {
        result.problem = bad;
        return result;
    }
    // ふたのマテリアル: 指定が無ければ、使っている番号とマテリアルの数の後ろ。
    int maxUsed = -1;
    for (const space3d::MeshPart& part : mesh.parts) maxUsed = std::max(maxUsed, part.material);
    result.capMaterial = options.capMaterial >= 0 ? options.capMaterial : std::max(static_cast<int>(mesh.materials.size()), maxUsed + 1);
    if (options.capMaterial < 0) {
        // 前に斬った形: その「切り口」のマテリアルを使う (斬るたびにマテリアルが増えない)。
        for (size_t i = 0; i < mesh.materials.size(); ++i) {
            if (mesh.materials[i].name == kCapMaterialName) {
                result.capMaterial = static_cast<int>(i);
                break;
            }
        }
    }

    // --- 形をコピーし、位置を細かな格子にそろえる (ほぼ同じ位置の縫い目を 1 つに) ---
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const MeshVertex& v : mesh.vertices) {
        lo = {std::min(lo.x, v.position.x), std::min(lo.y, v.position.y), std::min(lo.z, v.position.z)};
        hi = {std::max(hi.x, v.position.x), std::max(hi.y, v.position.y), std::max(hi.z, v.position.z)};
    }
    const float extent = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 1e-6f});
    if (!std::isfinite(extent)) {
        result.problem = "形の頂点に数でない値があります";
        return result;
    }
    const float grid = extent * (1.f / 1048576.f);
    Work w;
    w.vertices = mesh.vertices;
    for (MeshVertex& v : w.vertices) {
        v.position = {std::round(v.position.x / grid) * grid, std::round(v.position.y / grid) * grid, std::round(v.position.z / grid) * grid};
    }
    w.tris.resize(triCount);
    w.material.assign(triCount, -1);
    for (size_t t = 0; t < triCount; ++t) w.tris[t] = {mesh.indices[t * 3], mesh.indices[t * 3 + 1], mesh.indices[t * 3 + 2]};
    for (const space3d::MeshPart& part : mesh.parts) {
        for (uint32_t i = part.firstIndex / 3; i < (part.firstIndex + part.indexCount) / 3 && i < triCount; ++i) w.material[i] = part.material;
    }

    const Frame f = FrameOf(blade);
    const Line line(blade.line);
    const float eps = extent * 1e-6f;
    auto local = [&](Vec3 p) {
        const Vec3 r = Sub(p, f.origin);
        return Vec3{Dot(r, f.u), Dot(r, f.v), Dot(r, f.w)};
    };
    std::vector<float> d;
    std::vector<bool> side;
    auto fieldOf = [&](auto&& fn) {
        d.resize(w.vertices.size());
        for (size_t i = 0; i < w.vertices.size(); ++i) {
            float x = fn(local(w.vertices[i].position));
            if (std::fabs(x) < eps || !std::isfinite(x)) x = eps;  // (刃の上にちょうど乗った頂点は表へ)
            d[i] = x;
        }
    };

    // --- 1 折れ目ごとに分ける ---
    for (size_t k = 1; k + 1 < line.pts.size(); ++k) {
        const float uk = line.pts[k].x;
        fieldOf([&](Vec3 p) { return p.x - uk; });
        SplitBy(w, d, side, nullptr);
    }
    // --- 2・3 刃で分ける ---
    fieldOf([&](Vec3 p) { return p.y - line.F(p.x); });
    const size_t original = w.vertices.size();
    std::vector<std::pair<uint32_t, uint32_t>> cuts;
    SplitBy(w, d, side, &cuts);
    // どちらかの側に、刃から離れた頂点が無い (刃が形をかすっただけ・外): 斬らない。
    float reachF = 0, reachB = 0;
    for (size_t t = 0; t < w.tris.size(); ++t) {
        for (uint32_t i : w.tris[t]) {
            if (i >= original) continue;
            if (side[t]) reachF = std::max(reachF, d[i]);
            else reachB = std::max(reachB, -d[i]);
        }
    }
    if (reachF <= eps * 4 || reachB <= eps * 4) return result;

    // --- 両側の形 ---
    Piece pieces[2];  // 0: 表、1: 裏
    for (int s = 0; s < 2; ++s) {
        std::vector<uint32_t> remap(w.vertices.size(), UINT32_MAX);
        Piece& p = pieces[s];
        for (size_t t = 0; t < w.tris.size(); ++t) {
            if (side[t] != (s == 0)) continue;
            for (uint32_t i : w.tris[t]) {
                if (remap[i] == UINT32_MAX) {
                    remap[i] = static_cast<uint32_t>(p.mesh.vertices.size());
                    p.mesh.vertices.push_back(w.vertices[i]);
                }
                p.mesh.indices.push_back(remap[i]);
            }
            p.material.push_back(w.material[t]);
        }
    }
    result.cut = !pieces[0].mesh.indices.empty() && !pieces[1].mesh.indices.empty();
    if (!result.cut) return result;

    // --- 4 ふた: 切り口の線分を輪につなぐ ---
    if (options.cap && !cuts.empty()) {
        std::map<PosKey, int> ids;
        std::vector<Vec3> at;
        auto idOf = [&](uint32_t v) {
            const Vec3 p = w.vertices[v].position;
            const auto [it, added] = ids.try_emplace(KeyOf(p), static_cast<int>(at.size()));
            if (added) at.push_back(p);
            return it->second;
        };
        std::vector<std::pair<int, int>> segs;
        for (const auto& [a, b] : cuts) {
            const int ia = idOf(a), ib = idOf(b);
            if (ia != ib) segs.emplace_back(ia, ib);
        }
        std::unordered_multimap<int, size_t> from;
        for (size_t i = 0; i < segs.size(); ++i) from.emplace(segs[i].first, i);
        std::vector<bool> used(segs.size(), false);
        std::vector<std::vector<int>> loops;
        bool closed = true;
        for (size_t i = 0; i < segs.size() && closed; ++i) {
            if (used[i]) continue;
            std::vector<int> loop{segs[i].first};
            used[i] = true;
            int nextId = segs[i].second;
            while (nextId != loop.front()) {
                size_t found = segs.size();
                const auto range = from.equal_range(nextId);
                for (auto it = range.first; it != range.second; ++it) {
                    if (!used[it->second]) {
                        found = it->second;
                        break;
                    }
                }
                if (found == segs.size()) {
                    closed = false;
                    break;
                }
                used[found] = true;
                loop.push_back(nextId);
                nextId = segs[found].second;
            }
            if (closed && loop.size() >= 3) loops.push_back(std::move(loop));
        }
        if (!closed) {
            result.problem = "切り口の輪がつながりません (閉じていない形・穴の開いたモデル): ふたを作らずに斬りました";
        } else if (!loops.empty()) {
            // 広げた 2D: (s, w)。表のふたの外の輪は反時計回り (Slice.h)。
            std::vector<std::vector<Vec2>> flat;
            std::vector<int> pointId;  // 全部の輪の点を順につなげた並び -> at の番号
            for (const auto& loop : loops) {
                std::vector<Vec2> l;
                for (int id : loop) {
                    const Vec3 q = local(at[static_cast<size_t>(id)]);
                    float sv = line.S(q.x);
                    // 折れ目に乗った点 (1 で分けた点) は、ちょうど折れ目の上へ (ふたを折れ目で分けるときに細い切れ端を作らない)。
                    for (size_t k = 1; k + 1 < line.pts.size(); ++k) {
                        if (std::fabs(q.x - line.pts[k].x) <= eps * 16) sv = line.s[k];
                    }
                    l.push_back({sv, q.z});
                    pointId.push_back(id);
                }
                flat.push_back(std::move(l));
            }
            std::vector<Vec2> all;
            for (const auto& l : flat) all.insert(all.end(), l.begin(), l.end());
            const std::vector<uint32_t> tris = TriangulateLoops(flat);
            // 折れ目で分けて、折れた面へ戻す。区間ごとに法線が違う (ふたの頂点は三角形ごとに作る)。
            std::vector<MeshVertex> capVerts;
            std::vector<uint32_t> capIdx;
            const float uvScale = std::isfinite(options.capUvScale) ? options.capUvScale : 1.f;
            const size_t slabs = line.Slabs();
            for (size_t t = 0; t + 2 < tris.size(); t += 3) {
                std::vector<CapPoint> tri{{all[tris[t]], static_cast<int>(tris[t])},
                                          {all[tris[t + 1]], static_cast<int>(tris[t + 1])},
                                          {all[tris[t + 2]], static_cast<int>(tris[t + 2])}};
                for (size_t j = 0; j < slabs; ++j) {
                    const std::vector<CapPoint> poly = slabs == 1 ? tri : ClipStrip(tri, line.s, j == 0 ? SIZE_MAX : j, j + 1 == slabs ? SIZE_MAX : j + 1);
                    if (poly.size() < 3) continue;
                    // 表のふたは裏を向く: 区間の面の法線 (表へ) の逆。
                    const Vec3 n = Normalized(Sub(f.v, Mul(f.u, line.slope[j])), f.v);
                    const Vec3 out = Mul(n, -1);
                    const uint32_t base = static_cast<uint32_t>(capVerts.size());
                    for (const CapPoint& cp : poly) {
                        MeshVertex v;
                        Vec2 flatAt = cp.p;
                        if (cp.id >= 0) {
                            v.position = at[static_cast<size_t>(pointId[static_cast<size_t>(cp.id)])];
                        } else {
                            // 辺 (番号の小さい方から) と折れ目の交わり。折れ目の上なので u・v は折れ目の点そのもの。
                            const int a = std::min(cp.ea, cp.eb), b = std::max(cp.ea, cp.eb);
                            const size_t k = static_cast<size_t>(cp.fold);
                            const Vec2 pa = all[static_cast<size_t>(a)], pb = all[static_cast<size_t>(b)];
                            const float along = pb.x != pa.x ? (line.s[k] - pa.x) / (pb.x - pa.x) : 0.f;
                            flatAt = {line.s[k], pa.y + (pb.y - pa.y) * along};
                            v.position = Add(f.origin, Add(Mul(f.u, line.pts[k].x), Add(Mul(f.v, line.pts[k].y), Mul(f.w, flatAt.y))));
                        }
                        v.normal = out;
                        v.uv = {flatAt.x * uvScale, flatAt.y * uvScale};
                        capVerts.push_back(v);
                    }
                    for (size_t k = 1; k + 1 < poly.size(); ++k) {
                        capIdx.push_back(base);
                        capIdx.push_back(base + static_cast<uint32_t>(k));
                        capIdx.push_back(base + static_cast<uint32_t>(k + 1));
                    }
                }
            }
            if (!capIdx.empty()) {
                result.capped = true;
                for (int s = 0; s < 2; ++s) {
                    Piece& p = pieces[s];
                    const uint32_t base = static_cast<uint32_t>(p.mesh.vertices.size());
                    for (MeshVertex v : capVerts) {
                        if (s == 1) v.normal = Mul(v.normal, -1);
                        p.mesh.vertices.push_back(v);
                    }
                    for (size_t k = 0; k + 2 < capIdx.size(); k += 3) {
                        p.mesh.indices.push_back(base + capIdx[k]);
                        // 裏のふたは三角形を裏返す。
                        p.mesh.indices.push_back(base + capIdx[s == 0 ? k + 1 : k + 2]);
                        p.mesh.indices.push_back(base + capIdx[s == 0 ? k + 2 : k + 1]);
                        p.material.push_back(result.capMaterial);
                    }
                }
            }
        }
    }

    // --- 仕上げ: マテリアル・パーツ・境界 ---
    for (int s = 0; s < 2; ++s) {
        MeshData& m = pieces[s].mesh;
        m.materials = mesh.materials;
        m.images = mesh.images;
        // 使っている番号がマテリアルより後ろ (ファイル無しの形は 0 番を持たない): そこまで既定のマテリアルを足す
        // (SortByMaterial は無い番号を「マテリアル無し」にしてしまう)。
        const int need = std::max(maxUsed, result.capped ? result.capMaterial : -1) + 1;
        if (need > static_cast<int>(m.materials.size())) {
            const size_t had = m.materials.size();
            m.materials.resize(static_cast<size_t>(need));
            if (result.capped && static_cast<size_t>(result.capMaterial) >= had) m.materials[static_cast<size_t>(result.capMaterial)].name = kCapMaterialName;
        }
        space3d::SortByMaterial(m, pieces[s].material);
        space3d::ComputeBounds(m);
    }
    result.front = std::move(pieces[0].mesh);
    result.back = std::move(pieces[1].mesh);
    return result;
}

float Volume(const MeshData& mesh) {
    double v = 0;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const Vec3 a = mesh.vertices[mesh.indices[i]].position, b = mesh.vertices[mesh.indices[i + 1]].position,
                   c = mesh.vertices[mesh.indices[i + 2]].position;
        v += static_cast<double>(Dot(a, Cross(b, c)));
    }
    return static_cast<float>(v / 6.0);
}

bool Closed(const MeshData& mesh) {
    if (mesh.indices.empty()) return false;
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const MeshVertex& v : mesh.vertices) {
        lo = {std::min(lo.x, v.position.x), std::min(lo.y, v.position.y), std::min(lo.z, v.position.z)};
        hi = {std::max(hi.x, v.position.x), std::max(hi.y, v.position.y), std::max(hi.z, v.position.z)};
    }
    const double q = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 1e-3f}) * 1e-5;
    std::map<std::array<int64_t, 3>, int> ids;
    std::vector<int> id(mesh.vertices.size());
    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
        const Vec3 p = mesh.vertices[i].position;
        const std::array<int64_t, 3> k{std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)};
        id[i] = ids.try_emplace(k, static_cast<int>(ids.size())).first->second;
    }
    std::map<std::pair<int, int>, int> edges;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        for (int k = 0; k < 3; ++k) {
            const int a = id[mesh.indices[i + static_cast<size_t>(k)]], b = id[mesh.indices[i + static_cast<size_t>((k + 1) % 3)]];
            if (a != b) ++edges[{a, b}];
        }
    }
    for (const auto& [e, n] : edges) {
        const auto it = edges.find({e.second, e.first});
        if (it == edges.end() || it->second != n) return false;
    }
    return true;
}

Vec3 Recenter(MeshData& mesh) {
    space3d::ComputeBounds(mesh);
    const Vec3 c{(mesh.min.x + mesh.max.x) * 0.5f, (mesh.min.y + mesh.max.y) * 0.5f, (mesh.min.z + mesh.max.z) * 0.5f};
    for (MeshVertex& v : mesh.vertices) v.position = Sub(v.position, c);
    mesh.min = Sub(mesh.min, c);
    mesh.max = Sub(mesh.max, c);
    return c;
}

}  // namespace rm::mesh_edit
