#include "rm_engine/tilemap_x_physics/runtime/TileColliders.h"

#include "base/Log.h"
#include "core/paint/Runs.h"

#include <algorithm>

namespace rm::tilemap_x_physics {

namespace {

constexpr double kTableLookSeconds = 0.5;  // エディターでタイルセットを読み直す間

}  // namespace

uint64_t PieceKey(int x, int y, int surface) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(x) & 0xFFFFFFu) << 40) | (static_cast<uint64_t>(static_cast<uint32_t>(y) & 0xFFFFFFu) << 16) |
           static_cast<uint64_t>(surface & 0xFFFF);
}

const tilemap::Tileset* TileColliders::SetOf(const AssetRef& ref, const AssetBytes& bytes, double now) {
    const Table* t = TableOf(ref, bytes, now);
    return t ? &t->set : nullptr;
}

const tilemap::CollisionTable* TileColliders::CollisionOf(const AssetRef& ref, const AssetBytes& bytes, double now) {
    const Table* t = TableOf(ref, bytes, now);
    return t ? &t->table : nullptr;
}

namespace {

// 物体を分ける当たりの性質 (すり抜け床は受け止める側の向きでも分ける)。
struct Surface {
    float friction = 0.5f, bounciness = 0.f, beltX = 0.f, beltY = 0.f;
    bool oneWay = false, report = false;
    float upX = 0.f, upY = 1.f;  // すり抜け床の受け止める側 (マスの中。すり抜け床でないときは上のまま)
    bool operator==(const Surface&) const = default;
};

// `flips`: マスの値の反転 (ベルトを左右反転して置くと逆へ運ぶ。回すと縦に運ぶ。すり抜け床を上下反転すると下から乗る:
// どちらもベルトと同じ tilemap::FlipDirection。docs/ONE_WAY.md 2 章)。
Surface SurfaceOf(const tilemap::TileInfo& i, tilemap::TileValue flips) {
    Surface s;
    s.friction = i.friction;
    s.bounciness = i.bounciness;
    s.oneWay = i.oneWay;
    if (i.oneWay) {
        const Vec2 up = tilemap::FlipDirection({0, 1}, flips);
        s.upX = up.x;
        s.upY = up.y;
    }
    if (i.gimmick == tilemap::TileGimmick::Conveyor) {
        const Vec2 belt = tilemap::FlipDirection({i.beltSpeed, 0}, flips);
        s.beltX = belt.x;
        s.beltY = belt.y;
    }
    s.report = i.gimmick == tilemap::TileGimmick::Break || i.gimmick == tilemap::TileGimmick::Box || i.gimmick == tilemap::TileGimmick::Spring;
    return s;
}

}  // namespace

const TileColliders::Table* TileColliders::TableOf(const AssetRef& ref, const AssetBytes& bytes, double now) {
    if (ref.Empty() || !bytes) return nullptr;
    Table& t = tables_[ref.guid];
    const bool look = t.readAt < 0 || (reread_ && (now - t.readAt >= kTableLookSeconds || now < t.readAt));
    if (look) {
        t.readAt = now;
        const auto got = bytes(ref);
        if (!got) {
            if (!t.told) log::Warn("タイルの当たり: タイルセット ({}) が見つからないので、その層は当たりません", ref.guid);
            t.told = true;
            t.ok = false;
            t.bytes.clear();
        } else if (*got != t.bytes || !t.ok) {
            t.bytes = *got;
            std::string err;
            const auto set = tilemap::ReadTileset(*got, &err);
            t.ok = set.has_value();
            if (set) t.table = tilemap::CollisionTable(*set), t.set = *set;
            if (!set && !t.told) log::Warn("タイルの当たり: タイルセット ({}) を読めません: {}", ref.guid, err);
            t.told = !set;
        }
    }
    return t.ok ? &t : nullptr;
}

std::vector<physics::StaticPiece> TileColliders::Pieces(const game_production::Scene& scene, int entity, const game_x_tilemap::TileLayer& layer,
                                                        const AssetBytes& bytes, double now) {
    std::vector<physics::StaticPiece> out;
    const Table* table = TableOf(layer.tileset, bytes, now);
    auto& chunks = layers_[entity];
    if (!table || table->table.Empty() || layer.chunk != tilemap::kChunkSize) {
        chunks.clear();
        return out;
    }
    const tilemap::GridGeometry grid = game_x_tilemap::GridOf(scene, entity);
    const uint64_t fp = table->table.Fingerprint();
    std::map<std::pair<int, int>, Chunk> now2;
    for (const tilemap::TileChunk& ch : layer.chunks) {
        auto it = chunks.find({ch.x, ch.y});
        Chunk c = it != chunks.end() ? std::move(it->second) : Chunk{};
        if (!c.built || c.cells != ch.cells || c.table != fp || !(c.grid == grid)) {
            const std::vector<tilemap::TileValue> cells = paint::DecodeRunsU32(ch.cells, tilemap::kChunkCells);
            // 性質ごとにマスを分けてから、それぞれをまとめる。
            std::vector<Surface> surfaces;
            std::vector<int> of(cells.size(), -1);
            for (size_t i = 0; i < cells.size(); ++i) {
                const tilemap::TileInfo* info = table->table.Find(cells[i]);
                if (!info) continue;
                const Surface s = SurfaceOf(*info, tilemap::FlipsOf(cells[i]));
                auto at = std::find(surfaces.begin(), surfaces.end(), s);
                if (at == surfaces.end()) at = surfaces.insert(surfaces.end(), s);
                of[i] = static_cast<int>(at - surfaces.begin());
            }
            c.pieces.clear();
            for (size_t k = 0; k < surfaces.size(); ++k) {
                std::vector<tilemap::TileValue> only(cells.size(), 0);
                for (size_t i = 0; i < cells.size(); ++i) {
                    if (of[i] == static_cast<int>(k)) only[i] = cells[i];
                }
                const tilemap::ChunkCollision col = tilemap::CollideChunk(only, {ch.x, ch.y}, grid, table->table);
                if (col.Empty()) continue;
                const Surface& s = surfaces[k];
                auto g = std::make_shared<physics::StaticGeometry>();
                for (const tilemap::CollisionBox& b : col.boxes) g->boxes2D.push_back({b.min, b.max});
                g->polygons2D = col.polygons;
                g->friction = s.friction;
                g->bounciness = s.bounciness;
                g->oneWay = s.oneWay;
                g->oneWayUp = {s.upX, s.upY};
                g->report = s.report;
                g->surfaceVelocity = {s.beltX, s.beltY};
                c.pieces.push_back({PieceKey(ch.x, ch.y, static_cast<int>(k)), nextVersion_++, std::move(g)});
            }
            c.cells = ch.cells;
            c.table = fp;
            c.grid = grid;
            c.built = true;
        }
        out.insert(out.end(), c.pieces.begin(), c.pieces.end());
        now2.emplace(std::pair{ch.x, ch.y}, std::move(c));
    }
    chunks = std::move(now2);  // (層から消えた区画は忘れる)
    return out;
}

void TileColliders::Forget(const std::vector<int>& alive) {
    std::erase_if(layers_, [&](const auto& kv) { return std::find(alive.begin(), alive.end(), kv.first) == alive.end(); });
}

}  // namespace rm::tilemap_x_physics
