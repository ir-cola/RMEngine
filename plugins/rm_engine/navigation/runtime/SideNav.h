#pragma once
// ナビゲーション - 横から見る 2D (横スクロール) の足場の網。ナビメッシュは使わない。純粋。tests/TestNavigation.cpp。
// 設計 docs/NAVIGATION.md 17-4・18 章。
//
//   1. 固いもの (多角形。凸でなくてよい) を細かいマスに塗る。片側だけの形 (すり抜け床・一方通行の壁) は向きも塗る
//   2. 立てるマス (下が固いかすり抜け床で、体の幅と高さが空いている) を点にする
//   3. 点のつながり: 歩く (隣の列。1 段の上り下りも)・落ちる (足場の端から下へ。一方通行)・
//      跳ぶ (放物線。高さと距離の中で、体がどこにも当たらないとき。すり抜け床は下から抜けて上に乗れる)・
//      降りる (すり抜け床の上から、その床を抜けて真下へ)・登る (はしごの下と上の足場の間。途中のすり抜け床も抜ける)
//   4. 坂: 足元は形の本当の高さ (マスの階段ではない)。段差と坂は 2 つの点の真ん中の高さで見分ける。登れる坂より急な坂は
//      下りだけ (滑る)。坂の横では体の箱を坂の高さまで上げて見る (箱の角が坂に当たって立てない、を避ける)
//   5. 道は A*。重力は下 (-Y) の向き
//
// 片側だけの形の決まり (docs/ONE_WAY.md と同じ考え): 受け止める側 (上・下・左・右の近い方) から入ってくる体だけを止める。
// もう重なっている形は止めない (深く入った物は抜ける)。立つのは上向きの形の上だけ。

#include "base/Math.h"

#include <cstdint>
#include <span>
#include <vector>

namespace rm::navigation {

struct SideParams {
    float radius = 0.3f, height = 1.f;  // 体 (足元から上へ height、左右に radius)
    float jumpHeight = 2.5f;            // 足元から跳べる高さ
    float jumpDistance = 3.f;           // 横に跳べる距離
    float dropHeight = 8.f;             // 落ちてよい高さ
    float cell = 0.25f;                 // 細かさ
    float maxSlope = 45.f;              // 登れる坂 (度)。これより急な坂は下りだけ (滑る)
};

// 固いもの 1 つ (平面の x, y)。`oneWayUp` が (0, 0) でない: 片側だけ。受け止める側の向き (長さは何でもよい)。
struct SideSolid {
    std::vector<Vec2> outline;
    Vec2 oneWayUp{0, 0};
};

// 動く床 (docs/NAVIGATION.md 18-4)。上の面は向きを変えずに動く前提。
struct SidePlatform {
    int id = 0;               // 持ち主の印 (エンティティ。網は中を見ない: 動く者が今の位置を読むのに)
    std::vector<Vec2> track;  // 上の面の真ん中が通る所 (道に沿って細かく、道の順に)
    bool closed = false;      // 輪 (最後の点から最初の点へもつながる)
    float half = 0.5f;        // 上の面の半分の幅
    Vec2 top{0, 0};           // 持ち主の原点から上の面の真ん中まで (動く者が使う)
};

struct SideInput {
    std::vector<SideSolid> solids;
    // はしご (平面の多角形。囲む長方形を使う: 真ん中の X を上り下りする)。
    std::vector<std::vector<Vec2>> ladders;
    // 動く床 (足場の網には固い物として入れない: 乗り場と「乗る」だけ)。
    std::vector<SidePlatform> platforms;
};

// 降りる (Drop) は落ちるの仲間: すり抜け床の上から、真下の足場へ。
// 登る (Climb): 横に歩いてはしごの X へ → 縦に登る / 降りる → 横に歩いて次の点へ。
// 滑る (Slide): 登れる坂より急な坂を下る (まっすぐ。下りだけ)。
// 乗る (Ride): 乗り場で動く床を待ち、乗って運ばれ、降り場で降りて次の点へ歩く。
enum class SideMove : uint8_t { Walk, Jump, Fall, Drop, Climb, Slide, Ride };

// 道の 1 歩: 次の点 (足元) へ、`move` で。跳ぶときは `apex` (一番高い所の Y)、登るときは `ladderX` (はしごの X)、
// 乗るときは `platform` (動く床の SidePlatform::id)。
struct SideStep {
    Vec2 to{0, 0};
    SideMove move = SideMove::Walk;
    float apex = 0;
    float ladderX = 0;
    int platform = 0;
};

struct SideLink {
    int to = 0;
    SideMove move = SideMove::Walk;
    float cost = 0;
    float apex = 0;
    float ladderX = 0;
    int platform = 0;
};

// はしごの範囲を登れる足場の高さ (足元)。下と上の端からこの体の高さの割合まで離れていてよい (はしごが床から少し浮いている・
// 足場の少し下で終わる)。
inline constexpr float kLadderReach = 0.5f;

class SideGraph {
public:
    // `min` .. `max`: 調べる長方形。
    static SideGraph Build(const SideInput& input, Vec2 min, Vec2 max, const SideParams& params);
    // 全部固い多角形だけ。
    static SideGraph Build(const std::vector<std::vector<Vec2>>& solids, Vec2 min, Vec2 max, const SideParams& params);

