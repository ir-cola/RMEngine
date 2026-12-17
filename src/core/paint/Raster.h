#pragma once
// 絵のピクセルの計算 (8 ビット RGBA・ストレートアルファ。PNG と同じ並び)。絵のソフト (plugins/rm_engine/illustration)
// が使い、後のテクスチャに描く・ドット絵も使う。どのソフトの言葉も知らない。純粋 - tests/TestPaint.cpp でテストする。
// 設計: docs/PAINT.md 4・7・8 章。
//
//   Raster layer(256, 256);                       透明な絵
//   MaskedPaint paint;
//   paint.Begin(&layer, {.color = {255, 0, 0, 255}, .opacity = 1});
//   paint.Dab(10, 10, 4, 1, 1);                   丸い筆の 1 押し (中心・半径・硬さ・強さ)
//   paint.Dab(12, 10, 4, 1, 1);                   重なっても 1 本の中では濃くならない (マスクは大きい方)
//   TileEdit edit = paint.End();                  触ったタイル (64x64) の前と後 → Undo の 1 件
//   edit.Apply(layer, false);                     描く前に戻す

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace rm::paint {

struct Rgba8 {
    uint8_t r = 0, g = 0, b = 0, a = 0;
    bool operator==(const Rgba8&) const = default;
};

// ピクセルの四角 [x0, x1) x [y0, y1)。
struct IRect {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool Empty() const { return x1 <= x0 || y1 <= y0; }
    int Width() const { return x1 - x0; }
    int Height() const { return y1 - y0; }
    IRect Union(const IRect& o) const;      // どちらかが空ならもう片方
    IRect Intersect(const IRect& o) const;  // 重ならなければ空
    bool operator==(const IRect&) const = default;
};

// 1 枚の絵 (レイヤー 1 枚分)。行は上から、すき間なし。
class Raster {
public:
    // 一辺の上限 (これを超える大きさは作らない: 8192 x 8192 で 256 MB)。
    static constexpr int kMaxSide = 8192;

    Raster() = default;
    Raster(int width, int height, Rgba8 fill = {});  // 大きさは 1..kMaxSide に収める
    int Width() const { return w_; }
    int Height() const { return h_; }
    IRect Bounds() const { return {0, 0, w_, h_}; }
    bool Empty() const { return w_ == 0 || h_ == 0; }
    Rgba8 At(int x, int y) const;  // 外: 透明
    void Set(int x, int y, Rgba8 c);  // 外: 何もしない
    uint8_t* Row(int y) { return px_.data() + static_cast<size_t>(y) * w_ * 4; }
    const uint8_t* Row(int y) const { return px_.data() + static_cast<size_t>(y) * w_ * 4; }
    std::vector<uint8_t>& Bytes() { return px_; }
    const std::vector<uint8_t>& Bytes() const { return px_; }
    void Fill(Rgba8 c);
    bool operator==(const Raster&) const = default;

private:
    int w_ = 0, h_ = 0;
    std::vector<uint8_t> px_;
};

// ストレートアルファの「上に重ねる」(通常の合成)。opacity は src の濃さに掛ける (0..1)。
Rgba8 Over(Rgba8 dst, Rgba8 src, float opacity = 1.f);
// `src` を `dst` の上に重ねる (同じ大きさ。`r` の中だけ)。
void CompositeOver(Raster& dst, const Raster& src, float opacity, IRect r);
// 合成した絵 → Direct2D が描く形 (乗算済みアルファの BGRA)。`r` の中を `out` (行の幅 `stride` バイト。`r` の左上が先頭) へ。
void ToPremultipliedBgra(const Raster& src, IRect r, uint8_t* out, size_t stride);

void FlipHorizontal(Raster& r);
void FlipVertical(Raster& r);

// 塗りつぶし: (x, y) から上下左右につながり、その色との差 (RGBA の各成分の差の一番大きいもの。透明どうしは同じ)
// が `tolerance` (0..255) 以下のピクセル。`expand` ピクセルだけ外へ広げる (線の縁のにじみとのすき間を埋める)。
// 結果は絵と同じ大きさのマスク (0 か 255)、`bounds` に入っている所の四角。(x, y) が外: 空。
std::vector<uint8_t> FloodMask(const Raster& ref, int x, int y, int tolerance, int expand, IRect* bounds);

// 多角形 (点の並び x0, y0, x1, y1, ...) がピクセル (x, y) を覆う割合 (0..1)。ピクセルあたり 4 x 4 の点で何割が中か
// (偶奇の規則)。塗った多角形 (MaskedPaint::FillPolygon) と投げ縄の範囲選択の 1 つの式。
float PolygonPixelCoverage(std::span<const float> xy, int x, int y);

// --- タイル (Undo の単位) ---
inline constexpr int kTile = 64;

// 触ったタイルの前と後 (Undo の 1 件の中身)。タイルは絵の外にはみ出した所を持たない (右と下の端は小さい)。
struct TileEdit {
    struct Tile {
        int tx = 0, ty = 0;
        std::vector<uint8_t> before, after;  // そのタイルの (絵の中の) 幅 x 高さ x 4
    };
    std::vector<Tile> tiles;
    bool Empty() const { return tiles.empty(); }
    size_t Bytes() const;
    void Apply(Raster& r, bool after) const;  // after: 後の絵にする / false: 前の絵に戻す
    IRect Bounds() const;
};
// 絵の `r` を覆うタイルの今の中身 (前の絵として持っておく)。
std::vector<TileEdit::Tile> SnapshotTiles(const Raster& raster, IRect r);
// 前の絵 `before` (SnapshotTiles) と今の絵から TileEdit を作る (変わっていないタイルは入れない)。
TileEdit FinishTiles(const Raster& raster, std::vector<TileEdit::Tile> before);

// --- マスクを通して描く (ストローク・図形・塗りつぶし) ---
// 描いている間、触ったタイルの描く前の絵と「濃さのマスク」(0..255。重なった所は大きい方) を持ち、
// 絵 = 描く前の絵 + マスク x 色 x 不透明度 を、変わった所だけ計算し直す。1 本の中では同じ所を何度なぞっても濃くならない。
// 形のある 1 押し (MaskedPaint::ShapedDab)。丸い 1 押し (MaskedPaint::Dab) を広げたもの。
struct DabForm {
    float x = 0, y = 0;
    float radius = 1;     // 長い方の半径 (ピクセル)
    float hardness = 1;   // 0..1 (1: 縁だけ 1 ピクセルのにじみ)
    float strength = 1;   // 0..1
    float roundness = 1;  // 短い方 / 長い方 (0.05..1。1: 丸)
    float angle = 0;      // 長い方の向き (ラジアン)
    // かすれ: 線の向き (dirX, dirY) に沿った筋 (筆の毛) のうち、この割合 (0..1) が抜ける。どの筋が抜けるかは
    // 線の真ん中からの横の位置と seed で決まる (1 本の線の中で同じ筋が抜け続ける)。
    float dry = 0;
    float dirX = 1, dirY = 0;
    uint32_t seed = 0;
};
// かすれの筋の数 (半径から)。
int BristleCount(float radius);

class MaskedPaint {
public:
    struct Paint {
        Rgba8 color{0, 0, 0, 255};
        float opacity = 1.f;     // 0..1 (色の透明度にも掛かる)
        bool erase = false;      // 消しゴム: 透明度を下げる (色は使わない)
        bool lockAlpha = false;  // 透明の所を守る: 透明度を変えずに色だけ変える
        // 1 押しの濃さ (筆の「濃度」。0..1)。1: 1 本の中で重ねても濃くならない (マスクは大きい方)。1 より小さい:
        // 1 押しごとに、マスクをその押しの濃さへ flow の割合だけ近づける (同じ所をこするほど濃くなり、その押しの
        // 濃さ x opacity で止まる)。丸い筆の 1 押し (Dab) だけに効く。間隔に合わせた値は paint::DabFlow。
        float flow = 1.f;
        // 範囲選択 (絵と同じ大きさのマスク 0..255。null: 全部に描ける)。描く濃さに掛ける (範囲の外は変わらない)。
        // 描いている間、指している中身を変えない・消さないこと。
        const std::vector<uint8_t>* clip = nullptr;
    };
    void Begin(Raster* target, Paint paint);
    bool Active() const { return target_ != nullptr; }
    const Paint& GetPaint() const { return paint_; }

    // 丸い筆の 1 押し。radius はピクセル (0.5 より小さくはしない)、hardness 0..1 (1: 縁だけ 1 ピクセルのにじみ)、
    // strength 0..1 (筆圧の濃さ)。
    void Dab(float cx, float cy, float radius, float hardness, float strength);
    // 形のある 1 押し (平たい・かすれ)。丸・かすれなしは Dab と同じ。
    void ShapedDab(const DabForm& f);
    // 塗った四角 / 楕円 (縁はピクセルにかかる面積でなめらかに)。
    void FillRect(float x0, float y0, float x1, float y1);
    void FillEllipse(float cx, float cy, float rx, float ry);
    // 塗った多角形 (点の並び x0, y0, x1, y1, ...。縁はピクセルあたり 4 x 4 の点で何割が中か: 偶奇の規則)。
    void FillPolygon(const std::vector<float>& xy);
    // 絵と同じ大きさのマスク (FloodMask) を全部入れる。
    void CoverMask(const std::vector<uint8_t>& mask, IRect bounds);

    // 描いた物を消して描く前に戻す (マスクも空に。図形のドラッグで形が変わったとき)。描くのは続く。
    void Reset();
    // 前に呼んでから絵が変わった四角 (表示を写し直す所)。
    IRect TakeDirty();
    // 描き終わり: 変わったタイルの前と後。絵は描いたまま。
    TileEdit End();
    // やめる: 描く前に戻して終わる。
    void Cancel();

private:
    struct Tile {
        std::vector<uint8_t> before;  // 描く前 (タイルの絵の中の幅 x 高さ x 4)
        std::vector<uint8_t> mask;    // タイルの幅 x 高さ
    };
    Tile& TileAt(int tx, int ty);  // 初めて触るタイルは、今の絵を「描く前」として写す
    void Recomposite(IRect r);     // `r` の中を、描く前 + マスクから計算し直す
    // `r` の中の各ピクセルのマスクを coverage(x, y) (0..1) との大きい方にして、計算し直す。
    // flow < 1: 大きい方ではなく、coverage へ flow の割合だけ近づける (Paint::flow)。
    template <class F>
    void CoverRect(IRect r, F coverage, float flow = 1.f);

    Raster* target_ = nullptr;
    Paint paint_;
    int tilesX_ = 0;
    std::unordered_map<int, Tile> tiles_;
    IRect dirty_;
};

}  // namespace rm::paint
