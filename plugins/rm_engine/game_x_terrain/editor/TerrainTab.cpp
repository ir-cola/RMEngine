#include "rm_engine/game_x_terrain/editor/TerrainTab.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "core/reflect/FieldCommand.h"
#include "editor/inspector/Inspector.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/Shell.h"
#include "rm_engine/game_x_terrain/editor/TerrainEdit.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/terrain/runtime/Brush.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_x_terrain {

namespace {

namespace w = editor::w;
namespace theme = editor::theme;
namespace inspector = editor::inspector;
using editor::Tr;
using editor::TrF;
using editor::TrU8;
using game_production::Scene;
using game_production::SceneViewHost;
using ui::Rect;

constexpr float kPad = 8, kRow = 26, kGap = 8, kLabelW = 128;

// 折り返す説明の文字 (高さを返す)。
float Note(ui::Context& c, float x, float y, float width, const std::wstring& text, Color color = theme::TextDim) {
    ui::TextStyle ts;
    ts.size = 12;
    ts.wrap = true;
    ts.color = color;
    ts.v = ui::VAlign::Top;
    const float h = c.P().TextHeight(text, ts.size, width) + 2;
    c.P().Text({x, y, width, h}, text, ts);
    return h;
}

void Label(ui::Context& c, const Rect& r, const std::wstring& text, bool bold = false, Color color = theme::Text) {
    ui::TextStyle ts;
    ts.color = color;
    ts.bold = bold;
    c.P().Text(r, text, ts);
}

class TerrainTab final : public game_production::SceneView {
public:
    void Draw(ui::Context& c, const Rect& r, SceneViewHost& host) override {
        if (r.w < 80 || r.h < 60) return;
        const Rect area = r.Inset(kPad);
        const float scroll = w::BeginScroll(c, "terrain.tab", area, contentH_);
        float y = area.y - scroll;
        Body(c, area.x, y, area.w - 12, host);
        contentH_ = y + scroll - area.y + kPad;
        w::EndScroll(c, "terrain.tab", area, contentH_);
        if (growMenu_.open && host.playing) growMenu_.open = false;
        if (growMenu_.open) GrowMenu(c, host);
    }

    void LoadState(const json::Value& s) override {
        TerrainEditing& e = Editing();
        e.settings = {};
        e.unknowns = {};
        if (s.IsObject()) reflect::Load(e.settings, s, &e.unknowns);
    }
    json::Value SaveState() const override { return reflect::Save(Editing().settings, &Editing().unknowns); }

private:
    void Body(ui::Context& c, float x, float& y, float width, SceneViewHost& host) {
        if (host.space == "2d") {
            y += Note(c, x, y, width, Tr(L"地形は 3D のゲームだけです (ゲームの設定の「ゲームの空間」が 3D のとき)。"));
            return;
        }
        const auto target = FindTarget(host.scene, host.selection);
        if (!target) {
            Editing().tool = -1;
            y += Note(c, x, y, width,
                      Tr(L"このシーンには地形がありません。「地形を作る」で 512 m 四方の地形を置きます (階層の「追加 ▸ 3D オブジェクト ▸ 地形」でも置けます)。")) +
                 kGap;
            const std::wstring make = Tr(L"地形を作る");
            if (w::Button(c, "terrain.make", {x, y, w::ButtonWidth(c, make), kRow}, make, w::ButtonKind::Primary, !host.playing && host.editScene != nullptr)) {
                MakeTerrain(host);
            }
            y += kRow;
            return;
        }
        const game_production::SceneEntity* e = host.scene.Find(target->entity);
        const std::wstring entityName = e ? Utf8ToWide(e->data.name) : std::wstring{};
        if (target->asset.Empty()) {
            Title(c, x, y, width, Tr(L"地形: (空)"), entityName);
            y += Note(c, x, y, width, Tr(L"部品「地形」の欄が空です。インスペクターの「新しい地形を作る」で作れます。"));
            return;
        }
        StoredTerrain* s = EditTerrain(host.host, target->asset, c.Time(), false);
        Title(c, x, y, width, TrF(L"地形: {}", host.host.AssetFile(target->asset).filename().wstring()), entityName);
        if (!s) {
            y += Note(c, x, y, width, Tr(L"地形のファイルを読めません (わけはコンソールにあります)。"), theme::Danger);
            return;
        }
        Tools(c, x, y, width, host, *s);
        y += kGap;
        Brush(c, x, y, width, host, *s);
        y += kGap;
        Layers(c, x, y, width, host, *target, *s);
        y += kGap;
        Foliage(c, x, y, width, host, *target, *s);
        y += kGap;
        Size(c, x, y, width, host, *s);
        y += kGap;
        Range(c, x, y, width, host, *target, *s);
        y += kGap;
        HeightImage(c, x, y, width, host, *target, *s);
    }

