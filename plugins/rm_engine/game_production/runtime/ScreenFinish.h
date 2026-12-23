#pragma once
// 画面の一番最後 (docs/ACCESSIBILITY.md 2-d): 画面のフラッシュ (rm::Screen::Flash) を塗り、色覚の補正 / 見え方の真似の色の行列を
// ゲームの画面全体 (3D・2D・ゲーム UI・字幕の全部) に 1 回掛ける。書き出したゲーム (GamePlayer) とエディターのゲームビューの
// 同じ 1 本 (憲法 3)。シーンの切り替えの演出の後に呼ぶ。
//
//   色の行列: 描き終えた画面を写し (ID2D1Bitmap1::CopyFromBitmap)、ColorMatrix エフェクトを通して同じ所に描き直す。
//   単位行列 (補正なし・真似なし) なら何もしない (写さない)。

#include "rm_engine/game_production/runtime/GameDraw.h"
#include "rm_engine/game_production/runtime/ScreenColor.h"

#include <d2d1_1.h>
#include <wrl/client.h>

#include <cstdint>

namespace rm::game_production {

class ScreenFinishDrawer {
public:
    // f の場所 (x, y, width, height) に、`flash` (透明: 塗らない) を塗り、`matrix` を掛ける。true: 行列を掛けた。
    bool Draw(const ScreenDrawFrame& f, Color flash, const ColorMatrix3& matrix);

private:
    template <class T>
    using Com = Microsoft::WRL::ComPtr<T>;
    uint64_t generation_ = 0;
    ID2D1DeviceContext* owner_ = nullptr;
    Com<ID2D1SolidColorBrush> brush_;
    Com<ID2D1Bitmap1> copy_;
    Com<ID2D1Effect> matrix_;
};

}  // namespace rm::game_production
