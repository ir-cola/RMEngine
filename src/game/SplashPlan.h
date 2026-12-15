#pragma once
// 起動のロゴ (スプラッシュ。設計 docs/NEXT_DESIGN.md 16 章): 書き出したゲームが、窓を出してすぐに見せるロゴの並び。
// UE 風: 背景の真ん中にロゴだけが、ゆっくり浮かび上がり (フェードイン)、少し止まり、ゆっくり消える (フェードアウト)。
// それを 1 枚ずつ (エンジンのロゴ → 作った人のロゴ …)。その間にゲームを読む。
//
// 書き出しが .rmpak の kSplashPath に SplashPlan を JSON で入れる (無い・絵が 1 枚も無い: ロゴを出さない)。
// ここは純粋 (時間の計算だけ)。描くのは game/Splash.h (ゲームと、書き出しの画面の「試しに見る」が同じものを使う)。

#include "base/Math.h"
#include "core/reflect/Reflect.h"
#include "ui/Types.h"

#include <string>
#include <vector>

namespace rm::game {

inline constexpr char kSplashPath[] = "rm/splash.json";        // .rmpak の中の並び
inline constexpr char kEngineLogoPath[] = "rm/engine_logo.png";  // エンジンのロゴ (1 色の絵)
inline constexpr float kSplashSkipAfter = 0.5f;  // 1 枚が出てからこの秒数までは飛ばせない (押しっぱなしで全部飛ばない)
inline constexpr float kSplashSkipFade = 0.25f;  // 飛ばしたときに消える速さ (秒)

// 1 枚のロゴ。
RM_STRUCT()
struct SplashCard {
    RM_PROPERTY() std::string image;  // .rmpak の中のパス
    RM_PROPERTY() float seconds = 2;  // 出す時間 (フェードを含む)
    // 1 色の絵 (エンジンのロゴ): 形だけを残し、背景の上で目立つ白か黒 (InkOn) で描く。false: 絵の色のまま。
    RM_PROPERTY() bool tint = false;
};

// ゲームに入る並び (書き出しの設定から書き出しが作る)。
RM_STRUCT()
struct SplashPlan {
    RM_PROPERTY() Color background{0, 0, 0, 1};
    RM_PROPERTY() float fade = 0.6f;     // 出るとき・消えるとき (秒)
    RM_PROPERTY() bool skippable = true;  // キー・クリック・パッドで今の 1 枚を飛ばせる
    RM_PROPERTY() std::vector<SplashCard> cards;
};

// ロゴの絵を置く所: `area` の真ん中に、高さが area の 1/4 (窓の大きさが変わっても同じ割合)。横に長い絵は幅が area の
// 8 割に収まるまで縮める。pixelW / pixelH: 絵の画素の大きさ (縦横比だけを使う)。
ui::Rect SplashLogoRect(const ui::Rect& area, float pixelW, float pixelH);

// ロゴの並びの時計。毎フレーム Advance し、Card() の絵を Alpha() の濃さで描く。
//   1 枚: 0 → fade で浮かび上がり、seconds - fade から消えて seconds で次へ (短い 1 枚はフェードを半分ずつに縮める)
//   読み込み中 (loaded = false): 最後の 1 枚は消え始める所で待つ (読み終わるまでロゴを出したまま)
//   飛ばす (Skip): 出てから kSplashSkipAfter 秒より後なら、今の濃さから kSplashSkipFade 秒で消して次へ。
//                  読み込み中の最後の 1 枚は飛ばせない (消えても待つだけなので)
class SplashClock {
public:
    SplashClock() = default;
    SplashClock(std::vector<float> seconds, float fade);

    void Advance(double dt, bool loaded);
    bool Skip(bool loaded);  // 受け付けたら true
    bool Done() const { return card_ >= seconds_.size(); }
    size_t Card() const { return card_; }
    float Alpha() const;          // 今の 1 枚の濃さ (0..1)
    float Time() const { return t_; }  // 今の 1 枚が出てからの秒
    bool FullyShown() const;      // 今の 1 枚が浮かび上がりきった (読み込みを始めてよい)

private:
    float Fade() const;  // 今の 1 枚のフェードの長さ
    void Next();

    std::vector<float> seconds_;
    float fade_ = 0;
    size_t card_ = 0;
    float t_ = 0;
    bool skipping_ = false;
    float skipFrom_ = 1;  // 飛ばし始めたときの濃さ
    float skipT_ = 0;
};

}  // namespace rm::game
