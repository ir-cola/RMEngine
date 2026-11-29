#include "rm_engine/game_x_tilemap/editor/TilePalettePanel.h"

#include "base/Utf.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "rm_engine/game_x_2d/editor/EditorImages2D.h"
#include "rm_engine/game_x_tilemap/editor/TileBrush.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/tilemap/runtime/TileAnim.h"
#include "rm_engine/tilemap/runtime/TileAuto.h"

#include <algorithm>
#include <format>
#include <string>
#include <vector>

namespace rm::game_x_tilemap {

namespace {

namespace theme = editor::theme;
namespace w = editor::w;
using editor::Tr;
using editor::TrF;
using ui::Rect;

constexpr float kPad = 8, kGap = 6, kHead = 22;

// 並べる物 1 つ: タイル 1 枚か、オートタイルの種類。
struct Part {
    std::wstring name;
    tilemap::TileValue tile = 0;  // 見せるタイル (動くなら今のコマ)
    int autoSet = 0, autoKind = 0;  // autoKind != 0: オートタイルの種類
};

class TilePalettePanel final : public game_production::SceneView {
public:
    void Draw(ui::Context& c, const Rect& r, game_production::SceneViewHost& host) override {
        if (r.w < 60 || r.h < 60) return;
        images_.Begin(c.Time(), host.host.Graphics().Generation(), "パネル「タイルパレット」");
        const Rect body{r.x + kPad, r.y + kPad, r.w - 2 * kPad, r.h - 2 * kPad};
        const int layerId = TargetLayer(host);
        const TileLayer* layer = layerId ? LayerOf(host.scene, layerId) : nullptr;
        if (!layer || layer->tileset.Empty()) {
            Note(c, body, Tr(L"タイルセットの入ったタイルの層を選ぶと、置ける物が並びます。"));
            return;
        }
        const tilemap::Tileset* set = reader_.Get(host.host, layer->tileset, c.Time());
        if (!set) {
            Note(c, body, Tr(L"タイルセットを読めません (コンソールに理由が出ています)。"));
            return;
        }
        const tilemap::TileMotion motion(*set);
        const tilemap::AutoTable table(*set);
        // 区切りごとの物。
        std::vector<std::pair<std::wstring, std::vector<Part>>> groups;
        std::vector<Part> moving, named, autos, gimmicks;
        for (const tilemap::TileInfo& info : set->tiles) {
            const tilemap::TileValue v = tilemap::MakeTile(info.source, info.column, info.row);
            if (!v || !tilemap::FindSource(*set, info.source)) continue;
            const std::wstring name = info.name.empty() ? TrF(L"{} 列 {} 行", info.column, info.row) : Utf8ToWide(info.name);
            if (info.gimmick != tilemap::TileGimmick::None) {
                gimmicks.push_back({info.name.empty() ? Tr(GimmickName(info.gimmick)) : name, v});
            } else if (motion.Moves(v)) {
                moving.push_back({name, v});
            } else if (!info.name.empty()) {
                named.push_back({name, v});
            }
        }
        for (const tilemap::AutoSet& a : set->autoSets) {
            for (const tilemap::AutoKind& k : a.kinds) {
                const tilemap::TileValue sample = table.SampleOf(a.id, k.id);
                if (!sample) continue;
                autos.push_back({k.name.empty() ? TrF(L"種類 {}", k.id) : Utf8ToWide(k.name), sample, a.id, k.id});
            }
        }
        if (!gimmicks.empty()) groups.push_back({Tr(L"仕掛け"), std::move(gimmicks)});
        if (!moving.empty()) groups.push_back({Tr(L"動くタイル"), std::move(moving)});
        if (!autos.empty()) groups.push_back({Tr(L"オートタイル"), std::move(autos)});
        if (!named.empty()) groups.push_back({Tr(L"名前を付けたタイル"), std::move(named)});
        if (groups.empty()) {
            Note(c, body, Tr(L"並べる物はまだありません。「タイル」タブの「タイルセット」で、仕掛けを決めるか、コマの並びをなぞって「動くタイルにする」か、タイルに名前を付けると、ここに並びます。"));
            return;
        }
        const int columns = std::max(1, static_cast<int>((body.w + kGap) / (w::kPartButtonW + kGap)));
        float height = 0;
        for (const auto& [title, parts] : groups) {
            height += kHead + static_cast<float>((static_cast<int>(parts.size()) + columns - 1) / columns) * (w::kPartButtonH + kGap);
        }
        const float off = w::BeginScroll(c, "tile_parts_scroll", body, height);
        c.P().PushClip(body);
        float y = body.y - off;
        TileBrush& brush = Brush();
        const bool mine = brush.state.tileset == layer->tileset.guid;
        int index = 0;
        for (const auto& [title, parts] : groups) {
            ui::TextStyle head;
            head.size = 12;
            head.color = theme::TextDim;
            head.v = ui::VAlign::Center;
            c.P().Text({body.x, y, body.w, kHead}, title, head);
            y += kHead;
            for (size_t i = 0; i < parts.size(); ++i) {
                const Part& part = parts[i];
                const Rect at{body.x + static_cast<float>(static_cast<int>(i) % columns) * (w::kPartButtonW + kGap),
                              y + static_cast<float>(static_cast<int>(i) / columns) * (w::kPartButtonH + kGap), w::kPartButtonW, w::kPartButtonH};
                ++index;
                if (at.Bottom() < body.y || at.y > body.Bottom()) continue;
                const bool selected = mine && (part.autoKind != 0
                                                   ? brush.state.autoKind == part.autoKind && brush.state.autoSet == part.autoSet
                                                   : brush.state.autoKind == 0 && brush.picked.Empty() && brush.state.width == 1 && brush.state.height == 1 &&
                                                         brush.state.source == tilemap::SourceOf(part.tile) && brush.state.column == tilemap::ColumnOf(part.tile) &&
                                                         brush.state.row == tilemap::RowOf(part.tile));
                // 動くタイルの絵は、マウスを載せたときと「動かして見る」のときに動く。
                const bool live = brush.state.preview || c.IsHovered(at);
                const tilemap::TileValue shown = live ? motion.At(part.tile, c.Time()) : part.tile;
                if (live && motion.Moves(part.tile)) c.RequestAnimation();
                const tilemap::TileSource* src = tilemap::FindSource(*set, tilemap::SourceOf(shown));
                const game_x_2d::Image2D* img = src ? images_.Get(c, src->image, host.host) : nullptr;
                const Rect from = img ? TileBitmapRect(*img, *src, tilemap::ColumnOf(shown), tilemap::RowOf(shown)) : Rect{};
                if (w::PartButton(c, std::format("tile_part_{}", index), at, img ? img->bitmap : nullptr, src && (src->crisp || (img && img->sharp)), from, part.name,
                                  selected)) {
                    Choose(layer->tileset.guid, part);
                }
            }
            y += static_cast<float>((static_cast<int>(parts.size()) + columns - 1) / columns) * (w::kPartButtonH + kGap);
        }
        c.P().PopClip();
        w::EndScroll(c, "tile_parts_scroll", body, height);
    }

