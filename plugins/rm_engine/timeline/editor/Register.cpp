#include "rm_engine/timeline/editor/Register.h"

#include "editor/assets/AssetFileType.h"
#include "editor/help/HelpPage.h"
#include "editor/lang/Lang.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/timeline/editor/TimelineTab.h"
#include "rm_engine/timeline/runtime/Timeline.h"

namespace rm::timeline {

namespace {

std::string Fresh() { return WriteTimeline(FreshTimeline()); }

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    static const editor::AssetFileType kFile{
        .extension = kTimelineExtension,
        .kind = kTimelineKind,
        .type = &reflect::TypeOf<TimelineFile>,
        .label = editor::TrKey(L"タイムライン"),
        .newName = editor::TrKey(L"新しいタイムライン"),
        .folder = "Timelines",
        .note = editor::TrKey(L"トラックとキーはタブ「タイムライン」で編集します。物に部品「タイムラインを流す」を付けて流します"),
        .fresh = &Fresh,
    };
    registry.Contribute(editor::kAssetFileTypePoint, kFile);
    // タブ「タイムライン」: 最初は下の段 (シーンビューを見ながら使う)。裏に回ると試し見をやめる (Background)。
    static const game_production::ViewPanelInfo kTab{
        .id = "timeline",
        .title = editor::TrKey(L"タイムライン"),
        .create = &CreateTimelineTab,
        .background = true,
        .help = editor::HelpPage("rm_engine/timeline"),
        .bottom = true,
    };
    registry.Contribute(game_production::kViewPanelPoint, kTab);
}

}  // namespace rm::timeline
