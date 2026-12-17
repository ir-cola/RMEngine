#include "rm_engine/game_x_tilemap/editor/TilePanel.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "editor/assets/AssetContentCommand.h"
#include "editor/inspector/Inspector.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "rm_engine/game_x_2d/editor/EditorImages2D.h"
#include "rm_engine/game_x_tilemap/editor/TileBrush.h"
#include "rm_engine/game_x_tilemap/editor/TileEdit.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/space2d/runtime/Atlas.h"
#include "rm_engine/tilemap/runtime/TileAnim.h"
#include "rm_engine/tilemap/runtime/TileAuto.h"
#include "rm_engine/tilemap/runtime/TileCollision.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace rm::game_x_tilemap {

namespace {

namespace theme = editor::theme;
namespace w = editor::w;
namespace inspector = editor::inspector;
using editor::Tr;
using editor::TrF;
using editor::TrU8;
using ui::Rect;

constexpr float kPad = 8, kRow = 28, kGap = 6;
// 向き (上から時計回り) の、タイルを 3 x 3 に分けたます (左から, 上から)。
constexpr std::array<std::pair<int, int>, 8> kSubOfDir{{{1, 0}, {2, 0}, {2, 1}, {2, 2}, {1, 2}, {0, 2}, {0, 1}, {0, 0}}};
constexpr size_t kMaxSourceTabs = 8;  // 絵の元をこれより多く持つと、タブの代わりに ◀ ▶ で選ぶ

void Note(ui::Context& c, const Rect& r, std::wstring_view text, ui::Color color = theme::TextDim) {
    ui::TextStyle ts;
    ts.wrap = true;
    ts.size = 13;
    ts.color = color;
    ts.v = ui::VAlign::Top;
    c.P().Text(r, text, ts);
}

void Label(ui::Context& c, const Rect& r, std::wstring_view text, ui::Color color = theme::TextDim, ui::HAlign h = ui::HAlign::Left) {
    ui::TextStyle ts;
    ts.size = 13;
    ts.color = color;
    ts.h = h;
    ts.v = ui::VAlign::Center;
    c.P().Text(r, text, ts);
}

std::wstring SourceName(const tilemap::TileSource& s) {
    return s.name.empty() ? TrF(L"絵の元 {}", s.id) : Utf8ToWide(s.name);
}

class TilePanel final : public game_production::SceneView {
public:
    void Draw(ui::Context& c, const Rect& r, game_production::SceneViewHost& host) override {
        if (r.w < 60 || r.h < 60) return;
        now_ = c.Time();
        images_.Begin(now_, host.host.Graphics().Generation(), "パネル「タイル」");
        TileBrush& brush = Brush();
        float y = r.y + kPad;
        const float x = r.x + kPad, wd = r.w - 2 * kPad;
        // パレット | タイルセット
        const std::wstring palette = Tr(L"パレット"), tileset = Tr(L"タイルセット");
        const std::array<std::wstring_view, 2> pages{palette, tileset};
        const float segW = std::min(wd, w::SegmentedWidth(c, pages));
        if (const int i = w::Segmented(c, "tiles_page", {x, y, segW, kRow}, pages, brush.state.page); i >= 0) brush.state.page = i;
        const int layerId = TargetLayer(host);
        const TileLayer* layer = layerId ? LayerOf(host.scene, layerId) : nullptr;
        if (layer && !layer->tileset.Empty()) {
            const std::filesystem::path file = host.host.AssetFile(layer->tileset);
            Label(c, {x + segW + kGap, y, wd - segW - kGap, kRow}, file.empty() ? Tr(L"(見つからないタイルセット)") : file.filename().wstring(), theme::TextDim,
                  ui::HAlign::Right);
        }
        y += kRow + kGap * 2;
        const Rect body{x, y, wd, r.Bottom() - kPad - y};
        if (!layer) {
            Note(c, body, Tr(L"タイルの層を選んでください。階層の右クリック「追加 ▸ 2D オブジェクト ▸ タイルマップ」で、グリッドと層 1 つを作れます。"));
            return;
        }
        if (layer->tileset.Empty()) {
            Note(c, body, Tr(L"この層にはタイルセットがありません。アセットのパネルの右クリック「作成 ▸ タイルセット」で作り、インスペクターの「タイルセット」の欄に入れてください。"));
            return;
        }
        const tilemap::Tileset* set = reader_.Get(host.host, layer->tileset, now_);
        if (!set) {
            Note(c, body, Tr(L"タイルセットを読めません (コンソールに理由が出ています)。"), theme::Warn);
            return;
        }
        if (brush.state.page == 1) {
            DrawTileset(c, body, host, layer->tileset, *set);
        } else {
            DrawPalette(c, body, host, layer->tileset, *set);
        }
    }

    void LoadState(const json::Value& s) override {
        Brush().state = {};
        unknowns_ = {};
        reflect::Warnings warnings;
        if (s.IsObject()) reflect::Load(Brush().state, s, &unknowns_, &warnings);
        for (const auto& wtext : warnings) log::Warn("パネル「タイル」の見え方: {}", wtext);
    }
    json::Value SaveState() const override { return reflect::Save(Brush().state, &unknowns_); }

private:
    // 絵の元を選ぶ帯 (タブ、多ければ ◀ 名前 ▶)。下の y を返す。`chosen` は選んだ絵の元の番号。
    float SourceBar(ui::Context& c, const Rect& r, std::string_view id, const tilemap::Tileset& set, int& chosen) {
        if (set.sources.empty()) return r.y;
        if (!tilemap::FindSource(set, chosen)) chosen = set.sources.front().id;
        size_t at = 0;
        for (size_t i = 0; i < set.sources.size(); ++i) {
            if (set.sources[i].id == chosen) at = i;
        }
        if (set.sources.size() <= kMaxSourceTabs) {
            std::vector<std::wstring> names;
            for (const auto& s : set.sources) names.push_back(SourceName(s));
            std::vector<std::wstring_view> views(names.begin(), names.end());
            const float segW = std::min(r.w, w::SegmentedWidth(c, views));
            if (const int i = w::Segmented(c, id, {r.x, r.y, segW, kRow}, views, static_cast<int>(at)); i >= 0) chosen = set.sources[static_cast<size_t>(i)].id;
        } else {
            const std::string prev = std::string(id) + "_prev", next = std::string(id) + "_next";
            if (w::IconButton(c, prev, {r.x, r.y, kRow, kRow}, w::Icon::ChevronLeft)) chosen = set.sources[(at + set.sources.size() - 1) % set.sources.size()].id;
            Label(c, {r.x + kRow + 4, r.y, std::min(r.w - 2 * kRow - 8, 220.f), kRow}, TrF(L"{} ({} / {})", SourceName(set.sources[at]), at + 1, set.sources.size()), theme::Text);
            if (w::IconButton(c, next, {r.x + std::min(r.w - kRow, 2 * kRow + 228.f), r.y, kRow, kRow}, w::Icon::ChevronRight)) {
                chosen = set.sources[(at + 1) % set.sources.size()].id;
            }
        }
        return r.y + kRow + kGap;
    }

    // 絵の元の画像を、切った格子とその選択とともに、スクロールできる四角に描く。選んだら true。
    bool ImageGrid(ui::Context& c, const Rect& view, std::string_view id, game_production::SceneViewHost& host, const tilemap::TileSource& src, float zoom,
                   w::TileSelection& sel, bool pick, std::span<const w::TileMark> marks = {}) {
        const game_x_2d::Image2D* img = images_.Get(c, src.image, host.host);
        if (src.image.Empty()) {
            Note(c, view, Tr(L"この絵の元には画像がありません。「タイルセット」で画像を入れてください。"));
            return false;
        }
        if (!img || !img->bitmap) {
            Note(c, view, Tr(L"画像を読んでいます…"));
            return false;
        }
        const w::TileGridCut g = CutFor(*img, src, zoom);
        const space2d::GridCount n{g.columns, g.rows};
        const float iw = static_cast<float>(img->width) * zoom, ih = static_cast<float>(img->height) * zoom;
        const std::string scroll = std::string(id) + "_scroll";
        const float off = w::BeginScroll(c, scroll, view, ih + 8);
        c.P().PushClip(view);
        const bool picked = w::TilePalette(c, id, {view.x, view.y - off, iw, ih}, img->bitmap, src.crisp || img->sharp, g, sel, pick, marks);
        c.P().PopClip();
        w::EndScroll(c, scroll, view, ih + 8);
        if (n.columns == 0 || n.rows == 0) Note(c, {view.x, view.y + std::min(ih, view.h - 40) + 4, view.w, 40}, Tr(L"この切り方では、画像にタイルが 1 つも入りません。"), theme::Warn);
        return picked;
    }