    void LoadState(const json::Value& s) override { (void)s; }
    json::Value SaveState() const override { return json::Value::MakeObject(); }

private:
    static const wchar_t* GimmickName(tilemap::TileGimmick g) {
        switch (g) {
            case tilemap::TileGimmick::Break: return editor::TrKey(L"壊せる");
            case tilemap::TileGimmick::Box: return editor::TrKey(L"中身の箱");
            case tilemap::TileGimmick::Spring: return editor::TrKey(L"ばね");
            default: return editor::TrKey(L"ベルト");
        }
    }

    static void Note(ui::Context& c, const Rect& r, std::wstring_view text) {
        ui::TextStyle ts;
        ts.wrap = true;
        ts.size = 13;
        ts.color = theme::TextDim;
        ts.v = ui::VAlign::Top;
        c.P().Text(r, text, ts);
    }

    static void Choose(const std::string& tileset, const Part& part) {
        TileBrush& brush = Brush();
        brush.state.tileset = tileset;
        brush.picked = {};
        if (part.autoKind != 0) {
            brush.state.autoSet = part.autoSet;
            brush.state.autoKind = part.autoKind;
        } else {
            brush.state.autoKind = 0;
            brush.state.source = tilemap::SourceOf(part.tile);
            brush.state.column = tilemap::ColumnOf(part.tile);
            brush.state.row = tilemap::RowOf(part.tile);
            brush.state.width = brush.state.height = 1;
        }
        brush.wantPen = true;
    }

    game_x_2d::EditorImages2D images_;
    TilesetReader reader_;
};

}  // namespace

std::unique_ptr<game_production::SceneView> CreateTilePalettePanel() { return std::make_unique<TilePalettePanel>(); }

}  // namespace rm::game_x_tilemap
