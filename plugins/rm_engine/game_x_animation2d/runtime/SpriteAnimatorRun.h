#pragma once
// ゲーム制作 × 2D アニメーション - ゲームが動いている間の 1 つのスプライトのアニメーター (docs/ANIMATION.md 7-4)。
// 状態とルールは 3D と同じ animation::RulesRun。2D の決まり:
//   - 時刻は「今のコマの位置 / コマの数」(t)、ended は 1 回のクリップを最後のコマまで見せ終えた (ループは 1 周)
//   - フェードは使わない (すぐ切り替える)
//   - 混ぜる状態 (1D / 2D) は、重みが一番大きいクリップを選ぶ。切り替えるとき割合 (t) を引き継ぐ (歩きの足がそろう)
//   - レイヤーは使わない (体だけ)
// 純粋 (描画もファイルもシーンもない)。tests/TestGameAnimation2d.cpp でテストする。

#include "rm_engine/animation/runtime/RulesRun.h"
#include "rm_engine/game_x_animation2d/runtime/SpriteAnimator.h"
#include "rm_engine/space2d/runtime/FrameClip.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_x_animation2d {

struct SpriteAnimatorRun : animation::RulesRun {
    int owner = 0;  // このアニメーターのエンティティ (部品が写されたら、写した先は新しく作る)
    std::string setId;  // 読んだ .rmframes のアセット id
    bool setFailed = false;
    std::shared_ptr<const space2d::FrameClipSet> set;
    bool started = false;      // 最初のクリップを流した
    std::string playing;       // 今流しているクリップの欄の値 (SpriteAnimator::clip。変わったら流し直す)
    bool asked = false;        // スクリプトが流すことを頼んだ (始めから流す が外れていても流す)
    bool paused = false;       // スクリプトの Pause、または 始めから流す が外れている
    int clip = -1;             // 今のクリップ (set->clips の番号。-1: 無い)
    double time = 0;           // 今のクリップの中の時刻 (秒。回していない積み上げ)
    bool fresh = false;        // 流し始めた: 次の StepSprite で始めのコマのイベントも
    std::string missing;       // 見つからないと知らせたクリップの名前 (システムが知らせる)
    bool toldNoSprite = false, toldBoth = false, toldPlaying = false;
};

// 部品のゲームの間の再生 (無い・別のエンティティから写されたものなら新しく作る)。
SpriteAnimatorRun& RunOf(SpriteAnimator& a, int entity);
// 読んだクリップ集をつなぐ (流していたものは止まり、次の StepSprite で欄のクリップを始めから)。
void BindSet(SpriteAnimatorRun& run, std::shared_ptr<const space2d::FrameClipSet> set);
// 状態とルールをつなぐ (1 つ目の状態に入る。null: 外す)。
void BindSpriteRules(SpriteAnimatorRun& run, SpriteAnimator& a, std::shared_ptr<const animation::CompiledController> rules);
// ルールを 1 回 (StepSprite の前に)。混ぜる状態は一番重いクリップを選ぶ。
void StepSpriteRules(SpriteAnimatorRun& run, SpriteAnimator& a, float dt);
// 時刻を dt 秒 x 速さ 進め、着いたコマのイベントを `fired` へ。
void StepSprite(SpriteAnimatorRun& run, const SpriteAnimator& a, float dt, std::vector<const space2d::FrameEvent*>& fired);
// クリップを始めから流す。無いクリップ: false (今のコマのまま)。
bool PlayClip(SpriteAnimatorRun& run, SpriteAnimator& a, std::string_view clip);
// ルールを飛ばして状態へ。無い名前: false。
bool PlayState(SpriteAnimatorRun& run, SpriteAnimator& a, std::string_view state);

// 今のクリップ (無い: null)。
const space2d::FrameClip* CurrentClip(const SpriteAnimatorRun& run);
bool Looping(const SpriteAnimatorRun& run, const SpriteAnimator& a);  // 部品 (状態) とクリップの両方がループ
float Duration(const SpriteAnimatorRun& run);                         // 今のクリップの長さ (秒)
float Time(const SpriteAnimatorRun& run, const SpriteAnimator& a);    // クリップの中の時刻 (秒)
void SetTime(SpriteAnimatorRun& run, float seconds);
bool Ended(const SpriteAnimatorRun& run, const SpriteAnimator& a);
float StateFraction(const SpriteAnimatorRun& run, const SpriteAnimator& a);
// 今見せるセルの番号 (-1: クリップが無い - スプライトのコマはそのまま)。
int CurrentCell(const SpriteAnimatorRun& run, const SpriteAnimator& a);

}  // namespace rm::game_x_animation2d