    void Title(ui::Context& c, float x, float& y, float width, const std::wstring& title, const std::wstring& entity) {
        const float tw = std::min(c.P().TextWidth(title, 13, true) + 4, width);
        Label(c, {x, y, tw, kRow}, title, true);
        if (!entity.empty()) Label(c, {x + tw + 12, y, std::max(0.f, width - tw - 12), kRow}, entity, false, theme::TextDim);
        y += kRow + 4;
    }

    // 道具: 押すとシーンビューの左ドラッグがその筆になる (もう一度押すと外す)。
    void Tools(ui::Context& c, float x, float& y, float width, SceneViewHost& host, const StoredTerrain& s) {
        TerrainEditing& ed = Editing();
        const std::array<std::wstring, terrain::kBrushTools> names{Tr(L"上げる"), Tr(L"下げる"), Tr(L"ならす"), Tr(L"平ら"),
                                                                   Tr(L"穴"),     Tr(L"塗る"),   Tr(L"草木"),   Tr(L"1 本ずつ")};
        const std::array<std::wstring, terrain::kBrushTools> tips{
            Tr(L"上げる: 左ドラッグで地面を盛る (Shift で下げる)"), Tr(L"下げる: 左ドラッグで地面を削る (Shift で上げる)"),
            Tr(L"ならす: 左ドラッグで、まわりの高さの平均へ寄せる (でこぼこをなめらかに)"),
            Tr(L"平ら: 左ドラッグで「平らにする高さ」へ寄せる (Ctrl + クリックでその所の高さを拾う)"),
            Tr(L"穴: 左ドラッグで地面に穴をあける (Shift でふさぐ。穴の所は描かず、当たりも無い)"),
            Tr(L"塗る: 左ドラッグで、下の「層」で選んだ層を塗る (Shift で薄くする)"),
            Tr(L"草木: 左ドラッグで、下の「草木」で選んだ種類を濃く塗る (Shift で薄くする)。濃い所ほどたくさん生えます"),
            Tr(L"1 本ずつ: 左ドラッグで、下の「草木」で選んだ種類を 1 本ずつ置く (種類の「間隔」より近くには置きません。Shift で消す)")};
        constexpr const char* kIds[terrain::kBrushTools] = {"terrain.tool.raise", "terrain.tool.lower",   "terrain.tool.smooth",  "terrain.tool.flatten",
                                                            "terrain.tool.hole",  "terrain.tool.paint",   "terrain.tool.foliage", "terrain.tool.plant"};
        Label(c, {x, y, kLabelW, kRow}, Tr(L"道具"));
        const bool editable = !host.playing && s.editable;
        float bx = x + kLabelW;
        for (int i = 0; i < terrain::kBrushTools; ++i) {
            const float bw = w::ButtonWidth(c, names[static_cast<size_t>(i)]);
            if (bx > x + kLabelW && bx + bw > x + width) {
                bx = x + kLabelW;
                y += kRow + 4;
            }
            const Rect b{bx, y, bw, kRow};
            if (w::Button(c, kIds[i], b, names[static_cast<size_t>(i)], ed.tool == i ? w::ButtonKind::Primary : w::ButtonKind::Secondary, editable)) {
                ed.tool = ed.tool == i ? -1 : i;
            }
            if (c.IsHovered(b)) w::Tooltip(c, tips[static_cast<size_t>(i)]);
            bx += bw + 4;
        }
        y += kRow + 4;
        std::wstring help;
        if (host.playing) {
            help = Tr(L"Play 中は塗れません (■ で止めてから)。");
        } else if (!s.editable) {
            help = Tr(L"この地形は書き出した形なので、変えられません。");
        } else if (ed.tool < 0) {
            help = Tr(L"道具を押すと、シーンビューの左ドラッグがその筆になります (もう一度押すか Esc で外す)。右 / 中ドラッグ・ホイールはいつもどおりカメラ。");
        } else {
            help = Tr(L"シーンビューで左ドラッグして塗ります。1 回のドラッグが元に戻す (Ctrl+Z) の 1 回です。Esc: ドラッグの途中ならやめる / 道具を外す。");
        }
        y += Note(c, x + kLabelW, y, std::max(40.f, width - kLabelW), help, host.playing ? theme::Warn : theme::TextDim);
    }

