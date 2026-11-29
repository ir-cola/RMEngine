#include "rm_engine/game_x_animation2d/editor/Connector.h"

#include "base/Utf.h"
#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_animation2d/editor/FrameClipsPanel.h"
#include "rm_engine/game_x_animation2d/runtime/SpriteAnimator.h"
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
    static const game_production::ComponentLook kLook{.type = &reflect::TypeOf<SpriteAnimator>, .icon = "image", .choices = &Choices};
    registry.Contribute(game_production::kComponentLookPoint, kLook);
}

}  // namespace rm::game_x_animation2d
