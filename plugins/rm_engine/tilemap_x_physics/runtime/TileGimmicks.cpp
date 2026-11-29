#include "rm_engine/tilemap_x_physics/runtime/TileGimmicks.h"

#include "base/Json.h"
#include "base/Log.h"
#include "core/paint/Runs.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/runtime/Prefab.h"
#include "rm_engine/game_x_2d/runtime/ScriptTransform2D.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/game_x_tilemap/runtime/TileStream.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/tilemap/runtime/TileCell.h"

#include <cmath>
#include <format>
#include <unordered_map>

namespace rm::tilemap_x_physics {

namespace {

using game_production::Scene;
using game_production::SystemContext;
using tilemap::Cell;
using tilemap::TileGimmick;
using tilemap::TileValue;

// Play のコピーごとに覚える物 (タイルセットの表と、中身の Prefab)。
struct GimmickState {
    TileColliders colliders{false};
    std::unordered_map<std::string, std::optional<json::Value>> prefabs;
};

TileValue CellValue(const game_x_tilemap::TileLayer& layer, Cell c) {
    const Cell k = tilemap::ChunkOf(c);
    const std::string text = tilemap::ChunkCells(layer.chunks, k.x, k.y);
    if (text.empty()) return 0;
    return paint::DecodeRunsU32(text, tilemap::kChunkCells)[static_cast<size_t>(tilemap::IndexInChunk(c))];
}

void SetCellValue(game_x_tilemap::TileLayer& layer, Cell c, TileValue v) {
    const Cell k = tilemap::ChunkOf(c);
    const std::string text = tilemap::ChunkCells(layer.chunks, k.x, k.y);
    std::vector<TileValue> cells = text.empty() ? std::vector<TileValue>(tilemap::kChunkCells, 0) : paint::DecodeRunsU32(text, tilemap::kChunkCells);
    cells[static_cast<size_t>(tilemap::IndexInChunk(c))] = v;
    bool empty = true;
    for (const TileValue x : cells) empty = empty && tilemap::IsEmpty(x);
    game_x_tilemap::SetLayerChunk(layer, k.x, k.y, empty ? std::string() : paint::EncodeRuns(std::span<const TileValue>(cells)));
}

// 中身の Prefab をワールドの点 `at` に作る。
void Spawn(SystemContext& ctx, GimmickState& state, const AssetBytes& bytes, const AssetRef& ref, Vec2 at) {
    const game_production::PrefabReader reader = [&](const AssetRef& r) -> const json::Value* {
        auto [it, fresh] = state.prefabs.try_emplace(r.guid);
        if (fresh) {
            std::optional<json::Value> doc;
            if (const auto got = bytes(r)) doc = json::Parse(*got);
            if (doc && !game_production::IsPrefab(*doc)) doc.reset();
            if (doc && ctx.registry) game_production::UpgradePrefab(*doc, *ctx.registry);
            if (!doc) log::Warn("タイルの仕掛け: 中身の Prefab ({}) を読めません", r.guid);
            it->second = std::move(doc);
        }
        return it->second ? &*it->second : nullptr;
    };
    reflect::Warnings warnings;
    const int made = game_production::SpawnPrefab(ctx.scene, ref, 0, reader, warnings);
    for (const auto& w : warnings) log::Warn("タイルの仕掛け: {}", w);
    if (!made) return;
    game_production::SceneEntity* e = ctx.scene.Find(made);
    game_production::Component* t = e ? e->FindComponent(reflect::TypeOf<space2d::Transform2D>().name) : nullptr;
    if (t && t->Known()) static_cast<space2d::Transform2D*>(t->value.Get())->position = at;  // (一番上なのでそのままワールド)
}

void Tell(SystemContext& ctx, int layer, const char* name, Cell c, int other) {
    if (ctx.events) ctx.events->push_back({layer, name, 0, std::format("{},{}", c.x, c.y), other});
}

}  // namespace

AssetBytes BytesFrom(const game_production::AssetAccess* assets) {
    return [assets](const AssetRef& ref) -> std::optional<std::string> {
        if (!assets) return std::nullopt;
        if (assets->bytes) {
            if (auto b = assets->bytes(ref)) return b;
        }
        if (assets->file) {
            const std::filesystem::path file = assets->file(ref);
            std::string err;
            if (!file.empty()) return platform::ReadFileBytes(file, &err);
        }
        return std::nullopt;
    };
}

void RunTileGimmicks(SystemContext& ctx) {
    physics::PhysicsWorld* world = physics::FindWorldOf(ctx.scene);
    if (!world || world->StaticContacts().empty()) return;
    GimmickState& state = ctx.scene.PlayState<GimmickState>("rm_engine.tilemap_x_physics.gimmicks");
    const AssetBytes bytes = BytesFrom(ctx.assets);
    const std::vector<physics::StaticContact> contacts = world->StaticContacts();  // (下で層を変えるので写し)
    for (const physics::StaticContact& k : contacts) {
        const game_x_tilemap::TileLayer* found = game_x_tilemap::LayerOf(ctx.scene, k.owner);
        if (!found || found->chunk != tilemap::kChunkSize) continue;
        const tilemap::CollisionTable* table = state.colliders.CollisionOf(found->tileset, bytes);
        const tilemap::Tileset* set = state.colliders.SetOf(found->tileset, bytes);
        if (!table || !set) continue;
        const space2d::Mat3 m = game_x_2d::WorldMatrix2D(ctx.scene, k.owner);
        const auto inv = space2d::Inverse(m);
        if (!inv) continue;
        const tilemap::GridGeometry grid = game_x_tilemap::GridOf(ctx.scene, k.owner);
        // 当たったマス: 形の側へ少し入った点。横は相手の真ん中の列を先に (下から叩くとき、頭の真上のマス)。
        const Vec2 inside = space2d::TransformPoint(*inv, {k.point.x - k.normal.x * 0.05f, k.point.y - k.normal.y * 0.05f});
        const Vec2 center = space2d::TransformPoint(*inv, {k.otherCenter.x, k.otherCenter.y});
        const Vec2 origin = space2d::TransformPoint(*inv, {0, 0});
        const Vec2 n2 = space2d::TransformPoint(*inv, {k.normal.x, k.normal.y});
        Vec2 normal{n2.x - origin.x, n2.y - origin.y};  // 層の中の向き
        const float len = std::sqrt(normal.x * normal.x + normal.y * normal.y);
        if (len > 1e-6f) normal = {normal.x / len, normal.y / len};
        Cell cell = tilemap::CellOfPoint(grid, {center.x, inside.y});
        const tilemap::TileInfo* info = table->Find(CellValue(*found, cell));
        if (!info || info->gimmick == TileGimmick::None) {
            cell = tilemap::CellOfPoint(grid, inside);
            info = table->Find(CellValue(*found, cell));
        }
        if (!info) continue;
        const tilemap::TileInfo tile = *info;  // (層を変えると表を作り直すことがある)
        game_production::SceneEntity* e = ctx.scene.Find(k.owner);
        game_production::Component* comp = e ? e->FindComponent(reflect::TypeOf<game_x_tilemap::TileLayer>().name) : nullptr;
        if (!comp) continue;
        auto& layer = *static_cast<game_x_tilemap::TileLayer*>(comp->value.Get());
        const Vec2 up2 = space2d::TransformPoint(m, {0, 1}), o2 = space2d::TransformPoint(m, {0, 0});
        Vec2 up{up2.x - o2.x, up2.y - o2.y};
        const float upLen = std::sqrt(up.x * up.x + up.y * up.y);
        if (upLen > 1e-6f) up = {up.x / upLen, up.y / upLen};
        if (tile.gimmick == TileGimmick::Spring) {
            if (normal.y < 0.7f) continue;  // (上に乗ったときだけ)
            const auto v = world->Velocity(ctx.scene, k.other);
            Vec3 out = v.value_or(Vec3{});
            const float along = out.x * up.x + out.y * up.y;
            out.x += up.x * (tile.springSpeed - along);
            out.y += up.y * (tile.springSpeed - along);
            if (world->Launch(ctx.scene, k.other, out)) Tell(ctx, k.owner, "TileSpring", cell, k.other);
            continue;
        }
        if (tile.gimmick != TileGimmick::Break && tile.gimmick != TileGimmick::Box) continue;
        const bool fromSide = tile.hitFrom == tilemap::TileHitFrom::Below   ? normal.y < -0.7f
                              : tile.hitFrom == tilemap::TileHitFrom::Above ? normal.y > 0.7f
                                                                            : true;
        if (!fromSide || k.speed < tile.hitSpeed) continue;
        if (tile.gimmick == TileGimmick::Break) {
            SetCellValue(layer, cell, 0);
            Tell(ctx, k.owner, "TileBroken", cell, k.other);
            continue;
        }
        TileValue after = 0;
        if (!tile.after.empty()) {
            for (const tilemap::TileInfo& t : set->tiles) {
                if (t.name == tile.after) after = tilemap::MakeTile(t.source, t.column, t.row);
            }
            if (!after) log::Warn("タイルの仕掛け: 叩いた後のタイル「{}」がタイルセットにありません", tile.after);
        }
        SetCellValue(layer, cell, after);
        if (!tile.content.Empty()) {
            const Vec2 above = tilemap::CenterOf(grid, cell);  // (1 マス分上)
            Spawn(ctx, state, bytes, tile.content, space2d::TransformPoint(m, {above.x, above.y + grid.cell.y}));
        }
        Tell(ctx, k.owner, "TileOpened", cell, k.other);
    }
}

}  // namespace rm::tilemap_x_physics
