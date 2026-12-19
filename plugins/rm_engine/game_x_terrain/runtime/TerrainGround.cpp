#include "rm_engine/game_x_terrain/runtime/TerrainGround.h"

#include "platform/Shell.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>

namespace rm::game_x_terrain {

TerrainStore::Reader ReaderOf(const game_production::AssetAccess* assets) {
    if (!assets || (!assets->bytes && !assets->file)) return {};  // (読めない: 読んである物だけ)
    auto asset = [assets](const AssetRef& ref) -> std::optional<std::string> {
        if (assets->bytes) {
            if (auto bytes = assets->bytes(ref)) return bytes;
        }
        if (assets->file) {
            const std::filesystem::path path = assets->file(ref);
            if (!path.empty()) {
                std::string err;
                return platform::ReadFileBytes(path, &err);
            }
        }
        return std::nullopt;
    };
    std::function<std::filesystem::path(const AssetRef&)> file;
    if (assets->file) file = [assets](const AssetRef& ref) { return assets->file(ref); };
    std::function<std::optional<std::string>(std::string_view)> path;
    if (assets->path) path = [assets](std::string_view p) { return assets->path(p); };
    return TerrainStore::Reader{std::move(asset), PartReader(std::move(file), std::move(path))};
}

std::vector<PlacedTerrain> PlacedTerrains(const game_production::Scene& scene, const TerrainStore::Reader& read) {
    std::vector<PlacedTerrain> out;
    const std::string type = reflect::TypeOf<TerrainRenderer>().name;
    const auto name = [](const AssetRef& ref) { return ref.guid; };
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        if (!t.activeInHierarchy) continue;
        const game_production::Component* c = t.entity->FindComponent(type);
        if (!c || !c->Known()) continue;
        const auto& tr = *static_cast<const TerrainRenderer*>(c->value.Get());
        if (tr.terrain.Empty()) continue;
        game_production::Pose pose;
        if (!game_x_3d::Pose3D(scene, t.entity->data.id, pose)) continue;  // (Transform が無い: 描かないので地面も無い)
        // (読み方が無い: 読んである物だけ。読んで「無い」と覚えると、後で読める所 - 描く側 - からも読まなくなる)
        const StoredTerrain* s = read ? Terrains().Get(tr.terrain, read, name, Terrains().Now(), false) : Terrains().Loaded(tr.terrain);
        if (!s) continue;
        out.push_back({t.entity->data.id, pose.position, s});
    }
    return out;
}

std::optional<game_x_3d::GroundHere> TerrainGroundAt(std::span<const PlacedTerrain> terrains, float x, float z) {
    std::optional<game_x_3d::GroundHere> best;
    for (const PlacedTerrain& p : terrains) {
        const terrain::TerrainData& t = p.stored->data;
        const float lx = x - p.origin.x, lz = z - p.origin.z;
        const std::optional<float> h = terrain::HeightAt(t, lx, lz);
        if (!h) continue;
        const float y = p.origin.y + *h;
        if (best && best->height >= y) continue;
        best = game_x_3d::GroundHere{y, terrain::NormalAt(t, lx, lz).value_or(Vec3{0, 1, 0})};
    }
    return best;
}

const terrain::TerrainLayer* LayersHere::Dominant() const {
    if (!data || data->layers.empty()) return nullptr;
    size_t best = 0;
    for (size_t k = 1; k < data->layers.size() && k < weights.size(); ++k) {
        if (weights[k] > weights[best]) best = k;
    }
    return &data->layers[best];
}

float LayersHere::Weight(std::string_view name) const {
    float sum = 0;
    for (size_t k = 0; data && k < data->layers.size() && k < weights.size(); ++k) {
        if (data->layers[k].name == name) sum += weights[k];
    }
    return sum;
}

std::optional<LayersHere> TerrainLayersAt(std::span<const PlacedTerrain> terrains, float x, float z) {
    std::optional<LayersHere> best;
    float top = 0;
    for (const PlacedTerrain& p : terrains) {
        const terrain::TerrainData& t = p.stored->data;
        const float lx = x - p.origin.x, lz = z - p.origin.z;
        const std::optional<float> h = terrain::HeightAt(t, lx, lz);  // (穴・外: 地面が無い)
        if (!h) continue;
        const float y = p.origin.y + *h;
        if (best && top >= y) continue;
        const auto w = terrain::LayerWeightsAt(t, lx, lz);
        if (!w) continue;
        best = LayersHere{&t, *w};
        top = y;
    }
    return best;
}

