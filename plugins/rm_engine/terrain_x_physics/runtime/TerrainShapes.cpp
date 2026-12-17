#include "rm_engine/terrain_x_physics/runtime/TerrainShapes.h"

#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_terrain/runtime/TerrainGround.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
#include "rm_engine/terrain/runtime/Splat.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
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
    // 材質の名前 = 層の名前 (光線の RayHit::materialName・スクリプトの rm::Physics::Raycast の地面の種類)。
    geometry.materialNames.reserve(t.layers.size());
    for (const terrain::TerrainLayer& l : t.layers) geometry.materialNames.push_back(l.name);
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
    for (const terrain::TerrainLayer& l : t.layers) {  // (層の並び: マスの材質の場所。名前: 材質の名前)
        h = (h ^ static_cast<uint32_t>(l.id)) * 1099511628211ull;
        for (const char ch : l.name) h = (h ^ static_cast<uint8_t>(ch)) * 1099511628211ull;
        h = (h ^ 0xFFu) * 1099511628211ull;  // (名前の切れ目)
    }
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

// 区画 1 つの高さの格子 / 木の幹を、物理が要るときに作る (地形の変えない写しを持つ: 裏のスレッドで作ってよい)。
struct GridMaker final : physics::StaticMaker {
    std::shared_ptr<const terrain::TerrainData> data;
    int cx = 0, cz = 0;
    physics::StaticGeometry Make() const override { return ChunkGeometry(*data, cx, cz); }
};
using TreeKinds = std::vector<std::pair<int, terrain::FoliageFile>>;
struct TreesMaker final : physics::StaticMaker {
    std::shared_ptr<const terrain::TerrainData> data;
    std::shared_ptr<const TreeKinds> kinds;
    int cx = 0, cz = 0;
    physics::StaticGeometry Make() const override { return ChunkTrees(*data, cx, cz, *kinds); }
};

double Seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

