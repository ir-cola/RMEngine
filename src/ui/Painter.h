#pragma once
// Direct2D + DirectWrite の上の、核の UI の描画。座標はすべて DIP
// (デバイスコンテキストの DPI はウィンドウが決めるので、1 単位 = 1/96 インチ)。
// UI の中で Direct2D に触るのはこのファイルだけ: 1 つのものを描く道は 1 本
// (憲法 7: 「同じものを描くコードを 2 本書かない」)。

#include "ui/FrameCache.h"
#include "ui/Path.h"
#include "ui/Grain.h"
#include "ui/Types.h"

#include <d2d1_2.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rm::ui {

// 書式のある文字 (RichText) の一部: text[start, start + length)。
struct TextRun {
    uint32_t start = 0, length = 0;
    bool bold = false;
    bool mono = false;       // 等幅 (コード)
    bool underline = false;  // (リンク)
    std::optional<Color> color;
};

// 矩形の各角の半径 (0 = 角張る): ほかに接しているパネルは、その角が四角。
struct Corners {
    float tl = 0, tr = 0, br = 0, bl = 0;
    static constexpr Corners All(float r) { return {r, r, r, r}; }
};

class Painter {
public:
    void Init(IDWriteFactory* dwrite, std::wstring fontFamily = L"Yu Gothic UI");
    // GPU のデバイスが作り直された: (古いデバイスで作った) ブラシとエフェクトを捨てる
    // (次の Begin / 使うときに作り直す)。文字のフォーマットは GPU の上にないので残る。
    void DeviceChanged();
    void Begin(ID2D1DeviceContext* dc);
    void End();
    ID2D1DeviceContext* DC() const { return dc_; }

    void Clear(Color c);
    void FillRect(const Rect& r, Color c);
    void FillRoundRect(const Rect& r, float radius, Color c);
    // 細かい粒の模様 (Grain.h: 砂のざらざら) で `r` (角の丸み `radius`) を塗る。模様はウィンドウの左上に
    // 固定 (パネルを動かしても粒は同じ所)。粒の絵は見た目ごとに 1 回だけ作り、繰り返して敷く。
    void FillGrain(const Rect& r, float radius, const GrainLook& look);
    // 市松模様 (絵の透明な所): 一辺 `cell` DIP の 2 色のます目を、`r` の左上から敷く。ます目の絵は色の組ごとに 1 回作る。
    void FillChecker(const Rect& r, Color light, Color dark, float cell);
    void StrokeRect(const Rect& r, Color c, float width = 1.f);
    void StrokeRoundRect(const Rect& r, float radius, Color c, float width = 1.f);
    void Line(float x1, float y1, float x2, float y2, Color c, float width = 1.f);
    // 点を順につなぐ折れ線 (閉じない)。点の多いグラフは、Line を何百回も呼ぶより 1 つの形で描くほうが速い。
    void Polyline(std::span<const Vec2> points, Color c, float width = 1.f);
    void FillCircle(float cx, float cy, float radius, Color c);
    // 縦のグラデーション: 上の端が top、下の端が bottom の色。
    void FillRectGradient(const Rect& r, Color top, Color bottom);
    void FillRoundRectGradient(const Rect& r, float radius, Color top, Color bottom);
    // 各角に別々の半径。上から下へ塗る、または、色が上から下へ変わる線で縁取る。
    void FillRoundRectGradient(const Rect& r, Corners radii, Color top, Color bottom);
    void StrokeRoundRectGradient(const Rect& r, Corners radii, Color top, Color bottom, float width = 1.f);
    // どんな形でも (ui/Path.h)、1 色で塗る。重なって同じ向きに回る図形は、
    // つながる (巻き数で塗る)。
    void FillPath(const Path& path, Color c);
    // FillPath の形だけを先に作る (止まった絵を毎フレーム作り直さない: w::DrawOrnamentPicture が覚えておく)。
    // 形は GPU のデバイスに結び付かない (ファクトリーのもの) ので、デバイスが作り直されても使える。作れないときは null。
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> PathShape(const Path& path);
    // PathShape で作った形を 1 色で塗る (null なら何もしない)。
    void FillShape(ID2D1Geometry* shape, Color c);
    // 角丸の矩形のまわりのやわらかい影 (少しずつ広がる数層。箱より先に描く)。
    void Shadow(const Rect& r, float radius, Color c, float size);

    // 1 行で `style.ellipsis` の文字が入らないとき (四角の幅、左揃えなら今の切り取りの右端まで)、前から入るだけ残して
    // "…" を付けて描く (ui/TextFit.h)。そのとき SetCutHook の関数に、見えている四角と全文を渡す (札で全文を出すため)。
    void Text(const Rect& r, std::wstring_view text, const TextStyle& style);
    // Text が文字を "…" で切ったときに呼ぶ関数 (ui::Context がフレームの間だけ置く。空: 呼ばない)。
    void SetCutHook(std::function<void(const Rect& shown, std::wstring_view full)> hook) { cutHook_ = std::move(hook); }
    float TextWidth(std::wstring_view text, float size, bool bold = false);
    // `width` で折り返したときの文字の高さ (Text が style.wrap で描くのと同じ)。
    float TextHeight(std::wstring_view text, float size, float width, bool bold = false);
    // 幅 r.w で折り返す、書式のある文字 (ヘルプのページ: 太字・コード・リンク)。高さを返す
    // (draw = false: 測るだけ)。`runs` の外は `color` のふつうの文字。
    float RichText(const Rect& r, std::wstring_view text, float size, Color color, std::span<const TextRun> runs, bool draw = true);
    // RichText と同じように並べたとき、(x, y) の下にある文字の番号 (文字の上でなければ nullopt)。
    std::optional<size_t> RichHitTest(const Rect& r, std::wstring_view text, float size, std::span<const TextRun> runs, float x, float y);
    // text[index] の前に置いたキャレットの x のずれ。
    float CaretX(std::wstring_view text, size_t index, float size, bool bold = false);
    // x に一番近いキャレット位置の番号。
    size_t HitTest(std::wstring_view text, float x, float size, bool bold = false);

