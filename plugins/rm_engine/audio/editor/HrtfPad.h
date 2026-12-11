#pragma once
// 音 - 立体音響の試し聞き (docs/AUDIO_MIXER.md 9 章「エディター」) の純粋な計算。ミキサーのパネルの「立体音響の試し聞き」
// (HrtfPreview.h) が使う。画面もエンジンも知らない (テスト: tests/TestAudioHrtfEditor.cpp)。
//
//   円     上から見た頭のまわり (部品 w::DirectionPad): 点は半径 1 の円の中 (x: 右、y: 前 = 画面の上)。
//          向き = 点の方位 (0 = 前、90 = 右、-90 = 左、±180 = 後ろ)、距離 = 中心からの長さ × kPadMaxDistance
//          (kPadMinDistance より近くはしない: 頭の中から聞こえる音は無い)
//   上下   仰角 (-90..90 度。測ってあるのは -40..90 で、それより下は -40 度の音) ↔ 縦のつまみの位置 (0..1)
//   場所   聞く人は原点・前は +Z・上は +Y (右 = +X)。向きと距離から音の場所 (Hrtf.h の DirectionOf の逆)

#include "base/Math.h"
#include "core/reflect/Reflect.h"

namespace rm::audio {

inline constexpr float kPadMaxDistance = 10.f;      // 円の縁の距離 (m)
inline constexpr float kPadMinDistance = 0.5f;      // これより近くはしない (m)
inline constexpr float kPadStartDistance = 2.f;     // 始め・戻したときの距離 (m)
inline constexpr float kElevationMin = -90.f;        // つまみの下の端 (度)
inline constexpr float kElevationMax = 90.f;         // つまみの上の端 (度)
inline constexpr float kElevationMeasuredMin = -40.f;  // KEMAR で測ってある一番下 (度。これより下は -40 度の音)

// 円の点から: 方位 (度。-180..180) と距離 (kPadMinDistance..kPadMaxDistance)。点が円の外: 縁に収める。中心 (と数でない
// 値): 前 (方位 0)。
struct PadDirection {
    float azimuth = 0;
    float distance = kPadStartDistance;
};
PadDirection PadToDirection(Vec2 point);
// 方位 (度) と距離 (m) の円の点 (距離は kPadMinDistance..kPadMaxDistance に収める)。PadToDirection の逆。
Vec2 DirectionToPad(float azimuth, float distance);

// 仰角 (度。kElevationMin..kElevationMax に収める) ↔ つまみの位置 (0: 真下 .. 1: 真上)。度は 1 度に丸める。
float ElevationToPosition(float elevation);
float PositionToElevation(float position);

// 聞く人 (原点・前 +Z・上 +Y) から見て 方位・仰角 (度)・距離 (m) の所。
Vec3 PreviewSourcePosition(float azimuth, float elevation, float distance);

// 試し聞きの画面の 1 行の向き: 「前」「右 45°」「左後ろ 135°」… の言葉を選ぶための区分 (方位を 8 つに)。
// 0: 前、1: 右前、2: 右、3: 右後ろ、4: 後ろ、5: 左後ろ、6: 左、7: 左前。
int AzimuthOctant(float azimuth);

// 試し聞きで鳴らす音 (パネルの中だけ。ファイルには入れない)。音の欄をインスペクターと同じ選び方で出すための型。
RM_STRUCT(Label="立体音響の試し聞き")
struct HrtfPreviewChoice {
    RM_PROPERTY(Edit, Label="音", Tooltip="試し聞きで鳴らす音のアセット (ループして鳴ります)。アセット パネルからドラッグしても入ります", AssetKind="audio") AssetRef sound;
};

}  // namespace rm::audio
