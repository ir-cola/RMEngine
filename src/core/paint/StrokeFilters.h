#pragma once
// 線の補正 (StrokeFilter の子)。純粋 - tests/TestPaint.cpp。設計: docs/PAINT.md 7 章。
//
//   StabilizerFilter  手ぶれ補正 (0〜100): 動く平均。強いほどなめらかで、ペンより遅れて付いてくる。離すと追いつく
//   StringFilter      紐で引く: 筆はペンから紐の長さだけ離れ、紐がぴんと張ったときだけ引っぱられて動く
//   TaperFilter       入り抜き: 線の始めと終わりの「長さ」の間、太さ (StrokePoint::taper) を 0 から 1 へ。
//                     終わりは先が分からないので、長さの分だけ遅らせて出し、離したときに残りを細くして出す
//   FilterChain       いくつかの補正を順に通す (紐 → 手ぶれ補正 → 入り抜き)
//   SmoothStroke      後補正: 離したあと、線全体をなめらかにした点の並び (描き直しは呼ぶ側)

#include "core/paint/Stroke.h"

#include <deque>
#include <memory>
#include <vector>

namespace rm::paint {

class StabilizerFilter final : public StrokeFilter {
public:
    explicit StabilizerFilter(int strength) : strength_(strength) {}
    // 1 点ごとに、前の位置から新しい点へ寄せる割合 (0: 動かない〜1: そのまま)。強さ 0 は 1。
    static float Weight(int strength);
    void Begin() override { started_ = false; }
    void Add(const StrokePoint& p, std::vector<StrokePoint>& out) override;
    void Finish(std::vector<StrokePoint>& out) override;  // 最後のペンの所まで、2 ピクセルごとの点で追いつく

private:
    int strength_;
    bool started_ = false;
    StrokePoint cur_, last_;
};

class StringFilter final : public StrokeFilter {
public:
    explicit StringFilter(float length) : length_(length) {}
    void Begin() override { started_ = false; }
    void Add(const StrokePoint& p, std::vector<StrokePoint>& out) override;
    // 画面に出す紐 (描いている間): 筆の位置とペンの位置。
    bool Started() const { return started_; }
    const StrokePoint& Brush() const { return brush_; }
    const StrokePoint& Pointer() const { return pointer_; }

private:
    float length_;
    bool started_ = false;
    StrokePoint brush_, pointer_;
};

class TaperFilter final : public StrokeFilter {
public:
    explicit TaperFilter(float length) : length_(length) {}
    // 端からの距離 d の所の太さの割合 (0..1。ゆるく立ち上がる: 1 - (1 - d / 長さ)^2)。
    static float Amount(float distance, float length);
    void Begin() override;
    void Add(const StrokePoint& p, std::vector<StrokePoint>& out) override;
    void Finish(std::vector<StrokePoint>& out) override;

private:
    struct Held {
        StrokePoint p;
        float at;  // 線の始めからの距離
    };
    float length_;
    bool started_ = false;
    float traveled_ = 0;
    StrokePoint last_;
    std::deque<Held> held_;  // まだ出していない点 (終わりから長さの中にあるかもしれない)
};

class FilterChain final : public StrokeFilter {
public:
    void Push(std::unique_ptr<StrokeFilter> f) { filters_.push_back(std::move(f)); }
    bool Empty() const { return filters_.empty(); }
    void Begin() override;
    void Add(const StrokePoint& p, std::vector<StrokePoint>& out) override;
    void Finish(std::vector<StrokePoint>& out) override;

private:
    void Run(size_t from, std::vector<StrokePoint> in, std::vector<StrokePoint>& out);
    std::vector<std::unique_ptr<StrokeFilter>> filters_;
};

// 後補正 (0〜100): 点を 2 ピクセルごとに並べ直し、両隣の平均へ寄せるのを強さの回数だけくり返す (両端は動かさない)。
// 強さ 0・点が 3 つより少ない: そのまま。筆圧と入り抜きの太さも同じ割合でつなぐ。
std::vector<StrokePoint> SmoothStroke(const std::vector<StrokePoint>& points, int strength);

}  // namespace rm::paint