class TerrainShapes final : public physics::StaticShapeSource {
public:
    void Collect(const game_production::Scene& scene, const game_production::AssetAccess* assets, std::vector<physics::StaticOwner>& out) override {
        const auto read = game_x_terrain::ReaderOf(assets);
        const std::vector<game_x_terrain::PlacedTerrain> placed = game_x_terrain::PlacedTerrains(scene, read);
        if (placed.empty()) {
            made_.clear();
            sent_.clear();
            return;
        }
        const std::vector<Vec3> focus = FocusPoints(scene);
        const double now = Seconds();
        std::unordered_set<std::string> used;
        std::unordered_set<int> placedEntities;
        for (const game_x_terrain::PlacedTerrain& p : placed) {
            const terrain::TerrainData& t = p.stored->data;
            Made& m = made_[p.stored->guid];
            used.insert(p.stored->guid);
            placedEntities.insert(p.entity);
            if (m.generation != p.stored->generation || m.grids.size() != t.chunks.size()) {
                m = Made{};
                m.generation = p.stored->generation;
                m.grids.assign(t.chunks.size(), {});
                m.trees.assign(t.chunks.size(), {});
            }
            m.snapshot.reset();  // (この刻みで新しい版の区画があれば、1 度だけ写す)
            Kinds(t, read, now, m);
            // 区画の場所 (地形の空間) から一番近い注目点までの横の距離 (注目点が無い: 地形の真ん中から)。
            std::vector<Vec2> near;
            for (const Vec3& f : focus) near.push_back({f.x - p.origin.x, f.z - p.origin.z});
            if (m.order.empty()) Order(t, near.empty() ? std::vector<Vec2>{{t.Width() * 0.5f, t.Depth() * 0.5f}} : near, m);

            // 前の刻みに渡した物 (置いた部品ごと) と比べて、変わった区画と急ぐようになった区画だけを渡す。
            Sent& sent = sent_[p.entity];
            const size_t count = t.chunks.size();
            uint64_t layers = 1469598103934665603ull;
            for (const terrain::TerrainLayer& l : t.layers) layers = (layers ^ static_cast<uint32_t>(l.id)) * 1099511628211ull;
            // 全部を渡す: 初め・大きさが変わった・木の種類が無くなった (前に渡した木を消す)。
            const bool all = sent.generation != m.generation || sent.versions.size() != count || (sent.kinds != 0 && !m.kinds);
            const bool every = all || sent.layers != layers || sent.kinds != m.kindsHash;  // (層・木の種類が変わった: 全部の区画が変わった)
            if (all) {
                sent = Sent{};
                sent.generation = m.generation;
                sent.versions.assign(count, 0);
                sent.urgent.assign(count, 0);
            }
            sent.layers = layers;
            sent.kinds = m.kindsHash;
            changed_.assign(count, every ? 1 : 0);
            bool any = every;
            for (int i = 0; i < static_cast<int>(count); ++i) {  // (区画の版が変わった: その形を読むまわり 3 x 3 の区画を作り直す)
                const uint64_t v = t.chunks[static_cast<size_t>(i)] ? t.chunks[static_cast<size_t>(i)]->version : 0;
                if (sent.versions[static_cast<size_t>(i)] == v) continue;
                sent.versions[static_cast<size_t>(i)] = v;
                any = true;
                const int cx = i % t.size.chunksX, cz = i / t.size.chunksX;
                for (int z = std::max(cz - 1, 0); z <= std::min(cz + 1, t.size.chunksZ - 1); ++z) {
                    for (int x = std::max(cx - 1, 0); x <= std::min(cx + 1, t.size.chunksX - 1); ++x) changed_[static_cast<size_t>(z) * t.size.chunksX + x] = 1;
                }
            }
            // 急ぐ: 動く物・カメラから kUrgentMeters の中の区画 (その刻みで作る)。ほかは物理が裏で作る。
            const float span = t.size.cell * static_cast<float>(terrain::kChunkCells);
            std::vector<int> urgentNow;
            for (const Vec2& f : near) {
                const int x0 = std::max(static_cast<int>(std::floor((f.x - kUrgentMeters) / span)), 0);
                const int x1 = std::min(static_cast<int>(std::floor((f.x + kUrgentMeters) / span)), t.size.chunksX - 1);
                const int z0 = std::max(static_cast<int>(std::floor((f.y - kUrgentMeters) / span)), 0);
                const int z1 = std::min(static_cast<int>(std::floor((f.y + kUrgentMeters) / span)), t.size.chunksZ - 1);
                for (int z = z0; z <= z1; ++z) {
                    for (int x = x0; x <= x1; ++x) {
                        const float cx0 = static_cast<float>(x) * span, cz0 = static_cast<float>(z) * span;
                        const float dx = std::max({cx0 - f.x, 0.f, f.x - (cx0 + span)}), dz = std::max({cz0 - f.y, 0.f, f.y - (cz0 + span)});
                        if (dx * dx + dz * dz <= kUrgentMeters * kUrgentMeters) urgentNow.push_back(z * t.size.chunksX + x);
                    }
                }
            }
            for (const int i : urgentNow) {  // (急ぐようになった: 物理がまだ作っていなければ、その刻みで作る)
                if (sent.urgent[static_cast<size_t>(i)] || changed_[static_cast<size_t>(i)]) continue;
                changed_[static_cast<size_t>(i)] = 1;
                any = true;
            }
            for (const int i : sent.urgentList) sent.urgent[static_cast<size_t>(i)] = 0;
            for (const int i : urgentNow) sent.urgent[static_cast<size_t>(i)] = 1;
            sent.urgentList = std::move(urgentNow);

            physics::StaticOwner owner;
            owner.entity = p.entity;
            owner.positionOnly = true;  // (地形は場所だけ: 描くのと同じ)
            owner.changesOnly = !all;
            if (!any) {
                out.push_back(std::move(owner));  // (何も変わっていない: 物理は前の物を保つ)
                continue;
            }
            if (all) owner.pieces.reserve(count * (m.kinds ? 2 : 1));
            for (const int i : m.order) {  // (近い順: 物理は裏でこの順に作る)
                if (!changed_[static_cast<size_t>(i)]) continue;
                const int cx = i % t.size.chunksX, cz = i / t.size.chunksX;
                const bool urgent = count <= kNowChunks || sent.urgent[static_cast<size_t>(i)] != 0;  // (小さな地形: 全部すぐ)
                if (m.kinds) {  // 木の幹 (区画のまわり 3 x 3 の版と種類の中身が変わったら作り直す)
                    physics::StaticPiece& trees = m.trees[static_cast<size_t>(i)];
                    const uint64_t version = (terrain::ChunkMeshKey(t, cx, cz) ^ m.kindsHash) | 1;
                    if (!trees.make || trees.version != version) {
                        auto maker = std::make_shared<TreesMaker>();
                        maker->data = Snapshot(t, m);
                        maker->kinds = m.kinds;
                        maker->cx = cx;
                        maker->cz = cz;
                        trees.key = TreesKey(cx, cz);
                        trees.version = version;
                        trees.make = std::move(maker);
                    }
                    trees.later = !urgent;
                    owner.pieces.push_back(trees);
                }
                physics::StaticPiece& grid = m.grids[static_cast<size_t>(i)];
                const uint64_t version = ChunkGridVersion(t, cx, cz);
                if (!grid.make || grid.version != version) {  // (変わった区画だけ作り直す)
                    auto maker = std::make_shared<GridMaker>();
                    maker->data = Snapshot(t, m);
                    maker->cx = cx;
                    maker->cz = cz;
                    grid.key = ChunkKey(cx, cz);
                    grid.version = version;
                    grid.make = std::move(maker);
                }
                grid.later = !urgent;
                owner.pieces.push_back(grid);
            }
            out.push_back(std::move(owner));
        }
        std::erase_if(made_, [&](const auto& kv) { return !used.contains(kv.first); });
        std::erase_if(sent_, [&](const auto& kv) { return !placedEntities.contains(kv.first); });
    }

private:
    struct Made {
        uint64_t generation = 0;                    // 作った地形の全体の番号 (置き場の generation)
        std::vector<physics::StaticPiece> grids;    // 区画ごとの高さの格子
        std::vector<physics::StaticPiece> trees;    // 区画ごとの木の幹 (段階 6)
        std::vector<int> order;                     // 区画を渡す順 (初めの注目点に近い順: 物理は裏でこの順に作る)
        std::shared_ptr<const terrain::TerrainData> snapshot;  // この刻みの地形の写し (作る物が持つ)
        std::shared_ptr<const TreeKinds> kinds;     // 当たりのある木の種類 (無い: null)
        uint64_t kindsHash = 0;
        double kindsAt = -1e9;                      // 最後に種類のファイルを読んだ時刻 (kKindsSeconds ごとに読み直す)
    };