    // 絵の元の切り方を、格子の部品の形に。
    static w::TileGridCut CutFor(const game_x_2d::Image2D& img, const tilemap::TileSource& src, float zoom) {
        const space2d::GridCut cut = tilemap::CutOf(src);
        const space2d::GridCount n = space2d::GridCountOf(img.width, img.height, cut);
        w::TileGridCut g;
        g.columns = n.columns;
        g.rows = n.rows;
        g.cellW = static_cast<float>(cut.cellWidth);
        g.cellH = static_cast<float>(cut.cellHeight);
        g.margin = static_cast<float>(cut.margin);
        g.spacing = static_cast<float>(cut.spacing);
        g.zoom = zoom;
        return g;
    }

    // --- パレット ---------------------------------------------------------------------------
    void DrawPalette(ui::Context& c, const Rect& r, game_production::SceneViewHost& host, const AssetRef& ref, const tilemap::Tileset& set) {
        TileBrush& brush = Brush();
        if (set.sources.empty()) {
            Note(c, r, Tr(L"このタイルセットには絵の元がありません。「タイルセット」で絵の元を足して、画像を入れてください。"));
            return;
        }
        int chosen = brush.state.tileset == ref.guid ? brush.state.source : 0;
        float y = SourceBar(c, {r.x, r.y, r.w - 3 * kRow - 12, kRow}, "tiles_source", set, chosen);
        // 拡大 − / +
        const float zx = r.Right() - 3 * kRow - 4;
        if (w::IconButton(c, "tiles_zoom_out", {zx, r.y, kRow, kRow}, w::Icon::Dash)) brush.state.zoom = std::max(0.25f, brush.state.zoom / 2);
        Label(c, {zx + kRow, r.y, kRow, kRow}, std::format(L"{}x", brush.state.zoom), theme::TextDim, ui::HAlign::Center);
        if (w::IconButton(c, "tiles_zoom_in", {zx + 2 * kRow, r.y, kRow, kRow}, w::Icon::Plus)) brush.state.zoom = std::min(16.f, brush.state.zoom * 2);
        if (y == r.y) y += kRow + kGap;
        y = DrawBrushRow(c, {r.x, y, r.w, kRow}, host, ref, set);
        const tilemap::TileSource* src = tilemap::FindSource(set, chosen);
        if (!src) return;
        const bool mine = brush.state.tileset == ref.guid && brush.state.source == src->id && brush.picked.Empty();
        w::TileSelection sel = mine ? w::TileSelection{brush.state.column, brush.state.row, brush.state.width, brush.state.height} : w::TileSelection{};
        if (chosen != brush.state.source || brush.state.tileset != ref.guid) {  // (別の絵の元に切り替えた: そちらを選ぶ準備)
            if (brush.state.tileset != ref.guid) {
                brush.state.autoKind = 0;
                brush.picked = {};  // (拾ったスタンプは前のタイルセットの値: 別のタイルセットの層に違う絵で塗れてしまった - 2026-12-04)
            }
            brush.state.tileset = ref.guid;
            brush.state.source = chosen;
            brush.state.width = brush.state.height = 0;
        }
        const float noteH = 22;
        const Rect view{r.x, y, r.w, r.Bottom() - y - noteH};
        if (ImageGrid(c, view, "tiles_palette", host, *src, brush.state.zoom, sel, true)) {
            brush.state.tileset = ref.guid;
            brush.state.source = src->id;
            brush.state.column = sel.column;
            brush.state.row = sel.row;
            brush.state.width = sel.width;
            brush.state.height = sel.height;
            brush.picked = {};
            brush.state.autoKind = 0;  // (タイルを選んだ: オートタイルでは塗らない)
        }
        std::wstring line;
        const tilemap::AutoSet* autoSet = brush.state.tileset == ref.guid && brush.state.autoKind != 0 ? tilemap::FindAutoSet(set, brush.state.autoSet) : nullptr;
        if (autoSet) {
            line = TrF(L"オートタイル「{}」で塗ります (まわりを見て絵を選びます)", KindName(set, *autoSet, brush.state.autoKind));
        } else if (brush.state.random && brush.state.width * brush.state.height > 1 && brush.picked.Empty()) {
            line = TrF(L"ランダム: 選んだ {} 枚から、重みで 1 つずつ塗ります", brush.state.width * brush.state.height);
        } else if (!brush.picked.Empty() && brush.state.tileset == ref.guid) {
            line = TrF(L"スポイトで取ったスタンプ ({} x {}) で塗ります。パレットをクリックすると、そちらに戻ります", brush.picked.width, brush.picked.height);
        } else if (brush.state.width > 0) {
            line = TrF(L"選んだタイル: {} 列 {} 行から {} x {}。シーンビューの筆 (B) か四角 (U) で塗ります", brush.state.column, brush.state.row, brush.state.width, brush.state.height);
        } else {
            line = Tr(L"塗るタイルをクリック (ドラッグで四角に選ぶとスタンプ)");
        }
        Label(c, {r.x, r.Bottom() - noteH, r.w, noteH}, line);
    }

    // --- タイルセット: 切り方 | タイル | オートタイル | 動くタイル | 独自データの欄 ------------------------------
    void DrawTileset(ui::Context& c, const Rect& r, game_production::SceneViewHost& host, const AssetRef& ref, const tilemap::Tileset& set) {
        TileBrush& brush = Brush();
        const std::wstring cut = Tr(L"切り方"), tiles = Tr(L"タイル"), autos = Tr(L"オートタイル"), moving = Tr(L"動くタイル"), fields = Tr(L"独自データの欄");
        const std::array<std::wstring_view, 5> pages{cut, tiles, autos, moving, fields};
        constexpr std::array<int, 5> kPageOf{0, 1, 3, 4, 2};  // (並びの番号 -> 覚える番号。前の版の 2 = 独自データの欄のまま)
        const std::wstring cutTip = Tr(L"絵の元 (画像) を足す・消す、タイルの大きさ・余白・間"), tilesTip = Tr(L"タイルごとの当たりの形 (絵の上に塗る)・名前・タグ・独自データ"),
                           fieldsTip = Tr(L"タイルに持たせる値の名前と種類 (かたさ・移動コスト など)"),
                           autoTip = Tr(L"まわりを見て絵を選ぶ組 (3x3・2x2 の角・辺) と、タイルの印"),
                           movingTip = Tr(L"コマの並びをなぞって、水や旗のような動くタイルを作る");
        const std::array<std::wstring_view, 5> tips{cutTip, tilesTip, autoTip, movingTip, fieldsTip};
        int shownPage = 0;
        for (size_t i = 0; i < kPageOf.size(); ++i) {
            if (kPageOf[i] == brush.state.tilesetPage) shownPage = static_cast<int>(i);
        }
        const float segW = std::min(r.w, w::SegmentedWidth(c, pages));
        if (const int i = w::Segmented(c, "tiles_tileset_page", {r.x, r.y, segW, kRow}, pages, shownPage, tips); i >= 0) brush.state.tilesetPage = kPageOf[static_cast<size_t>(i)];
        const Rect body{r.x, r.y + kRow + kGap, r.w, r.h - kRow - kGap};
        if (brush.state.tilesetPage == 1) {
            DrawTiles(c, body, host, ref, set);
        } else if (brush.state.tilesetPage == 2) {
            DrawFields(c, body, host, ref, set);
        } else if (brush.state.tilesetPage == 3) {
            DrawAuto(c, body, host, ref, set);
        } else if (brush.state.tilesetPage == 4) {
            DrawMotion(c, body, host, ref, set);
        } else {
            DrawCut(c, body, host, ref, set);
        }
    }

