#pragma once
// ゲーム制作 × パーティクル - パーティクル タブ (ゲームのソフトのパネル。シーンとゲームの隣:
// ゲーム制作 の ViewPanelInfo)。選んだエンティティの パーティクル のエフェクトを作る:
//
//   ┌ fire.rmparticle                         [＋ エミッター] ┐
//   │  プレビュー: 床の上で動くエフェクト (ドラッグで回す)  │
//   ├ エミッター「火」 ─────────────┬ 選んだモジュールの値 ───────┤
//   │   ☑ 形: 円すい      ↑ ↓ ×       │  広がる角度 (度)   [ 25 ]    │
//   │   ☑ はじめの値      ↑ ↓ ×       │  出る所の半径      [ 0.1 ]   │
//   │   ＋ モジュール                 │                              │
//
// エミッター自身の設定 (rate、burst ...) は、その行を選ぶとインスペクターに出る (その RM_STRUCT から:
// 憲法 1)。編集はどれも、エフェクトのファイルへの Undo の 1 件 (前と後の中身: SoftwareHost::
// SetAssetContent - シーンビューと Play はすぐそれを映す。編集が終わったときファイルに書く。
// インスペクターの取り込みの設定と同じ)。

#include "platform/Gfx.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/particles/runtime/ParticlePlayer.h"
#include "ui/Context.h"

#include <memory>
#include <string_view>

namespace rm::game_x_particles {

std::unique_ptr<game_production::SceneView> CreateParticleTab();

// 口: 選んだエンティティに合う、タブの中のプレビューの絵 (2D の物: つなぎ パーティクル × 2D が差し出す)。
// 合うものが無ければ、3D の床の上 (Preview3D)。エフェクトを進めるのはタブ (床から 1 上に置き、高さ 0 の床に当たる):
// プレビューは描くだけ。
//
//   static const game_x_particles::ParticlePreviewInfo kPreview{&Fits, &Create};
//   registry.Contribute(game_x_particles::kParticlePreviewPoint, kPreview);
inline constexpr char kParticlePreviewPoint[] = "rm_engine.game_x_particles.preview";

class ParticlePreview {
public:
    virtual ~ParticlePreview() = default;
    // `player` を `r` に描く (その上のマウスも扱う: `id` でドラッグを区別する)。描けないときは false。
    virtual bool Draw(ui::Context& c, const ui::Rect& r, platform::Gfx& gfx, std::string_view id, particles::EffectPlayer& player,
                      const particles::EffectPlayer::ImageLookup& images) = 0;
};

struct ParticlePreviewInfo {
    bool (*fits)(const game_production::SceneEntity& entity) = nullptr;  // このプレビューで見せる物か
    std::unique_ptr<ParticlePreview> (*create)() = nullptr;
};

}  // namespace rm::game_x_particles
