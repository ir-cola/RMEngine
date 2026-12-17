#pragma once
// 部品「タイムラインを流す」(docs/TIMELINE.md 2): どのタイムラインを・いつ流すか・終わったらどうするか・役をシーンのどの物に結ぶか。
// 純粋なデータ: インスペクター・保存・Undo はリフレクションから。流すのはシステム「タイムライン」(TimelineWorld)。

#include "base/Ref.h"
#include "core/reflect/Reflect.h"

#include <string>
#include <vector>

namespace rm::timeline {

RM_ENUM(Label="終わったら")
enum class AfterEnd {
    RM_ITEM(Label="最後のまま") Hold,       // 動かした物は最後の値のまま
    RM_ITEM(Label="流す前に戻す") Restore,  // 動かした物を、流し始めた時の値と有効に戻す
    RM_ITEM(Label="繰り返す") Loop,         // 始めに戻ってもう一度 (TimelineDone は届かない)
};

RM_STRUCT(Label="割り当て")
struct TimelineBinding {
    RM_PROPERTY(Edit, Label="役", Tooltip="タイムラインのトラックの「役」") std::string role;
    RM_PROPERTY(Edit, Label="物", Tooltip="その役をするシーンの物 (空: 役と同じ名前の物)") EntityRef target;
};

RM_STRUCT(Label="タイムラインを流す")
struct Director {
    RM_PROPERTY(Edit, Label="タイムライン", Tooltip="流すタイムライン (.rmtimeline)。タブ「タイムライン」で編集します", AssetKind=".rmtimeline")
    AssetRef timeline;
    RM_PROPERTY(Edit, Label="Play で始める", Tooltip="切ると、スクリプトの rm::Timeline::Play(物) で始めます") bool playOnStart = true;
    RM_PROPERTY(Edit, Label="終わったら", Tooltip="最後のまま / 流す前に戻す (動かした物の値と有効) / 繰り返す") AfterEnd afterEnd = AfterEnd::Hold;
    RM_PROPERTY(Edit, Label="割り当て", Tooltip="トラックの「役」をシーンの物に結びます。ここに無い役は、同じ名前の物を探します")
    std::vector<TimelineBinding> bindings;
};

// 役の割り当て (無い・空: 0)。
inline uint64_t BoundEntity(const Director& d, const std::string& role) {
    for (const TimelineBinding& b : d.bindings) {
        if (b.role == role) return b.target.id;
    }
    return 0;
}

}  // namespace rm::timeline
