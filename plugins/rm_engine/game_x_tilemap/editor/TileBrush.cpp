#include "rm_engine/game_x_tilemap/editor/TileBrush.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/space2d/runtime/Atlas.h"

#include <d2d1.h>

namespace rm::game_x_tilemap {

namespace {

constexpr double kLookSeconds = 0.25;

}  // namespace

tilemap::Stamp TileBrush::Current(const std::string& tileset) const {
    if (tileset.empty() || tileset != state.tileset) return {};
    if (!picked.Empty()) return picked;
    if (state.source <= 0 || state.width <= 0 || state.height <= 0) return {};
    return tilemap::StampOfTiles(state.source, state.column, state.row, state.width, state.height);
}

TileBrush& Brush() {
    static TileBrush brush;
    return brush;
}

const tilemap::Tileset* TilesetReader::Get(editor::SoftwareHost& host, const AssetRef& ref, double now) {
    if (ref.Empty()) return nullptr;
    Entry& e = entries_[ref.guid];
    if (e.lookedAt >= 0 && now - e.lookedAt < kLookSeconds && now >= e.lookedAt) return e.set ? &*e.set : nullptr;
    e.lookedAt = now;
    const auto bytes = host.AssetContent(ref);
    if (!bytes) {
        if (!e.told) log::Warn("タイル: タイルセット ({}) がプロジェクトに見つかりません", ref.guid);
        e.told = true;
        e.set.reset();
        e.bytes.clear();
        return nullptr;
    }
    if (*bytes != e.bytes || !e.set) {
        e.bytes = *bytes;
        std::string err;
        e.set = tilemap::ReadTileset(*bytes, &err);
        if (!e.set && !e.told) log::Warn("タイル: タイルセット「{}」を読めません: {}", PathToUtf8(host.AssetFile(ref).filename()), err);
        e.told = !e.set;
    }
    return e.set ? &*e.set : nullptr;
}

void TilesetReader::Invalidate() {
    for (auto& [guid, e] : entries_) e.lookedAt = -1;
}

ui::Rect TileBitmapRect(const game_x_2d::Image2D& img, const tilemap::TileSource& src, int column, int row) {
    if (!img.bitmap) return {};
    const D2D1_SIZE_U px = img.bitmap->GetPixelSize();
    const uint32_t fw = img.width > 0 ? img.width : px.width, fh = img.height > 0 ? img.height : px.height;
    const space2d::PixelRect r = space2d::GridCellOf(fw, fh, tilemap::CutOf(src), column, row);
    if (r.w == 0 || r.h == 0 || fw == 0 || fh == 0) return {};
    const float kx = static_cast<float>(px.width) / static_cast<float>(fw), ky = static_cast<float>(px.height) / static_cast<float>(fh);
    return {static_cast<float>(r.x) * kx, static_cast<float>(r.y) * ky, static_cast<float>(r.w) * kx, static_cast<float>(r.h) * ky};
}

int TargetLayer(const game_production::SceneViewHost& host) {
    for (auto it = host.selection.rbegin(); it != host.selection.rend(); ++it) {
        if (LayerOf(host.scene, *it)) return *it;
    }
    return 0;
}

}  // namespace rm::game_x_tilemap