    // 筆の設定 (見え方: Undo に積まない)。
    void Brush(ui::Context& c, float x, float& y, float width, SceneViewHost& host, const StoredTerrain& s) {
        (void)host;
        TerrainTabState& st = Editing().settings;
        const float field = std::min(120.f, std::max(60.f, width - kLabelW));
        Label(c, {x, y, width, kRow}, Tr(L"筆"), true);
        y += kRow;
        Label(c, {x, y, kLabelW, kRow}, Tr(L"半径 (m)"));
        w::NumberField(c, "terrain.radius", {x + kLabelW, y, field, kRow}, st.radius, terrain::kMinBrushRadius, terrain::kMaxBrushRadius, radiusText_);
        y += kRow + 4;
        const float slider = std::max(40.f, width - kLabelW - 64);
        Label(c, {x, y, kLabelW, kRow}, Tr(L"筆の強さ"));
        w::Slider(c, "terrain.strength", {x + kLabelW, y, slider, kRow}, st.strength, 0.f, 1.f);
        Label(c, {x + kLabelW + slider + 8, y, 56, kRow}, std::format(L"{:.2f}", st.strength), false, theme::TextDim);
        y += kRow + 4;
        Label(c, {x, y, kLabelW, kRow}, Tr(L"縁のやわらかさ"));
        w::Slider(c, "terrain.soft", {x + kLabelW, y, slider, kRow}, st.soft, 0.f, 100.f);
        Label(c, {x + kLabelW + slider + 8, y, 56, kRow}, std::format(L"{:.0f} %", st.soft), false, theme::TextDim);
        y += kRow + 4;
        Label(c, {x, y, kLabelW, kRow}, Tr(L"平らにする高さ (m)"));
        w::NumberField(c, "terrain.flat", {x + kLabelW, y, field, kRow}, st.flatHeight, s.data.size.low, s.data.size.high, flatText_);
        Label(c, {x + kLabelW + field + 8, y, std::max(0.f, width - kLabelW - field - 8), kRow}, Tr(L"Ctrl + クリックで拾う"), false, theme::TextDim);
        y += kRow;
    }

    // 層の一覧 (塗る層を選ぶ・足す・消す) と、選んだ層の欄 (名前・マテリアル・繰り返しの大きさ・エリアの名前: インスペクターと
    // 同じ描き方)。どの編集も中身全体の前と後の Undo の 1 件 (EditTerrainLayers。欄に打ち続ける間は 1 件)。
    void Layers(ui::Context& c, float x, float& y, float width, SceneViewHost& host, const TerrainTarget& target, const StoredTerrain& s) {
        const terrain::TerrainData& t = s.data;
        const bool editable = !host.playing && s.editable;
        TerrainTabState& st = Editing().settings;
        const terrain::TerrainLayer* chosen = PaintLayer(t);
        if (chosen) st.layer = chosen->id;  // (選んだ層が無い地形: 1 つ目の層を選ぶ)
        const std::wstring add = Tr(L"＋ 層を足す");
        const float aw = w::ButtonWidth(c, add);
        Label(c, {x, y, std::max(0.f, width - aw - 8), kRow}, TrF(L"層 ({} / {})", t.layers.size(), terrain::kMaxLayers), true);
        const Rect addRect{x + width - aw, y, aw, kRow};
        if (w::Button(c, "terrain.layer.add", addRect, add, w::ButtonKind::Secondary, editable && t.layers.size() < static_cast<size_t>(terrain::kMaxLayers))) {
            AddLayer(host, target);
        }
        if (c.IsHovered(addRect)) w::Tooltip(c, TrF(L"層を足します ({} つまで)。足した層はマテリアルを選んでから「塗る」で塗ります", terrain::kMaxLayers));
        y += kRow + 4;
        ui::TextStyle dim;
        dim.color = theme::TextDim;
        dim.h = ui::HAlign::Right;
        for (const terrain::TerrainLayer& l : t.layers) {
            const Rect row{x, y, width - kRow - 4, kRow};
            if (w::Selectable(c, std::format("terrain.layer.{}", l.id), row, chosen && chosen->id == l.id).clicked) st.layer = l.id;
            Label(c, {row.x + 8, row.y, row.w * 0.45f, row.h}, LayerName(l));
            const std::wstring material = l.material.Empty() ? Tr(L"(マテリアル無し)") : host.host.AssetFile(l.material).stem().wstring();
            c.P().Text({row.x + row.w * 0.45f, row.y, row.w * 0.55f - 8, row.h}, TrF(L"{} ・ {:g} m", material, l.tile), dim);
            const Rect remove{row.Right() + 4, y, kRow, kRow};
            if (w::IconButton(c, std::format("terrain.layer.remove.{}", l.id), remove, w::Icon::Close, editable && t.layers.size() > 1)) {
                RemoveLayer(host, target, l);
            }
            if (c.IsHovered(remove)) w::Tooltip(c, Tr(L"この層を消します (塗った所はほかの層になります)"));
            y += kRow + 2;
        }
        if (!chosen) return;
        // 選んだ層の欄。
        y += 4;
        layerCopy_ = *chosen;
        inspector::Block b;
        b.type = &reflect::TypeOf<terrain::TerrainLayer>();
        b.object = &layerCopy_;
        b.title = TrF(L"層「{}」", LayerName(*chosen));
        b.readOnly = !editable;
        std::vector<inspector::Block> blocks;
        blocks.push_back(std::move(b));
        inspector::Refs refs;
        host.host.FillInspectorRefs(refs);
        const float h = std::max(120.f, layerInspector_.contentHeight + 4);
        if (const auto edit = inspector::Draw(c, layerInspector_, {x, y, width, h}, blocks, {}, {}, &refs); edit && editable) {
            const int id = chosen->id;
            EditTerrainLayers(host.host, target.asset, edit->label, edit->merge, [&](terrain::TerrainData& d) {
                const int at = d.LayerIndex(id);
                if (at < 0) return false;
                terrain::TerrainLayer& l = d.layers[static_cast<size_t>(at)];
                const reflect::PathTarget pt = reflect::Resolve(reflect::TypeOf<terrain::TerrainLayer>(), &l, nullptr, edit->path);
                if (pt.field) reflect::LoadField(*pt.field, pt.owner, edit->after, nullptr, nullptr);
                l.id = id;  // (番号は変えない)
                return true;
            });
            c.RequestRedraw();
        }
        y += h;
    }