    size_t Nodes() const { return nodes_.size(); }
    Vec2 Node(int i) const { return nodes_[static_cast<size_t>(i)]; }
    const std::vector<SideLink>& Links(int i) const { return links_[static_cast<size_t>(i)]; }
    // この点はすり抜け床の上か。
    bool OnOneWay(int i) const { return oneWay_[static_cast<size_t>(i)] != 0; }
    // 歩いてつながる足場の組の番号 (点ごと)。
    const std::vector<int>& Groups() const { return groups_; }
    // `at` (足元) に一番近い点。下にある足場を先に。無い: -1。
    int Nearest(Vec2 at) const;
    // `from` から `to` の点へ (始めは含まない)。行けない: 空で `ok` が false。`avoid`: 乗らない動く床 (SidePlatform::id)。
    std::vector<SideStep> FindPath(int from, int to, bool* ok = nullptr, std::span<const int> avoid = {}) const;
    // 動く床 (Build に渡したもの)。無い id: null。
    const SidePlatform* Platform(int id) const;
    const std::vector<SidePlatform>& Platforms() const { return platforms_; }
    const SideParams& Params() const { return params_; }

private:
    SideParams params_;
    std::vector<SidePlatform> platforms_;
    std::vector<Vec2> nodes_;
    std::vector<char> oneWay_;
    std::vector<int> groups_;
    std::vector<std::vector<SideLink>> links_;
};

// 動く床の乗り場: 上の面の高さと足元の違いがこれまで (1 段: 床に上がる・下りる) で、
// 上の面の真ん中から横にこれまで (床の半分の幅 + 体の半径 + 1 マス) なら、乗り降りできる。網と動く者で同じ値を使う。
float SideRideLevel(const SideParams& p);
float SideRideReach(const SideParams& p, const SidePlatform& platform);

// 跳ぶ道の上の点 (t: 0 .. 1)。`apex` を通る放物線。
Vec2 SideArc(Vec2 a, Vec2 b, float apex, float t);
// 1 歩の形を折れ線で (`from` は入れずに、その後の点を `out` に足す)。線を描く所 (地図・シーンビュー) が使う。
// 跳ぶ: 弧を `arc` 個に・落ちる: 端から出て下へ・登る: はしごへ、縦に、次の点へ・歩く / 降りる / 滑る / 乗る: まっすぐ。
void SideStepPoints(Vec2 from, const SideStep& step, std::vector<Vec2>& out, int arc = 10);

}  // namespace rm::navigation
