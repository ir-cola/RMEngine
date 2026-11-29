#pragma once
// ナビゲーション - 横から見る 2D (横スクロール) の足場の網。ナビメッシュは使わない。純粋。tests/TestNavigation.cpp。
// 設計 docs/NAVIGATION.md 17-4。
//
//   1. 固いもの (多角形。凸でなくてよい) を細かいマスに塗る
//   2. 立てるマス (下が固く、体の幅と高さが空いている) を点にする
//   3. 点のつながり: 歩く (隣の列。1 段の上り下りも)・落ちる (足場の端から下へ。一方通行)・
//      跳ぶ (放物線。高さと距離の中で、体がどこにも当たらないとき)
//   4. 道は A*。重力は下 (-Y) の向き

#include "base/Math.h"

#include <cstdint>
#include <vector>

namespace rm::navigation {

struct SideParams {
    float radius = 0.3f, height = 1.f;  // 体 (足元から上へ height、左右に radius)
    float jumpHeight = 2.5f;            // 足元から跳べる高さ
    float jumpDistance = 3.f;           // 横に跳べる距離
    float dropHeight = 8.f;             // 落ちてよい高さ
    float cell = 0.25f;                 // 細かさ
};

enum class SideMove : uint8_t { Walk, Jump, Fall };

// 道の 1 歩: 次の点 (足元) へ、`move` で。跳ぶときは `apex` (一番高い所の Y)。
struct SideStep {
    Vec2 to{0, 0};
    SideMove move = SideMove::Walk;
    float apex = 0;
};

struct SideLink {
    int to = 0;
    SideMove move = SideMove::Walk;
    float cost = 0;
    float apex = 0;
};

class SideGraph {
public:
    // `solids`: 固い多角形 (平面の x, y)。`min` .. `max`: 調べる長方形。
    static SideGraph Build(const std::vector<std::vector<Vec2>>& solids, Vec2 min, Vec2 max, const SideParams& params);

    size_t Nodes() const { return nodes_.size(); }
    Vec2 Node(int i) const { return nodes_[static_cast<size_t>(i)]; }
    const std::vector<SideLink>& Links(int i) const { return links_[static_cast<size_t>(i)]; }
    // `at` (足元) に一番近い点。下にある足場を先に。無い: -1。
    int Nearest(Vec2 at) const;
    // `from` から `to` の点へ (始めは含まない)。行けない: 空で `ok` が false。
    std::vector<SideStep> FindPath(int from, int to, bool* ok = nullptr) const;

private:
    std::vector<Vec2> nodes_;
    std::vector<std::vector<SideLink>> links_;
};

// 跳ぶ道の上の点 (t: 0 .. 1)。`apex` を通る放物線。
Vec2 SideArc(Vec2 a, Vec2 b, float apex, float t);

}  // namespace rm::navigation