    // 草木の一覧 (塗る・置く種類を選ぶ・足す・消す) と、選んだ草木の欄 (種類のアセット)。どの編集も中身全体の前と後の Undo の
    // 1 件 (EditTerrainLayers)。種類の中身 (形・モデル・大きさ・当たり) は .rmfoliage のアセットのインスペクターで。
    void Foliage(ui::Context& c, float x, float& y, float width, SceneViewHost& host, const TerrainTarget& target, const StoredTerrain& s) {
        const terrain::TerrainData& t = s.data;
        const bool editable = !host.playing && s.editable;
        TerrainTabState& st = Editing().settings;
        const terrain::TerrainFoliage* chosen = PaintFoliage(t);
        if (chosen) st.foliage = chosen->id;
        const std::wstring add = Tr(L"＋ 草木を足す");
        const float aw = w::ButtonWidth(c, add);
        Label(c, {x, y, std::max(0.f, width - aw - 8), kRow}, TrF(L"草木 ({} / {})", t.foliage.size(), terrain::kMaxFoliage), true);
        const Rect addRect{x + width - aw, y, aw, kRow};
        if (w::Button(c, "terrain.foliage.add", addRect, add, w::ButtonKind::Secondary, editable && t.foliage.size() < static_cast<size_t>(terrain::kMaxFoliage))) {
            AddFoliage(host, target);
        }
        if (c.IsHovered(addRect)) {
            w::Tooltip(c, Tr(L"草木を足します。足したら下の「種類」で草木の種類 (.rmfoliage) を選びます。種類はアセットのパネルの「作成 ▸ 草木の種類」で作れます"));
        }
        y += kRow + 4;
        if (t.foliage.empty()) {
            y += Note(c, x, y, width, Tr(L"草木がありません。「＋ 草木を足す」で足し、道具の「草木」(濃さで塗る) か「1 本ずつ」で地面に生やします。"));
            return;
        }
        ui::TextStyle dim;
        dim.color = theme::TextDim;
        dim.h = ui::HAlign::Right;
        for (const terrain::TerrainFoliage& fo : t.foliage) {
            const Rect row{x, y, width - kRow - 4, kRow};
            if (w::Selectable(c, std::format("terrain.foliage.{}", fo.id), row, chosen && chosen->id == fo.id).clicked) st.foliage = fo.id;
            Label(c, {row.x + 8, row.y, row.w * 0.55f, row.h}, FoliageName(host.host, fo));
            std::wstring kindText = Tr(L"(種類が空)");
            if (const auto kind = ReadKind(host.host, fo.kind)) {
                kindText = kind->shape == terrain::FoliageShape::Tree ? Tr(L"木") : Tr(L"草");
                kindText += kind->model.Empty() ? Tr(L" ・ 板") : Tr(L" ・ モデル");
            } else if (!fo.kind.Empty()) {
                kindText = Tr(L"(読めません)");
            }
            c.P().Text({row.x + row.w * 0.55f, row.y, row.w * 0.45f - 8, row.h}, kindText, dim);
            const Rect remove{row.Right() + 4, y, kRow, kRow};
            if (w::IconButton(c, std::format("terrain.foliage.remove.{}", fo.id), remove, w::Icon::Close, editable)) RemoveFoliage(host, target, fo);
            if (c.IsHovered(remove)) w::Tooltip(c, Tr(L"この草木を地形から外します (塗った濃さと 1 本ずつ置いた物も消えます)"));
            y += kRow + 2;
        }
        if (!chosen) return;
        y += 4;
        foliageCopy_ = *chosen;
        inspector::Block b;
        b.type = &reflect::TypeOf<terrain::TerrainFoliage>();
        b.object = &foliageCopy_;
        b.title = TrF(L"草木「{}」", FoliageName(host.host, *chosen));
        b.readOnly = !editable;
        std::vector<inspector::Block> blocks;
        blocks.push_back(std::move(b));
        inspector::Refs refs;
        host.host.FillInspectorRefs(refs);
        const float h = std::max(60.f, foliageInspector_.contentHeight + 4);
        if (const auto edit = inspector::Draw(c, foliageInspector_, {x, y, width, h}, blocks, {}, {}, &refs); edit && editable) {
            const int id = chosen->id;
            EditTerrainLayers(host.host, target.asset, edit->label, edit->merge, [&](terrain::TerrainData& d) {
                const int at = d.FoliageIndex(id);
                if (at < 0) return false;
                terrain::TerrainFoliage& fo = d.foliage[static_cast<size_t>(at)];
                const reflect::PathTarget pt = reflect::Resolve(reflect::TypeOf<terrain::TerrainFoliage>(), &fo, nullptr, edit->path);
                if (pt.field) reflect::LoadField(*pt.field, pt.owner, edit->after, nullptr, nullptr);
                fo.id = id;  // (番号は変えない)
                return true;
            });
            c.RequestRedraw();
        }
        y += h;
        y += Note(c, x, y, width, Tr(L"種類の形・モデル・大きさ・間隔・当たりは、その .rmfoliage をアセットのパネルで選ぶとインスペクターで変えられます。描く距離と草の濃さは部品「地形」の欄です。"));
    }

