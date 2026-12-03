#include "rm_engine/game_x_terrain/runtime/TerrainGround.h"

#include "platform/Shell.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <string>

namespace rm::game_x_terrain {

TerrainStore::Reader ReaderOf(const game_production::AssetAccess* assets) {
    if (!assets || (!assets->bytes && !assets->file)) return {};  // (読めない: 読んである物だけ)
    return [assets](const AssetRef& ref) -> std::optional<std::string> {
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

}  // namespace rm::game_x_terrain
