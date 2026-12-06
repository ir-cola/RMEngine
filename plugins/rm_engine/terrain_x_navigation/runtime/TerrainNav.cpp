#include "rm_engine/terrain_x_navigation/runtime/TerrainNav.h"

#include "rm_engine/terrain/runtime/Splat.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rm::terrain_x_navigation {

namespace {

// 範囲の中の、点の番号の範囲 [lo, hi] (点 = 地形の角から `cell` ごと)。触れない: lo > hi。
std::pair<int, int> PointRange(float min, float max, float origin, float cell, int points) {
    if (!(cell > 0) || !std::isfinite(min) || !std::isfinite(max)) return {1, 0};
    const int lo = static_cast<int>(std::floor((min - origin) / cell));
    const int hi = static_cast<int>(std::ceil((max - origin) / cell));
    return {std::max(lo, 0), std::min(hi, points - 1)};
}

}  // namespace

std::vector<uint8_t> LayerAreaCodes(const terrain::TerrainData& t, std::span<const game_x_navigation::NavAreaKind> areas) {
    std::vector<uint8_t> out(t.layers.size(), navigation::kAreaNormal);
    for (size_t i = 0; i < t.layers.size(); ++i) {
        const std::string& name = t.layers[i].area;
        if (name.empty()) continue;
        for (const game_x_navigation::NavAreaKind& a : areas) {
            if (a.name != name || a.id < 0 || a.id > navigation::kMaxAreaKinds) continue;
            out[i] = a.id == 0 ? navigation::kAreaNormal : static_cast<uint8_t>(a.id);
            break;
        }
    }
    return out;
}

void AddGround(const terrain::TerrainData& t, Vec3 origin, const navigation::NavBounds& bounds, std::span<const uint8_t> layerAreas,
               game_x_navigation::NavShape& out) {
    if (t.chunks.empty()) return;
    const float cell = t.size.cell;
    const auto [x0, x1] = PointRange(bounds.min.x, bounds.max.x, origin.x, cell, t.PointsX());
    const auto [z0, z1] = PointRange(bounds.min.z, bounds.max.z, origin.z, cell, t.PointsZ());
    if (x1 <= x0 || z1 <= z0) return;
    // 点 (範囲の中の格子) を 1 回ずつ。
    const int nx = x1 - x0 + 1;
    const uint32_t base = static_cast<uint32_t>(out.points.size());
    for (int pz = z0; pz <= z1; ++pz) {
        for (int px = x0; px <= x1; ++px) {
            out.points.push_back({origin.x + static_cast<float>(px) * cell, origin.y + t.Point(px, pz), origin.z + static_cast<float>(pz) * cell});
        }
    }
    auto index = [&](int px, int pz) { return base + static_cast<uint32_t>((pz - z0) * nx + (px - x0)); };
    for (int pz = z0; pz < z1; ++pz) {
        for (int px = x0; px < x1; ++px) {
            const uint32_t p00 = index(px, pz), p10 = index(px + 1, pz), p01 = index(px, pz + 1), p11 = index(px + 1, pz + 1);
            // 高さの範囲が箱に触れないマスは入れない。
            const float lo = std::min({out.points[p00].y, out.points[p10].y, out.points[p01].y, out.points[p11].y});
            const float hi = std::max({out.points[p00].y, out.points[p10].y, out.points[p01].y, out.points[p11].y});
            if (hi < bounds.min.y || lo > bounds.max.y) continue;
            const bool h00 = t.Hole(px, pz), h11 = t.Hole(px + 1, pz + 1);
            if (h00 || h11) continue;
            const int layer = t.layers.empty() ? -1 : terrain::DominantLayer(t, px, pz);
            const uint8_t area = layer >= 0 && static_cast<size_t>(layer) < layerAreas.size() ? layerAreas[static_cast<size_t>(layer)] : navigation::kAreaNormal;
            if (!t.Hole(px + 1, pz)) {  // 東南 (描く三角形と同じ並び: 上から見て反時計回り)
                out.indices.insert(out.indices.end(), {p00, p11, p10});
                out.areas.push_back(area);
            }
            if (!t.Hole(px, pz + 1)) {  // 北西
                out.indices.insert(out.indices.end(), {p00, p01, p11});
                out.areas.push_back(area);
            }
        }
    }
}

void AddTrunks(const terrain::TerrainData& t, Vec3 origin, const navigation::NavBounds& bounds,
               std::span<const std::pair<int, terrain::FoliageFile>> kinds, game_x_navigation::NavShape& out) {
    if (t.chunks.empty()) return;
    for (const auto& [id, kind] : kinds) {
        if (kind.shape != terrain::FoliageShape::Tree || !kind.collision) continue;
        for (int cz = 0; cz < t.size.chunksZ; ++cz) {
            for (int cx = 0; cx < t.size.chunksX; ++cx) {
                // (区画が箱に触れないなら、木も触れない: 幹は区画からはみ出しても半径の分だけ)
                const float size = t.size.cell * static_cast<float>(terrain::kChunkCells), pad = 50.f;
                const float ax = origin.x + static_cast<float>(cx) * size, az = origin.z + static_cast<float>(cz) * size;
                if (ax - pad > bounds.max.x || ax + size + pad < bounds.min.x || az - pad > bounds.max.z || az + size + pad < bounds.min.z) continue;
                for (const terrain::PlantPlace& p : terrain::ScatterChunk(t, cx, cz, id, kind)) {
                    // 物理のカプセルと同じ半径と高さ (terrain_x_physics::ChunkTrees)。
                    const float radius = std::max(kind.trunkRadius * p.scale, 0.01f);
                    const float height = std::max(kind.trunkHeight * p.scale, 2.f * radius + 0.02f);
                    const Vec3 c{origin.x + p.x, origin.y + p.y, origin.z + p.z};
                    const float y0 = c.y - 0.5f, y1 = c.y + height;  // (根元の少し下から: 坂でも地面とのすき間を作らない)
                    if (c.x + radius < bounds.min.x || c.x - radius > bounds.max.x || c.z + radius < bounds.min.z || c.z - radius > bounds.max.z ||
                        y1 < bounds.min.y || y0 > bounds.max.y) {
                        continue;
                    }
                    const uint32_t base = static_cast<uint32_t>(out.points.size());
                    for (int i = 0; i < kTrunkSides; ++i) {
                        const float a = 2.f * std::numbers::pi_v<float> * static_cast<float>(i) / kTrunkSides;
                        const float x = c.x + radius * std::cos(a), z = c.z + radius * std::sin(a);
                        out.points.push_back({x, y0, z});
                        out.points.push_back({x, y1, z});
                    }
                    const uint32_t top = static_cast<uint32_t>(out.points.size());
                    out.points.push_back({c.x, y1, c.z});
                    for (uint32_t i = 0; i < kTrunkSides; ++i) {
                        const uint32_t j = (i + 1) % kTrunkSides;
                        const uint32_t b0 = base + 2 * i, t0 = b0 + 1, b1 = base + 2 * j, t1 = b1 + 1;
                        // 横 (外から見て反時計回り) と、ふた
                        out.indices.insert(out.indices.end(), {b0, t0, t1, b0, t1, b1, t0, top, t1});
                        out.areas.insert(out.areas.end(), {navigation::kAreaNone, navigation::kAreaNone, navigation::kAreaNone});
                    }
                }
            }
        }
    }
}

}  // namespace rm::terrain_x_navigation
