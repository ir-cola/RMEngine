#pragma once
// ゲーム制作 × 2D アニメーション - 部品「スプライトのアニメーター」(docs/ANIMATION.md 7-4)。3D の「アニメーター」と同じ
// 状態とルール (.rmanim) で、2D のコマのクリップ (.rmframes: space2d/runtime/FrameClip.h) を流す。ゲームが動いている間、
// システム「スプライトのアニメーター」が同じエンティティのスプライトの画像・切り方・コマを書く。

#include "base/Ref.h"
#include "core/reflect/Reflect.h"

#include <memory>
#include <string>

namespace rm::game_x_animation2d {

struct SpriteAnimatorRun;

RM_STRUCT(Label="スプライトのアニメーター")
struct SpriteAnimator {
    RM_PROPERTY(Edit, Label="状態とルール", Tooltip="状態とルールのファイル (.rmanim。3D のアニメーターと同じもの)。入れると、ゲームの間はルールが状態を決め、その状態のクリップ・ループ・速さで流します", AssetKind=".rmanim")
    AssetRef rules;
    RM_PROPERTY(Edit, Label="コマのクリップ集", Tooltip="画像とコマのクリップを持つファイル (.rmframes。アセットのパネルの右クリック →「作成」→「コマのクリップ集」)", AssetKind=".rmframes")
    AssetRef clips;
    RM_PROPERTY(Edit, Label="クリップ", Tooltip="流すクリップ (コマのクリップ集の中の名前)。空なら最初のクリップ")
    std::string clip;
    RM_PROPERTY(Edit, Label="ループ", Tooltip="外すと、最後のコマで止まります (クリップの「繰り返す」も入っているときだけ繰り返します)") bool loop = true;
    RM_PROPERTY(Edit, Label="速さ", Tooltip="再生の速さの倍率 (2 で倍の速さ。負の数で逆に流れます)", Min=-10, Max=10, Step=0.05) float speed = 1;
    RM_PROPERTY(Edit, Label="始めから流す", Tooltip="外すと、ゲームでは最初のコマで止まったままです") bool playOnStart = true;
    // ゲームが動いている間の再生 (システムが作る。Play するコピーだけが持つ)。
    RM_TRANSIENT() std::shared_ptr<SpriteAnimatorRun> run;
};

}  // namespace rm::game_x_animation2d