    // 草木を足す (Undo の 1 件)。足した草木を選ぶ。
    static void AddFoliage(SceneViewHost& host, const TerrainTarget& target) {
        int added = 0;
        EditTerrainLayers(host.host, target.asset, "地形の草木を足す", 0, [&](terrain::TerrainData& d) {
            const auto id = terrain::AddFoliage(d, {});
            added = id.value_or(0);
            return id.has_value();
        });
        if (added > 0) Editing().settings.foliage = added;
    }

    // 草木を消す (Undo の 1 件)。
    static void RemoveFoliage(SceneViewHost& host, const TerrainTarget& target, const terrain::TerrainFoliage& foliage) {
        const int id = foliage.id;
        EditTerrainLayers(host.host, target.asset, "地形の草木を外す", 0, [id](terrain::TerrainData& d) { return terrain::RemoveFoliage(d, id); });
    }

    // 層を足す (Undo の 1 件)。足した層を選ぶ。
    static void AddLayer(SceneViewHost& host, const TerrainTarget& target) {
        int added = 0;
        EditTerrainLayers(host.host, target.asset, "地形の層を足す", 0, [&](terrain::TerrainData& d) {
            const auto id = terrain::AddLayer(d, TrU8("新しい層"));
            added = id.value_or(0);
            return id.has_value();
        });
        if (added > 0) Editing().settings.layer = added;
    }

    // 層を消す (Undo の 1 件)。塗った所の重みはほかの層へ (terrain::RemoveLayer)。
    static void RemoveLayer(SceneViewHost& host, const TerrainTarget& target, const terrain::TerrainLayer& layer) {
        const int id = layer.id;
        const std::string name = layer.name;
        EditTerrainLayers(host.host, target.asset, std::format("地形の層「{}」を消す", name), 0, [id](terrain::TerrainData& d) { return terrain::RemoveLayer(d, id); });
    }

    // 大きさと「区画を足す ▾」。
    void Size(ui::Context& c, float x, float& y, float width, SceneViewHost& host, const StoredTerrain& s) {
        const terrain::TerrainSize& z = s.data.size;
        Label(c, {x, y, width, kRow}, Tr(L"地形の大きさ"), true);
        y += kRow;
        const std::wstring grow = Tr(L"区画を足す ▾");
        const float bw = w::ButtonWidth(c, grow);
        const std::wstring text = TrF(L"{} x {} 区画 ({:g} x {:g} m・マス {:g} m)", z.chunksX, z.chunksZ, s.data.Width(), s.data.Depth(), z.cell);
        Label(c, {x, y, std::max(0.f, width - bw - 8), kRow}, text);
        const bool room = z.chunksX < terrain::kMaxChunksPerSide || z.chunksZ < terrain::kMaxChunksPerSide;
        const Rect b{x + width - bw, y, bw, kRow};
        if (w::Button(c, "terrain.grow", b, grow, w::ButtonKind::Secondary, !host.playing && s.editable && room)) growMenu_.OpenAt(b.x, b.Bottom());
        if (c.IsHovered(b)) {
            w::Tooltip(c, TrF(L"地形の東西南北のどれかに 1 列 (64 マス) 足します。1 辺 {} マス ({} 区画) まで", terrain::kMaxCellsPerSide, terrain::kMaxChunksPerSide));
        }
        y += kRow;
    }