    // 切り方: 絵の元を足す・消す、選んだ絵の元の欄、絵の上の格子。
    void DrawCut(ui::Context& c, const Rect& r, game_production::SceneViewHost& host, const AssetRef& ref, const tilemap::Tileset& set) {
        const bool canEdit = !host.playing;
        float y = r.y;
        // 絵の元を足す / 消す
        const std::wstring add = Tr(L"絵の元を足す"), remove = Tr(L"この絵の元を消す");
        const float addW = w::ButtonWidth(c, add), removeW = w::ButtonWidth(c, remove);
        if (w::Button(c, "tiles_source_add", {r.x, y, addW, kRow}, add, w::ButtonKind::Secondary, canEdit && tilemap::NewSourceId(set) != 0)) {
            int made = 0;
            EditTileset(host, ref, "絵の元を足す", 0, [&](tilemap::Tileset& t) {
                tilemap::TileSource s;
                s.id = made = tilemap::NewSourceId(t);
                s.name = TrU8("絵の元") + " " + std::to_string(s.id);
                t.sources.push_back(std::move(s));
            });
            if (made) editSource_ = made;
            c.RequestRedraw();
            return;  // (足した絵の元は次のフレームから: 今の `set` には無い)
        }
        const bool any = !set.sources.empty();
        if (w::Button(c, "tiles_source_remove", {r.x + addW + kGap, y, removeW, kRow}, remove, w::ButtonKind::Secondary, canEdit && any)) {
            const int id = editSource_;
            EditTileset(host, ref, "絵の元を消す", 0, [id](tilemap::Tileset& t) { tilemap::RemoveSource(t, id); });
        }
        y += kRow + kGap;
        if (!any) {
            Note(c, {r.x, y, r.w, r.Bottom() - y}, Tr(L"「絵の元を足す」で、タイルを並べた画像を 1 つ足してください。"));
            return;
        }
        y = SourceBar(c, {r.x, y, r.w, kRow}, "tiles_edit_source", set, editSource_);
        const tilemap::TileSource* src = tilemap::FindSource(set, editSource_);
        if (!src) return;
        // 選んだ絵の元の欄: インスペクターと同じ描き方 (変更は Edit で返る: 中身の Undo の 1 件ずつ)。
        sourceCopy_ = *src;
        inspector::Block b;
        b.type = &reflect::TypeOf<tilemap::TileSource>();
        b.object = &sourceCopy_;
        b.title = TrF(L"絵の元「{}」", SourceName(*src));
        b.readOnly = !canEdit;
        std::vector<inspector::Block> blocks;
        blocks.push_back(std::move(b));
        inspector::Refs refs;
        host.host.FillInspectorRefs(refs);
        const float inspH = std::min(r.Bottom() - y, 270.f);
        if (const auto edit = inspector::Draw(c, inspector_, {r.x, y, r.w, inspH}, blocks, {}, {}, &refs); edit && canEdit) {
            const int id = src->id;
            EditTileset(host, ref, edit->label, edit->merge, [&](tilemap::Tileset& t) {
                for (tilemap::TileSource& s : t.sources) {
                    if (s.id != id) continue;
                    const reflect::PathTarget pt = reflect::Resolve(reflect::TypeOf<tilemap::TileSource>(), &s, nullptr, edit->path);
                    if (pt.field) reflect::LoadField(*pt.field, pt.owner, edit->after, nullptr, nullptr);
                    break;
                }
            });
            c.RequestRedraw();
        }
        y += inspH + kGap;
        // 切り方を見る: 絵の上の格子 (選ばない)。
        if (r.Bottom() - y > 40) {
            w::TileSelection none;
            ImageGrid(c, {r.x, y, r.w, r.Bottom() - y}, "tiles_cut_preview", host, *src, Brush().state.zoom, none, false);
        }
    }

    // タイル: 当たりの形を絵の上に塗る (案 B) か、選んで名前・当たり・タグ・独自データ・自分で描く形を変える。
    void DrawTiles(ui::Context& c, const Rect& r, game_production::SceneViewHost& host, const AssetRef& ref, const tilemap::Tileset& set) {
        TileBrush& brush = Brush();
        const bool canEdit = !host.playing;
        if (set.sources.empty()) {
            Note(c, r, Tr(L"「切り方」で絵の元を足して、画像を入れてください。"));
            return;
        }
        float y = SourceBar(c, {r.x, r.y, r.w, kRow}, "tiles_shape_source", set, editSource_);
        const tilemap::TileSource* src = tilemap::FindSource(set, editSource_);
        if (!src) return;
        if (editSource_ != tileSource_) {  // (別の絵の元: 選んだタイルは外す)
            tileSource_ = editSource_;
            tileSel_ = {};
        }
        // 選ぶ | なし 全部 上 下 左 右 ◣ ◢ ◤ ◥ 描く (入らなければ 2 行)
        const std::array<std::wstring, 12> names{Tr(L"選ぶ"), Tr(L"なし"), Tr(L"全部"), Tr(L"上"), Tr(L"下"), Tr(L"左"), Tr(L"右"),
                                                 L"\u25E3", L"\u25E2", L"\u25E4", L"\u25E5", Tr(L"描く")};
        const std::array<std::wstring, 12> tips{Tr(L"タイルを選んで、下の欄で名前・当たり・タグ・独自データを変える (ドラッグで四角に選ぶ)"),
                                                Tr(L"当たりを消す (クリック・ドラッグで塗る)"), Tr(L"マスいっぱいの四角"), Tr(L"上半分"), Tr(L"下半分"), Tr(L"左半分"),
                                                Tr(L"右半分"), Tr(L"斜め: 直角が左下"), Tr(L"斜め: 直角が右下"), Tr(L"斜め: 直角が左上"), Tr(L"斜め: 直角が右上"),
                                                Tr(L"自分で描く: 塗ってから「選ぶ」で点を置く")};
        std::vector<std::wstring_view> all(names.begin(), names.end()), allTips(tips.begin(), tips.end());
        const int chosen = std::clamp(brush.state.paint, 0, 11);
        if (w::SegmentedWidth(c, all) <= r.w) {
            if (const int i = w::Segmented(c, "tiles_paint", {r.x, y, w::SegmentedWidth(c, all), kRow}, all, chosen, allTips); i >= 0) brush.state.paint = i;
            y += kRow + kGap;
        } else {
            const std::span<const std::wstring_view> a(all.data(), 7), b(all.data() + 7, 5), ta(allTips.data(), 7), tb(allTips.data() + 7, 5);
            if (const int i = w::Segmented(c, "tiles_paint_a", {r.x, y, std::min(r.w, w::SegmentedWidth(c, a)), kRow}, a, chosen < 7 ? chosen : -1, ta); i >= 0) {
                brush.state.paint = i;
            }
            y += kRow + 4;
            if (const int i = w::Segmented(c, "tiles_paint_b", {r.x, y, std::min(r.w, w::SegmentedWidth(c, b)), kRow}, b, chosen >= 7 ? chosen - 7 : -1, tb); i >= 0) {
                brush.state.paint = i + 7;
            }
            y += kRow + kGap;
        }
        // 絵と、その上の当たりの形 (この絵の元のタイル)。
        std::vector<w::TileMark> marks;
        for (const tilemap::TileInfo& info : set.tiles) {
            if (info.source != src->id || info.shape == tilemap::TileShape::None) continue;
            for (std::vector<Vec2>& shape : tilemap::ShapePolygons(info, 0)) marks.push_back({info.column, info.row, std::move(shape)});  // (自分で描く形は 2 つまで)
        }
        const bool selecting = brush.state.paint == 0;
        const float below = selecting && tileSel_.width > 0 ? std::min(std::max(r.Bottom() - y - 120.f, 0.f), 460.f) : 0.f;
        w::TileSelection sel = selecting ? tileSel_ : w::TileSelection{};
        const Rect view{r.x, y, r.w, r.Bottom() - y - below};
        if (ImageGrid(c, view, "tiles_shapes", host, *src, brush.state.zoom, sel, canEdit, marks)) {
            if (selecting) {
                tileSel_ = sel;
                pointsGrab_ = false;
            } else {
                const auto shape = static_cast<tilemap::TileShape>(brush.state.paint - 1);
                const int sourceId = src->id;
                EditTileset(host, ref, "タイルの当たりを塗る", 0, [&](tilemap::Tileset& t) {
                    for (int row = sel.row; row < sel.row + sel.height; ++row) {
                        for (int col = sel.column; col < sel.column + sel.width; ++col) {
                            tilemap::TileInfo info = tilemap::TileOrDefault(t, sourceId, col, row);
                            info.shape = shape;
                            if (shape != tilemap::TileShape::Custom) {
                                info.points.clear();
                                info.points2.clear();
                            } else if (info.points.empty()) {
                                info.points = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};  // (始めはマスいっぱい。「選ぶ」で点を動かす)
                            }
                            tilemap::SetTile(t, std::move(info));
                        }
                    }
                });
            }
        }
        if (below > 0) DrawTileFields(c, {r.x, r.Bottom() - below + kGap, r.w, below - kGap}, host, ref, set, *src);
    }

