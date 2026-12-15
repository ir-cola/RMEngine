#pragma once
// コネクター 天候 × 気候 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY から呼ぶ):
// 気候の気温と湿り気から、天候の「場所ごとの降り方」(WeatherPlace.h) に答える。設計: docs/CLIMATE.md。
//   - 雨粒と雪の 1 粒ずつ: カメラのまわりの格子 (天候の口 rm_engine.weather.place)
//   - Play の間の今の天候 (霧など): カメラのいる所を、数秒かけて Weather::placeSnow / placeMore に
//     (システム「天候 × 気候」: 天候のシステムの前)
//   - Play の間の濡れと積雪: カメラのまわりの地図のマスごと (weather::PlaceCellsFor。同じシステム)
//   - 気候の地図に描いた雨雲: その場所だけ降る量 (WeatherPlace::local。シーンの降水量が 0 でも降る。
//     雨か雪かはその場所の気温)。シーン全体の雨は天候の「降水量」(インスペクター)
//   - 気候の地図に塗った雲: Play の間、カメラのいる所の雲 (Weather::placeClouds / placeCloudShare)
//   - 空に描く雲の地図 (天候の口の clouds: 空を描くたび、エディターでも): 塗った雲と、描いた雨雲の降る量。
//     天候は降る所の上に、降る量に比例した雨雲を描く (雨雲の無い所には降らない)
//   - その地図の降るマスの雪の割合 (天候の口の cloudSnows: 遠くの雨の幕を雪にする。地面の高さの気温で: 山の上は雪)
//   - 気候の地図に塗った天気の地域 (段階 3): その場所の土地の天気 (WeatherPlace::own。天気予報で時間とともに変わる)。
//     粒・濡れと積雪・カメラのいる所 (Weather::placeOwn)・空の雲の地図のマスごと (PlaceClouds::owns ...)・スクリプト (口の at)

#include "core/RuntimeRegistry.h"
#include "rm_engine/climate/runtime/Climate.h"
#include "rm_engine/weather/runtime/Weather.h"
#include "rm_engine/weather/runtime/WeatherPlace.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace rm::weather_x_climate {

void RegisterRuntime(RuntimeRegistry& registry);

