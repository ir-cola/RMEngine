#include "rm_engine/achievements/editor/Connector.h"

#include "base/Utf.h"
#include "core/asset/AssetIndex.h"
#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "rm_engine/achievements/editor/AchievementPanel.h"
#include "rm_engine/achievements/runtime/Achievements.h"
#include "rm_engine/game_production/editor/GameExport.h"
#include "rm_engine/game_production/editor/SceneView.h"

namespace rm::achievements {

namespace {

using editor::TrKey;

std::string Fresh() { return WriteAchievementList(SampleAchievementList()); }

bool IsList(const game_production::ExportAsset& a) { return asset::Extension(PathToUtf8(a.file.filename())) == kListExtension; }

// 一覧のファイルは焼かない (ゲームはファイルのまま読む)。一覧があれば、このプラグインをゲームに入れる。
game_production::BakeResult Bake(const game_production::ExportAsset&, game_production::ExportBaked&, std::string*) {
    return game_production::BakeResult::NotMine;
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    static const editor::AssetFileType kFile{
        .extension = kListExtension,
        .kind = kListKind,
        .type = &reflect::TypeOf<AchievementList>,
        .label = TrKey(L"実績の一覧"),
        .newName = TrKey(L"実績"),
        .note = TrKey(L"ゲームが使うのは、ゲームの設定の「実績の一覧」で選んだ 1 つです。スクリプトは rm::Achievements::Unlock(\"ID\") で取ります"),
        .fresh = &Fresh,
    };
    registry.Contribute(editor::kAssetFileTypePoint, kFile);
    static const game_production::ExportBaker kBaker{&Bake, &IsList};
    registry.Contribute(game_production::kExportBakePoint, kBaker);
    static const game_production::ViewPanelInfo kPanel{"achievements", TrKey(L"実績"), &CreateAchievementPanel};
    registry.Contribute(game_production::kViewPanelPoint, kPanel);
}

}  // namespace rm::achievements