    void Image(ID2D1Bitmap* bmp, const Rect& dst, float opacity = 1.f);
    // ピクセルをぼかさずに (最近傍で) 拡大する: ドット絵のタイルのパレット。
    void ImageCrisp(ID2D1Bitmap* bmp, const Rect& dst, float opacity = 1.f);
    // 画像の一部 `source` (ビットマップのピクセル) を `dst` に。`crisp`: 最近傍で。
    void ImagePart(ID2D1Bitmap* bmp, const Rect& dst, const Rect& source, bool crisp, float opacity = 1.f);
    // 1 色の画像: 形 (アルファ) だけを残し、すべてのピクセルを `c` で塗る
    // (1 色のロゴやアイコンを、背景やテーマに合わせた色で出す)。
    void ImageTinted(ID2D1Bitmap* bmp, const Rect& dst, Color c);

    void PushClip(const Rect& r);
    // `r` に切り取り、さらに `holes` の四角の中には描かない (2026-11-26: テーマの絵をボタンの下に出さない)。
    // 重なった穴の重なりの所は穴にならない (ふつうは重ならない)。PopClip で戻す。
    void PushClipExcept(const Rect& r, std::span<const Rect> holes);
    void PopClip();  // (いちばん新しい切り取りを戻す: PushClip のものも PushClipExcept のものも)

private:
    IDWriteTextFormat* Format(float size, bool bold);
    // Text の並べた文字 (同じ文字・書式・四角なら毎フレーム作り直さない: 2026-12-03)。`cut`: "…" で切った。
    struct Shaped {
        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
        bool cut = false;
    };
    const Shaped* ShapedText(std::wstring_view text, const TextStyle& style, float width, float height);
    Microsoft::WRL::ComPtr<IDWriteTextLayout> Layout(std::wstring_view text, float size, bool bold);
    // 色の付いた部分のブラシは `brushes` に持たせる (描き終わるまで生きている)。
    Microsoft::WRL::ComPtr<IDWriteTextLayout> RichLayout(std::wstring_view text, float size, float width, std::span<const TextRun> runs,
                                                         std::vector<Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>>* brushes);
    ID2D1SolidColorBrush* Brush(Color c);
    ID2D1LinearGradientBrush* Gradient(Color top, Color bottom, float y0, float y1);
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> RoundRectPath(const Rect& r, Corners radii);
    bool CornersShape(const Rect& r, Corners radii, float stroke, Color top, Color bottom);
    Microsoft::WRL::ComPtr<ID2D1Effect> tint_;  // ImageTinted (デバイスコンテキストごとに 1 回作る)
    ID2D1DeviceContext* tintOwner_ = nullptr;

    IDWriteFactory* dwrite_ = nullptr;
    std::wstring family_;
    ID2D1DeviceContext* dc_ = nullptr;
    ID2D1DeviceContext* brushOwner_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    // 色の組ごとにグラデーションのブラシを 1 つ (1 回作り、矩形ごとに動かす)。
    std::unordered_map<uint64_t, Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush>> gradients_;
    // 粒の模様の見た目ごとに 1 つ (FillGrain)。
    std::unordered_map<uint64_t, Microsoft::WRL::ComPtr<ID2D1BitmapBrush>> grains_;
    std::unordered_map<uint64_t, Microsoft::WRL::ComPtr<ID2D1BitmapBrush>> checkers_;  // FillChecker (色の組ごと)
    std::unordered_map<uint32_t, Microsoft::WRL::ComPtr<IDWriteTextFormat>> formats_;
    std::unordered_map<uint32_t, Microsoft::WRL::ComPtr<IDWriteInlineObject>> ellipsis_;
    // 文字の並べ方 (Text) と幅 (TextWidth) の覚え書き。DirectWrite の物は GPU の上にないので、デバイスが変わっても使える。
    struct TextKey {
        std::wstring text;
        uint32_t size = 0, flags = 0;  // flags: 太字・揃え・折り返し・"…"
        float width = 0, height = 0;
        bool operator==(const TextKey&) const = default;
    };
    struct TextKeyHash {
        size_t operator()(const TextKey& k) const;
    };
    FrameCache<TextKey, Shaped, TextKeyHash> shaped_;
    FrameCache<TextKey, float, TextKeyHash> widths_;
    std::function<void(const Rect&, std::wstring_view)> cutHook_;
    // 角ごとの半径の四角の下ごしらえ (CornersShape)。こちらは GPU のデバイスのもの。
    struct ShapeKey {
        float w = 0, h = 0, tl = 0, tr = 0, br = 0, bl = 0, stroke = 0, dpi = 0;
        bool operator==(const ShapeKey&) const = default;
    };
    struct ShapeKeyHash {
        size_t operator()(const ShapeKey& k) const;
    };
    Microsoft::WRL::ComPtr<ID2D1DeviceContext1> dc1_;
    FrameCache<ShapeKey, Microsoft::WRL::ComPtr<ID2D1GeometryRealization>, ShapeKeyHash> shapes_{120, 1024};
    // 切り取りの重なり: layer = レイヤー (PushClipExcept) か四角 (PushClip) か。r: 外の四角 (前のものと重ねた所。
    // Text が、切り取りの右端で切れる左揃えの文字に "…" を付けるため)。
    struct Clip {
        bool layer = false;
        Rect r;
    };
    std::vector<Clip> clips_;
};

}  // namespace rm::ui
