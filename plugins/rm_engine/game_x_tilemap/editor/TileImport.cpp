#include "rm_engine/game_x_tilemap/editor/TileImport.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "editor/assets/AssetAction.h"
#include "platform/Image.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_production/runtime/Prefab.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/space2d/runtime/Transform2D.h"

#include <filesystem>
#include <format>

namespace rm::game_x_tilemap {

namespace {

namespace fs = std::filesystem;
using game_production::AddComponentTo;
using game_production::Scene;

constexpr int kOrderStep = 10;  // 層の並び順の間 (あとで間に層やキャラクターを挟める)

int Placed(Scene& scene, const std::string& name, int parent, Vec2 position, Vec2 scale = {1, 1}) {
    const int id = scene.Create(name.empty() ? std::string("-") : name, parent);
    if (space2d::Transform2D* t = AddComponentTo<space2d::Transform2D>(scene, id)) {
        t->position = position;
        t->scale = scale;
    }
    return id;
}

void AddGrid(Scene& scene, int entity, const tilemap::ImportedGrid& g, const AssetRef& tileset) {
    if (TileGrid* grid = AddComponentTo<TileGrid>(scene, entity)) {
        grid->shape = g.shape;
        grid->cellSize = g.cell;
    }
    int order = 0;
    for (const tilemap::ImportedLayer& l : g.layers) {
        const int id = Placed(scene, l.name, entity, l.offset, l.scale);
        if (game_production::SceneEntity* e = scene.Find(id)) e->data.active = l.visible;
        if (l.objects) {
            for (const tilemap::ImportedObject& o : l.items) {
                const int obj = Placed(scene, o.name.empty() ? (o.type.empty() ? std::string("Object") : o.type) : o.name, id, o.position);
                if (game_production::SceneEntity* e = scene.Find(obj)) e->data.tag = o.type;
            }
            continue;
        }
        if (TileLayer* layer = AddComponentTo<TileLayer>(scene, id)) {
            layer->tileset = tileset;
            layer->order = order;
            layer->color = l.color;
            layer->collision = l.collision;
            layer->chunk = tilemap::kChunkSize;
            layer->chunks = l.chunks;
        }
        order += kOrderStep;
    }
}

size_t CountLayers(const tilemap::ImportedMap& map, bool objects) {
    size_t n = 0;
    for (const auto& g : map.grids)
        for (const auto& l : g.layers) n += objects ? l.items.size() : (l.objects ? 0 : 1);
    return n;
}

}  // namespace

json::Value ImportedPrefab(const tilemap::ImportedMap& map, const AssetRef& tileset, const std::string& name, const json::Value* previous) {
    Scene scene;
    const int root = Placed(scene, name, 0, {});
    if (map.grids.size() == 1) {
        AddGrid(scene, root, map.grids[0], tileset);
    } else {
        for (const tilemap::ImportedGrid& g : map.grids) AddGrid(scene, Placed(scene, g.name, root, g.position), g, tileset);
    }
    return game_production::MakePrefab(scene, root, nullptr, previous);
}

void ConvertMapAsset(const editor::AssetActionContext& ctx) {
    const fs::path folder = ctx.file.parent_path();
    const std::string fileName = PathToUtf8(ctx.file.filename());
    const std::string stem = PathToUtf8(ctx.file.stem());
    std::string why;
    const auto bytes = platform::ReadFileBytes(ctx.file, &why);
    if (!bytes) {
        log::Warn("「{}」を読めません: {}", fileName, why);
        return;
    }
    const tilemap::MapFileLoader load = [&folder](const std::string& rel) -> std::optional<std::string> {
        std::string ignored;
        return platform::ReadFileBytes((folder / PathFromUtf8(rel)).lexically_normal(), &ignored);
    };
    auto map = tilemap::ImportMapFile(fileName, *bytes, load, &why);
    if (!map) {
        log::Warn("「{}」をタイルマップに変換できません: {}", fileName, why);
        return;
    }
    // 絵の元の画像 (マップが指すもの・作ったもの) の ID。
    for (const tilemap::ImportedImage& img : map->images) {
        fs::path at;
        if (!img.madeName.empty()) {
            at = folder / PathFromUtf8(img.madeName);
            platform::Image pixels;
            pixels.width = static_cast<uint32_t>(img.width);
            pixels.height = static_cast<uint32_t>(img.height);
            pixels.pixels = img.rgba;
            const auto png = platform::EncodeRgbaPng(platform::ThreadImagingFactory(), pixels, &why);
            if (!png || !platform::WriteFileAtomic(at, *png, &why)) {
                log::Warn("「{}」を書けません: {}", img.madeName, why);
                continue;
            }
        } else {
            at = (folder / PathFromUtf8(img.path)).lexically_normal();
        }
        std::error_code ec;
        if (!fs::exists(at, ec)) {
            log::Warn("「{}」: 画像「{}」がありません", fileName, img.path);
            continue;
        }
        const std::string guid = ctx.idOf ? ctx.idOf(at) : std::string();
        if (guid.empty()) {
            log::Warn("「{}」: 画像「{}」が Assets の外にあるので、タイルセットに入れられません (マップと一緒に Assets に入れてください)", fileName, img.path);
            continue;
        }
        for (tilemap::TileSource& s : map->tileset.sources)
            if (s.id == img.source) s.image = AssetRef{guid};
    }
    // タイルセット (前のファイルの知らないキーは残す)。
    const fs::path tilesetFile = folder / PathFromUtf8(stem + tilemap::kTilesetExtension);
    reflect::Unknowns unknowns;
    if (std::error_code ec; fs::exists(tilesetFile, ec)) {
        std::string ignored;
        if (const auto old = platform::ReadFileBytes(tilesetFile, &ignored)) tilemap::ReadTileset(*old, &ignored, &unknowns);
    }
    if (!platform::WriteFileAtomic(tilesetFile, tilemap::WriteTileset(map->tileset, &unknowns), &why)) {
        log::Warn("「{}」を書けません: {}", PathToUtf8(tilesetFile.filename()), why);
        return;
    }
    const std::string tilesetId = ctx.idOf ? ctx.idOf(tilesetFile) : std::string();
    if (tilesetId.empty()) {
        log::Warn("「{}」をアセットにできませんでした", PathToUtf8(tilesetFile.filename()));
        return;
    }
    // Prefab (前のものが読めれば、その知らないキーは残す)。
    const fs::path prefabFile = folder / PathFromUtf8(stem + game_production::kPrefabExtension);
    std::optional<json::Value> previous;
    if (std::error_code ec; fs::exists(prefabFile, ec)) {
        std::string ignored;
        if (const auto old = platform::ReadFileBytes(prefabFile, &ignored)) previous = json::Parse(*old);
        if (previous && (!game_production::IsPrefab(*previous) || game_production::NewerPrefab(*previous))) previous.reset();
    }
    const json::Value prefab = ImportedPrefab(*map, AssetRef{tilesetId}, stem, previous ? &*previous : nullptr);
    if (!platform::WriteFileAtomic(prefabFile, json::Write(prefab), &why)) {
        log::Warn("「{}」を書けません: {}", PathToUtf8(prefabFile.filename()), why);
        return;
    }
    if (ctx.idOf) ctx.idOf(prefabFile);
    for (const std::string& w : map->warnings) log::Warn("「{}」: {}", fileName, w);
    log::Info("「{}」をタイルマップに変換しました: {} と {} (グリッド {} 個・層 {} 個・オブジェクト {} 個・絵の元 {} 個)", fileName,
              PathToUtf8(tilesetFile.filename()), PathToUtf8(prefabFile.filename()), map->grids.size(), CountLayers(*map, false), CountLayers(*map, true),
              map->tileset.sources.size());
}

}  // namespace rm::game_x_tilemap
