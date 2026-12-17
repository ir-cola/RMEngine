#pragma once
// 範囲選択のマスク: 絵と同じ大きさの 1 チャンネル (0..255。縁はなめらか)。中だけに描く・中を消す・反転・広げる / 狭める
// と、縁の点線の線。純粋 - tests/TestPaint.cpp。設計: docs/PAINT.md 4 章。
//
//   SelectionMask sel = RectMask(w, h, 10, 10, 50, 40);        四角を選ぶ
//   Combine(sel, PolygonMask(w, h, lasso), SelectOp::Add);      投げ縄で足す
//   MaskedPaint::Paint p; p.clip = &sel.v;                       中だけに描く

#include "core/paint/Raster.h"

#include <span>
#include <vector>

namespace rm::paint {

struct SelectionMask {
    int w = 0, h = 0;
    std::vector<uint8_t> v;  // 幅 x 高さ。空: 選んでいない (絵の全部に描ける)
    bool Empty() const { return v.empty(); }
    uint8_t At(int x, int y) const;  // 外・空: 0
};

enum class SelectOp : uint8_t {
    Replace,   // 新しく選ぶ
    Add,       // 足す (大きい方)
    Subtract,  // 引く
};

// 四角 (ピクセルの境目に合わせる: 端は四捨五入)。大きさが 0 の四角: 空のマスク。
SelectionMask RectMask(int w, int h, float x0, float y0, float x1, float y1);
// 多角形 (投げ縄。点の並び x0, y0, x1, y1, ...。閉じていなくてよい)。縁はピクセルあたり 4 x 4 の点で何割が中か。
SelectionMask PolygonMask(int w, int h, std::span<const float> xy);
// 全部。
SelectionMask AllMask(int w, int h);
// `sel` に `shape` を合わせる。全部 0 になったら空 (選んでいない) にする。大きさが違う: Replace 以外は何もしない。
void Combine(SelectionMask& sel, const SelectionMask& shape, SelectOp op);
// 反転 (空: 全部になる / 全部: 空になる)。
void InvertMask(SelectionMask& sel, int w, int h);
// 0 より大きい所を囲む四角 (空: 空)。
IRect MaskBounds(const SelectionMask& sel);
// 縁の線: 128 以上と未満の境目の、ピクセルの角を結ぶ水平・垂直の線分 (x0, y0, x1, y1 の並び。まっすぐ続く所は 1 本に
// まとめる)。点線 (選んでいる印) を描くため。
std::vector<float> MaskOutline(const SelectionMask& sel);
// 範囲を広げる (pixels > 0) / 狭める (< 0)。縁は距離からなめらかに作り直す (128 以上を中として、中 / 外までの
// 距離を正確な距離変換で求める)。絵の端は外として数えない (全部を選んでいれば狭めても変わらない)。全部 0: 空。
void GrowMask(SelectionMask& sel, int pixels);
// 距離変換: seed のピクセルまでの距離の 2 乗 (seed が 1 つも無い: どこも 1e20)。Felzenszwalb と Huttenlocher の方法 (縦と
// 横の 1 次元を 2 回)。
std::vector<float> SquaredDistanceTo(int w, int h, const std::vector<uint8_t>& seed);

// 範囲の中を消す (透明度 x (1 - マスク))。`r` の中だけ。
void ClearInside(Raster& raster, const SelectionMask& sel, IRect r);

}  // namespace rm::paint
