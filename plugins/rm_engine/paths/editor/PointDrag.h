#pragma once
// シーンビューで道の点を動かす 1 回のドラッグ (docs/PATH.md 6 章)。押してから離すまでで Undo の 1 件 (憲法 7)。
// 空間を知らない: 道 × 3D・道 × 2D の道具が、マウスから道の物から見た位置を出して Move に渡す。
//
//   Begin(host, 道の物, 点)          押した (点を足すときは insert: 同じ 1 件に入る)
//   Move(host, 道の物から見た位置)    ドラッグの途中 (すぐ部品に入れる。履歴が動いたらやめる)
//   Commit / Cancel                   離した (Undo に積む) / Esc・道具が使えなくなった (元に戻す。何も積まない)

#include "base/Json.h"
#include "core/reflect/FieldCommand.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/paths/runtime/PathComponents.h"

#include <cstdint>
#include <functional>
#include <optional>

namespace rm::path {

class PointDrag {
public:
    // `insert`: その番号にこの点を足してから、それを動かす。false: 道が無い (始めない)。
    bool Begin(game_production::SceneViewHost& host, int pathEntity, int point, std::optional<std::pair<int, PathPoint>> insert = std::nullopt);
    bool Active() const { return active_; }
    int Entity() const { return active_ ? entity_ : 0; }
    int Point() const { return active_ ? point_ : -1; }
    // 点を道の物から見た `local` へ。false: 続けられない (道が消えた・ドラッグ中に Undo / Redo があった: やめた)。
    bool Move(game_production::SceneViewHost& host, const Vec3& local);
    void Commit(game_production::SceneViewHost& host);
    void Cancel();

private:
    Path* Target() const;
    json::Value Points() const;
    void End();

    bool active_ = false;
    int entity_ = 0;
    int point_ = -1;
    bool inserted_ = false;
    std::function<reflect::EditTarget()> resolve_;
    json::Value before_, last_;
    uint64_t changes_ = 0;  // 始めたときの履歴 (UndoHistory::Changes)
};

}  // namespace rm::path