void AnswerGround(const game_production::Scene& scene, const game_production::AssetAccess* assets, std::span<const Vec2> xz,
                  std::span<std::optional<game_x_3d::GroundHere>> out) {
    const std::vector<PlacedTerrain> terrains = PlacedTerrains(scene, ReaderOf(assets));
    if (terrains.empty()) return;
    for (size_t i = 0; i < xz.size() && i < out.size(); ++i) {
        const auto g = TerrainGroundAt(terrains, xz[i].x, xz[i].y);
        if (g && (!out[i] || out[i]->height < g->height)) out[i] = g;
    }
}

uint64_t GroundAnswerStamp(const game_production::Scene& scene, const game_production::AssetAccess* assets) {
    uint64_t h = 0xCBF29CE484222325ull;
    auto mix = [&h](uint64_t v) { h = (h ^ v) * 0x100000001B3ull; };
    auto bits = [](float f) { return static_cast<uint64_t>(std::bit_cast<uint32_t>(f)); };
    for (const PlacedTerrain& p : PlacedTerrains(scene, ReaderOf(assets))) {
        mix(static_cast<uint64_t>(p.entity));
        mix(bits(p.origin.x) | bits(p.origin.y) << 32);
        mix(bits(p.origin.z));
        mix(reinterpret_cast<uintptr_t>(p.stored));
        mix(p.stored->generation);
        mix(p.stored->loads);
        mix(p.stored->edits);
        mix(p.stored->data.chunks.size());
        for (const auto& c : p.stored->data.chunks) mix(reinterpret_cast<uintptr_t>(c.get()));
    }
    return h;
}

bool ShapeTerrainAt(const game_production::Scene& scene, const TerrainStore::Reader& read, terrain::BrushTool tool, Vec3 at, float radius, float amount,
                    float height, bool invert) {
    if (!std::isfinite(at.x) || !std::isfinite(at.z) || !std::isfinite(radius) || !(radius > 0)) return false;
    const std::vector<PlacedTerrain> terrains = PlacedTerrains(scene, read);
    const PlacedTerrain* pick = nullptr;
    float best = std::numeric_limits<float>::lowest();
    bool ground = false;
    for (const PlacedTerrain& p : terrains) {
        const terrain::TerrainData& t = p.stored->data;
        const float x = at.x - p.origin.x, z = at.z - p.origin.z;
        if (x < -radius || z < -radius || x > t.Width() + radius || z > t.Depth() + radius) continue;  // (筆がかからない)
        const auto g = TerrainGroundAt(std::span<const PlacedTerrain>(&p, 1), at.x, at.z);
        if (g ? !ground || g->height > best : !ground && !pick) {
            pick = &p;
            if (g) {
                ground = true;
                best = g->height;
            }
        }
    }
    if (!pick) return false;
    StoredTerrain* s = Terrains().Loaded(AssetRef{pick->stored->guid});
    if (!s) return false;
    const Vec2 here{at.x - pick->origin.x, at.z - pick->origin.z};
    TerrainStore::LoadAround(*s, here, radius);  // (まだ読んでいない区画: 先に読む)
    std::optional<terrain::TerrainData> before;
    if (!s->beforePlay) before = s->data;  // (区画は写しを指すだけ: 軽い)
    const std::vector<terrain::ChunkSwap> swaps = terrain::ShapeTerrain(s->data, tool, here, radius, amount, height - pick->origin.y, invert);
    if (swaps.empty()) return false;
    if (before) s->beforePlay = std::move(before);
    if (s->editedAt.size() != s->data.chunks.size()) s->editedAt.assign(s->data.chunks.size(), 0);
    ++s->edits;
    for (const terrain::ChunkSwap& w : swaps) {
        if (w.index >= 0 && static_cast<size_t>(w.index) < s->editedAt.size()) s->editedAt[static_cast<size_t>(w.index)] = s->edits;
    }
    return true;
}

}  // namespace rm::game_x_terrain
