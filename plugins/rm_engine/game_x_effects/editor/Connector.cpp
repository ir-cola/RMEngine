#include "rm_engine/game_x_effects/editor/Connector.h"

#include "editor/assets/AssetFileType.h"
#include "editor/help/HelpPage.h"
#include "editor/lang/Lang.h"
#include "rm_engine/effects/runtime/Effect.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_x_effects/editor/EffectTab.h"
#include "rm_engine/game_x_effects/runtime/EffectSource.h"

namespace rm::game_x_effects {

namespace {

// 作成 ▸ エフェクト: 光の板と広がる輪 (材料の名前は画面の言語で)。
std::string Fresh() {
    effects::Effect e = effects::NewEffect();
    for (effects::EffectItem& item : e.items) item.name = editor::TrU8(item.name);
    return effects::WriteEffect(e);
}

// 追加 ▸ エフェクト ▸ エフェクト: 部品「エフェクト」を持つ物を置く (ファイルはタブ「エフェクト」で作る)。
void FillEffect(game_production::Scene& scene, int entity) { game_production::AddComponentTo<EffectSource>(scene, entity); }

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    static const editor::AssetFileType kFile{
        .extension = effects::kEffectExtension,
        .kind = effects::kEffectKind,
        .type = &reflect::TypeOf<effects::EffectFile>,
        .label = editor::TrKey(L"エフェクト"),
        .newName = editor::TrKey(L"新しいエフェクト"),
        .folder = "Effects",
        .note = editor::TrKey(L"材料はタブ「エフェクト」で並べます。物に部品「エフェクト」を付けて出します"),
        .fresh = &Fresh,
    };
    registry.Contribute(editor::kAssetFileTypePoint, kFile);
    // タブ「エフェクト」: パーティクルの隣。
    static const game_production::ViewPanelInfo kTab{
        .id = "effects",
        .title = editor::TrKey(L"エフェクト"),
        .create = &CreateEffectTab,
        .help = editor::HelpPage("rm_engine/game_x_effects"),
    };
    registry.Contribute(game_production::kViewPanelPoint, kTab);
    static const game_production::CreateItemInfo kItem{.label = editor::TrKey(L"エフェクト"), .folder = editor::TrKey(L"エフェクト"), .fill = &FillEffect};
    registry.Contribute(game_production::kCreateItemPoint, kItem);
    // 階層の絵と 3D シーンビューの印: きらめき (パーティクルと同じ)。
    static const game_production::ComponentLook kLook{.type = &reflect::TypeOf<EffectSource>, .icon = "effect"};
    registry.Contribute(game_production::kComponentLookPoint, kLook);
}

}  // namespace rm::game_x_effects