    // 選んだタイル (tileSel_) の欄: 名前・当たり・タグ (インスペクターと同じ描き方)・独自データ・自分で描く形の点。
    // 何枚も選んでいるときは、最初のタイルの値を見せ、変えた欄だけを全部に当てる。
    void DrawTileFields(ui::Context& c, const Rect& r, game_production::SceneViewHost& host, const AssetRef& ref, const tilemap::Tileset& set,
                        const tilemap::TileSource& src) {
        const bool canEdit = !host.playing;
        const w::TileSelection sel = tileSel_;
        const int sourceId = src.id;
        auto forEach = [sel, sourceId](tilemap::Tileset& t, const std::function<void(tilemap::TileInfo&)>& change) {
            for (int row = sel.row; row < sel.row + sel.height; ++row) {
                for (int col = sel.column; col < sel.column + sel.width; ++col) {
                    tilemap::TileInfo info = tilemap::TileOrDefault(t, sourceId, col, row);
                    change(info);
                    tilemap::SetTile(t, std::move(info));
                }
            }
        };
        tileCopy_ = tilemap::TileOrDefault(set, sourceId, sel.column, sel.row);
        // 何枚も選んだとき: 全部で同じではない値は「—」(インスペクターの others)。
        others_.clear();
        for (int row = sel.row; row < sel.row + sel.height; ++row) {
            for (int col = sel.column; col < sel.column + sel.width; ++col) {
                if (row == sel.row && col == sel.column) continue;
                others_.push_back(tilemap::TileOrDefault(set, sourceId, col, row));
            }
        }
        const bool custom = tileCopy_.shape == tilemap::TileShape::Custom;
        const float pointsW = custom ? std::max(std::min(150.f, r.h - 8 - kRow - 4), 40.f) : 0.f;  // (下に 形 1 / 形 2 の帯)
        const Rect left{r.x, r.y, r.w - (pointsW > 0 ? pointsW + kGap : 0), r.h};
        // 名前・当たり・タグ。
        inspector::Block b;
        b.type = &reflect::TypeOf<tilemap::TileInfo>();
        b.object = &tileCopy_;
        for (const tilemap::TileInfo& other : others_) b.others.push_back(&other);
        b.title = sel.width * sel.height > 1 ? TrF(L"タイル {} 個 ({} 列 {} 行から)", sel.width * sel.height, sel.column, sel.row)
                                            : TrF(L"タイル ({} 列 {} 行)", sel.column, sel.row);
        b.readOnly = !canEdit;
        std::vector<inspector::Block> blocks;
        blocks.push_back(std::move(b));
        const float fieldsH = static_cast<float>(set.fields.size()) * (kRow + 4);
        const float inspH = std::max(left.h - fieldsH, 60.f);
        inspector::Refs refs;  // (仕掛けの中身の Prefab を選ぶ欄)
        host.host.FillInspectorRefs(refs);
        if (const auto edit = inspector::Draw(c, tileInspector_, {left.x, left.y, left.w, inspH}, blocks, {}, {}, &refs); edit && canEdit) {
            EditTileset(host, ref, edit->label, edit->merge, [&](tilemap::Tileset& t) {
                forEach(t, [&](tilemap::TileInfo& info) {
                    const reflect::PathTarget pt = reflect::Resolve(reflect::TypeOf<tilemap::TileInfo>(), &info, nullptr, edit->path);
                    if (pt.field) reflect::LoadField(*pt.field, pt.owner, edit->after, nullptr, nullptr);
                    // 仕掛け・すり抜け床を決めたのに当たりが無い: 当たらないので、マスいっぱいにする。
                    if (info.shape == tilemap::TileShape::None && (info.gimmick != tilemap::TileGimmick::None || info.oneWay)) {
                        info.shape = tilemap::TileShape::Full;
                    }
                    if (info.shape != tilemap::TileShape::Custom) {
                        info.points.clear();
                        info.points2.clear();
                    }
                    if (info.shape == tilemap::TileShape::Custom && info.points.empty() && info.points2.empty()) info.points = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
                });
            });
            c.RequestRedraw();
        }
        // 独自データ: 欄の種類ごとの入れ物。
        float y = left.y + inspH + 4;
        const float labelW = std::floor(left.w * 0.4f);
        for (const tilemap::TileField& f : set.fields) {
            if (y + kRow > left.Bottom() + 1) break;
            const std::wstring label = f.name.empty() ? Tr(L"(名前の無い欄)") : Utf8ToWide(f.name);
            const bool mixed = std::any_of(others_.begin(), others_.end(), [&](const tilemap::TileInfo& o) {
                return tilemap::TileData(set, o, f.name) != tilemap::TileData(set, tileCopy_, f.name);
            });
            Label(c, {left.x + 4, y, labelW - 8, kRow}, mixed ? label + L" —" : label);  // (—: 選んだタイルで値が違う)
            const Rect box{left.x + labelW, y, left.w - labelW, kRow};
            const std::string value = tilemap::TileData(set, tileCopy_, f.name);
            const std::string id = "tiles_data_" + f.name;
            std::optional<std::string> changed;
            switch (f.kind) {
                case tilemap::TileFieldKind::Bool: {
                    bool on = value == "true" || value == "1";
                    if (w::Checkbox(c, id, box, on, {}) && canEdit) changed = on ? "true" : "false";
                    break;
                }
                case tilemap::TileFieldKind::Int:
                case tilemap::TileFieldKind::Number: {
                    float v = 0;
                    try {
                        v = value.empty() ? 0.f : std::stof(value);
                    } catch (...) {
                        v = 0;
                    }
                    if (w::NumberField(c, id, box, v, -1e9f, 1e9f, dataText_[id]) && canEdit) {
                        changed = f.kind == tilemap::TileFieldKind::Int ? std::to_string(static_cast<long long>(std::llround(v))) : std::format("{}", v);
                    }
                    break;
                }
                case tilemap::TileFieldKind::Text: {
                    std::string text = value;
                    if (w::TextField(c, id, box, text, {}, canEdit) && canEdit) changed = text;
                    break;
                }
            }
            if (changed) {
                const std::string name = f.name, v = *changed;
                EditTileset(host, ref, "タイルの独自データを変更", editor::AssetContentCommand::MergeKey(id), [&](tilemap::Tileset& t) {
                    forEach(t, [&](tilemap::TileInfo& info) { tilemap::SetTileData(t, info, name, v); });
                });
            }
            y += kRow + 4;
        }
        // 自分で描く形: 拡大したタイルの上に点を置く。形は 2 つまで (下の 形 1 / 形 2 で選ぶ。もう 1 つは薄く見せる)。
        if (pointsW > 0) {
            const game_x_2d::Image2D* img = images_.Get(c, src.image, host.host);
            const Rect square{r.Right() - pointsW, r.y, pointsW, pointsW};
            const bool second = pointsSlot_ == 1;
            const std::vector<Vec2>& editing = second ? tileCopy_.points2 : tileCopy_.points;
            if (!pointsGrab_) points_ = editing;
            const Rect part = img ? TileBitmapRect(*img, src, sel.column, sel.row) : Rect{};
            const std::vector<Vec2> outline = tilemap::ConvexHull(points_);
            const std::vector<Vec2> other = tilemap::ConvexHull(second ? tileCopy_.points : tileCopy_.points2);
            const bool done =
                w::ShapePoints(c, "tiles_points", square, img ? img->bitmap : nullptr, part, src.crisp || (img && img->sharp), outline, points_, other);
            pointsGrab_ = c.In().down[0] && (pointsGrab_ || c.IsHovered(square)) && !done;
            if (done && canEdit) {
                std::vector<Vec2> pts = points_;
                EditTileset(host, ref, "当たりの形の点を変更", 0, [&](tilemap::Tileset& t) {
                    forEach(t, [&](tilemap::TileInfo& info) {
                        if (info.shape == tilemap::TileShape::Custom) (second ? info.points2 : info.points) = pts;
                    });
                });
                pointsGrab_ = false;
            }
            const std::wstring first = Tr(L"形 1"), next = Tr(L"形 2");
            const std::array<std::wstring_view, 2> slots{first, next};
            const std::wstring tip1 = Tr(L"1 つ目の当たりの形の点を置く"), tip2 = Tr(L"2 つ目の当たりの形の点を置く (L 字・離れた 2 つの足場など。点が 3 つに足りなければ無し)");
            const std::array<std::wstring_view, 2> tips{tip1, tip2};
            if (const int i = w::Segmented(c, "tiles_points_slot", {square.x, square.Bottom() + 4, square.w, kRow}, slots, pointsSlot_, tips); i >= 0 && i != pointsSlot_) {
                pointsSlot_ = i;
                pointsGrab_ = false;
            }
            Label(c, {square.x, square.Bottom() + 4 + kRow + 2, square.w, 18}, Tr(L"左: 点を足す・動かす / 右: 消す"), theme::TextFaint);
        }
    }

