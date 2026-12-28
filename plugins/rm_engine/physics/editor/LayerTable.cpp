// 「当たる組み合わせ」の表: ゲームの設定の「レイヤー」を縦と横に並べた、チェックの半分の表 (A と B は B と A と同じ)。
// 横は逆の順 (上の行が一番長い三角)、見出しはレイヤーの番号。チェックを外した組が CollisionLayers::apart に入る。

#include "rm_engine/physics/editor/LayerTable.h"

#include "base/Utf.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "rm_engine/game_production/editor/GameSettingLook.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/physics/runtime/CollisionLayers.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

namespace rm::physics {

namespace {

namespace theme = editor::theme;
namespace w = editor::w;
using editor::Tr;
using editor::TrF;
using editor::TrU8;
using game_production::GameSettingDrawHost;
using ui::Rect;

constexpr float kRowH = 22.f, kHeadH = 18.f, kNoteGap = 6.f, kButtonH = 26.f;

struct Row {
    std::string name;  // "": 既定
    int number = 0;
};

// 表の行: 既定と、名前のある当たりに使えるレイヤー (同じ名前は最初の 1 つ)。
std::vector<Row> RowsOf(const std::vector<std::string>& layers) {
    std::vector<Row> rows{{}};
    for (size_t i = 0; i < layers.size(); ++i) {
        const int number = static_cast<int>(i) + 1;
        if (number < kMaxLayers && game_production::LayerNumber(layers, layers[i]) == number) rows.push_back({layers[i], number});
    }
    return rows;
}

// 今の一覧に無い名前の組 (名前を変えた・消した): 効かないが、残っている。
bool Stale(const std::vector<std::string>& layers, const LayerPair& p) {
    return game_production::LayerNumber(layers, p.a) < 0 || game_production::LayerNumber(layers, p.b) < 0;
}

const CollisionLayers& ValueOf(const GameSettingDrawHost& h) { return *static_cast<const CollisionLayers*>(h.value); }

size_t StaleCount(const GameSettingDrawHost& h) {
    const auto& apart = ValueOf(h).apart;
    return static_cast<size_t>(std::count_if(apart.begin(), apart.end(), [&](const LayerPair& p) { return Stale(h.settings->layers, p); }));
}

std::wstring Shown(const Row& row) { return row.name.empty() ? Tr(L"(既定)") : Utf8ToWide(row.name); }

std::wstring NoteOf(size_t rows) {
    if (rows < 2) return Tr(L"上の「レイヤー」に名前を足すと、レイヤーごとに当たる相手をここで選べます (今は全部の物が当たります)");
    return Tr(L"チェックを外した 2 つのレイヤーの物は、物理で当たりません (通り抜けます。トリガーにも入りません)。3D も 2D も同じ表を使います。横の数字は左の番号と同じです");
}

float NoteHeight(ui::Context& c, size_t rows, float width) { return std::ceil(c.P().TextHeight(NoteOf(rows), 11, width)); }

float Height(ui::Context& c, const GameSettingDrawHost& h, float width) {
    const size_t rows = RowsOf(h.settings->layers).size();
    float y = NoteHeight(c, rows, width) + kNoteGap;
    if (rows >= 2) y += kHeadH + kRowH * static_cast<float>(rows);
    if (StaleCount(h) > 0) y += kNoteGap + kButtonH;
    return y + 4;
}

void Draw(ui::Context& c, const Rect& r, const GameSettingDrawHost& h) {
    const std::vector<Row> rows = RowsOf(h.settings->layers);
    const CollisionLayers& value = ValueOf(h);
    ui::TextStyle note;
    note.size = 11;
    note.color = theme::TextFaint;
    note.wrap = true;
    note.v = ui::VAlign::Top;
    const float noteH = NoteHeight(c, rows.size(), r.w);
    c.P().Text({r.x, r.y, r.w, noteH}, NoteOf(rows.size()), note);
    float y = r.y + noteH + kNoteGap;

    if (rows.size() >= 2) {
        const float n = static_cast<float>(rows.size());
        const float nameW = std::clamp(r.w - n * 24.f, 70.f, 160.f);
        const float cell = std::clamp((r.w - nameW) / n, 17.f, 26.f);
        auto columnX = [&](size_t j) { return r.x + nameW + static_cast<float>(rows.size() - 1 - j) * cell; };
        ui::TextStyle head;
        head.size = 10;
        head.color = theme::TextDim;
        head.h = ui::HAlign::Center;
        head.ellipsis = false;
        for (size_t j = 0; j < rows.size(); ++j) c.P().Text({columnX(j), y, 16, kHeadH}, std::to_wstring(rows[j].number), head);
        y += kHeadH;
        ui::TextStyle name;
        name.size = 12;
        name.color = theme::Text;
        ui::TextStyle number = head;
        for (size_t i = 0; i < rows.size(); ++i) {
            c.P().Text({r.x, y, 18, kRowH}, std::to_wstring(rows[i].number), number);
            c.P().Text({r.x + 22, y, nameW - 28, kRowH}, Shown(rows[i]), name);
            for (size_t j = i; j < rows.size(); ++j) {
                const Rect box{columnX(j), y, 16, kRowH};
                bool hits = !LayersApart(value, rows[i].name, rows[j].name);
                if (w::Checkbox(c, std::format("layer_pair.{}.{}", rows[i].number, rows[j].number), box, hits, {})) {
                    h.edit("当たる組み合わせを変える", [a = rows[i].name, b = rows[j].name, hits](void* v) {
                        SetLayersApart(*static_cast<CollisionLayers*>(v), a, b, !hits);
                    });
                }
                if (c.IsHovered(box)) {
                    w::Tooltip(c, hits ? TrF(L"{} と {}: 当たる", Shown(rows[i]), Shown(rows[j])) : TrF(L"{} と {}: 通り抜ける", Shown(rows[i]), Shown(rows[j])));
                }
            }
            y += kRowH;
        }
    }

    if (const size_t stale = StaleCount(h); stale > 0) {
        y += kNoteGap;
        const std::wstring label = TrF(L"一覧に無いレイヤーの組を消す ({} 個)", stale);
        const Rect button{r.x, y, std::min(r.w, w::ButtonWidth(c, label)), kButtonH};
        if (w::Button(c, "layer_pair.stale", button, label, w::ButtonKind::Secondary)) {
            h.edit("一覧に無いレイヤーの組を消す", [layers = h.settings->layers](void* v) {
                std::erase_if(static_cast<CollisionLayers*>(v)->apart, [&](const LayerPair& p) { return Stale(layers, p); });
            });
        }
        if (c.IsHovered(button)) w::Tooltip(c, Tr(L"レイヤーの名前を変えるか消すと、前の名前の組は効かなくなります (名前を戻すとまた効きます)"));
    }
}

}  // namespace

void RegisterLayerTable(editor::PluginRegistry& registry) {
    static const game_production::GameSettingLook kTable{
        .type = &reflect::TypeOf<CollisionLayers>, .tab = game_production::GameSettingTab::Scene, .height = &Height, .draw = &Draw};
    registry.Contribute(game_production::kGameSettingLookPoint, kTable);
}

}  // namespace rm::physics
