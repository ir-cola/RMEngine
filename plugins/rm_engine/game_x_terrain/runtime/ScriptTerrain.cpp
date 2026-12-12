#include "rm_engine/game_x_terrain/runtime/ScriptTerrain.h"

#include "base/Log.h"
#include "rm_engine/game_x_terrain/runtime/TerrainGround.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/game_x_terrain/runtime/sdk/RMTerrainAbi.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rm::game_x_terrain {

namespace {

using game_production::ScriptWorld;

// Play のシーンの地形 (読めない物は入らない)。
std::vector<PlacedTerrain> Placed(const ScriptWorld& w) {
    TerrainStore::Reader read;
    if (w.asset) read = [&w](const AssetRef& ref) { return w.asset(ref); };
    return PlacedTerrains(*w.scene, read);
}

bool Usable(const ScriptWorld& w, const float at[3]) { return w.scene && at && std::isfinite(at[0]) && std::isfinite(at[2]); }

int GroundAt(void* ctx, const float at[3], float* height, float normal[3]) {
    const ScriptWorld& w = *static_cast<const ScriptWorld*>(ctx);
    if (!Usable(w, at)) return 0;
    const std::vector<PlacedTerrain> terrains = Placed(w);
    const auto g = TerrainGroundAt(terrains, at[0], at[2]);
    if (!g) return 0;
    if (height) *height = g->height;
    if (normal) {
        normal[0] = g->normal.x;
        normal[1] = g->normal.y;
        normal[2] = g->normal.z;
    }
    return 1;
}

int LayerAt(void* ctx, const float at[3], char* out, uint32_t cap) {
    const ScriptWorld& w = *static_cast<const ScriptWorld*>(ctx);
    if (!Usable(w, at)) return -1;
    const std::vector<PlacedTerrain> terrains = Placed(w);
    const auto here = TerrainLayersAt(terrains, at[0], at[2]);
    if (!here) return -1;
    const terrain::TerrainLayer* layer = here->Dominant();
    const std::string& name = layer ? layer->name : std::string{};
    if (out && cap > 0) {
        const size_t n = std::min<size_t>(name.size(), cap - 1);
        std::memcpy(out, name.data(), n);
        out[n] = '\0';
    }
    return static_cast<int>(name.size());
}

float LayerWeight(void* ctx, const float at[3], const char* name) {
    const ScriptWorld& w = *static_cast<const ScriptWorld*>(ctx);
    if (!Usable(w, at) || !name) return 0.f;
    const std::vector<PlacedTerrain> terrains = Placed(w);
    const auto here = TerrainLayersAt(terrains, at[0], at[2]);
    return here ? here->Weight(name) : 0.f;
}

int Shape(void* ctx, int tool, const float at[3], float radius, float amount, float height) {
    const ScriptWorld& w = *static_cast<const ScriptWorld*>(ctx);
    if (!Usable(w, at)) return 0;
    terrain::BrushTool brush = terrain::BrushTool::Raise;
    bool invert = false;
    switch (tool) {
        case 0: brush = terrain::BrushTool::Raise; break;
        case 1: brush = terrain::BrushTool::Lower; break;
        case 2: brush = terrain::BrushTool::Smooth; break;
        case 3: brush = terrain::BrushTool::Flatten; break;
        case 4: brush = terrain::BrushTool::Hole; break;
        case 5:
            brush = terrain::BrushTool::Hole;
            invert = true;
            break;
        default: return 0;
    }
    TerrainStore::Reader read;
    if (w.asset) read = [&w](const AssetRef& ref) { return w.asset(ref); };
    return ShapeTerrainAt(*w.scene, read, brush, {at[0], at[1], at[2]}, radius, amount, height, invert) ? 1 : 0;
}

float GrassDistance(void* ctx, float meters) {
    const ScriptWorld& w = *static_cast<const ScriptWorld*>(ctx);
    if (!w.scene) return -1.f;
    const std::string type = reflect::TypeOf<TerrainRenderer>().name;
    float now = -1.f;
    for (const game_production::TreeEntry& t : w.scene->TreeOrder()) {
        if (!t.activeInHierarchy) continue;
        game_production::SceneEntity* e = w.scene->Find(t.entity->data.id);
        game_production::Component* c = e ? e->FindComponent(type) : nullptr;
        if (!c || !c->Known()) continue;
        auto& tr = *static_cast<TerrainRenderer*>(c->value.Get());
        if (std::isfinite(meters) && meters >= 0) tr.grassDistance = meters;
        if (now < 0) now = tr.grassDistance;
    }
    return now;
}

constexpr RmTerrainApi kTable{&GroundAt, &LayerAt, &LayerWeight, &Shape, &GrassDistance};

}  // namespace

const game_production::ScriptApiPart& ScriptTerrainPart() {
    static const game_production::ScriptApiPart part{RM_PART_TERRAIN, RM_PART_TERRAIN_VERSION, &kTable};
    return part;
}

const game_production::ScriptApiPart& ScriptTerrainPartVersion3() {
    // 版 3 の表は、今の版の頭 (grassDistance の無い前の SDK で作ったスクリプト)。
    static const game_production::ScriptApiPart part{RM_PART_TERRAIN, 3u, &kTable};
    return part;
}

const game_production::ScriptApiPart& ScriptTerrainPartVersion2() {
    // 版 2 の表は、今の版の頭 (shape の無い前の SDK で作ったスクリプト)。
    static const game_production::ScriptApiPart part{RM_PART_TERRAIN, 2u, &kTable};
    return part;
}

const game_production::ScriptApiPart& ScriptTerrainPartVersion1() {
    // 版 1 の表は、今の版の頭 (groundAt が同じ場所にある)。
    static const game_production::ScriptApiPart part{RM_PART_TERRAIN, 1u, &kTable};
    return part;
}

namespace {

class PlayTerrainEdits final : public game_production::PlayService {
public:
    ~PlayTerrainEdits() override { Undo(); }
    void SceneSwitched(std::span<const int> kept) override {
        (void)kept;
        Undo();
    }

private:
    static void Undo() {
        if (const int n = Terrains().UndoPlayEdits()) log::Info("スクリプトが変えた地形を {} つ元に戻しました", n);
    }
};

}  // namespace

std::unique_ptr<game_production::PlayService> CreatePlayTerrainEdits(const game_production::PlayHost& host) {
    (void)host;
    return std::make_unique<PlayTerrainEdits>();
}

}  // namespace rm::game_x_terrain
