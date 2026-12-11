#pragma once
// 音 - 空間の計算 (docs/AUDIO_MIXER.md 8 章。段階 ②): 距離で小さくなる曲線・空気のこもり・ドップラー効果・壁
// (オクルージョン / オブストラクション)。純粋 (XAudio2・物理・シーンを知らない。テストあり)。AudioEngine が声ごとに使う。
//
//   小さくなり方   直線 / 現実 (近い所 ÷ 距離。今までの DistanceGain) / 対数 / なし / 自分で描く曲線
//   空気のこもり   遠いほど高い音が消える (ローパスの周波数が下がる)。強さ 0: こもらない
//   ドップラー     近づく音は高く、離れる音は低く (音の速さ 343 単位 / 秒。強さで速さを何倍にも見せる)
//   壁             音源から聞く人へ光線を数本 (真ん中 + まわり)。光線ごとの「通した割合」(0: ふさがれた .. 1: 抜けた) から、
//                  全部ふさがれた = オクルージョン (小さく・強くこもる)、一部 = オブストラクション (少しこもる)
//
// こもり (ローパス) の周波数は kOpenHz 以上で「こもらない」(フィルターを通さない)。空気と壁は小さい方を使う。

#include "base/Math.h"
#include "core/reflect/Reflect.h"

#include <span>
#include <vector>

namespace rm::audio {

inline constexpr float kOpenHz = 20000.f;       // これ以上: こもらない
inline constexpr float kAirFarHz = 1500.f;      // 空気の強さ 1 で、聞こえなくなる距離での周波数
inline constexpr float kSpeedOfSound = 343.f;   // 単位 / 秒 (1 単位 = 1 m のつもり)
inline constexpr float kMinDoppler = 0.5f, kMaxDoppler = 2.f;
inline constexpr float kOccludedHz = 800.f;     // 全部ふさがれた (オクルージョン 1) ときの周波数
inline constexpr float kObstructedHz = 4000.f;  // 一部ふさがれた (オブストラクション 1) ときの周波数

RM_ENUM(Label="小さくなり方")
enum class Rolloff {
    RM_ITEM(Label="現実 (近いほど急に)") Inverse,  // 今までの DistanceGain (そのままの大きさの距離 ÷ 距離。最後は 0 へ細る)
    RM_ITEM(Label="直線") Linear,
    RM_ITEM(Label="対数") Logarithmic,
    RM_ITEM(Label="なし (左右だけ)") None,
    RM_ITEM(Label="自分で描く") Custom,
};

// 自分で描く曲線の 1 点: 距離 (聞こえなくなる距離に対する割合 0..1) と大きさ (0..1)。
RM_STRUCT(Label="曲線の点")
struct CurvePoint {
    RM_PROPERTY(Edit, Label="距離 (割合)", Min=0, Max=1, Step=0.01) float distance = 0;
    RM_PROPERTY(Edit, Label="音の大きさ", Min=0, Max=1, Step=0.01) float volume = 1;
};

// 距離 `distance` での大きさ (0..1)。
//   Inverse      DistanceGain と同じ
//   Linear       minDistance まで 1、maxDistance で 0 へ直線
//   Logarithmic  minDistance まで 1、そのあと 1 - log(d / min) / log(max / min) (max で 0)
//   None         いつも 1
//   Custom       `curve` を distance / maxDistance で折れ線に読む (点は距離の順に並べ替えて使う。最初の点より前は最初の
//                点、最後より後は最後の点の大きさ)。点が無い: Inverse
float RolloffGain(Rolloff rolloff, float distance, float minDistance, float maxDistance, std::span<const CurvePoint> curve = {});
// 既定の曲線 (自分で描くを選んだときの始めの形): 現実 (Inverse) を 5 点で写した物。
std::vector<CurvePoint> DefaultCurve(float minDistance, float maxDistance);

// 空気のこもり: 距離 `distance` でのローパスの周波数 (Hz)。kOpenHz × (kAirFarHz / kOpenHz)^(amount × d / max)。
// amount 0 以下・maxDistance 0 以下: kOpenHz。
float AirCutoffHz(float distance, float maxDistance, float amount);

// ドップラー効果のピッチの倍率。音源 (`sourcePos`, `sourceVel`) と聞く人 (`listenerPos`, `listenerVel`)、速さは単位 / 秒。
// (c + 聞く人が音源へ近づく速さ × scale) / (c + 音源が聞く人から離れる速さ × scale)。kMinDoppler..kMaxDoppler に収める。
// scale 0 以下・同じ場所: 1。
float DopplerRatio(Vec3 sourcePos, Vec3 sourceVel, Vec3 listenerPos, Vec3 listenerVel, float scale, float speedOfSound = kSpeedOfSound);

// 壁の結果: 音量に掛ける倍率と、こもり (ローパスの周波数)。
struct Muffle {
    float gain = 1;
    float cutoffHz = kOpenHz;
    bool operator==(const Muffle&) const = default;
};
// 光線ごとの通した割合 `rays` (0..1。並びは問わない。空: 何もない) から:
//   オクルージョン o = 1 - 一番通した光線  (全部ふさがれたほど 1)
//   オブストラクション b = (1 - 平均) - o   (一部だけふさがれたほど大きい。0 以上)
//   gain = (1 - o × (1 - wallVolume)) × (1 - 0.2 × b)
//   cutoff = kOpenHz × (kOccludedHz / kOpenHz)^o × (kObstructedHz / kOpenHz)^b
// `wallVolume` = 全部ふさがれたときの大きさ (0..1。音源の「壁の向こうの大きさ」)。
Muffle WallMuffle(std::span<const float> rays, float wallVolume);
// 時間で滑らかに: `from` から `to` へ、`seconds` (時定数) で dt だけ近づける (周波数は対数で)。
Muffle SmoothMuffle(Muffle from, Muffle to, float dt, float seconds = 0.15f);

}  // namespace rm::audio
