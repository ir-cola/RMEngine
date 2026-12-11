#pragma once
// ゲーム制作 × 音 - シーンビューに描く音の範囲の線 (docs/AUDIO_MIXER.md 8 章「シーンビュー」)。純粋 (シーン・色・描画を
// 知らない。テスト: tests/TestAudioSpaceEditor.cpp)。Connector.cpp が選んだエンティティの場所から呼び、DebugDraw に足す。
//
//   音源       そのままの大きさの距離と、聞こえなくなる距離の球 (3D: 向きの違う大きな円 3 つ。2D: XY の円 1 つ)
//   音の環境   外の形 (箱: 12 辺 / 2D は 4 辺。球: 円 3 つ / 2D は 1 つ) と、全部掛かる内側 (境のぼかしの分だけ縮めた形。
//              ZoneWeight が 1 になる所。縮めて無くなる: 内側なし)

#include "base/Math.h"
#include "rm_engine/game_x_audio/runtime/AudioZone.h"

#include <vector>

namespace rm::game_x_audio {

struct LineSeg {
    Vec3 a, b;
};

// 範囲の置き場所: 中心と、向きの 3 つの軸 (長さ 1。2D: 右 = +X、上 = +Y)。
struct LineFrame {
    Vec3 origin{0, 0, 0};
    Vec3 right{1, 0, 0};
    Vec3 up{0, 1, 0};
    Vec3 forward{0, 0, 1};
};

inline constexpr int kCircleSegments = 48;

// 円: 中心 `center`、面を張る 2 本の軸 `a` `b` (長さ 1)、半径 `radius` を `segments` 本の線に。半径 0 以下: なし。
void CircleSegments(Vec3 center, Vec3 a, Vec3 b, float radius, int segments, std::vector<LineSeg>& out);
// 球 (3D: 軸の面ごとに大きな円 3 つ) か、`flat` (2D) なら right と up の面の円 1 つ。
void SphereSegments(const LineFrame& frame, float radius, bool flat, std::vector<LineSeg>& out);
// 箱 (中心から各向きへ `half`): 12 辺。`flat`: right と up の面の長方形 4 辺 (z は見ない)。どれかが 0 以下: なし。
void BoxSegments(const LineFrame& frame, Vec3 half, bool flat, std::vector<LineSeg>& out);
// 音源の聞こえる範囲: そのままの大きさの距離 → `inner`、聞こえなくなる距離 → `outer` (向きは世界のまま)。
void SourceRangeSegments(Vec3 position, float minDistance, float maxDistance, bool flat, std::vector<LineSeg>& outer,
                         std::vector<LineSeg>& inner);
// 音の環境の外の形 → `outer`、全部掛かる内側 → `inner`。大きさに `scale` (Transform の大きさ) を掛ける (球の半径は
// 一番大きい向き。flat: x と y の大きい方)。
void ZoneSegments(const AudioZone& zone, const LineFrame& frame, Vec3 scale, bool flat, std::vector<LineSeg>& outer,
                  std::vector<LineSeg>& inner);

}  // namespace rm::game_x_audio