    // 種類の名前 (組が 2 つ以上なら「組 / 種類」)。
    static std::wstring KindName(const tilemap::Tileset& set, const tilemap::AutoSet& autoSet, int kind) {
        const tilemap::AutoKind* k = tilemap::FindAutoKind(autoSet, kind);
        const std::wstring name = k && !k->name.empty() ? Utf8ToWide(k->name) : TrF(L"種類 {}", kind);
        if (set.autoSets.size() < 2) return name;
        const std::wstring setName = autoSet.name.empty() ? TrF(L"組 {}", autoSet.id) : Utf8ToWide(autoSet.name);
        return setName + L" / " + name;
    }

    // パレットの上の行: オートタイルの種類を選ぶ帯・ランダム・規則で塗り直す。下の y を返す。
    float DrawBrushRow(ui::Context& c, const Rect& r, game_production::SceneViewHost& host, const AssetRef& ref, const tilemap::Tileset& set) {
        TileBrush& brush = Brush();
        float y = r.y;
        std::vector<std::pair<int, int>> choices{{0, 0}};
        std::vector<std::wstring> names{Tr(L"なし")};
        for (const tilemap::AutoSet& a : set.autoSets) {
            for (const tilemap::AutoKind& k : a.kinds) {
                choices.push_back({a.id, k.id});
                names.push_back(KindName(set, a, k.id));
            }
        }
        if (choices.size() > 1) {
            const std::wstring label = Tr(L"オートタイル");
            const float labelW = std::min(c.P().TextWidth(label, 13) + 8, r.w * 0.4f);
            Label(c, {r.x, y, labelW, kRow}, label);
            int selected = 0;
            for (size_t i = 1; i < choices.size(); ++i) {
                if (brush.state.tileset == ref.guid && choices[i] == std::pair{brush.state.autoSet, brush.state.autoKind}) selected = static_cast<int>(i);
            }
            std::vector<std::wstring_view> views(names.begin(), names.end());
            const float segW = std::min(r.w - labelW, w::SegmentedWidth(c, views));
            if (const int i = w::Segmented(c, "tiles_auto_kind", {r.x + labelW, y, segW, kRow}, views, selected); i >= 0) {
                brush.state.tileset = ref.guid;
                brush.state.autoSet = choices[static_cast<size_t>(i)].first;
                brush.state.autoKind = choices[static_cast<size_t>(i)].second;
            }
            y += kRow + 4;
        }
        const std::wstring random = Tr(L"ランダム (選んだタイルから重みで)"), repaint = Tr(L"規則で塗り直す");
        w::Checkbox(c, "tiles_random", {r.x, y + 2, std::min(r.w, 260.f), 24}, brush.state.random, random);
        if (!set.autoSets.empty()) {
            const float bw = w::ButtonWidth(c, repaint);
            const Rect button{r.Right() - bw, y, bw, kRow};
            if (button.x > r.x + 264 && w::Button(c, "tiles_repaint", button, repaint, w::ButtonKind::Secondary, !host.playing)) {
                const int layerId = TargetLayer(host);
                const int n = RepaintLayer(host, layerId, tilemap::AutoTable(set));
                log::Info("タイル: オートタイルを規則で塗り直しました (変わった区画 {})", n);
            }
            if (c.IsHovered(button)) w::Tooltip(c, Tr(L"選んだ層のオートタイルのタイルを、今の印で選び直す (Ctrl+Z で戻せます)"));
        }
        return y + kRow + kGap;
    }

