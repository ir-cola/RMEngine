#pragma once
// 天候 - 場所ごとの降り方の口: 降るもののうち、その場所でどれだけ雪になるか (残りは雨) と、降る量の倍率と、
// その場所だけ降る量 (雨雲: シーンの降水量が 0 でも降る)。
// 天候はここに答える者を知らない (今はつなぎ「天候 × 気候」が気温と湿り気から答える。docs/CLIMATE.md)。
//
//   static const weather::WeatherPlaceInfo kPlace{&Grid};
//   registry.Contribute(weather::kWeatherPlacePoint, kPlace);
//
// 答える者がいるとき:
//   - 雨粒と雪の 1 粒ずつが、自分の場所の割合で出るか消えるかを決める (境目では両方が混ざる: みぞれ)。
//     割合はカメラのまわりの格子で渡す (WeatherDraw)
//   - Play の間の「今の天候」(霧・濡れ・積雪) は、答える者が Weather::placeSnow / placeMore に書く
//     (カメラのいる所。数秒かけて近づける)。そのあいだ「雪にする」は使わない

#include "base/Math.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"

#include <cstdint>
#include <vector>

namespace rm::weather {

struct Weather;

// RuntimeRegistry の口: 項目は WeatherPlaceInfo (static)。
inline constexpr char kWeatherPlacePoint[] = "rm_engine.weather.place";

// 土地の天気 (段階 3。今はつなぎ 天候 × 気候 が、気候の地図に塗った天気の地域から答える): その場所では、シーン全体の
// 天気の代わりにこの天気が `weight` の分だけ勝つ (境目ではなめらかに混ざる)。降水量は PlacedShare が、雲・霧・雷・
// 風の強さは TargetOf / NowOf (ApplyOwn) が混ぜる。量は 0 .. 1 (天候の各項目を 100 で割ったもの)、風は m/s。
struct OwnWeather {
    float weight = 0;     // 0: シーン全体の天気のまま .. 1: この天気
    float clouds = 0;     // 雲の量
    float rain = 0;       // 降水量 (雨と雪に分ける前。倍率 more を掛ける前)
    float fog = 0;        // 霧の量
    float lightning = 0;  // 雷 (0.5 より上で光る)
    float wind = 0;       // 風の強さ (m/s。向きはシーン全体のまま)
};

struct WeatherPlace {
    float snow = 0;  // 0: 雨 .. 1: 雪
    float more = 1;  // 降水量の倍率 (0: 降らない .. 1: そのまま .. 1.5 ほど: 多い)
    // その場所だけ降る量 (0 .. 1: 雨雲)。その場所で降る量 = max(土地の降水量 x more, local) (PlacedShare)。
    float local = 0;
    OwnWeather own;  // 土地の天気 (無い: weight 0)
    // 塗った雲 (その場所のまわりの、雲を塗った割合 0 .. 1 と、その雲の量 0 .. 1)。スクリプトの rm::Sky::WeatherAt が使う
    // (粒と濡れは読まない。カメラのいる所は Weather::placeClouds / placeCloudShare)。
    float cloudShare = 0;
    float clouds = 0;
};

// カメラのまわりの雲の地図 (空に描く。kCloudMapCells x kCloudMapCells マス、1 マス kCloudMapCell m: Weather.h)。
// 行が z (z の小さい行から)。マスの真ん中のまわり 1 マス四方の、雲を塗った割合 (shares: 0 .. 1)・塗った所の
// 雲の量 (amounts: 0 .. 1)・その場所だけ降る量 (rains: 0 .. 1: 雨雲)。最初のマスの真ん中が (firstX, firstZ)。
// 空のまま: 地図が無い (空の雲はどこも同じ)。
// snows: 降るマスの、降るもののうち雪の割合 (0: 雨 .. 1: 雪。間はみぞれ。並びは rains と同じ。降らないマスは 0)。
// 答える者の cloudSnows が書く (遠くの幕を雪にする)。空: みな雨。
// driftX / Z: 地図を作ったときの、雲を運んだ風 (Weather::driftX / Z)。マスの気候の地図の上の場所は
// (firstX + i x マス - driftX, ...): 答える者はマスを気候の地図の上でそろえる (雲が流れても中身は同じで、firstX が動くだけ)。
// key: 地図の中身の印 (0: 無い)。同じ key の地図は同じ中身 (firstX / Z と drift だけが違ってよい): 受け取る側は、
// それから作るもの (空の雨雲の広がり CloudSpreadOf・遠くの幕の雪の割合) を作り置ける。答える者は、渡された `out` の
// key がもう今の地図のものなら、中身を書き直さない (場所 firstX / Z と drift だけ直す。snows はそのまま)。
// owns / ownClouds / ownRains: マスの真ん中の、土地の天気 (OwnWeather の weight・clouds・rain。並びは rains と同じ)。
// 天気予報で時間とともに変わるので key に入らない (受け取る側は作り置かない。答える者は毎回書く)。空: 土地の天気は無い。
struct PlaceClouds {
    float firstX = 0, firstZ = 0;
    std::vector<float> shares, amounts, rains;
    std::vector<float> snows;
    float driftX = 0, driftZ = 0;
    uint64_t key = 0;
    std::vector<float> owns, ownClouds, ownRains;
};

// 雲の地図のマス `k` で、場所で決まって降るもの (0 .. 1): 描いた雨雲 (rains) と、土地の天気の雨 (owns x ownRains) の多いほう。
// 遠くの雨の幕 (RainShafts) と、その雪の割合 (答える者の cloudSnows) が使う。マスが無い: 0。
inline float PlaceFallsAt(const PlaceClouds& map, size_t k) {
    auto unit = [](float v) { return v > 0 && v < 1e30f ? (v < 1 ? v : 1.f) : 0.f; };
    const float drawn = k < map.rains.size() ? unit(map.rains[k]) : 0.f;
    if (k >= map.owns.size() || k >= map.ownRains.size() || map.owns.size() != map.rains.size()) return drawn;
    const float land = unit(map.owns[k]) * unit(map.ownRains[k]);
    return drawn > land ? drawn : land;
}

struct WeatherPlaceInfo {
    // `center` を真ん中に、真上から見て `step` m おきに `count` x `count` 点 (高さは center.y) の降り方を
    // `out` に (行が z、列が x。z の小さい行から)。
    void (*grid)(const game_production::Scene& scene, Vec3 center, float step, int count, WeatherPlace* out) = nullptr;
    // シーンのどこかで、その場所だけ降る量 (local) の一番多いもの (0 .. 1)。粒をどれだけ用意するか。null: 0。
    float (*mostLocal)(const game_production::Scene& scene) = nullptr;
    // カメラ `eye` のまわりの雲の地図を `out` に (描いた雲も雨雲も無い: 空のまま)。null: 地図は無い。
    // 空を描くたびに呼ぶ (エディターのシーンビューでも)。
    void (*clouds)(const game_production::Scene& scene, Vec3 eye, PlaceClouds& out) = nullptr;
    // 濡れと積雪の地図のマス (Weather::placeCells と placeFirstX / Z。1 マス `cell` m: Play は kWetMapCell、エディターの
    // 「はじめから積もっている雪」の見本は kPreviewWetMapCell) を `w` に書く (カメラ `eye` のまわり)。答える者は、マスの
    // 気温を地面の高さで聞いてよい (`registry`: 地面の口、`assets`: アセットを読む方法。null: 読んである物だけ)。
    // null: grid でカメラの高さ (PlaceCellsFor)。
    void (*cells)(Weather& w, const game_production::Scene& scene, const RuntimeRegistry* registry, const game_production::AssetAccess* assets,
                  Vec3 eye, float cell) = nullptr;
    // 雲の地図 `map` (clouds が書いたもの。カメラ `eye` のまわり) の、降るマスの雪の割合を map.snows に (降る雨粒と雪と
    // 同じ決め方)。答える者は、マスの気温を地面の高さで聞いてよい (cells と同じ)。遠くの雨の幕 (RainShafts) が使う
    // (描くたび)。null: snows は空のまま (遠くの幕はみな雨)。
    void (*cloudSnows)(PlaceClouds& map, const game_production::Scene& scene, const RuntimeRegistry* registry,
                       const game_production::AssetAccess* assets, Vec3 eye) = nullptr;
    // 場所 `at` の、今から `later` 秒あとの降り方を `out` に (土地の天気は天気予報のその時のもの。塗った雲も入れる)。
    // スクリプトの rm::Sky::WeatherAt が使う。null: grid の 1 点 (later は見ない)。
    void (*at)(const game_production::Scene& scene, Vec3 at, double later, WeatherPlace& out) = nullptr;
    // cells の答えの印: 同じ印 (0 以外) のあいだ、同じ場所のマスには同じ答えを書く (気候・気候エリア・気候の地図・地面を変えたら
    // 変わる)。聞く側は印が同じなら前の答えを使い回せる。0: 分からない。null: 印を出さない。
    uint64_t (*cellsStamp)(const game_production::Scene& scene, const RuntimeRegistry* registry, const game_production::AssetAccess* assets) = nullptr;
};

// 降水量の倍率の一番大きいもの (答える者はこれまでにする): 粒はこの倍率のぶん (と、その場所だけ降る量の
// 一番多いもの: mostLocal の多いほう) 用意して、場所で減らす。
inline constexpr float kPlaceMostMore = 1.5f;
// 粒の格子の点の数 (一辺)。箱の一辺をこの数 - 1 で割った間隔で並べる。
inline constexpr int kPlaceGrid = 13;  // (雨の箱 24 m で 2 m おき: 雨雲の境目の外へ粒がにじまない)

}  // namespace rm::weather
