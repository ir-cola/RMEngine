#include "rm_engine/game_production/editor/EntityOutline.h"

#include "base/Utf.h"
#include "editor/assets/AssetViews.h"
#include "editor/lang/Lang.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Prefab.h"
#include "rm_engine/game_production/runtime/SceneFile.h"

#include <format>
#include <unordered_map>

namespace rm::game_production {

namespace {

std::unique_ptr<editor::AssetViewPart> OpenEntities(const editor::AssetViewRequest& request) {
    // 表示の名前は、ここ (UI の糸) で集めておく: 読むのは別の糸。
    std::unordered_map<std::string, std::wstring> labels;
    if (request.registry) {
        for (const auto& info : request.registry->Contributions<ComponentInfo>(kComponentPoint)) {
            const reflect::TypeDesc& type = info.item->type();
            labels.emplace(type.name, Utf8ToWide(editor::TrU8(type.label ? type.label : type.name)));
        }
    }
    return editor::MakeOutlineView(
        request, [labels = std::move(labels)](const editor::AssetViewRequest& r, std::string* error) -> std::shared_ptr<std::vector<editor::OutlineRow>> {
            const auto bytes = editor::ReadViewBytes(r, 512u << 20, nullptr, error);
            if (!bytes) return nullptr;
            json::ParseError bad;
            const auto doc = json::Parse(*bytes, &bad);
            if (!doc) {
                if (error) *error = std::format("JSON として読めません ({} 行目: {})", bad.line, bad.message);
                return nullptr;
            }
            const auto labelOf = [&](std::string_view type) {
                const auto it = labels.find(std::string(type));
                if (it != labels.end()) return it->second;
                const size_t colon = type.rfind(':');  // (スクリプトの型・無いプラグインの型: 名前だけ)
                return Utf8ToWide(colon == std::string_view::npos ? type : type.substr(colon + 1));
            };
            const auto nameOf = [&](std::string_view guid) { return r.find ? r.find(guid).stem().wstring() : std::wstring(); };
            auto rows = std::make_shared<std::vector<editor::OutlineRow>>(EntityOutline(*doc, labelOf, nameOf));
            if (rows->empty()) rows->push_back({0, editor::Tr(L"空です (エンティティがありません)"), L"", false});
            return rows;
        });
}

}  // namespace

void RegisterEntityOutline(editor::PluginRegistry& registry) {
    static const editor::AssetViewer kScene{.kind = asset::Kind::Other, .extensions = kSceneExtension, .open = &OpenEntities};
    static const editor::AssetViewer kPrefab{.kind = asset::Kind::Other, .extensions = kPrefabExtension, .open = &OpenEntities};
    registry.Contribute(editor::kAssetViewPoint, kScene);
    registry.Contribute(editor::kAssetViewPoint, kPrefab);
}

}  // namespace rm::game_production
