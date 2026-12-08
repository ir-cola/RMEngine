#pragma once
// 音 - 距離の曲線 (小さくなり方「自分で描く」) の編集の純粋な計算 (docs/AUDIO_MIXER.md 8 章)。音源のインスペクターの
// 曲線の欄が使う。画面もファイルも知らない (テスト: tests/TestAudioSpaceEditor.cpp)。
//
//   点       距離 (聞こえなくなる距離に対する割合 0..1) と大きさ (0..1)。編集の間はいつも距離の順に並べておく
//   始め     曲線が空 (= 現実と同じ) のときは、DefaultCurve (現実を写した点) から描き始める
//   絵       曲線の上の点を RolloffGain で取る (式は Spatial.h の 1 か所。ここでは書かない)

#include "base/Math.h"
#include "rm_engine/audio/runtime/Spatial.h"

#include <cstddef>
#include <span>
#include <vector>

namespace rm::audio {

// 0..1 に収めた点 (数でない値は 0)。
CurvePoint ClampCurvePoint(CurvePoint p);
// 編集する曲線: 点を収めて距離の順に並べた物。空: DefaultCurve(minDistance, maxDistance)。
std::vector<CurvePoint> EditableCurve(std::span<const CurvePoint> curve, float minDistance, float maxDistance);
// 点 `p` を (収めて) 距離の順の所に足し、その番号を返す。同じ距離の点があればその後ろ。
size_t InsertCurvePoint(std::vector<CurvePoint>& curve, CurvePoint p);
// `i` 番目の点を `p` へ (収めて)。距離は隣の点の間に止める (並びは変わらない)。無い番号: false。
bool MoveCurvePoint(std::vector<CurvePoint>& curve, size_t i, CurvePoint p);
// `i` 番目の点を消す。最後の 1 点は消さない (空 = 現実に戻るので、それは「形を戻す」で)。消した: true。
bool RemoveCurvePoint(std::vector<CurvePoint>& curve, size_t i);
// 絵の折れ線: 距離 0..maxDistance を `samples` 個 (2 以上) に分けて RolloffGain を読んだ点 (x: 距離の割合 0..1、
// y: 大きさ 0..1)。maxDistance が 0 以下: 空。
std::vector<Vec2> RolloffLine(Rolloff rolloff, float minDistance, float maxDistance, std::span<const CurvePoint> curve, int samples = 64);

}  // namespace rm::audio