    void GrowMenu(ui::Context& c, SceneViewHost& host) {
        const auto target = FindTarget(host.scene, host.selection);
        StoredTerrain* s = target && !target->asset.Empty() ? EditTerrain(host.host, target->asset, c.Time(), false) : nullptr;
        if (!s) {
            growMenu_.open = false;
            return;
        }
        const bool wide = s->data.size.chunksX < terrain::kMaxChunksPerSide, deep = s->data.size.chunksZ < terrain::kMaxChunksPerSide;
        std::vector<w::MenuItem> items(4);
        items[0].label = Tr(L"東 (+X) に 1 列");
        items[0].enabled = wide;
        items[1].label = Tr(L"西 (-X) に 1 列");
        items[1].enabled = wide;
        items[2].label = Tr(L"北 (+Z) に 1 列");
        items[2].enabled = deep;
        items[3].label = Tr(L"南 (-Z) に 1 列");
        items[3].enabled = deep;
        const int chosen = w::MenuPopup(c, growMenu_, items, 220);
        if (chosen >= 0) Grow(host, *target, chosen == 1 ? 1 : 0, chosen == 0 ? 1 : 0, chosen == 3 ? 1 : 0, chosen == 2 ? 1 : 0);
    }

    // 区画を足す (Undo の 1 件)。西 / 南に足すときは、前の地面が同じ場所に残るように、エンティティを同じだけ動かす。
    void Grow(SceneViewHost& host, const TerrainTarget& target, int west, int east, int south, int north) {
        StoredTerrain* s = EditTerrain(host.host, target.asset, Terrains().Now(), true);
        if (!s || !s->editable || host.playing) return;
        const auto next = terrain::GrowTerrain(s->data, west, east, south, north);
        if (!next) {
            log::Warn("地形をこれ以上広げられません (1 辺 {} マスまで)", terrain::kMaxCellsPerSide);
            return;
        }
        const auto before = host.host.AssetContent(target.asset);
        if (!before) return;
        const char* label = "地形に区画を足す";
        auto group = std::make_unique<CommandGroup>(label);
        group->Add(std::make_unique<TerrainContentCommand>(host.host, target.asset, *before,
                                                           terrain::WriteTerrainFile(terrain::EncodeTerrain(*next), &s->unknowns), label));
        if ((west > 0 || south > 0) && host.component) {
            const reflect::TypeDesc& type = reflect::TypeOf<space3d::Transform>();
            auto resolve = host.component(target.entity, type.name);
            const reflect::EditTarget t = resolve ? resolve() : reflect::EditTarget{};
            size_t field = type.fields.size();
            for (size_t i = 0; i < type.fields.size(); ++i) {
                if (std::string_view(type.fields[i].name) == "position") field = i;
            }
            if (t.object && field < type.fields.size()) {
                const auto& now = *static_cast<const space3d::Transform*>(t.object);
                space3d::Transform moved = now;
                const float span = s->data.size.cell * static_cast<float>(terrain::kChunkCells);
                moved.position.x -= span * static_cast<float>(west);
                moved.position.z -= span * static_cast<float>(south);
                group->Add(std::make_unique<reflect::SetFieldCommand>(type, reflect::FieldPath{field}, reflect::SaveField(type.fields[field], &now, nullptr),
                                                                      reflect::SaveField(type.fields[field], &moved, nullptr), resolve, label));
            }
        }
        host.host.History().Push(std::move(group), false);
        log::Info("地形に区画を足しました ({} x {} 区画)", next->size.chunksX, next->size.chunksZ);
    }

