#include "rm_engine/game_x_animation2d/editor/Connector.h"

#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "editor/help/HelpPage.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_animation2d/editor/FrameClipsPanel.h"
#include "rm_engine/game_x_animation2d/runtime/SpriteAnimator.h"
#include "rm_engine/game_x_animation2d/runtime/SpriteAnimatorRun.h"
#include "rm_engine/game_x_animation_tab/editor/TabProvider.h"
#include "rm_engine/space2d/runtime/FrameClip.h"

namespace rm::game_x_animation2d {

namespace {

using editor::Tr;
using editor::TrF;

std::optional<space2d::FrameClipSet> ReadSet(editor::SoftwareHost& host, const AssetRef& ref) {
    if (ref.Empty()) return std::nullopt;
    const auto bytes = host.AssetContent(ref);
    return bytes ? space2d::ReadFrameClips(*bytes) : std::nullopt;
}

std::optional<std::vector<editor::inspector::Choice>> Choices(editor::SoftwareHost& host, const game_production::Scene& scene, int entity,
                                                              const reflect::FieldPath& path) {
    const reflect::TypeDesc& type = reflect::TypeOf<SpriteAnimator>();
    if (path.size() != 1 || path[0] >= type.fields.size() || std::string_view(type.fields[path[0]].name) != "clip") return std::nullopt;
    const game_production::SceneEntity* e = scene.Find(entity);
    const game_production::Component* c = e ? e->FindComponent(type.name) : nullptr;
    if (!c || !c->Known()) return std::nullopt;
    const auto set = ReadSet(host, static_cast<const SpriteAnimator*>(c->value.Get())->clips);
    if (!set) return std::nullopt;  // (クリップ集が無い: ふつうの文字の欄)
    std::vector<editor::inspector::Choice> out;
    out.push_back({"", Tr(L"(最初のクリップ)")});
    for (const space2d::FrameClip& clip : set->clips) {
        out.push_back({clip.name, TrF(L"{} ({:.2f} 秒)", Utf8ToWide(clip.name), space2d::ClipSeconds(clip, space2d::CellCount(*set)))});
    }
    return out;
}

// --- アニメーション タブの口 (TabProvider.h): 選んだスプライトのアニメーター。レイヤー・フェード・プレビューは無い。---
const SpriteAnimator* AnimatorOn(const game_production::Scene& scene, int entity) {
    const game_production::SceneEntity* e = scene.Find(entity);
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<SpriteAnimator>().name) : nullptr;
    return c && c->Known() ? static_cast<const SpriteAnimator*>(c->value.Get()) : nullptr;
}
std::optional<game_x_animation_tab::TabTarget> Find(const game_production::SceneViewHost& host) {
    for (const int id : host.selection) {
        if (const SpriteAnimator* a = AnimatorOn(host.scene, id)) {
            return game_x_animation_tab::TabTarget{id, host.scene.Find(id)->data.name, a->rules, a->run.get()};
        }
    }
    return std::nullopt;
}
float Fraction(const game_production::SceneViewHost& host, int entity, const animation::RulesRun& run) {
    const SpriteAnimator* a = AnimatorOn(host.scene, entity);
    return a ? StateFraction(static_cast<const SpriteAnimatorRun&>(run), *a) : 0.f;
}
std::vector<std::string> Clips(game_production::SceneViewHost& host, int entity) {
    const SpriteAnimator* a = AnimatorOn(host.scene, entity);
    return a ? FrameClipNames(host.host, a->clips) : std::vector<std::string>();
}
void SetRules(game_production::SceneViewHost& host, int entity, const AssetRef& ref) {
    const reflect::TypeDesc& type = reflect::TypeOf<SpriteAnimator>();
    for (size_t i = 0; i < type.fields.size(); ++i) {
        if (std::string_view(type.fields[i].name) != "rules") continue;
        host.host.History().Push(std::make_unique<reflect::SetFieldCommand>(type, reflect::FieldPath{i}, json::Value(std::string()), json::Value(ref.guid),
                                                                           host.component(entity, type.name), "状態とルールを作る", 0),
                                 false);
    }
}

}  // namespace

std::vector<std::string> FrameClipNames(editor::SoftwareHost& host, const AssetRef& ref) {
    std::vector<std::string> out;
    if (const auto set = ReadSet(host, ref)) {
        for (const space2d::FrameClip& clip : set->clips) out.push_back(clip.name);
    }
    return out;
}

void RegisterEditor(editor::PluginRegistry& registry) {
    using editor::TrKey;
    // コマのクリップ集 (.rmframes): 画像を格子に切って、クリップ (コマの並び) を作る。
    static const editor::AssetFileType kFrames{
        .extension = space2d::kFrameClipsExtension,
        .kind = space2d::kFrameClipsKind,
        .type = &reflect::TypeOf<space2d::FrameClipSet>,
        .label = TrKey(L"コマのクリップ集"),
        .newName = TrKey(L"新しいコマのクリップ集"),
        .folder = "Animations",
        .note = TrKey(L"部品「スプライトのアニメーター」の「コマのクリップ集」に入れます"),
        .open = &OpenFrameClips,
    };
    registry.Contribute(editor::kAssetFileTypePoint, kFrames);
    static const game_production::ComponentLook kLook{.type = &reflect::TypeOf<SpriteAnimator>, .icon = "image", .choices = &Choices,
                                                       .help = editor::HelpPage("rm_engine/game_x_animation2d/sprite_animator")};
    registry.Contribute(game_production::kComponentLookPoint, kLook);
    static const game_x_animation_tab::TabProvider kTab{&Find, &Fraction, &Clips, &SetRules, nullptr, nullptr, nullptr, false};
    registry.Contribute(game_x_animation_tab::kTabProviderPoint, kTab);
}

}  // namespace rm::game_x_animation2d
