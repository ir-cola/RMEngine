#pragma once
// ナビゲーション - 焼く: 三角形 (NavInput) と体の形 (NavAgent) と範囲から、ナビメッシュ (NavData) を作る。
// 中身は Recast (src/third_party/RecastNavigation。型はこのプラグインの .cpp の中だけ: 設計 docs/NAVIGATION.md 2 章)。
//
//   範囲を区画 (タイル: tileCells x tileCells マス) に分け、区画ごとに Recast の 7 段:
//     1 細かい箱 (ボクセル) に三角形を塗る       4 つながった床を領域に分ける
//     2 歩ける箱を選ぶ (坂・天井・段差)         5 縁をたどって線に (輪郭)
//     3 壁から半径の分だけ削る                  6 凸の多角形にする       7 細かい高さの三角形を足す
//   区画は互いに関係しないので、スレッドに並べる (CPU の数 - 1、多くて 8)。結果は区画の順に並べるので、
//   同じ入力ならスレッドの数によらず同じバイトになる (時刻も入れない)。
//
//   つなぎの線 (NavInput::links) は、始めのある区画に入れる (Detour のオフメッシュリンク)。
//   動く障害物を使う (obstacles) ときは、3 の後で高さの層 (DetourTileCache の層) にして持つ: ゲームの中で
//   障害物のまわりの区画だけを、層から作り直す (4 から後はそのとき)。
//   変わった所だけ (previous): 区画ごとの指紋 (その区画に触れる三角形・エリアの形・つなぎの線・体の形) が前と同じ区画は、
//   前に焼いた物をそのまま使う (全部焼いたときと同じバイトになる)。
//   区画の四角だけ (only): ゲームの中で地形が変わった所。四角の外の区画は前の物のまま (指紋も数えない) なので、入力は四角の
//   まわり (CollectBounds) の物だけでよい。広い地形でも、変えた所のまわりだけを集めて焼く (docs/TERRAIN.md 12 章)。
//
// 作業スレッドで呼ぶ (エディターの「焼く」)。`stop` が立つと途中でやめて false (*error は空)。
// 純粋 (ファイルも描画もない)。tests/TestNavigation.cpp でテストする。

#include "rm_engine/navigation/runtime/NavTypes.h"

#include <functional>
#include <optional>
#include <stop_token>
#include <string>

namespace rm::navigation {

// 区画の四角 [x0, x1) x [z0, z1) (区画の番号)。
struct TileRect {
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    bool Empty() const { return x1 <= x0 || z1 <= z0; }
};

struct BakeOptions {
    NavAgent agent;
    NavBounds bounds;
    int tileCells = 64;            // 区画の一辺のマスの数
    int threads = 0;               // 0: CPU の数 - 1 (多くて 8)。1: このスレッドだけ
    bool obstacles = false;        // 動く障害物を使う (区画が層を持つ)
    const NavData* previous = nullptr;  // 前に焼いた物 (変わった区画だけ焼く。形が合わなければ全部)
    int* bakedTiles = nullptr;     // 焼いた区画の数 (前の物を使った区画は数えない)
    float autoDrop = 0;            // 自動のつなぎの線 (AutoLinks.h): 飛び降りる高さの上限 (0: 作らない)
    float autoGap = 0;             // ... 跳び越えるすき間の上限
    // 区画の四角だけを焼き直す (上の「区画の四角だけ」)。`previous` が要る (形が合わない・無い: 焼かずに false)。
    // つなぎの線は前の物 (previous->links) のまま (入力の links は見ない)。自動のつなぎの線は作り直さない。
    std::optional<TileRect> only;
};

// 区画の数の上限 (細かすぎる・広すぎるときは焼かずに理由を返す)。
inline constexpr int kMaxTilesPerSide = 512;

// 体の形の値を、焼けるように直したもの (負・0・NaN を既定へ、細かさを下限へ)。
NavAgent Sanitized(const NavAgent& a);

// 焼いた物 `d` の区画のうち、焼いた形がワールドの箱 `box` (x, z) の中の物で変わりうる区画の四角 (区画のまわりの縁 - 体の
// 半径 + 3 マス - の分も見る)。触れない: 空の四角。
TileRect TilesTouching(const NavData& d, const NavBounds& box);
// 区画の四角 `r` を焼き直すのに要る入力の範囲 (ワールド: 四角と縁を、焼いた範囲で切った物。高さは `d` の範囲のまま)。
NavBounds CollectBounds(const NavData& d, const TileRect& r);

// `progress(済んだ区画, 全部の区画)` は作業スレッドのどれかから呼ばれる (null 可)。
// 歩ける所が 1 つも無いときも true (out.tiles が空)。
bool Bake(const NavInput& input, const BakeOptions& options, std::stop_token stop, const std::function<void(int, int)>& progress, NavData& out,
          std::string* error);

}  // namespace rm::navigation
