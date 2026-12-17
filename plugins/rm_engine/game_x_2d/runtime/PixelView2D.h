#pragma once
// ゲーム制作 × 2D - 2D のゲームの絵を「小さな絵に描いて広げる」口 (ドット絵のプラグインが使う: docs/NEXT_DESIGN.md 8-b)。
// ゲーム制作 × 2D はドット絵を知らない: 口に答える物があれば、ゲームの絵 (書き出したゲームとエディターのゲームビュー。
// シーンビュー・映す絵・3D の上に重ねる層は変えない) を、答えのとおりに小さな絵に描き、最近傍で広げて置く。
//
//   // つなぎのランタイム側 (runtime/Register.cpp) で:
//   static const game_x_2d::PixelView2DInfo kPixel{&MakePixelView};
//   registry.Contribute(game_x_2d::kPixelView2DPoint, kPixel);

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/space2d/runtime/Renderer2D.h"
#include "rm_engine/space2d/runtime/View2D.h"

#include <d2d1_1.h>
#include <wrl/client.h>

#include <optional>
#include <span>

namespace rm::game_x_2d {

// 描き手が口に聞くこと。
struct PixelView2DAsk {
    const game_production::GameSettings* settings = nullptr;  // ゲームの設定 (プラグインの欄 parts も)
    space2d::Camera2D camera;    // ふつうに描くときのカメラ (`area` の高さに合わせたもの: zoom は 1 単位の DIP)
    space2d::ScreenRect area;    // 描く所 (DIP)
    space2d::ScreenRect screen;  // ゲームの画面全体を置いた所 (同じ座標。分けた画面の 1 つなら、その全体)
    float pixelsPerDip = 1;      // DIP 1 つの本当のピクセルの数 (DPI / 96)
};

// 答え: こう描く。
struct PixelView2D {
    int width = 0, height = 0;   // 小さな絵のピクセル数
    space2d::Camera2D camera;    // 小さな絵を見るカメラ (zoom: 1 単位 = 小さな絵の何ピクセル)
    space2d::ScreenRect dest;    // 小さな絵を広げて置く所 (`area` の中、DIP)。`area` の残りは黒
    float snap = 0;              // > 0: 描く物の角をこの長さ (平面の単位) の格子にそろえる (動きの計算は変えない)
};

// RuntimeRegistry の口: 中身は PixelView2DInfo (static)。最初に答えた物を使う。
inline constexpr char kPixelView2DPoint[] = "rm_engine.game_x_2d.pixel_view";
struct PixelView2DInfo {
    // nullopt: ふつうに描く。
    std::optional<PixelView2D> (*make)(const PixelView2DAsk& ask) = nullptr;
};

// 口に聞く (答える物が無い・どれも nullopt: nullopt)。
std::optional<PixelView2D> AskPixelView(const RuntimeRegistry* registry, const PixelView2DAsk& ask);

// 描く物の場所を格子 `snap` にそろえる: 画像・図形・束の箱の角 (中心から大きさの半分戻った所) を格子の上へ動かす
// (回っている物も同じ量だけ動かす)。自分で描く物 (パーティクル) は動かさない。snap <= 0: 何もしない。純粋。
void SnapDraws(std::span<space2d::SpriteDraw> draws, float snap);

// 小さな絵の描き場 (書き出したゲームとエディターのゲームビューが同じに使う: 描き方は 1 本)。
//   ID2D1DeviceContext* low = pass.Begin(dc, w, h);   (別の描き場。null: 作れなかった - ふつうに描く)
//   ... low に描く ...
//   pass.End(dc, area, dest);                          (area を黒く塗り、dest に最近傍で広げる)
class PixelPass2D {
public:
    ID2D1DeviceContext* Begin(ID2D1DeviceContext* main, int width, int height);
    void End(ID2D1DeviceContext* main, const space2d::ScreenRect& area, const space2d::ScreenRect& dest);

private:
    Microsoft::WRL::ComPtr<ID2D1Device> device_;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> aside_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap_;
    int width_ = 0, height_ = 0;
    bool drawing_ = false;
};

// `dc` の DPI から DIP 1 つの本当のピクセルの数。
float PixelsPerDip(ID2D1DeviceContext* dc);

}  // namespace rm::game_x_2d
