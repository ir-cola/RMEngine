#include "rm_engine/terrain_x_physics/runtime/TerrainShapes.h"

#include "rm_engine/game_x_terrain/runtime/TerrainGround.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
#include "rm_engine/terrain/runtime/Splat.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rm::terrain_x_physics {

physics::StaticGeometry ChunkGeometry(const terrain::TerrainData& t, int cx, int cz) {
    constexpr int n = terrain::kChunkCells + 1;
    physics::StaticHeightGrid g;
    g.samples = n;
    g.cell = t.size.cell;
    g.offset = terrain::ChunkCorner(t, cx, cz);
    g.maxError = kMaxError;
    g.heights.resize(static_cast<size_t>(n) * n);
    const int px0 = cx * terrain::kChunkCells, pz0 = cz * terrain::kChunkCells;
    bool anyHole = false, anyGround = false;
    std::vector<uint8_t> holes(g.heights.size(), 0);
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const size_t k = static_cast<size_t>(j) * n + i;
            g.heights[k] = t.Point(px0 + i, pz0 + j);
            if (t.Hole(px0 + i, pz0 + j)) {
                holes[k] = 1;
                anyHole = true;
            } else {
                anyGround = true;
            }
        }
    }
    physics::StaticGeometry geometry;
    if (!anyGround) return geometry;  // (全部が穴: 物体は無い)
    if (anyHole) g.holes = std::move(holes);
    // マスの材質 = そのマスの一番濃い層の場所 (光線の RayHit::material で当たった所の層が分かる。材質の無い格子は -1 に
    // なるので、塗っていない区画も 0 で持つ)。
    g.materials.assign(static_cast<size_t>(n - 1) * (n - 1), 0);
    bool painted = false;  // (読む区画 - 自分・東・北・北東 - がどれも塗っていない: 全部 1 つ目の層 = 0)
    for (int z = cz; z <= std::min(cz + 1, t.size.chunksZ - 1); ++z) {
        for (int x = cx; x <= std::min(cx + 1, t.size.chunksX - 1); ++x) painted = painted || !t.Chunk(x, z).layers.empty();
    }
    for (int j = 0; painted && j + 1 < n; ++j) {
        for (int i = 0; i + 1 < n; ++i) g.materials[static_cast<size_t>(j) * (n - 1) + i] = static_cast<uint8_t>(terrain::DominantLayer(t, px0 + i, pz0 + j));
    }
    geometry.heightGrids.push_back(std::move(g));
    return geometry;
}

uint64_t ChunkGridVersion(const terrain::TerrainData& t, int cx, int cz) {
    uint64_t h = 1469598103934665603ull;  // (FNV-1a で版を混ぜる。無い区画は 0)
    for (int z = cz; z <= cz + 1; ++z) {
        for (int x = cx; x <= cx + 1; ++x) {
            const bool inside = x >= 0 && z >= 0 && x < t.size.chunksX && z < t.size.chunksZ;
            const uint64_t v = inside ? t.Chunk(x, z).version : 0;
            for (int b = 0; b < 8; ++b) h = (h ^ ((v >> (b * 8)) & 0xFF)) * 1099511628211ull;
        }
    }
    for (const terrain::TerrainLayer& l : t.layers) h = (h ^ static_cast<uint32_t>(l.id)) * 1099511628211ull;  // (層の並び: マスの材質の場所)
    return h == 0 ? 1 : h;
}

uint64_t ChunkKey(int cx, int cz) { return (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) | static_cast<uint32_t>(cz); }

uint64_t TreesKey(int cx, int cz) { return ChunkKey(cx, cz) ^ (1ull << 63); }

physics::StaticGeometry ChunkTrees(const terrain::TerrainData& t, int cx, int cz, std::span<const std::pair<int, terrain::FoliageFile>> kinds) {
    physics::StaticGeometry g;
    for (const auto& [id, kind] : kinds) {
        if (kind.shape != terrain::FoliageShape::Tree || !kind.collision) continue;
        for (const terrain::PlantPlace& p : terrain::ScatterChunk(t, cx, cz, id, kind)) {
            const float radius = std::max(kind.trunkRadius * p.scale, 0.01f), height = std::max(kind.trunkHeight * p.scale, 2.f * radius + 0.02f);
            physics::StaticCapsule c;
            c.center = {p.x, p.y + 0.5f * height, p.z};
            c.halfHeight = 0.5f * height - radius;  // (円柱の部分の半分。両端に半径の半球)
            c.radius = radius;
            g.capsules.push_back(c);
        }
    }
    return g;
}

