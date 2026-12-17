// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// STG のテンプレートのスクリプトが一緒に使う小さな道具 (エンジンを呼ぶもの。純粋な計算は RMStg.h)。
#pragma once

#include "RM.h"
#include "RM2D.h"
#include "RMStg.h"

namespace rm::stg {

// 今のゲームのカメラ (2D) に映る範囲。カメラが無ければ false (min / max は変えない)。
inline bool CameraBox(rm::Vec2& min, rm::Vec2& max) {
    const rm::Entity camera = rm::Game::Camera();
    const rm::Camera2D view(camera);
    if (!view.Valid()) return false;
    const rm::Vec2 center = rm::Transform2D(camera).WorldPosition();
    const rm::Vec2 half = view.HalfExtent();
    min = center - half;
    max = center + half;
    return true;
}

// at の所に Prefab を出す (欄が空なら何もしない)。
inline rm::Entity SpawnAt(const rm::PrefabRef& prefab, rm::Vec2 at) {
    const rm::Entity e = rm::Spawn(prefab);
    if (e.Valid()) rm::Transform2D(e).SetWorldPosition(at);
    return e;
}

}  // namespace rm::stg
