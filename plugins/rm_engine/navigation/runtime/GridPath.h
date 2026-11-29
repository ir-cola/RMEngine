#pragma once
// ナビゲーション - マス目の道 (マスごとに動くゲーム: RPG・戦略・倉庫番)。ナビメッシュは使わない。純粋
// (描画もシーンも知らない)。tests/TestNavigation.cpp。設計 docs/NAVIGATION.md 5-4。
//
//   向き    4 (上下左右) / 8 (斜めも) / 16 (斜めと、桂馬のような (±1, ±2)・(±2, ±1))
//   角      斜めと桂馬は、線が通るマスが全部通れるときだけ (壁の角をすり抜けない)
//   費用    1 マス進む長さ x 入るマスの費用 (桂馬は通るマスの費用の平均)。費用 1 より小さい値は 1、0 以下は通れない
//   同じ費用のときはいつも同じ道 (足した順で比べる)

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace rm::navigation {

struct GridCell {
    int x = 0, y = 0;
    bool operator==(const GridCell&) const = default;
};

enum class GridDirections { Four = 4, Eight = 8, Sixteen = 16 };

// マスの費用 (0 以下: 通れない)。範囲の外は呼ばれない。
using GridCost = std::function<float(GridCell)>;

struct GridQuery {
    GridCost cost;
    GridDirections directions = GridDirections::Four;
    GridCell min{0, 0}, max{0, 0};  // 探す範囲 (両端を含む)
    int maxNodes = 200'000;         // 広げるマスの上限 (超えたら見つからない)
};

// `from` から `to` へ通るマス (両端を含む。1 歩ずつ。桂馬は 2 マス先)。行けないときは空。
std::vector<GridCell> FindGridPath(GridCell from, GridCell to, const GridQuery& q);
// 2 つのマスの真ん中を結ぶ線が通るマス (始めと終わりを含む。角をちょうど通るときは両側のマスも)。
std::vector<GridCell> GridLineCells(GridCell a, GridCell b);
// まっすぐ行ける (線が通るマスが全部通れる)。
bool GridLineClear(GridCell a, GridCell b, const GridQuery& q);
// 見通せるマスを飛ばして点を減らす (自由に動くとき)。費用の高いマスを通る近道はしない (費用 1 のマスだけを飛ばす)。
std::vector<GridCell> SmoothGridPath(const std::vector<GridCell>& path, const GridQuery& q);
// 1 歩で通るマス (`from` を除き、`to` を含む)。
std::vector<GridCell> GridStepCells(GridCell from, GridCell to);

// マスの予約: 今いるマスと次に入るマスを取る。ほかの持ち主のマスは取れない (マス目ではよけるの代わり)。
class GridReservations {
public:
    // `cells` が全部空いている (か自分の物) なら全部取って true。1 つでもほかの物なら何も取らない。
    bool Reserve(const std::vector<GridCell>& cells, int owner);
    void Release(GridCell cell, int owner);
    void ReleaseAll(int owner);
    // 持ち主 (0: 空き)。
    int Owner(GridCell cell) const;
    void Clear() { cells_.clear(); }

private:
    static uint64_t Key(GridCell c) { return (static_cast<uint64_t>(static_cast<uint32_t>(c.x)) << 32) | static_cast<uint32_t>(c.y); }
    std::unordered_map<uint64_t, int> cells_;
};

}  // namespace rm::navigation
