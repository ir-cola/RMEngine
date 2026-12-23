#pragma once
// タブ「タイムライン」(docs/TIMELINE.md。最初は下の段): 選んだ部品「タイムラインを流す」のタイムライン (.rmtimeline) を、横に時間・縦にトラックで
// 並べて編集する。編集はファイルの中身を変える Undo の 1 件 (AssetContentCommand)。選んだトラック・キー・帯・イベントの値は右の欄で直す。
//
//   時刻のつまみ・▶        試し見: シーンビューにその時刻の姿を出す (ゲーム制作の試し見 = Undo に積まない・保存しない一時の書き換え)
//   ◆ キー                 今の時刻に、トラックの物の今の値をキーにする
//   ● 記録                 入れている間、試し見の物をギズモ・インスペクターで動かすと、物は動かさずに今の時刻のキーにする

#include "rm_engine/game_production/editor/SceneView.h"

#include <memory>

namespace rm::timeline {

std::unique_ptr<game_production::SceneView> CreateTimelineTab();

}  // namespace rm::timeline
