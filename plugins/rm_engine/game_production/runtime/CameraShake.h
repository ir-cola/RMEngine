#pragma once
// カメラを揺らす (スクリプトの rm::Camera::Shake / rm::Camera2D::Shake)。空間を知らない純粋な計算: 3D のカメラと
// カメラ (2D) が部品の中に RM_TRANSIENT で 1 つずつ持ち (保存しない)、空間のシステムが毎フレーム進め、描く所が
// 映すときだけずらす (Transform は変えない)。tests/TestCameraScript.cpp でテストする。
//
//   スクリプト:      StartShake(s, 0.3f, 0.5f)   一番強いときのずれ 0.3 単位、0.5 秒で 0 へ (まっすぐ弱まる)
//                                                 揺れている間は、今の揺れより強いときだけ置き換える (強い方が勝つ)
//   システム:        AdvanceShake(s, dt)          ゲームの時間で (一時停止の間は止まる)
//   描く所:          ShakeOffsetOf(s)             このフレームのずれ (位置と少しの回転)

#include "base/Math.h"

namespace rm::game_production {

struct CameraShake {
    float strength = 0;  // 始めの強さ (一番強いときのずれ。単位)
    float seconds = 0;   // 弱まって 0 になるまでの全体の秒数
    float left = 0;      // 残りの秒数 (0: 揺れていない)
    float clock = 0;     // 揺れ始めてからの秒数 (揺れの形を決める)
};

// 揺れの回転: 強さ 1 単位あたりの度 (3D: X / Y / Z のまわり、2D: 画面の回転)。上限は kShakeMaxTurnDegrees。
inline constexpr float kShakeTurnDegreesPerUnit = 2.0f;
inline constexpr float kShakeMaxTurnDegrees = 8.0f;
// 揺らせる上限 (strength: 単位、seconds: 秒)。それより大きい値はここで止める。
inline constexpr float kShakeMaxStrength = 1000.f;
inline constexpr float kShakeMaxSeconds = 60.f;

// 今の強さ (残りの時間でまっすぐ弱まる)。0: 揺れていない。
float ShakeAmount(const CameraShake& s);
// 揺らし始める (strength・seconds が 0 以下や数でない: 何もしない)。今の揺れの方が強ければそのまま。true: 置き換えた。
bool StartShake(CameraShake& s, float strength, float seconds);
void StopShake(CameraShake& s);
void AdvanceShake(CameraShake& s, float dt);

struct ShakeOffset {
    Vec3 move;         // 位置のずれ (2D は x, y だけ使う)。どの成分も -ShakeAmount .. ShakeAmount
    Vec3 turnDegrees;  // 回転のずれ (度。2D は z だけ使う)
};
// このフレームのずれ (なめらかに揺れる: いくつかの波を足したもの。同じ状態なら同じ値)。揺れていなければ 0。
// 遊ぶ人の「画面の揺れ」の倍率 (ShakeScale) を掛けたもの。
ShakeOffset ShakeOffsetOf(const CameraShake& s);

// 遊ぶ人の設定「画面の揺れ」の倍率 (0..1。1: 作ったまま、0: 揺らさない)。値の置き場はここ 1 か所 (3D と 2D のカメラの両方に効く)。
// 書くのはプラグイン「アクセシビリティ」(docs/ACCESSIBILITY.md 2-b)。入っていないゲームは 1 のまま。0..1 の外・数でない値は収める。
void SetShakeScale(float scale);
float ShakeScale();
// ずれ `o` に倍率 `scale` (0..1 に収める) を掛けたもの。
ShakeOffset ScaleShake(const ShakeOffset& o, float scale);

}  // namespace rm::game_production
