#pragma once
// 地形 - 筆の計算 (docs/TERRAIN.md 5-1)。純粋 (ファイルも GPU も画面も使わない)。tests/TestTerrain.cpp でテストする。
//
//   重み     中心からの距離 d で w = 1 (縁のやわらかさの内側) 〜 0 (半径)。間はなめらかな段 (smoothstep)
//   判子     押した所に 1 つ。押したまま動かすと、なぞった線の上に半径の 3 割ごと (kStampSpacing)。止めている間は
//            1 秒に kStampsPerSecond 回、その場所に (どちらもフレームの速さで結果が変わらない: StrokePath)
//   操作     上げる   h += 強さ x w x 1 回の量 (半径 x kRaisePerRadius)。反対 (Shift) で下げる
//            下げる   h -= 同じ。反対で上げる
//            ならす   h を まわり 3 x 3 の点の平均へ 強さ x w だけ寄せる (平均は判子の前の高さで)
//            平ら     h を 決めた高さへ 強さ x w だけ寄せる
//            穴       w > 0.5 の点を穴にする。反対で穴を消す
//            塗る     選んだ層 (BrushSettings::layer) の重みを 強さ x w x 255 だけ増やし、ほかの層を減らす (合計 255:
//                     Splat.h の AddWeight)。反対 (Shift) でその層を薄くする (ほかの層へ。ほかが無ければ 1 つ目の層へ)
//            草木     選んだ草木の種類 (BrushSettings::foliage) の濃さを 強さ x w x 255 だけ増やす。反対で減らす (Foliage.h)
//            1 本ずつ 判子ごとに、筆の中の乱数の場所に 1 本置く (同じ種類の 1 本ずつの草木から間隔より近い所・穴には置かない。
//                     向きと大きさは BrushSettings の種類の値でばらす)。反対で筆の中のその種類の 1 本ずつの草木を消す
//   高さは高さの範囲 (low / high) に切り詰め、16 ビットに丸めた値で持つ (ファイルと同じ: Undo の後も同じ値)。
//
// 判子は区画を書き換えない: 変わった区画を新しい写し (新しい版) に差し替え、前の写しを返す (Undo が持つ前の区画・
// 作業スレッドが持つ写しはそのまま)。区画をまたいでよい (点は持ち主の区画に書く)。

#include "base/Math.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace rm::terrain {

enum class BrushTool : int { Raise = 0, Lower = 1, Smooth = 2, Flatten = 3, Hole = 4, Paint = 5, Foliage = 6, Plant = 7 };
inline constexpr int kBrushTools = 8;

inline constexpr float kStampSpacing = 0.3f;     // なぞった線の上の判子の間 (半径の割合)
inline constexpr float kStampsPerSecond = 10.f;  // 止めている間の判子 (1 秒に)
inline constexpr float kRaisePerRadius = 0.05f;  // 上げる / 下げる の 1 回の量 (強さ 1・真ん中で、半径のこの割合 m)
inline constexpr float kMinBrushRadius = 0.1f, kMaxBrushRadius = 1000.f;

struct BrushSettings {
    float radius = 8.f;     // m
    float strength = 0.4f;  // 0..1
    float soft = 70.f;      // 縁のやわらかさ (%: 0 = くっきり、100 = 中心からなめらか)
    float target = 0.f;     // 平らにする高さ (m。地形の角の高さから)
    int layer = 1;          // 塗る層の番号 (TerrainLayer::id)
    // 草木・1 本ずつ (段階 6): 種類の番号 (TerrainFoliage::id) と、その種類 (.rmfoliage) の間隔・大きさの幅・向きをばらすか。
    int foliage = 1;
    float spacing = 4.f;
    float scaleMin = 1.f, scaleMax = 1.f;
    bool randomYaw = true;
};

// 中心から `distance` m の重み (0..1)。
float BrushWeight(const BrushSettings& b, float distance);

// 押してから離すまでのなぞり方: 判子の場所を出す (地形の (x, z))。
class StrokePath {
public:
    // 押した所 (最初の判子)。
    std::vector<Vec2> Begin(Vec2 at);
    // 今の場所 `at` へ動いた・`dt` 秒たった: 新しい判子の場所。`spacing` m ごと (前の判子から線に沿って測る)。
    // 判子の後 1 / kStampsPerSecond 秒動かなければ (判子の間隔より動かなければ)、今の場所にもう 1 つ。
    std::vector<Vec2> Move(Vec2 at, float dt, float spacing);
    bool Started() const { return started_; }

private:
    bool started_ = false;
    Vec2 cursor_{};       // 前に受けた場所
    float traveled_ = 0;  // 前の判子から線に沿って動いた m
    float waited_ = 0;    // 前の判子からの秒
};

// 判子 1 つで差し替えた区画: 番号 (TerrainData::chunks の中) と、差し替える前の写し。
struct ChunkSwap {
    int index = 0;
    std::shared_ptr<const TerrainChunk> before;
};

// 1 回のなぞり (押してから離すまで) が持ち越す端数: 点ごとに、丸めて書けなかった分 (高さ: m。塗る: 重み 0..1)。
// 判子ごとに 16 ビット (高さ) / 8 ビット (重み) に丸めるので、弱い筆・小さい筆は 1 回の量が半目盛りに届かず、何度押しても
// 何も変わらなかった (2026-12-04)。端数を次の判子に足せば、押し続けるうちに目盛りを越える。持つ値はいつも丸めた値のまま。
struct StampCarry {
    std::unordered_map<int64_t, float> rest;  // 点の番号 (pz x PointsX + px) -> 持ち越す分
};

// 地形の (x, z) に判子を 1 つ押す (`invert`: Shift。上げる <-> 下げる、穴を消す)。中身の変わった区画だけを新しい写しに
// 差し替え、その番号と前の写しを返す (何も変わらなければ空)。`carry`: なぞりの間の端数 (無ければ持ち越さない)。
std::vector<ChunkSwap> ApplyStamp(TerrainData& t, BrushTool tool, const BrushSettings& b, bool invert, Vec2 at, StampCarry* carry = nullptr);

// スクリプトが地形を変える (段階 10。スクリプトの RMTerrain.h): 筆の式 (ApplyStamp。縁のやわらかさは筆の初めの値) をそのまま
// 使う。`at` は地形の (x, z)、`radius` は m。
//   Raise / Lower    真ん中で `amount` m 上げる / 下げる (負: 反対)。1 回の量 (半径 x kRaisePerRadius) を超えれば判子を
//                    重ねる (kMaxScriptStamps まで。端数は持ち越す)
//   Smooth / Flatten 強さ `amount` (0..1) で 1 回。Flatten の高さは `target` (地形の角の高さから m)
//   Hole             穴を開ける (`invert`: 埋める)
// 塗る・草木は無し (空を返す)。差し替えた区画 (番号ごとに 1 つ、変える前の写し。番号の順) を返す。
inline constexpr int kMaxScriptStamps = 1000;
std::vector<ChunkSwap> ShapeTerrain(TerrainData& t, BrushTool tool, Vec2 at, float radius, float amount, float target, bool invert);

}  // namespace rm::terrain
