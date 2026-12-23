#pragma once
// パネル「実績」(docs/ACHIEVEMENTS.md): ゲームの設定の「実績の一覧」のファイルの実績を上から並べて書く。知らせの設定も。
// 編集はファイルの中身を変える Undo の 1 件 (AssetContentCommand)。一覧が無ければ Assets/Achievements.rmachievements を作り、
// ゲームの設定に入れる (Undo の 1 件)。エディターの Play の記録 (Library/Saves/achievements.json) の今の状態と「取り消す」も出す
// (記録は遊んだ結果なので Undo に積まない)。

#include "rm_engine/game_production/editor/SceneView.h"

#include <memory>

namespace rm::achievements {

std::unique_ptr<game_production::SceneView> CreateAchievementPanel();

}  // namespace rm::achievements