    // 高さの範囲 (変えるボタンで 1 回: 打っている途中の値で高さを切り詰めないように)。
    void Range(ui::Context& c, float x, float& y, float width, SceneViewHost& host, const TerrainTarget& target, const StoredTerrain& s) {
        const terrain::TerrainSize& z = s.data.size;
        if (rangeGuid_ != s.guid || rangeGeneration_ != s.generation) {
            rangeGuid_ = s.guid;
            rangeGeneration_ = s.generation;
            low_ = z.low;
            high_ = z.high;
        }
        Label(c, {x, y, width, kRow}, Tr(L"高さの範囲"), true);
        y += kRow;
        const float field = std::min(90.f, std::max(50.f, (width - kLabelW - 40) * 0.3f));
        Label(c, {x, y, kLabelW, kRow}, Tr(L"下 〜 上 (m)"));
        float fx = x + kLabelW;
        w::NumberField(c, "terrain.low", {fx, y, field, kRow}, low_, -100000.f, 100000.f, lowText_);
        fx += field;
        Label(c, {fx + 4, y, 20, kRow}, Tr(L"〜"), false, theme::TextDim);
        fx += 24;
        w::NumberField(c, "terrain.high", {fx, y, field, kRow}, high_, -100000.f, 100000.f, highText_);
        fx += field + 8;
        const std::wstring apply = Tr(L"範囲を変える");
        const bool changed = low_ != z.low || high_ != z.high;
        if (w::Button(c, "terrain.range", {fx, y, w::ButtonWidth(c, apply), kRow}, apply, w::ButtonKind::Secondary, !host.playing && s.editable && changed && high_ > low_)) {
            ChangeRange(host, target, low_, high_);
        }
        y += kRow + 4;
        y += Note(c, x + kLabelW, y, std::max(40.f, width - kLabelW),
                  TrF(L"範囲の外の高さは切り詰めます。高さの刻みは {:.2f} cm (範囲 ÷ 65535)。広げるほど粗くなります。", (z.high - z.low) / 65535.f * 100.f));
    }

    void ChangeRange(SceneViewHost& host, const TerrainTarget& target, float low, float high) {
        StoredTerrain* s = EditTerrain(host.host, target.asset, Terrains().Now(), true);
        if (!s || !s->editable || host.playing) return;
        const auto next = terrain::ChangeHeightRange(s->data, low, high);
        const auto before = host.host.AssetContent(target.asset);
        if (!next || !before) {
            log::Warn("地形の高さの範囲を {} 〜 {} m にできません", low, high);
            return;
        }
        host.host.History().Push(std::make_unique<TerrainContentCommand>(host.host, target.asset, *before,
                                                                          terrain::WriteTerrainFile(terrain::EncodeTerrain(*next), &s->unknowns),
                                                                          "地形の高さの範囲を変える"),
                                 false);
        log::Info("地形の高さの範囲を {} 〜 {} m にしました", low, high);
    }

    // 高さの絵 (段階 9): 選んだ絵の高さを地形に読む (中身全体の Undo の 1 件) / 地形の高さを絵に書く (地形と同じフォルダに
    // 新しい 16 ビットの PNG)。欄 (絵・黒と白の高さ) は道具の設定: Undo に積まない (筆の設定と同じ)。
    void HeightImage(ui::Context& c, float x, float& y, float width, SceneViewHost& host, const TerrainTarget& target, const StoredTerrain& s) {
        HeightImageSettings& hi = Editing().heightImage;
        inspector::Block b;
        b.type = &reflect::TypeOf<HeightImageSettings>();
        b.object = &hi;
        b.title = Tr(L"高さの絵");
        b.readOnly = host.playing;
        std::vector<inspector::Block> blocks;
        blocks.push_back(std::move(b));
        inspector::Refs refs;
        host.host.FillInspectorRefs(refs);
        const float h = std::max(90.f, heightInspector_.contentHeight + 4);
        if (const auto edit = inspector::Draw(c, heightInspector_, {x, y, width, h}, blocks, {}, {}, &refs); edit && !host.playing) {
            const reflect::PathTarget pt = reflect::Resolve(reflect::TypeOf<HeightImageSettings>(), &hi, nullptr, edit->path);
            if (pt.field) reflect::LoadField(*pt.field, pt.owner, edit->after, nullptr, nullptr);
            c.RequestRedraw();
        }
        y += h + 4;
        const std::wstring read = Tr(L"絵から高さを読む"), write = Tr(L"高さの絵に書く");
        const float rw = w::ButtonWidth(c, read), ww = w::ButtonWidth(c, write);
        const bool range = hi.white != hi.black;
        if (w::Button(c, "terrain.image.read", {x, y, rw, kRow}, read, w::ButtonKind::Secondary, !host.playing && s.editable && range && !hi.image.Empty())) {
            ReadImage(host, target);
        }
        if (w::Button(c, "terrain.image.write", {x + rw + 8, y, ww, kRow}, write, w::ButtonKind::Secondary, !host.playing && range)) {
            WriteImage(host, target, s);
        }
        y += kRow + 4;
        y += Note(c, x, y, width,
                  Tr(L"「絵から高さを読む」は地形の高さを全部、絵の高さにします (大きさが違えば絵を地形全体に引き伸ばします)。「高さの絵に書く」は地形の高さを、地形と同じフォルダの 16 ビットの PNG にします。アセットのパネルで絵を右クリックして「高さの絵から地形を作る」と、新しい地形にもなります。"));
    }

