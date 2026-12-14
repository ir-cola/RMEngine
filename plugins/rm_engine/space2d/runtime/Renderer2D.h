#pragma once
// 2D 空間の描画: Camera2D を通して見た平面を、渡された画面の長方形に Direct2D で描く
// (ウィンドウがすでに UI を描いているデバイスコンテキスト - 3D と違い自前の絵は持たない:
// Direct2D は回転・拡大縮小・色味付きの画像をもう GPU で描ける)。
//
//   lines    (平面上: 格子)                                  すべての下
//   sprites  (画像、または 1 色の四角、またはスプライトの束)   奥から手前へ、渡された順
//   fills    (平面上: 塗った多角形)                          スプライトの上
//   overlay  (平面上: 選んだものの輪郭)                       すべての上
//   debug    (平面上: ゲームの rm::Debug の線)                その上: 一度に多数。同じ色と太さの
//                                                              ひと続きごとに 1 回描く
//
// 画像は核の 1 つのやり方 (platform/Image: WIC) で読み、Direct2D のビットマップにする (BitmapFromImage)。
// ビットマップは Direct2D のデバイスのもので、全ウィンドウが共有するので、
// 別ウィンドウに移したパネルもそれを使える。

#include "rm_engine/space2d/runtime/Atlas.h"
#include "rm_engine/space2d/runtime/View2D.h"

#include <d2d1_3.h>
#include <wrl/client.h>

#include <span>
#include <vector>

namespace rm::space2d {

struct Line2D {
    Vec2 a, b;    // 平面上
    Color color;
    float width = 1.f;  // DIP (カメラがどれだけ近くても画面上で同じ)
};

// 塗った多角形 (平面の上。凸でなくてよい)。
struct Fill2D {
    std::vector<Vec2> points;
    Color color;
};

// 自分で描く物 (2026-12-14: 2D のパーティクル。Direct3D で別の絵に描き、それを重ねる)。スプライトの列の
// その場所で呼ばれる (変換は呼ぶ側の元のもの: ビューポートの DIP にそのまま描く)。持ち主は差し出した側で、
// その Render が終わるまで生かしておく。
class ScreenPainter2D {
public:
    virtual ~ScreenPainter2D() = default;
    virtual void Paint(ID2D1DeviceContext* dc, const ScreenRect& viewport, const Camera2D& camera) = 0;
};

struct SpriteDraw {
    // あると、ほかの欄は使わず、これに描かせる (ScreenPainter2D)。
    ScreenPainter2D* painter = nullptr;
    ID2D1Bitmap* image = nullptr;  // null: `color` の四角
    PixelRect part;                // 画像の一部 (アトラスのセル、ピクセル)。空: 全部
    Mat3 world;                    // 置かれた所 (親も含む)
    Vec2 size{1, 1};               // 平面上で `world` の前の大きさ (中心は物の原点)
    Color color{1, 1, 1, 1};       // 画像の色にかける (白: そのまま)
    bool flipX = false, flipY = false;
    bool crisp = false;            // 滑らかにせず最近傍のピクセル (ドット絵)
    // スプライトの束 (Direct2D の ID2D1SpriteBatch: 1 枚の画像 `image` から切った多くの四角を 1 回で描く。
    // タイルマップの区画)。あると `part` `size` `flip*` は使わず、束の中の四角 (その座標は `world` の前の
    // 平面の単位。色も束の中) を `world` で置いて描く。`crisp` は補間 (最近傍 / 線形)。束と画像は呼ぶ側が持つ。
    ID2D1SpriteBatch* batch = nullptr;
    // 図形 (2026-12-11): あると画像の代わりにこの多角形 (`world` の前の平面の単位) を `color` で塗り、`edgeWidth`
    // (同じ単位) > 0 なら縁を `edge` で描く。`size` は囲む箱 (画面の外か調べるだけ)。
    std::vector<Vec2> polygon;
    Color edge{0, 0, 0, 1};
    float edgeWidth = 0;
};

struct RenderFrame2D {
    ScreenRect viewport;
    Camera2D camera;
    Color clear{0, 0, 0, 1};  // アルファ 0: 塗らない (別の空間の絵の上の層)
    std::span<const Line2D> lines;
    std::span<const SpriteDraw> sprites;
    std::span<const Fill2D> fills;  // スプライトの上・輪郭の下 (半透明の面: ナビメッシュ)。同じ色の続きは 1 回で塗る
    std::span<const Line2D> overlay;
    std::span<const Line2D> debug;
};

class Renderer2D {
public:
    // `dc` に描く (変換はあとで元に戻す)。ビューポートへの切り抜きは呼ぶ側がする。
    void Render(ID2D1DeviceContext* dc, const RenderFrame2D& f);

private:
    void DrawLines(ID2D1DeviceContext* dc, const RenderFrame2D& f, std::span<const Line2D> lines);
    // 同じ色と太さのひと続きにまとめた線。1 続きを 1 つのパスにして一度に描く (何千本でも軽い)。
    void DrawBatched(ID2D1DeviceContext* dc, const RenderFrame2D& f, std::span<const Line2D> lines);
    void DrawFills(ID2D1DeviceContext* dc, const RenderFrame2D& f);
    // 図形 (SpriteDraw::polygon) を 1 つ。
    void DrawPolygon(ID2D1DeviceContext* dc, const Mat3& screen, const D2D1_MATRIX_3X2_F& old, const ScreenRect& viewport, const SpriteDraw& s);
    ID2D1SolidColorBrush* Brush(ID2D1DeviceContext* dc, Color c);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    Microsoft::WRL::ComPtr<ID2D1Effect> tint_;  // ColorMatrix: 画像に色をかける
    Microsoft::WRL::ComPtr<ID2D1DeviceContext3> dc3_;  // スプライトの束を描く (Windows 10 から)
    ID2D1DeviceContext* owner_ = nullptr;       // brush_ と tint_ と dc3_ を作ったコンテキスト
};

}  // namespace rm::space2d
