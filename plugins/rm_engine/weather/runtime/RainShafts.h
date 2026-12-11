#pragma once
// 天候 - 遠くの雨の幕 (2026-11-26): 雨粒はカメラのまわり (kRainBox の箱) にしか描かないので、少し離れると
// 描いた雨雲の下の雨が見えなかった。雨の降るマス (雲の地図のその場所だけ降る量) ごとに、雨雲の層 (カメラの
// kRainCloudHeight m 上) から地面の下まで、縦に流れる筋の入った半透明の板 (カメラの方へ縦の軸で回す) を立てる。
// 近く (雨粒の見える所) では消え、離れるほど見える。濃さは降る量で決まり、風下へ傾く。雪の降る所 (気候が決める) は
// 白いもやの幕 (2026-12-09)。
//
// 純粋 (I/O も描画もしない)。描くのは WeatherDraw.cpp。tests/TestWeather.cpp の Weather_RainShafts。

#include "base/Math.h"
#include "rm_engine/weather/runtime/WeatherPlace.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace rm::weather {

inline constexpr float kShaftReach = 1500.f;        // カメラからこの距離 (真上から見て) まで立てる (m)
inline constexpr float kShaftNear = 10.f;           // これより近いマスには立てない (雨粒が見える)
inline constexpr size_t kMostShafts = 2000;         // 板の数の上限 (近いものから)
inline constexpr float kLeastRainForShaft = 0.02f;  // これより少なく降る所には立てない
inline constexpr float kShaftFall = 9.f;            // 傾き: 風 (m/s) をこの落ちる速さ (m/s) で割った分だけ風下へ (雨)
inline constexpr float kSnowShaftFall = 4.f;        // (雪: ゆっくり落ちるので、風下へ大きく流れる)
// 板の幅 (マスの何倍)。横の濃さは 1 - smoothstep(0, 1, |u|) (真ん中が濃く、端へなめらかに 0): 隣のマス (1 マスおき) の板と
// 足すと、どこでも同じ濃さになる (s(p) + s(1 - p) = 1)。前の 1.4 倍・端だけ薄くする形は、板の重なる所が 2 割ほど濃くなり、
// 等間隔の縦の帯に見えた。
inline constexpr float kShaftWidthCells = 2.f;
// 板 1 枚のアルファ (降る量 1、マスの 1 列ぶん。降る量の 2 乗を掛ける: ShaftLookOf)。外から見ると、大雨は 4 割ほどから 6 割ほどの
// 灰色の幕、雨 (60 %) は 1 割ほどから 3 割ほどの薄い灰色、小雨 (20 %) はほとんど見えない。雪は同じ量でも薄い (白いもや)。
// (横の濃さの形の 1 列の和は 1)
// (2026-12-09: 0.07 だと、描いた幅の雨雲の下の幕がほとんど見えなかった。0.2 にすると、広く描いた雨の所を外から見ると
//  奥まで重なってどしゃぶりのように見えた - どちらも画面で確かめた。奥の板は kShaftFrontFrom から薄れる)
inline constexpr float kRainShaftAlpha = 0.2f;
inline constexpr float kSnowShaftAlpha = 0.13f;
// 奥の板を薄れさせる: 板からカメラの方へ kShaftFrontSteps マスまで見て、前にある降るマスを数える (この板より少なく降るマスと
// 小雨のマスは、その割合だけ)。kShaftFrontFrom マスで薄れ始め、kShaftFrontTo マスで消える。広い雨の所を外から見ても、手前の数マスの
// 濃さで止まる (奥まで重ねると、どの降る量も灰色の壁になった)。
inline constexpr int kShaftFrontSteps = 10;
inline constexpr float kShaftFrontFrom = 3.f;
inline constexpr float kShaftFrontTo = 6.f;
inline constexpr float kShaftFrontRain = 0.4f;  // (前のマスはこの降る量で 1 つ。少ないほど少なく数える: 小雨はほぼ透ける)