    void ReadImage(SceneViewHost& host, const TerrainTarget& target) {
        const HeightImageSettings hi = Editing().heightImage;
        StoredTerrain* s = EditTerrain(host.host, target.asset, Terrains().Now(), true);
        if (!s || !s->editable || host.playing) return;
        const std::filesystem::path file = host.host.AssetFile(hi.image);
        std::string why;
        const auto image = ReadHeightImageFile(file, &why);
        if (!image) {
            log::Warn("高さの絵 {} を読めません: {}", PathToUtf8(file), why);
            return;
        }
        const auto before = host.host.AssetContent(target.asset);
        if (!before) return;
        const terrain::TerrainData next = terrain::ApplyHeightImage(s->data, *image, hi.black, hi.white);
        host.host.History().Push(std::make_unique<TerrainContentCommand>(host.host, target.asset, *before,
                                                                          terrain::WriteTerrainFile(terrain::EncodeTerrain(next), &s->unknowns),
                                                                          "高さの絵から地形の高さを読む"),
                                 false);
        log::Info("高さの絵 {} ({} x {} 画素) を地形の高さにしました", PathToUtf8(file.filename()), image->width, image->height);
    }

    // 地形と同じフォルダに「<地形の名前>_高さ.png」(使われていれば 2、3 …)。書いた絵を欄に入れる (すぐ読み戻せるように)。
    void WriteImage(SceneViewHost& host, const TerrainTarget& target, const StoredTerrain& s) {
        namespace fs = std::filesystem;
        const HeightImageSettings hi = Editing().heightImage;
        std::string why;
        const auto png = HeightImagePng(s.data, hi.black, hi.white, &why);
        if (!png) {
            log::Warn("地形の高さを絵にできません: {}", why);
            return;
        }
        const fs::path terrainFile = host.host.AssetFile(target.asset);
        const std::string stem = PathToUtf8(terrainFile.stem()) + TrU8("_高さ");
        std::error_code ec;
        fs::path file;
        for (int n = 1; n < 1000; ++n) {
            file = terrainFile.parent_path() / PathFromUtf8(n == 1 ? stem + ".png" : std::format("{} {}.png", stem, n));
            if (!fs::exists(file, ec)) break;
        }
        if (!platform::WriteFileAtomic(file, *png, &why)) {
            log::Error("高さの絵を書けません ({}): {}", PathToUtf8(file), why);
            return;
        }
        if (const AssetRef ref = host.host.AssetOf(file); !ref.Empty()) Editing().heightImage.image = ref;
        log::Info("地形の高さを絵に書きました: {} ({} x {} 画素)", PathToUtf8(file), s.data.PointsX(), s.data.PointsZ());
    }

    // 「地形を作る」: Assets/Terrains に新しい地形を書き、部品「地形」の付いたエンティティを置く (Undo の 1 件。ファイルは残る)。
    static void MakeTerrain(SceneViewHost& host) {
        if (host.playing || !host.editScene) return;
        const AssetRef ref = CreateTerrainFile(host.host, TrU8("地形"));
        if (ref.Empty()) return;
        host.editScene({}, "地形を作る", [ref](Scene& scene) -> std::vector<int> {
            const int id = MakeTerrainEntity(scene, 0, Scene::kEnd);
            game_production::SceneEntity* e = scene.Find(id);
            game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<TerrainRenderer>().name) : nullptr;
            if (c && c->Known()) static_cast<TerrainRenderer*>(c->value.Get())->terrain = ref;
            return {id};
        });
    }

    float contentH_ = 0;
    std::string radiusText_, flatText_, lowText_, highText_;
    float low_ = 0, high_ = 0;  // 打っている高さの範囲 (「範囲を変える」まで地形は変えない)
    std::string rangeGuid_;
    uint64_t rangeGeneration_ = 0;
    terrain::TerrainLayer layerCopy_;  // 選んだ層の欄に見せる写し (インスペクターは書かない: 変更は Edit で返る)
    inspector::State layerInspector_;
    terrain::TerrainFoliage foliageCopy_;  // 選んだ草木の欄に見せる写し
    inspector::State foliageInspector_;
    inspector::State heightInspector_;
    w::Popup growMenu_;
};

}  // namespace

std::unique_ptr<game_production::SceneView> CreateTerrainTab() { return std::make_unique<TerrainTab>(); }

}  // namespace rm::game_x_terrain