// 気温 (℃) -> 降るもののうち雪の割合: +2 ℃ 以上は 0 (雨)、-1 ℃ 以下は 1 (雪)、間はなめらかに (みぞれ)。
float SnowShareOf(float celsius);
// 湿り気 (%) -> 降水量の倍率: 0 % で 0 (降らない)、50 % で 1、100 % で kPlaceMostMore (1.5)。
float MoreOf(float humidity);
// 気温・湿り気・描いた雨雲・天気の地域 -> 降り方 (雪の割合 = SnowShareOf、倍率 = MoreOf、
// その場所だけ降る量 = 雨雲の割合 x 降る量、土地の天気 = 天気の地域の割合と天気 (目盛りを 0 .. 1 に)、塗った雲)。
weather::WeatherPlace PlaceOf(const climate::ClimateHere& c);
// シーンのどこかで、その場所だけ降る量の一番多いもの (0 .. 1: 描いた雨雲の降る量)。
float MostLocalOf(const game_production::Scene& scene);
// `value` を `to` へ `dt` 秒ぶん近づける (約 2 秒で 63 %)。
void ApproachValue(float& value, float to, float dt);
// カメラのいる所の降り方へ、`dt` 秒ぶん近づける (ApproachValue。まだ無い (< 0): すぐにその値)。
void Approach(float& placeSnow, float& placeMore, float& placeLocal, const weather::WeatherPlace& to, float dt);
// カメラのいる所の土地の天気へ、`dt` 秒ぶん近づける (ApproachValue。`first`: すぐにその値)。天気の量は地域にいる (to.weight > 0)
// ときだけ動き、ほとんど外 (割合 0.001 以下) から入ったときはすぐにその量 (割合だけがなめらかに上がる)。
void ApproachOwn(weather::OwnWeather& own, const weather::OwnWeather& to, float dt, bool first);
// カメラのいる所の塗った雲 (割合 `weight`・量 `amount`) へ近づける (まだ無い (placeClouds < 0): すぐに)。
// 量は、塗った所にいるときだけ動かす (割合 0 の所の量は意味が無い)。
void ApproachClouds(float& placeClouds, float& placeShare, float weight, float amount, float dt);
// 描いた雲と雨雲を運んだ風 (x, z。m): 天候が Play の間に足し合わせた風 (Weather::driftX / Z)。天候が無い: 0。
// 描いた雲と雨雲は、描いた所から風下へこの分だけ動いた所にある (強い風ほど速く動く)。
Vec2 CloudDriftOf(const game_production::Scene& scene);
// 場所 `xz` の、描いた雲と雨雲 (風で運ばれた分を戻した所を読む)。雨雲は点で読む (描いた境目の外へにじませない)。
void DriftedClouds(const climate::ClimateField& field, Vec2 xz, Vec2 drift, climate::ClimateHere& here);
// カメラ `eye` のまわりの雲の地図の最初のマス (気候の地図の上のマスの番号。マス i の真ん中は (番号 + i + 0.5) x マス)。
// マスは気候の地図の上でそろえる: 風で運ばれた分 `drift` を戻した所 (eye - drift) のマスが地図の真ん中。だから
// 雲が流れても、カメラがマスをまたがない間は同じ番号 (同じ中身の地図: 作り置ける - 2026-12-09)。
struct CloudCorner {
    int64_t x = 0, z = 0;
    bool operator==(const CloudCorner&) const = default;
};
CloudCorner CloudCornerOf(Vec3 eye, Vec2 drift);
// カメラ `eye` のまわりの雲の地図 (weather::PlaceClouds) を `field` から書く: マスの真ん中のまわり 1 マス
// 四方の、塗った雲の割合と量・その場所だけ降る量 (雨雲の割合 x 降る量)。マスは CloudCornerOf のもの (気候の地図の上)
// で、ワールドでは風で運ばれた分 `drift` だけずれた所 (firstX = (番号 + 0.5) x マス + drift.x)。key は 0 (作り置きは口の clouds)。
// 雲も雨雲も天気の地域も描いていない地図: 空にする (天気の地域だけ: 雲と雨雲は 0 の地図。土地の天気は OwnCloudsFor)。
void CloudMapFor(weather::PlaceClouds& out, const climate::ClimateField& field, Vec3 eye, Vec2 drift = {0, 0});
// 雲の地図 `map` (一辺 `n` マス、1 マス `cell` m。CloudMapFor が書いたもの) の、降るマス (rains > 0) の雪の割合を map.snows に
// (並びは rains と同じ。降らないマスは 0)。降る雨粒と雪と同じ決め方: マスの真ん中の気温の SnowShareOf (気温は風で運ばない)。
// 気温を聞く高さは `heights` (n x n: マスの地面の高さ) のそのマスの値、`heights` の数が合わない (空) ときは `y`。
// 地図の rains の数が n x n でない: snows は空。
void CloudSnowsFor(weather::PlaceClouds& map, int n, float cell, const climate::ClimateField& field, std::span<const float> heights, float y);
// 濡れと積雪の地図のマス (一辺 `n`、行が z) の気温を聞く高さ: 地面のあるマス (`ground`) はその地面の高さ。地面の無いマス
// (地形の外・穴) は、上下左右にたどって一番近い地面のあるマスの高さ (同じ近さならたどった順の早いもの)。どのマスにも地面が
// 無い: `none` (気候の「基準の高さ」)。カメラの高さは使わない (2026-12-07: 地形の外のマスがカメラの高さで、カメラを上げると
// 全部白くなった - ROADMAP 5)。`ground` の数が n x n でない: 空。
std::vector<float> CellHeights(std::span<const std::optional<float>> ground, int n, float none);
// 天気の地域の割合の格子 (空の雲の地図の土地の天気のもと): ワールドに固定のマス (一辺 kCloudMapCell)、最初のマス (x, z) から
// 一辺 n マス。マスの真ん中の、地域ごとの割合 (PaintTables::RegionWeights。マスごとに regions 個: Regions() の並び)。
// 地図の中身と最初のマスだけで決まる (作り置ける。天気予報の今の天気は入らない)。
struct RegionGrid {
    int64_t x = 0, z = 0;
    int n = 0;
    size_t regions = 0;
    std::vector<float> weights;
};
// カメラ `eye` のまわりの RegionGrid (地域が無い: 空)。
RegionGrid RegionGridFor(const climate::PaintTables* tables, Vec3 eye);
// 雲の地図 `map` (マスの真ん中が firstX / Z から kCloudMapCell おき) の owns / ownClouds / ownRains を、格子 `grid` (マスの真ん中の入る
// 格子のマス。外は一番近いマス) と地域の今の天気 `now` (Regions() の並び) から書く。地域が無い・数が合わない: 空にする。
void OwnCloudsFor(weather::PlaceClouds& map, const RegionGrid& grid, std::span<const climate::RegionWeather> now);

}  // namespace rm::weather_x_climate
