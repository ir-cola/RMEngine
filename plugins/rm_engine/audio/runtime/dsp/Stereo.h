#pragma once
// 音 - 左右の効果 (docs/AUDIO_MIXER.md 10 章。段階 ④ 色づけ): パン・ステレオイメージャー。チャンネル 0 と 1 を
// 左と右とみなす (1 チャンネルのバスでは何もしない。3 チャンネル目から先は素通し)。
//
//   pan     左右の量を変える (バランス)。等しい力: 真ん中で両方そのまま、右いっぱいで 左 0・右 +3 dB
//           (左 = √2 cos θ、右 = √2 sin θ、θ = (位置 + 1) π / 4)
//   imager  真ん中 (M = (L + R) / 2) と横 (S = (L - R) / 2) に分け、横の量を幅の分だけ変えて戻す
//           (0% = モノラル、100% = そのまま、200% = 横が 2 倍)。「これより低い音は真ん中」の周波数より下の横を
//           切る (4 次のリンクウィッツ・ライリーのハイパス = 2 次のバターワースを 2 つ)

#include "rm_engine/audio/runtime/Effect.h"

#include <memory>
#include <span>

namespace rm::audio::dsp {

std::span<const EffectParam> PanParams();     // pan
std::span<const EffectParam> ImagerParams();  // width monoBelow

std::unique_ptr<Effect> CreatePan();
std::unique_ptr<Effect> CreateImager();

// パンの位置 (-1 左 .. 1 右) の左右の倍率。
struct PanGains {
    float left = 1, right = 1;
};
PanGains BalanceGains(float position);

}  // namespace rm::audio::dsp
