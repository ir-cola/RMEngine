#include "rm_engine/game_x_tilemap/editor/TileEdit.h"

#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"

#include <algorithm>

namespace rm::game_x_tilemap {

TileEditCommand::TileEditCommand(std::function<reflect::EditTarget()> resolve, std::vector<ChunkChange> changes, std::string label)
    : resolve_(std::move(resolve)), changes_(std::move(changes)), label_(std::move(label)) {}

bool TileEditCommand::IsNoOp() const {
    return std::all_of(changes_.begin(), changes_.end(), [](const ChunkChange& c) { return c.before == c.after; });
}

size_t TileEditCommand::Bytes() const {
    size_t n = 0;
    for (const ChunkChange& c : changes_) n += c.before.size() + c.after.size() + 16;
    return n;
}

void TileEditCommand::Apply(bool after) {
    const reflect::EditTarget t = resolve_ ? resolve_() : reflect::EditTarget{};
    if (!t.object) return;  // (層が消えた)
    auto& layer = *static_cast<TileLayer*>(t.object);
    for (const ChunkChange& c : changes_) tilemap::SetChunkCells(layer.chunks, c.x, c.y, after ? c.after : c.before);
}

int RepaintLayer(game_production::SceneViewHost& host, int entity, const tilemap::AutoTable& table) {
    if (!host.component || host.playing) return 0;
    auto resolve = host.component(entity, reflect::TypeOf<TileLayer>().name);
    const reflect::EditTarget t = resolve ? resolve() : reflect::EditTarget{};
    if (!t.object) return 0;
    const auto& layer = *static_cast<const TileLayer*>(t.object);
    if (layer.chunk != tilemap::kChunkSize) return 0;
    tilemap::TileStore store;
    store.Load(layer.chunks, layer.chunk);
    tilemap::ChunkSet touched;
    tilemap::AutoTable shaped = table;
    shaped.shape = GridOf(host.scene, entity).shape;
    if (!tilemap::RepaintAuto(store, shaped, touched)) return 0;
    std::vector<ChunkChange> changes;
    for (const tilemap::Cell& k : tilemap::ChunksOf(touched)) {
        std::string before = tilemap::ChunkCells(layer.chunks, k.x, k.y), after = store.Encode(k);
        if (before != after) changes.push_back({k.x, k.y, std::move(before), std::move(after)});
    }
    if (changes.empty()) return 0;
    const int n = static_cast<int>(changes.size());
    host.host.History().Push(std::make_unique<TileEditCommand>(std::move(resolve), std::move(changes), "オートタイルを規則で塗り直す"), false);
    return n;
}

}  // namespace rm::game_x_tilemap