    // 動く物 (剛体の「動く」「キネマティック」・キャラクター) とカメラのワールドの場所。
    static std::vector<Vec3> FocusPoints(const game_production::Scene& scene) {
        static const std::string body = reflect::TypeOf<physics::Rigidbody>().name, character = reflect::TypeOf<physics::Character>().name,
                                 camera = reflect::TypeOf<game_x_3d::Camera>().name;
        std::vector<Vec3> out;
        for (const game_production::TreeEntry& t : scene.TreeOrder()) {
            if (!t.activeInHierarchy) continue;
            const game_production::SceneEntity& e = *t.entity;
            bool moves = e.FindComponent(character) || e.FindComponent(camera);
            if (const game_production::Component* c = e.FindComponent(body); c && c->Known()) {
                moves = moves || static_cast<const physics::Rigidbody*>(c->value.Get())->motion != physics::Motion::Static;
            }
            game_production::Pose pose;
            if (moves && game_x_3d::Pose3D(scene, e.data.id, pose)) out.push_back(pose.position);
        }
        return out;
    }

    // 区画を渡す順: 一番近い注目点までの距離の近い順 (同じなら番号の順)。
    static void Order(const terrain::TerrainData& t, const std::vector<Vec2>& near, Made& m) {
        const float span = t.size.cell * static_cast<float>(terrain::kChunkCells);
        std::vector<std::pair<float, int>> byDistance;
        byDistance.reserve(t.chunks.size());
        for (int i = 0; i < static_cast<int>(t.chunks.size()); ++i) {
            const float x = (static_cast<float>(i % t.size.chunksX) + 0.5f) * span, z = (static_cast<float>(i / t.size.chunksX) + 0.5f) * span;
            float best = std::numeric_limits<float>::max();
            for (const Vec2& f : near) best = std::min(best, (x - f.x) * (x - f.x) + (z - f.y) * (z - f.y));
            byDistance.emplace_back(best, i);
        }
        std::sort(byDistance.begin(), byDistance.end());
        m.order.clear();
        for (const auto& [d, i] : byDistance) m.order.push_back(i);
    }