namespace {

class TerrainShapes final : public physics::StaticShapeSource {
public:
    void Collect(const game_production::Scene& scene, const game_production::AssetAccess* assets, std::vector<physics::StaticOwner>& out) override {
        const std::vector<game_x_terrain::PlacedTerrain> placed = game_x_terrain::PlacedTerrains(scene, game_x_terrain::ReaderOf(assets));
        std::unordered_set<std::string> used;
        for (const game_x_terrain::PlacedTerrain& p : placed) {
            const terrain::TerrainData& t = p.stored->data;
            Made& m = made_[p.stored->guid];
            used.insert(p.stored->guid);
            if (m.generation != p.stored->generation || m.pieces.size() != t.chunks.size()) {
                m.generation = p.stored->generation;
                m.pieces.assign(t.chunks.size(), {});
            }
            physics::StaticOwner owner;
            owner.entity = p.entity;
            owner.positionOnly = true;  // (地形は場所だけ: 描くのと同じ)
            owner.pieces.reserve(t.chunks.size());
            // 当たりのある木の種類 (中身を読む: 読めない種類は飛ばす) と、その中身の印。
            std::vector<std::pair<int, terrain::FoliageFile>> kinds;
            uint64_t kindsHash = 0;
            if (!t.foliage.empty()) {
                const auto read = game_x_terrain::ReaderOf(assets);
                for (const terrain::TerrainFoliage& fo : t.foliage) {
                    const std::optional<std::string> bytes = read && !fo.kind.Empty() ? read(fo.kind) : std::nullopt;
                    std::optional<terrain::FoliageFile> kind = bytes ? terrain::ReadFoliageFile(*bytes, nullptr) : std::nullopt;
                    if (!kind || kind->shape != terrain::FoliageShape::Tree || !kind->collision) continue;
                    kindsHash = (kindsHash ^ std::hash<std::string>{}(*bytes) ^ static_cast<uint32_t>(fo.id)) * 1099511628211ull;
                    kinds.emplace_back(fo.id, std::move(*kind));
                }
            }
            if (m.trees.size() != t.chunks.size()) m.trees.assign(t.chunks.size(), {});
            for (int cz = 0; cz < t.size.chunksZ; ++cz) {
                for (int cx = 0; cx < t.size.chunksX; ++cx) {
                    if (!kinds.empty()) {  // 木の幹 (区画のまわり 3 x 3 の版と種類の中身が変わったら作り直す)
                        physics::StaticPiece& trees = m.trees[static_cast<size_t>(cz * t.size.chunksX + cx)];
                        const uint64_t version = (terrain::ChunkMeshKey(t, cx, cz) ^ kindsHash) | 1;
                        if (!trees.geometry || trees.version != version) {
                            trees.key = TreesKey(cx, cz);
                            trees.version = version;
                            trees.geometry = std::make_shared<const physics::StaticGeometry>(ChunkTrees(t, cx, cz, kinds));
                        }
                        if (!trees.geometry->Empty()) owner.pieces.push_back(trees);
                    }
                    physics::StaticPiece& piece = m.pieces[static_cast<size_t>(cz * t.size.chunksX + cx)];
                    const uint64_t version = ChunkGridVersion(t, cx, cz);
                    if (!piece.geometry || piece.version != version) {  // (変わった区画だけ作り直す)
                        piece.key = ChunkKey(cx, cz);
                        piece.version = version;
                        piece.geometry = std::make_shared<const physics::StaticGeometry>(ChunkGeometry(t, cx, cz));
                    }
                    owner.pieces.push_back(piece);
                }
            }
            out.push_back(std::move(owner));
        }
        std::erase_if(made_, [&](const auto& kv) { return !used.contains(kv.first); });
    }

private:
    struct Made {
        uint64_t generation = 0;                 // 作った地形の全体の番号 (置き場の generation)
        std::vector<physics::StaticPiece> pieces;  // 区画ごと
        std::vector<physics::StaticPiece> trees;   // 区画ごとの木の幹 (段階 6)
    };
    std::unordered_map<std::string, Made> made_;  // 地形のアセットの ID ごと (同じ地形を置いた部品どうしで同じ形)
};

}  // namespace

std::unique_ptr<physics::StaticShapeSource> CreateTerrainShapes() { return std::make_unique<TerrainShapes>(); }

}  // namespace rm::terrain_x_physics
