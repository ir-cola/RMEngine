#pragma once
// Tween の純粋な計算 (docs/TWEEN.md): 頼まれてから t 秒後に、どこまで進んだか (待つ・繰り返す・往復・終わり) と、
// 始まったときの値から行く先 (ここへ / 今から足す) と、その間の値。I/O も描画もしない - tests/TestTween.cpp。
// スクリプトの rm::Tween も部品「動き (Tween)」も、ここを通る (憲法 3)。速さの曲線は base/Ease.h (UI と同じ式)。

#include "base/Ease.h"
#include "core/reflect/Reflect.h"

namespace rm::tween {

// 並びはスクリプトの rm::Tween::Loop と同じ番号。
RM_ENUM(Label="繰り返し")
enum class TweenLoop {
    RM_ITEM(Label="1 回") Once,
    RM_ITEM(Label="繰り返す") Repeat,  // 終わると始めの値に戻って、もう一度
    RM_ITEM(Label="往復") PingPong,    // 行って、同じ曲線を逆に通って戻る
};

// 部品「動き」の欄に出す速さの曲線。並びと番号は base/Ease.h の EaseCurve と同じ (EaseCurveOf で移す)。
RM_ENUM(Label="速さの曲線")
enum class TweenEase {
    RM_ITEM(Label="一定") Linear,
    RM_ITEM(Label="ゆっくり始まる") In,
    RM_ITEM(Label="ゆっくり終わる") Out,
    RM_ITEM(Label="ゆっくり始まって終わる") InOut,
    RM_ITEM(Label="はねる") Bounce,
    RM_ITEM(Label="行き過ぎて戻る") Back,
};
static_assert(static_cast<int>(TweenEase::Back) == static_cast<int>(EaseCurve::Back));
inline EaseCurve CurveOf(TweenEase e) { return EaseCurveOf(static_cast<int>(e)); }

// 1 つの Tween の時間の決まり。
struct TweenTiming {
    float seconds = 1;  // 1 回 (往復は片道) にかかる秒。0 以下: すぐ終わる
    EaseCurve ease = EaseCurve::Out;
    float delay = 0;    // 頼んでから動き始めるまでの秒
    TweenLoop loop = TweenLoop::Once;
    int count = 0;      // 繰り返す回数 (往復は 行って戻って で 1 回)。0 以下: ずっと。1 回 (Once) では見ない
};

// 頼んでから t 秒後のようす。
struct TweenSample {
    float amount = 0;       // 始めの値 (0) から行く先 (1) までのどこか (曲線を通した後。行き過ぎて戻る は 1 を少し超える)
    bool started = false;   // 待つ が終わった (ここで始めの値を読む)
    bool finished = false;  // 終わった (amount は終わりの値: 1 回・繰り返すは 1、往復は 0)
};

// 時間 t (秒。待つ を含む) のようす。数でない・負の秒・待つ・回数は 0 として扱う。
TweenSample SampleTween(const TweenTiming& timing, double t);

// つまみの値: 位置・回転 (度)・大きさは x y z (v[0..2])、色は r g b a (v[0..3])。
struct TweenValue {
    float v[4] = {0, 0, 0, 0};
    bool operator==(const TweenValue&) const = default;
};
inline constexpr unsigned kAllParts = 0xF;  // 変える成分の印 (ビット 0..3)。透明度だけ: 1 << 3

// 始まったときの値 `from` と頼まれた値 `value` から行く先: `mask` の成分だけ変える (ほかは from のまま)。
// relative: from に足す (今から足す: MoveBy など)。そうでなければ value そのもの (ここへ: MoveTo など)。
TweenValue TweenGoal(const TweenValue& from, const TweenValue& value, unsigned mask, bool relative);
// from から to までの amount (0..1、超えてもよい) の所。
TweenValue TweenMix(const TweenValue& from, const TweenValue& to, float amount);

}  // namespace rm::tween