// 雨の幕 1 枚: 地面の所 (x, z)、幅 (m)、降る量 (0 .. 1)、雪の割合 (0: 雨 .. 1: 雪)、板の数の上限で切る遠さの近くで
// 薄れる分 (1: そのまま .. 0)、模様の種。
struct RainShaft {
    float x = 0, z = 0;
    float width = 1;
    float rain = 0;
    uint32_t seed = 0;
    float snow = 0;
    float fade = 1;
};
// 雲の地図 `map` (一辺 `cells` マス、1 マス `cell` m) の、その場所だけ降る量のあるマスに 1 枚ずつ。カメラ `eye` から
// kShaftNear .. kShaftReach m (真上から見て)、近いものから kMostShafts 枚まで、並びは遠い順 (後ろから描く)。
// 手前に降るマスが多い板は薄れ、消えた板は入れない (kShaftFrontFrom)。
// 雪の割合は map.snows (数が合わない・空: 雨)。上限で切ったときは、切った遠さの 7 割から先を薄れさせる (幕が輪の形で
// ぷつりと切れない)。模様の種は気候の地図の上のマスの番号 (ワールドの場所 - map.driftX / Z) から (カメラが動いても、
// 雲が風で流れても同じ)。地図の数が合わない: 空。
void RainShaftsOf(const PlaceClouds& map, int cells, float cell, Vec3 eye, std::vector<RainShaft>& out);

// 幕 1 枚の見た目: 板 1 枚のアルファと、光 (雨雲の下の光) に掛ける明るさ。降る量 `rain` と雪の割合 `snow` から。
// アルファは降る量の 2 乗 (小雨は遠くからほとんど見えない・雨は薄い灰色・大雨ははっきり灰色)。雨は強いほど暗い灰色、雪は白く明るい
// (みぞれは間)。おかしな値: 0 (雨) にそろえる。
struct ShaftLook {
    float alpha = 0;
    float tone = 1;
};
ShaftLook ShaftLookOf(float rain, float snow);

// 描く三角形の頂点: 場所、板の上の場所 (u: -1 .. 1 横、v: 0 下 .. 1 上)、板 1 枚のアルファ (ShaftLookOf x fade)・模様の種・
// カメラからの距離 (m)・雪の割合、明るさ (ShaftLookOf)。
struct ShaftVertex {
    Vec3 position;
    float u = 0, v = 0;
    float alpha = 0, seed = 0, away = 0, snow = 0;
    float tone = 1;
};
// 板ごとに、カメラの方へ縦の軸で回した長方形 (三角形 2 つ・頂点 6 個): 下 `bottom` から上 `top` (高さ m)、
// 上の端は風 `wind` (m/s、x z) で風上へずらす (雨は風下へ流れて落ちる。雪はもっと: kSnowShaftFall)。
void ShaftQuads(std::span<const RainShaft> shafts, Vec3 eye, float bottom, float top, Vec2 wind, std::vector<ShaftVertex>& out);

// 幕を描くシェーダー (ShaftVS / ShaftPS。vs_4_0 / ps_4_0)。b4 に ShaftConstants、頂点は ShaftVertex。
// なめらかな値のノイズ (列の境目に段が出ない) の、雨は細く縦に長く速く落ちる筋、雪は大きくぼんやりした塊がゆっくり。
// 模様の濃淡は遠いほど弱い (ちらつかない)。横の端 (kShaftWidthCells)・上下の端・近く (雨粒の箱)・kShaftReach の近くで薄れる。
// 透ける (アルファで重ねる)。
extern const char kRainShaftHlsl[];
struct ShaftConstants {
    float viewProj[16];
    float light[4];  // rgb: 雨雲の下の光 (日なたより暗い: 空の光と、少しの太陽)
    float look[4];   // x: 秒、y: 消えきる近さ (m)、z: 見え始める距離 (m)、w: 薄れきる遠さ (kShaftReach)
};
static_assert(sizeof(ShaftConstants) % 16 == 0);
static_assert(sizeof(ShaftVertex) == 40, "ShaftIn と合わせる");

}  // namespace rm::weather
