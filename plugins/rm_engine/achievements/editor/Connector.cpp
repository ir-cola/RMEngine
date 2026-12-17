#include "rm_engine/achievements/editor/Connector.h"

#include "base/Utf.h"
#include "core/asset/AssetIndex.h"
#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "platform/Shell.h"
#include "rm_engine/achievements/editor/AchievementPanel.h"
#include "rm_engine/achievements/runtime/Achievements.h"
#include "rm_engine/achievements/runtime/NoticeDraw.h"
#include "rm_engine/game_production/editor/GameExport.h"
#include "rm_engine/game_production/editor/SceneView.h"

#include <format>
#include <optional>

namespace rm::achievements {

namespace {

using editor::TrKey;

std::string Fresh() { return WriteAchievementList(SampleAchievementList()); }

bool IsList(const game_production::ExportAsset& a) { return asset::Extension(PathToUtf8(a.file.filename())) == kListExtension; }

// 一覧のファイルは焼かない (ゲームはファイルのまま読む)。一覧があれば、このプラグインをゲームに入れる。書き出す前に一覧の問題と
// スクリプトが使う一覧に無い ID を調べ、あれば書き出しを止める (ここで Failed を返すと書き出しは止まる)。
game_production::BakeResult Bake(const game_production::ExportAsset& a, game_production::ExportBaked&, std::string* error) {
    if (!IsList(a)) return game_production::BakeResult::NotMine;
    std::string why;
    const auto bytes = platform::ReadFileBytes(a.file, &why);
    const auto list = bytes ? ReadAchievementList(*bytes, &why) : std::nullopt;
    if (!list) {
        if (error) *error = std::format("実績の一覧 ({}) を読めません: {}", a.rel, why);
        return game_production::BakeResult::Failed;
    }
    const std::vector<std::string> problems = ExportProblems(*list, a.documents ? *a.documents : std::vector<std::string>{});
    if (!problems.empty()) {
        std::string all;
        for (const std::string& p : problems) all += (all.empty() ? "" : " / ") + p;
        if (error) *error = all;
        return game_production::BakeResult::Failed;
    }
    return game_production::BakeResult::NotMine;  // (ファイルのまま入れる)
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
    // エディターの Play のゲームビューにも知らせの札を描く (書き出したゲームと同じ描き手)。
    registry.Contribute(game_production::kScreenDrawPoint, NoticeDrawPart());
}

}  // namespace rm::achievements