    // オートタイルの組と印: 組を足す・消す、組の名前・見方・種類、印を塗る (タイルを 3 x 3 に分けて)・決まった並びから一括。
    void DrawAuto(ui::Context& c, const Rect& r, game_production::SceneViewHost& host, const AssetRef& ref, const tilemap::Tileset& set) {
        TileBrush& brush = Brush();
        const bool canEdit = !host.playing;
        float y = r.y;
        const std::wstring add = Tr(L"組を足す"), remove = Tr(L"この組を消す");
        const float addW = w::ButtonWidth(c, add), removeW = w::ButtonWidth(c, remove);
        if (w::Button(c, "tiles_set_add", {r.x, y, addW, kRow}, add, w::ButtonKind::Secondary, canEdit)) {
            int made = 0;
            EditTileset(host, ref, "オートタイルの組を足す", 0, [&](tilemap::Tileset& t) {
                tilemap::AutoSet a;
                a.id = made = tilemap::NewAutoSetId(t);
                a.name = TrU8("組") + " " + std::to_string(a.id);
                a.kinds.push_back({1, TrU8("草"), tilemap::AutoKind{}.color});
                t.autoSets.push_back(std::move(a));
            });
            if (made) brush.state.editSet = made, brush.state.editKind = 1;
            c.RequestRedraw();
            return;  // (足した組は次のフレームから: 今の `set` には無い)
        }
        const tilemap::AutoSet* autoSet = tilemap::FindAutoSet(set, brush.state.editSet);
        if (!autoSet && !set.autoSets.empty()) {
            brush.state.editSet = set.autoSets.front().id;
            autoSet = &set.autoSets.front();
        }
        if (w::Button(c, "tiles_set_remove", {r.x + addW + kGap, y, removeW, kRow}, remove, w::ButtonKind::Secondary, canEdit && autoSet)) {
            const int id = brush.state.editSet;
            EditTileset(host, ref, "オートタイルの組を消す", 0, [id](tilemap::Tileset& t) {
                std::erase_if(t.autoSets, [id](const tilemap::AutoSet& a) { return a.id == id; });
                std::vector<tilemap::TileInfo> tiles = t.tiles;  // (消した組の印も外す)
                for (tilemap::TileInfo& info : tiles) {
                    if (info.autoSet != id) continue;
                    info.autoSet = info.autoKind = 0;
                    info.peering.clear();
                    tilemap::SetTile(t, info);
                }
            });
            return;
        }
        y += kRow + kGap;
        if (!autoSet) {
            Note(c, {r.x, y, r.w, r.Bottom() - y}, Tr(L"「組を足す」で、地面・水などの組を 1 つ作ります。組ごとに見方 (3x3・2x2 の角・辺) と種類を決め、タイルに印を塗ります。"));
            return;
        }
        if (set.autoSets.size() > 1) {
            std::vector<std::wstring> names;
            int selected = 0;
            for (size_t i = 0; i < set.autoSets.size(); ++i) {
                names.push_back(set.autoSets[i].name.empty() ? TrF(L"組 {}", set.autoSets[i].id) : Utf8ToWide(set.autoSets[i].name));
                if (set.autoSets[i].id == brush.state.editSet) selected = static_cast<int>(i);
            }
            std::vector<std::wstring_view> views(names.begin(), names.end());
            if (const int i = w::Segmented(c, "tiles_set_pick", {r.x, y, std::min(r.w, w::SegmentedWidth(c, views)), kRow}, views, selected); i >= 0) {
                brush.state.editSet = set.autoSets[static_cast<size_t>(i)].id;
                autoSet = &set.autoSets[static_cast<size_t>(i)];
            }
            y += kRow + kGap;
        }
        // 組の名前・見方・種類 (インスペクターの描き方: 種類は ＋ で足せる)。
        autoCopy_ = *autoSet;
        inspector::Block b;
        b.type = &reflect::TypeOf<tilemap::AutoSet>();
        b.object = &autoCopy_;
        b.readOnly = !canEdit;
        std::vector<inspector::Block> blocks;
        blocks.push_back(std::move(b));
        const float inspH = std::clamp((r.Bottom() - y) * 0.38f, 90.f, 220.f);
        const int setId = autoSet->id;
        if (const auto edit = inspector::Draw(c, autoInspector_, {r.x, y, r.w, inspH}, blocks); edit && canEdit) {
            EditTileset(host, ref, edit->label, edit->merge, [&](tilemap::Tileset& t) {
                for (tilemap::AutoSet& a : t.autoSets) {
                    if (a.id != setId) continue;
                    const reflect::PathTarget pt = reflect::Resolve(reflect::TypeOf<tilemap::AutoSet>(), &a, nullptr, edit->path);
                    if (pt.field) reflect::LoadField(*pt.field, pt.owner, edit->after, nullptr, nullptr);
                }
            });
            c.RequestRedraw();
            return;
        }
        y += inspH + kGap;
        if (set.sources.empty()) {
            Note(c, {r.x, y, r.w, r.Bottom() - y}, Tr(L"「切り方」で絵の元を足して、画像を入れてください。"));
            return;
        }
        // 塗る種類 (消す / 種類)。
        std::vector<std::wstring> kinds{Tr(L"印を消す")};
        std::vector<int> ids{0};
        for (const tilemap::AutoKind& k : autoSet->kinds) {
            kinds.push_back(k.name.empty() ? TrF(L"種類 {}", k.id) : Utf8ToWide(k.name));
            ids.push_back(k.id);
        }
        int selected = 0;
        for (size_t i = 0; i < ids.size(); ++i) {
            if (ids[i] == brush.state.editKind) selected = static_cast<int>(i);
        }
        brush.state.editKind = ids[static_cast<size_t>(selected)];
        std::vector<std::wstring_view> kindViews(kinds.begin(), kinds.end());
        if (const int i = w::Segmented(c, "tiles_paint_kind", {r.x, y, std::min(r.w, w::SegmentedWidth(c, kindViews)), kRow}, kindViews, selected); i >= 0) {
            brush.state.editKind = ids[static_cast<size_t>(i)];
        }
        y += kRow + 4;
        y = SourceBar(c, {r.x, y, r.w, kRow}, "tiles_auto_source", set, editSource_);
        const tilemap::TileSource* src = tilemap::FindSource(set, editSource_);
        if (!src) return;
        // 決まった並びを、最後に触ったタイルを左上にして当てる。
        const tilemap::Cell size = tilemap::PresetSize(autoSet->mode);
        const std::wstring preset = TrF(L"{} 列 x {} 行の並びを当てる", size.x, size.y);
        const float pw = w::ButtonWidth(c, preset);
        const bool hasAnchor = anchorSource_ == src->id && anchor_.x >= 0;
        if (w::Button(c, "tiles_preset", {r.x, y, pw, kRow}, preset, w::ButtonKind::Secondary, canEdit && hasAnchor && brush.state.editKind != 0)) {
            const tilemap::AutoMode mode = autoSet->mode;
            const int kind = brush.state.editKind;
            int other = 0;  // (角の見方で種類が 2 つ以上: 立たない角はもう一方の種類)
            if (mode == tilemap::AutoMode::Corners) {
                for (const tilemap::AutoKind& k : autoSet->kinds) {
                    if (k.id != kind && other == 0) other = k.id;
                }
            }
            const int sourceId = src->id;
            const tilemap::Cell at = anchor_;
            EditTileset(host, ref, "オートタイルの並びを当てる", 0, [&](tilemap::Tileset& t) {
                for (const tilemap::PresetTile& p : tilemap::PresetLayout(mode, kind, other)) {
                    tilemap::TileInfo info = tilemap::TileOrDefault(t, sourceId, at.x + p.dx, at.y + p.dy);
                    info.autoSet = setId;
                    info.autoKind = mode == tilemap::AutoMode::Corners ? 0 : kind;
                    info.peering.assign(p.bits.begin(), p.bits.end());
                    tilemap::SetTile(t, std::move(info));
                }
            });
        }
        Label(c, {r.x + pw + kGap, y, r.w - pw - kGap, kRow},
              hasAnchor ? TrF(L"左上: {} 列 {} 行 (タイルを押すと変わる)", anchor_.x, anchor_.y) : Tr(L"先に、並びの左上のタイルを押してください"), theme::TextFaint);
        y += kRow + kGap;
        // 印の付いたタイルの上に、種類の色の小さなます (中 = そのタイルの種類、まわり = その向きの種類)。
        std::vector<w::TileMark> marks;
        for (const tilemap::TileInfo& info : set.tiles) {
            if (info.source != src->id || info.autoSet != setId) continue;
            auto mark = [&](int sx, int sy, int kind) {
                const tilemap::AutoKind* k = tilemap::FindAutoKind(*autoSet, kind);
                if (!k) return;
                const float x0 = static_cast<float>(sx) / 3, x1 = static_cast<float>(sx + 1) / 3, y0 = 1 - static_cast<float>(sy + 1) / 3, y1 = 1 - static_cast<float>(sy) / 3;
                marks.push_back({info.column, info.row, {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, k->color});
            };
            if (autoSet->mode != tilemap::AutoMode::Corners) mark(1, 1, info.autoKind);
            for (int d = 0; d < tilemap::kDirCount && static_cast<size_t>(d) < info.peering.size(); ++d) {
                const auto [sx, sy] = kSubOfDir[static_cast<size_t>(d)];
                mark(sx, sy, info.peering[static_cast<size_t>(d)]);
            }
        }
        const game_x_2d::Image2D* img = images_.Get(c, src->image, host.host);
        if (!img || !img->bitmap) {
            Note(c, {r.x, y, r.w, r.Bottom() - y}, src->image.Empty() ? Tr(L"この絵の元には画像がありません。「タイルセット」で画像を入れてください。") : Tr(L"画像を読んでいます…"));
            return;
        }
        const Rect view{r.x, y, r.w, r.Bottom() - y - 20};
        const w::TileGridCut g = CutFor(*img, *src, brush.state.zoom);
        const float iw = static_cast<float>(img->width) * brush.state.zoom, ih = static_cast<float>(img->height) * brush.state.zoom;
        const float off = w::BeginScroll(c, "tiles_bits_scroll", view, ih + 8);
        c.P().PushClip(view);
        std::vector<w::TileBitHit> hits;
        const bool done = w::TileBits(c, "tiles_bits", {view.x, view.y - off, iw, ih}, img->bitmap, src->crisp || img->sharp, g, marks, 3, hits);
        const int targetLayer = TargetLayer(host);
        shape_ = targetLayer ? GridOf(host.scene, targetLayer).shape : tilemap::GridShape::Square;
        c.P().PopClip();
        w::EndScroll(c, "tiles_bits_scroll", view, ih + 8);
        Label(c, {r.x, r.Bottom() - 18, r.w, 18}, Tr(L"タイルを 3 x 3 に分けたますをクリック・ドラッグで塗る (中: そのタイルの種類、まわり: その向きの種類)"), theme::TextFaint);
        if (done && !hits.empty()) {
            anchor_ = {hits.front().column, hits.front().row};
            anchorSource_ = src->id;
        }
        if (done && canEdit) PaintBits(host, ref, *autoSet, src->id, hits, brush.state.editKind);
    }

    // 動くタイル: コマの並びをなぞって「動くタイルにする」。そのコマを押すと、名前・速さ・繰り返し・見本。
    void DrawMotion(ui::Context& c, const Rect& r, game_production::SceneViewHost& host, const AssetRef& ref, const tilemap::Tileset& set) {
        const bool canEdit = !host.playing;
        if (set.sources.empty()) {
            Note(c, r, Tr(L"「切り方」で絵の元を足して、画像を入れてください。"));
            return;
        }
        const float y = SourceBar(c, {r.x, r.y, r.w, kRow}, "tiles_motion_source", set, editSource_);
        const tilemap::TileSource* src = tilemap::FindSource(set, editSource_);
        if (!src) return;
        if (editSource_ != motionSource_) {
            motionSource_ = editSource_;
            motionSel_ = {};
        }
        // 選んでいる動くタイル: 1 マスを押したとき、そのタイルが 1 枚目か、どれかのコマならその動くタイル。
        const tilemap::TileInfo* chosen = nullptr;
        if (motionSel_.width == 1 && motionSel_.height == 1) {
            const int packed = tilemap::PackFrame(motionSel_.column, motionSel_.row);
            for (const tilemap::TileInfo& info : set.tiles) {
                if (info.source != src->id || info.motion.frames.empty()) continue;
                if (info.column == motionSel_.column && info.row == motionSel_.row) {
                    chosen = &info;
                    break;
                }
                if (!chosen && std::find(info.motion.frames.begin(), info.motion.frames.end(), packed) != info.motion.frames.end()) chosen = &info;
            }
        }
        std::vector<w::TileMark> marks;
        for (const tilemap::TileInfo& info : set.tiles) {
            if (info.source != src->id) continue;
            for (const int f : info.motion.frames) {
                marks.push_back({tilemap::FrameColumn(f), tilemap::FrameRow(f), {{0, 0}, {1, 0}, {1, 1}, {0, 1}}, theme::Accent.Alpha(&info == chosen ? 0.45f : 0.18f)});
            }
        }
        const float below = chosen ? 2 * (kRow + 4) + w::kPartButtonH : kRow + 30;
        const Rect view{r.x, y, r.w, std::max(r.Bottom() - y - below - kGap, 40.f)};
        w::TileSelection sel = motionSel_;
        if (ImageGrid(c, view, "tiles_motion_grid", host, *src, Brush().state.zoom, sel, true, marks)) {
            motionSel_ = sel;
            c.RequestRedraw();
            return;
        }
        float at = view.Bottom() + kGap;
        const int sourceId = src->id;
        if (!chosen) {
            const int count = motionSel_.width * motionSel_.height;
            if (count >= 2) {
                const std::wstring make = TrF(L"動くタイルにする ({} コマ)", count);
                if (w::Button(c, "tiles_motion_make", {r.x, at, w::ButtonWidth(c, make), kRow}, make, w::ButtonKind::Primary, canEdit)) {
                    const w::TileSelection s = motionSel_;
                    EditTileset(host, ref, "動くタイルを作る", 0, [&](tilemap::Tileset& t) {
                        size_t n = 0;
                        for (const tilemap::TileInfo& i : t.tiles) n += i.motion.frames.empty() ? 0 : 1;
                        tilemap::TileInfo info = tilemap::TileOrDefault(t, sourceId, s.column, s.row);
                        info.motion = {};
                        info.motion.frames = tilemap::FramesOfRect(s.column, s.row, s.width, s.height);
                        if (info.name.empty()) info.name = TrU8("動くタイル") + " " + std::to_string(n + 1);
                        tilemap::SetTile(t, std::move(info));
                    });
                    motionSel_ = {s.column, s.row, 1, 1};
                    c.RequestRedraw();
                }
                at += kRow + 4;
            }
            Note(c, {r.x, at, r.w, r.Bottom() - at}, count >= 2 ? Tr(L"コマは左から右、上の行から順に並びます。置くのは 1 枚目のタイルです。")
                                                          : Tr(L"コマの並んだ所を横や縦になぞってから「動くタイルにする」。作った物はコマを押すと直せます。"));
            return;
        }
        // 動くタイルの欄: 名前・速さ・繰り返す・見本・外す。
        const int column = chosen->column, row = chosen->row;
        auto editPart = [&](const std::string& label, uint64_t merge, const std::function<void(tilemap::TileInfo&)>& change) {
            EditTileset(host, ref, label, merge, [&](tilemap::Tileset& t) {
                tilemap::TileInfo info = tilemap::TileOrDefault(t, sourceId, column, row);
                change(info);
                tilemap::SetTile(t, std::move(info));
            });
        };
        const float labelW = std::min(110.f, r.w * 0.35f);
        Label(c, {r.x, at, labelW, kRow}, Tr(L"名前"));
        std::string name = chosen->name;
        if (w::TextField(c, "tiles_motion_name", {r.x + labelW, at, r.w - labelW, kRow}, name, {}, canEdit) && canEdit) {
            editPart("動くタイルの名前を変更", editor::AssetContentCommand::MergeKey("tiles_motion_name"), [&](tilemap::TileInfo& i) { i.name = name; });
        }
        at += kRow + 4;
        Label(c, {r.x, at, labelW, kRow}, Tr(L"1 秒のコマ数"));
        float speed = chosen->motion.framesPerSecond;
        const float numberW = std::min(90.f, r.w - labelW);
        if (w::NumberField(c, "tiles_motion_speed", {r.x + labelW, at, numberW, kRow}, speed, 0.f, 60.f, motionText_) && canEdit) {
            editPart("動くタイルの速さを変更", editor::AssetContentCommand::MergeKey("tiles_motion_speed"), [&](tilemap::TileInfo& i) { i.motion.framesPerSecond = speed; });
        }
        bool loop = chosen->motion.loop;
        if (w::Checkbox(c, "tiles_motion_loop", {r.x + labelW + numberW + kGap * 2, at + 2, std::max(0.f, r.w - labelW - numberW - kGap * 2), 24}, loop, Tr(L"繰り返す")) &&
            canEdit) {
            editPart("動くタイルの繰り返しを変更", 0, [&](tilemap::TileInfo& i) { i.motion.loop = loop; });
        }
        at += kRow + 4;
        // 見本 (繰り返さないものも、見本は繰り返す)。
        tilemap::TileInfo preview = *chosen;
        preview.motion.loop = true;
        tilemap::Tileset one;
        one.tiles = {preview};
        const tilemap::TileValue first = tilemap::MakeTile(sourceId, column, row);
        const tilemap::TileValue now = tilemap::TileMotion(one).At(first, c.Time());
        const game_x_2d::Image2D* img = images_.Get(c, src->image, host.host);
        const Rect from = img ? TileBitmapRect(*img, *src, tilemap::ColumnOf(now), tilemap::RowOf(now)) : Rect{};
        w::PartButton(c, "tiles_motion_preview", {r.x, at, w::kPartButtonW, w::kPartButtonH}, img ? img->bitmap : nullptr, src->crisp || (img && img->sharp), from,
                      TrF(L"{} コマ", chosen->motion.frames.size()), false);
        c.RequestAnimation();
        const std::wstring remove = Tr(L"動きを外す");
        if (w::Button(c, "tiles_motion_remove", {r.x + w::kPartButtonW + kGap * 2, at + 4, w::ButtonWidth(c, remove), kRow}, remove, w::ButtonKind::Secondary, canEdit)) {
            editPart("動くタイルの動きを外す", 0, [](tilemap::TileInfo& i) { i.motion = {}; });
            c.RequestRedraw();
        }
    }

    // 通った小さなますの印を `kind` (0: 消す) にする (Undo の 1 件)。
    void PaintBits(game_production::SceneViewHost& host, const AssetRef& ref, const tilemap::AutoSet& autoSet, int sourceId,
                   const std::vector<w::TileBitHit>& hits, int kind) {
        const int setId = autoSet.id;
        const bool hex = tilemap::IsHex(shape_);  // 六角の層を選んでいる: 6 つの向きの印
        const bool corners = !hex && autoSet.mode == tilemap::AutoMode::Corners;
        const bool sides = !hex && autoSet.mode == tilemap::AutoMode::Sides;
        const tilemap::GridShape shape = shape_;
        EditTileset(host, ref, "オートタイルの印を塗る", 0, [&](tilemap::Tileset& t) {
            for (const w::TileBitHit& h : hits) {
                int dir = -1;
                for (int d = 0; d < tilemap::kDirCount; ++d) {
                    if (kSubOfDir[static_cast<size_t>(d)] == std::pair{h.sx, h.sy}) dir = d;
                }
                const bool center = h.sx == 1 && h.sy == 1;
                if (!center && ((corners && !tilemap::IsCornerDir(dir)) || (sides && tilemap::IsCornerDir(dir)))) continue;  // (この見方では使わない)
                if (!center && hex && !tilemap::NeighborOf(shape, {0, 0}, dir)) continue;  // (六角に無い向き)
                tilemap::TileInfo info = tilemap::TileOrDefault(t, sourceId, h.column, h.row);
                if (info.autoSet != setId) {
                    if (kind == 0) continue;
                    info.autoSet = setId;
                    info.autoKind = corners ? 0 : kind;
                    info.peering.assign(tilemap::kDirCount, 0);
                }
                info.peering.resize(tilemap::kDirCount, 0);
                if (center) {
                    if (kind == 0) {  // (中を消す: このタイルの印を全部外す)
                        info.autoSet = info.autoKind = 0;
                        info.peering.clear();
                    } else if (corners) {
                        for (int d = 1; d < tilemap::kDirCount; d += 2) info.peering[static_cast<size_t>(d)] = kind;
                    } else {
                        info.autoKind = kind;
                    }
                } else {
                    info.peering[static_cast<size_t>(dir)] = kind;
                }
                tilemap::SetTile(t, std::move(info));
            }
        });
    }

    // 独自データの欄 (名前・種類・既定値) の一覧。インスペクターと同じ描き方 (足す・消す・並べ替え)。
    void DrawFields(ui::Context& c, const Rect& r, game_production::SceneViewHost& host, const AssetRef& ref, const tilemap::Tileset& set) {
        const bool canEdit = !host.playing;
        setCopy_ = set;
        inspector::Block b;
        b.type = &reflect::TypeOf<tilemap::Tileset>();
        b.object = &setCopy_;
        b.title = Tr(L"独自データの欄");
        b.note = Tr(L"欄を足すと、「タイル」で選んだタイルにその値を入れられます。欄を消しても、タイルの値はファイルに残ります");
        b.readOnly = !canEdit;
        b.fields = {"fields"};
        std::vector<inspector::Block> blocks;
        blocks.push_back(std::move(b));
        if (const auto edit = inspector::Draw(c, fieldsInspector_, r, blocks); edit && canEdit) {
            EditTileset(host, ref, edit->label, edit->merge, [&](tilemap::Tileset& t) {
                const reflect::PathTarget pt = reflect::Resolve(reflect::TypeOf<tilemap::Tileset>(), &t, nullptr, edit->path);
                if (pt.field) reflect::LoadField(*pt.field, pt.owner, edit->after, nullptr, nullptr);
            });
            c.RequestRedraw();
        }
    }

    // タイルセット `ref` (エディターが今持っている中身) を `change` で変えて、履歴に積む (Undo の 1 件)。
    void EditTileset(game_production::SceneViewHost& host, const AssetRef& ref, const std::string& label, uint64_t merge,
                     const std::function<void(tilemap::Tileset&)>& change) {
        const auto bytes = host.host.AssetContent(ref);
        if (!bytes) return;
        reflect::Unknowns unknowns;
        std::string err;
        auto t = tilemap::ReadTileset(*bytes, &err, &unknowns);
        if (!t) {
            log::Warn("タイル: タイルセットを読めないので変えられません: {}", err);
            return;
        }
        change(*t);
        tilemap::NormalizeIds(*t);
        std::string after = tilemap::WriteTileset(*t, &unknowns);
        if (after == *bytes) return;
        const uint64_t key = merge != 0 ? merge ^ editor::AssetContentCommand::MergeKey(ref.guid) : 0;
        host.host.History().Push(std::make_unique<editor::AssetContentCommand>(host.host, ref, *bytes, std::move(after), label, key), false);
        reader_.Invalidate();  // (次のフレームで読み直す。このフレームで渡した Tileset はまだ使っている)
    }

    double now_ = 0;
    game_x_2d::EditorImages2D images_;
    TilesetReader reader_;
    reflect::Unknowns unknowns_;  // 見え方の知らないキー (書き戻す)
    inspector::State inspector_;
    tilemap::TileSource sourceCopy_;
    int editSource_ = 0;
    // タイル (当たり・タグ・独自データ)
    int tileSource_ = 0;
    w::TileSelection tileSel_;
    tilemap::TileInfo tileCopy_;
    std::vector<tilemap::TileInfo> others_;  // 何枚も選んだときの、ほかのタイル
    inspector::State tileInspector_, fieldsInspector_;
    std::map<std::string, std::string> dataText_;  // 数の欄の打っている文字
    std::vector<Vec2> points_;  // 自分で描く形の点 (動かしている間の写し)
    bool pointsGrab_ = false;
    int pointsSlot_ = 0;  // 点を置いている自分で描く形 (0: 1 つ目・1: 2 つ目)
    tilemap::Tileset setCopy_;
    // オートタイル
    tilemap::GridShape shape_ = tilemap::GridShape::Square;  // 選んでいる層のマスの形
    tilemap::AutoSet autoCopy_;
    inspector::State autoInspector_;
    tilemap::Cell anchor_{-1, -1};  // 決まった並びの左上 (最後に押したタイル)
    int anchorSource_ = 0;
    // 動くタイル
    int motionSource_ = 0;
    w::TileSelection motionSel_;
    std::string motionText_;  // 速さの欄の打っている文字
};

}  // namespace

std::unique_ptr<game_production::SceneView> CreateTilePanel() { return std::make_unique<TilePanel>(); }

}  // namespace rm::game_x_tilemap
