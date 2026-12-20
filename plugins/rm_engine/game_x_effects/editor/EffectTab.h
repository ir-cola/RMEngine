#pragma once
// ゲーム制作 × エフェクト - タブ「エフェクト」(パーティクルの隣。docs/EFFECTS.md 2-7)。選んだ物の部品「エフェクト」の .rmeffect を作る:
//
//   ┌ explosion.rmeffect   ▶ ■  0.42 / 1.20 秒  ☐ くり返す         [＋ 材料] ┐
//   │  プレビュー: 床の上で再生するエフェクト (ドラッグで回す)                    │
//   ├ ☑ 板「閃光」  ↑ ↓ × │ 0    0.5    1.0                                  │
//   │ ☑ 板「火の玉」 ↑ ↓ × │ ▬▬▬▬▬▬▬▬                                       │
//   │ ☑ 輪「衝撃波」 ↑ ↓ × │     ▬▬▬▬▬▬▬▬▬▬                                 │
//
// 帯をドラッグで動かす・端で長さを変える。目盛りを押す・ドラッグでその時刻を見る。材料を選ぶとインスペクターに
// その欄 (EffectItem の RM_STRUCT から: 憲法 1)。編集はどれもファイルへの Undo の 1 件 (AssetContentCommand)。

#include "rm_engine/game_production/editor/SceneView.h"

#include <memory>

namespace rm::game_x_effects {

std::unique_ptr<game_production::SceneView> CreateEffectTab();

}  // namespace rm::game_x_effects
