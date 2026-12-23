// インスペクターの部品「関節」それぞれの下の段 (docs/PHYSICS_JOINTS.md 4 章): 「今の位置から決める」。
// 値は JointEdit.h の JointFromCurrentPlace。変える欄 (つなぐ点・相手の点・ばねの長さ) をまとめて Undo の 1 件にする。

#include "rm_engine/physics/editor/JointTools.h"

#include "base/Log.h"
#include "core/UndoHistory.h"
#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "editor/lang/Lang.h"
#include "editor/help/HelpPage.h"
#include "editor/plugin/Software.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/physics/editor/JointEdit.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace rm::physics {

namespace {

namespace theme = editor::theme;
namespace w = editor::w;
using editor::Tr;
using game_production::ComponentPanelHost;
using game_production::Scene;

constexpr float kRowH = 28.f;

std::wstring PanelNote() {
    return Tr(L"つなぐ点を 2 つの物の真ん中に置きます (相手が空: この物の所に)。ばねは、長さを今の 2 つの端の距離にします。点はシーンビューでもドラッグで動かせます");
}

float PanelHeight(ui::Context& c, float width) { return kRowH + 6 + std::ceil(c.P().TextHeight(PanelNote(), 11, width)) + 4; }

std::optional<size_t> FieldIndex(std::string_view name) {
    const auto fields = reflect::TypeOf<Joint>().fields;
    for (size_t i = 0; i < fields.size(); ++i) {
        if (fields[i].name == name) return i;
    }
    return std::nullopt;
}

// 部品「関節」の `nth` 番目を今の位置から決める (Undo の 1 件)。
void FromCurrentPlace(const ComponentPanelHost& h, int entity, size_t nth) {
    Scene* scene = h.scene;
    const Joint* joint = JointOn(*scene, entity, static_cast<int>(nth));
    const std::optional<EntityPlace> self = PlaceOfEntity(*scene, entity);
    if (!joint || !self) return;
    std::optional<JointFrame> other;
    if (const int o = JointOtherId(*joint); o != 0 && o != entity) {
        if (const std::optional<EntityPlace> op = PlaceOfEntity(*scene, o)) other = JointFrameOf(*op);
    }
    const std::optional<JointPlacement> placed = JointFromCurrentPlace(*joint, JointFrameOf(*self), other);
    if (!placed) {
        log::Warn("関節の点を決められませんでした (物の大きさが 0 の軸があります)");
        return;
    }
    Joint after = *joint;
    after.anchor = placed->anchor;
    after.otherAnchor = placed->otherAnchor;
    after.length = placed->length;
    auto resolve = [scene, entity, nth]() -> reflect::EditTarget {
        game_production::SceneEntity* e = scene->Find(entity);
        game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Joint>().name, nth) : nullptr;
        return c && c->Known() ? reflect::EditTarget{c->value.Get(), &c->unknowns} : reflect::EditTarget{};
    };
    const reflect::EditTarget now = resolve();
    if (!now.object) return;
    auto group = std::make_unique<CommandGroup>("関節を今の位置から決める");
    for (const char* name : {"anchor", "otherAnchor", "length"}) {
        const auto index = FieldIndex(name);
        if (!index) continue;
        const reflect::FieldDesc& field = reflect::TypeOf<Joint>().fields[*index];
        json::Value before = reflect::SaveField(field, now.object, now.unknowns);
        json::Value value = reflect::SaveField(field, &after, nullptr);
        if (before == value) continue;
        group->Add(std::make_unique<reflect::SetFieldCommand>(reflect::TypeOf<Joint>(), reflect::FieldPath{*index}, std::move(before),
                                                              std::move(value), resolve, "関節を今の位置から決める"));
    }
    if (group->Empty()) return;
    h.host->History().Push(std::move(group), false);
    h.host->Redraw();
}

void DrawPanel(ui::Context& c, const ui::Rect& r, const ComponentPanelHost& h, int entity) {
    if (!h.host || !h.scene) return;
    const std::wstring label = Tr(L"今の位置から決める");
    const float bw = std::min(r.w, w::ButtonWidth(c, label));
    const bool ok = JointOn(*h.scene, entity, static_cast<int>(h.nth)) && PlaceOfEntity(*h.scene, entity);
    const std::string id = "joint_panel.from_here." + std::to_string(h.nth);
    if (w::Button(c, id, {r.x, r.y, bw, kRowH}, label, w::ButtonKind::Secondary, ok)) FromCurrentPlace(h, entity, h.nth);
    ui::TextStyle note;
    note.size = 11;
    note.color = theme::TextFaint;
    note.wrap = true;
    note.v = ui::VAlign::Top;
    c.P().Text({r.x, r.y + kRowH + 6, r.w, r.h - kRowH - 6}, PanelNote(), note);
}

}  // namespace

void RegisterJointPanel(editor::PluginRegistry& registry) {
    using editor::TrKey;
    static const game_production::ComponentLook kJoint{
        .type = &reflect::TypeOf<Joint>,
        .panelTitle = TrKey(L"関節の点"),
        .panelHeight = &PanelHeight,
        .panel = &DrawPanel,
        .panelEach = true,
        .help = editor::HelpPage("rm_engine/physics/joints"),
    };
    registry.Contribute(game_production::kComponentLookPoint, kJoint);
}

}  // namespace rm::physics