    static std::shared_ptr<const terrain::TerrainData> Snapshot(const terrain::TerrainData& t, Made& m) {
        if (!m.snapshot) m.snapshot = std::make_shared<const terrain::TerrainData>(t);  // (区画は変えない写しの shared_ptr: 軽い)
        return m.snapshot;
    }

    // 当たりのある木の種類 (中身を読む: 読めない種類は飛ばす) と、その中身の印。ファイルは kKindsSeconds ごとに読み直す
    // (前は物理の刻みごとに読んでいた)。
    static void Kinds(const terrain::TerrainData& t, const game_x_terrain::TerrainStore::Reader& read, double now, Made& m) {
        if (now - m.kindsAt < kKindsSeconds) return;
        m.kindsAt = now;
        auto kinds = std::make_shared<TreeKinds>();
        uint64_t hash = 0;
        for (const terrain::TerrainFoliage& fo : t.foliage) {
            const std::optional<std::string> bytes = read && !fo.kind.Empty() ? read(fo.kind) : std::nullopt;
            std::optional<terrain::FoliageFile> kind = bytes ? terrain::ReadFoliageFile(*bytes, nullptr) : std::nullopt;
            if (!kind || kind->shape != terrain::FoliageShape::Tree || !kind->collision) continue;
            hash = (hash ^ std::hash<std::string>{}(*bytes) ^ static_cast<uint32_t>(fo.id)) * 1099511628211ull;
            kinds->emplace_back(fo.id, std::move(*kind));
        }
        if (kinds->empty()) {
            m.kinds.reset();
        } else if (!m.kinds || hash != m.kindsHash) {
            m.kinds = std::move(kinds);
        }
        m.kindsHash = hash;
    }

    // 置いた部品ごとの、物理に渡した物 (変わった区画だけを渡すため)。
    struct Sent {
        uint64_t generation = ~0ull;
        uint64_t layers = 0, kinds = 0;
        std::vector<uint64_t> versions;  // 区画ごとの最後に見た版
        std::vector<uint8_t> urgent;     // 区画ごと: 急ぐ (前の刻み)
        std::vector<int> urgentList;     // ... の区画の番号
    };

    std::unordered_map<std::string, Made> made_;
    std::unordered_map<int, Sent> sent_;  // 置いた部品 (エンティティ) ごと
    std::vector<uint8_t> changed_;        // (作業用: 渡す区画)  // 地形のアセットの ID ごと (同じ地形を置いた部品どうしで同じ形)
};

}  // namespace

std::unique_ptr<physics::StaticShapeSource> CreateTerrainShapes() { return std::make_unique<TerrainShapes>(); }

}  // namespace rm::terrain_x_physics
