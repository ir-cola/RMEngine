// 気候 段階 3: 天気の地域 (地図の層「天気」)・天気予報 (出やすさで移り変わる)・土地の天気 (天候 × 気候)・
// スクリプトの rm::Sky::WeatherAt (天候の部品の版 3)。設計: docs/CLIMATE.md の「段階 3」。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "core/reflect/Data.h"
#include "rm_engine/climate/runtime/Climate.h"
#include "rm_engine/climate/runtime/Register.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/weather/runtime/Register.h"
#include "rm_engine/weather/runtime/ScriptWeather.h"
#include "rm_engine/weather/runtime/Weather.h"
#include "rm_engine/weather/runtime/WeatherPlace.h"
#include "rm_engine/weather/runtime/sdk/RMWeatherAbi.h"
#include "rm_engine/weather_x_climate/runtime/Register.h"

#include <cmath>
#include <cstdint>
#include <vector>

using namespace rm;
using namespace rm::climate;
using game_production::Scene;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

ForecastWeather Row(const char* name, float chance, float minutes, float clouds, float precipitation) {
    ForecastWeather f;
    f.name = name;
    f.chance = chance;
    f.minMinutes = minutes;
    f.maxMinutes = minutes;
    f.clouds = clouds;
    f.precipitation = precipitation;
    return f;
}

// 気候の地図と天候のあるシーン。(0, 0) のまわり 20 m に地域 (雲 90・降水量 70 の 1 行だけ) を塗る。
Scene RegionScene(int& id) {
    Scene sc;
    sc.SetSettingTypes({&reflect::TypeOf<ClimateSettings>(), &reflect::TypeOf<ClimateMap>(), &reflect::TypeOf<weather::Weather>()});
    sc.SetComponentTypes({&reflect::TypeOf<space3d::Transform>()});
    ClimateMap& map = *sc.Setting<ClimateMap>();
    map.cellSize = 2;
    map.border = 0;
    WeatherRegion g;
    g.id = id = NewRegionId(map);
    g.name = "雨の谷";
    g.forecast.push_back(Row("雨", 1, 5, 90, 70));
    map.regions.push_back(g);
    PaintGrid grid;
    PaintCircle(grid, map.cellSize, {0, 0}, 20, id);
    SetPaint(map, grid, MapLayer::Weather);
    return sc;
}

}  // namespace

// 天気予報: 行が無い / 出やすさ 0 の行は出ない・同じ種ならいつも同じ並び・長さは 短い .. 長い・出やすさの割合・
// 変わり目はなめらかに。
RM_TEST(Climate_Forecast) {
    WeatherRegion empty;
    RegionWeather out;
    CHECK(ForecastStepAt(empty, 10).entry == -1 && !ForecastAt(empty, 10, out));
    empty.forecast.push_back(Row("晴れ", 0, 3, 0, 0));
    CHECK(ForecastStepAt(empty, 10).entry == -1);  // (出やすさ 0 だけ: 出る行が無い)

    WeatherRegion one;
    one.forecast = {Row("晴れ", 0, 3, 0, 0), Row("雨", 5, 2, 80, 60)};
    for (double t = 0; t < 3600; t += 97) CHECK(ForecastStepAt(one, t).entry == 1);
    CHECK(ForecastAt(one, 500, out) && Near(out.clouds, 80) && Near(out.precipitation, 60));

    // 同じ種と行: 同じ並び。区切りの長さは 短い .. 長い (分)。
    WeatherRegion a;
    a.seed = 7;
    a.forecast = {Row("晴れ", 1, 3, 0, 0), Row("くもり", 1, 3, 70, 0), Row("雨", 1, 3, 90, 60)};
    a.forecast[0].maxMinutes = 6;
    WeatherRegion b = a;
    b.name = "別の名前";  // (名前と天気の量は並びに効かない)
    b.forecast[2].precipitation = 100;
    std::vector<int> seq;
    double t = 0;
    for (int i = 0; i < 60; ++i) {
        const ForecastStep s = ForecastStepAt(a, t);
        const ForecastStep s2 = ForecastStepAt(b, t);
        CHECK(s.entry == s2.entry && s.start == s2.start && s.end == s2.end);
        CHECK(s.start <= t && t < s.end);
        const double minutes = (s.end - s.start) / 60.0;
        const ForecastWeather& f = a.forecast[static_cast<size_t>(s.entry)];
        CHECK(minutes >= f.minMinutes - 1e-6 && minutes <= f.maxMinutes + 1e-6);
        if (i > 0) CHECK(s.previous == seq.back());
        seq.push_back(s.entry);
        t = s.end;
    }
    // 時間を戻しても同じ (並びは時刻から決まる)。
    CHECK(ForecastStepAt(a, 1).entry == seq.front());
    // 種が違うと別の並び。
    WeatherRegion c = a;
    c.seed = 8;
    bool differs = false;
    t = 0;
    for (int i = 0; i < 60 && !differs; ++i) {
        const ForecastStep s = ForecastStepAt(c, t);
        differs = s.entry != seq[static_cast<size_t>(i)] || s.end != ForecastStepAt(a, t).end;
        t = s.end;
    }
    CHECK(differs);

    // 出やすさの割合: 3 : 1 なら、およそ 4 回に 3 回。
    WeatherRegion odds;
    odds.seed = 3;
    odds.forecast = {Row("晴れ", 3, 1, 0, 0), Row("雨", 1, 1, 90, 60)};
    int sunny = 0;
    constexpr int kSteps = 2000;
    for (int i = 0; i < kSteps; ++i) sunny += ForecastStepAt(odds, i * 60.0 + 30.0).entry == 0 ? 1 : 0;
    CHECK(std::fabs(static_cast<double>(sunny) / kSteps - 0.75) < 0.05);

    // 変わり目: 区切りの始めから「変わり目」の秒の間、前の行の天気からなめらかに (半分の所でちょうど半分)。
    odds.changeSeconds = 30;
    bool found = false;
    t = 0;
    for (int i = 0; i < 200 && !found; ++i) {
        const ForecastStep s = ForecastStepAt(odds, t);
        if (s.previous >= 0 && s.previous != s.entry) {
            found = true;
            const float from = odds.forecast[static_cast<size_t>(s.previous)].clouds, to = odds.forecast[static_cast<size_t>(s.entry)].clouds;
            CHECK(ForecastAt(odds, s.start, out) && Near(out.clouds, from));
            CHECK(ForecastAt(odds, s.start + 15, out) && Near(out.clouds, (from + to) * 0.5f));
            CHECK(ForecastAt(odds, s.start + 30, out) && Near(out.clouds, to));
            CHECK(ForecastAt(odds, s.start + 45, out) && Near(out.clouds, to));
        }
        t = s.end;
    }
    CHECK(found);
    odds.changeSeconds = 0;  // (0: すぐに切り替わる)
    const ForecastStep s = ForecastStepAt(odds, t);
    CHECK(ForecastAt(odds, s.start + 0.001, out) && Near(out.clouds, odds.forecast[static_cast<size_t>(s.entry)].clouds));

    // 行の天気: 目盛りをそろえる。
    ForecastWeather wild = Row("嵐", 1, 1, 150, -5);
    wild.lightning = true;
    wild.wind = 99;
    const RegionWeather r = WeatherOfEntry(wild);
    CHECK(r.clouds == 100.f && r.precipitation == 0.f && r.lightning == 1.f && r.wind == 40.f);
}

// 地図の層「天気」: 塗った所の割合・境目の幅・行の無い地域は使わない・地域を消すと塗った所も・保存と読み込み。
RM_TEST(Climate_RegionPaint) {
    int id = 0;
    Scene sc = RegionScene(id);
    ClimateMap& map = *sc.Setting<ClimateMap>();
    CHECK(id == 1 && NewRegionId(map) == 2 && FindRegion(map, id) && !FindRegion(map, 2));
    {
        const PaintTables tables(map);
        CHECK(tables.HasRegions() && tables.Regions().size() == 1 && !tables.Empty());
        std::vector<float> w;
        tables.RegionWeights({0, 0}, w);
        CHECK(w.size() == 1 && w[0] == 1.f);
        tables.RegionWeights({50, 0}, w);
        CHECK(w[0] == 0.f);
    }
    const ClimateField f(sc);
    CHECK(f.HasRegions() && f.RegionsNow().size() == 1);
    const ClimateHere in = f.At({0, 0, 0}), out = f.At({50, 0, 0});
    CHECK(Near(in.weatherWeight, 1) && Near(in.weather.clouds, 90) && Near(in.weather.precipitation, 70));
    CHECK(out.weatherWeight == 0.f);
    // 境目の幅: 縁 (x = 20) のまわりはなめらかに。
    map.border = 10;
    const ClimateField soft(sc);
    const float edge = soft.At({20, 0, 0}).weatherWeight;
    CHECK(edge > 0.2f && edge < 0.8f && Near(soft.At({0, 0, 0}).weatherWeight, 1));
    map.border = 0;
    // 行の無い地域は塗っても使わない (シーン全体の天気のまま)。
    WeatherRegion dry;
    dry.id = NewRegionId(map);
    map.regions.push_back(dry);
    PaintGrid grid = PaintOf(map, MapLayer::Weather);
    PaintCircle(grid, map.cellSize, {100, 0}, 10, dry.id);
    SetPaint(map, grid, MapLayer::Weather);
    CHECK(PaintTables(map).Regions().size() == 1 && ClimateField(sc).At({100, 0, 0}).weatherWeight == 0.f);
    // ペンで囲んだ形 (層「天気」、kind = 地域)。
    ClimateShape pen;
    pen.layer = MapLayer::Weather;
    pen.kind = id;
    pen.points = {{200, -10}, {220, -10}, {220, 10}, {200, 10}};
    map.shapes.push_back(pen);
    CHECK(Near(ClimateField(sc).At({210, 0, 0}).weatherWeight, 1));
    // 保存と読み込み: 地域・塗ったマス・形がそのまま。時計は保存しない。
    map.clock = 123;
    ClimateMap loaded;
    reflect::Load(loaded, reflect::Save(map));
    CHECK(loaded.regions == map.regions && loaded.shapes == map.shapes && loaded.regionCells == map.regionCells && loaded.regionX == map.regionX &&
          loaded.regionWidth == map.regionWidth && loaded.clock == 0);
    // 地域を消す: 塗ったマスと形も消える。
    RemoveRegion(map, id);
    CHECK(!FindRegion(map, id) && map.shapes.empty() && ClimateField(sc).At({0, 0, 0}).weatherWeight == 0.f);
    CHECK(PaintOf(map, MapLayer::Weather).At(0, 0) == 0);
}

// 天候: 土地の天気 (WeatherPlace::own) は、その場所の降水量・雲・霧・雷・風の強さをその天気へ寄せる (割合の分だけ)。
RM_TEST(Climate_OwnWeather) {
    float rain = 0, snow = 0;
    weather::WeatherPlace p{0.f, 1.f, 0.f};
    p.own = {1.f, 0.9f, 0.6f, 0.f, 0.f, 0.f};
    weather::PlacedShare(0.f, p, rain, snow);
    CHECK(Near(rain, 0.6f) && snow == 0.f);  // (シーン全体の降水量 0 でも、その地域は降る)
    p.own.weight = 0.5f;
    weather::PlacedShare(0.f, p, rain, snow);
    CHECK(Near(rain, 0.3f));
    p.own = {1.f, 0.f, 0.f, 0.f, 0.f, 0.f};
    weather::PlacedShare(0.8f, p, rain, snow);
    CHECK(rain == 0.f);  // (晴れの地域: シーン全体が雨でも降らない)
    p.local = 0.4f;
    weather::PlacedShare(0.8f, p, rain, snow);
    CHECK(Near(rain, 0.4f));  // (描いた雨雲は地域の上でも降る)

    weather::WeatherNow n;
    n.clouds = 0.2f;
    n.windX = 0;
    n.windZ = 2;
    weather::ApplyOwn(n, {1.f, 0.9f, 0.f, 0.5f, 1.f, 10.f}, 0);
    CHECK(Near(n.clouds, 0.9f) && Near(n.fog, 0.5f) && Near(n.lightning, 1.f) && Near(n.windX, 0.f) && Near(n.windZ, 10.f));
    weather::WeatherNow half;
    half.clouds = 0.2f;
    weather::ApplyOwn(half, {0.5f, 0.8f, 0.f, 0.f, 0.f, 0.f}, 0);
    CHECK(Near(half.clouds, 0.5f));
    weather::WeatherNow none = half;
    weather::ApplyOwn(none, {0.f, 1.f, 1.f, 1.f, 1.f, 30.f}, 0);
    CHECK(none.clouds == half.clouds && none.lightning == half.lightning);
    // 雷が光るのは、雷の天気で雲の多いとき。
    n.clouds = 1;
    CHECK(weather::LightningIn(n));
    n.lightning = 0.f;
    CHECK(!weather::LightningIn(n));

    // カメラのいる所の土地の天気 (Weather::placeOwn) は、今の天候に入る (場所の分を入れない天候にも: 空全体がその土地の天気)。
    weather::Weather w;
    w.cloudAmount = 20;
    w.precipitation = 0;
    w.placeSnow = 0;
    w.placeMore = 1;
    w.placeLocal = 0;
    w.placeOwn = {1.f, 0.9f, 0.5f, 0.f, 0.f, 2.f};
    CHECK(Near(weather::TargetOf(w).clouds, 0.9f) && Near(weather::TargetOf(w).rain, 0.5f));
    CHECK(Near(weather::TargetOf(w, false).clouds, 0.9f) && Near(weather::NowOf(w, false).rain, 0.5f));
    w.placeOwn.weight = 0;
    CHECK(Near(weather::TargetOf(w).clouds, 0.2f) && weather::TargetOf(w).rain == 0.f);
    // 場所の天気 (スクリプトの WeatherAt): シーンの天候に、その場所の降り方を入れたもの。
    weather::WeatherPlace there{0.f, 1.f, 0.f};
    there.own = {1.f, 0.3f, 0.2f, 0.f, 0.f, 2.f};
    const weather::WeatherNow at = weather::NowAt(w, there);
    CHECK(Near(at.clouds, 0.3f) && Near(at.rain, 0.2f) && at.snow == 0.f);
    there.snow = 1;
    CHECK(Near(weather::NowAt(w, there).snow, 0.2f) && weather::NowAt(w, there).rain == 0.f);
}

// 天候 × 気候: 地域の天気 -> 降り方 (PlaceOf)・近づけ方・口の at (あとの時刻も)・システム (気候の時計と土地の天気)・
// 降る量の一番多いもの・空の雲の地図のマスごとの土地の天気。
RM_TEST(Climate_RegionPlace) {
    using namespace rm::weather_x_climate;
    ClimateHere h;
    h.weatherWeight = 0.5f;
    h.weather = {80, 60, 10, 1, 12};
    const weather::WeatherPlace p = PlaceOf(h);
    CHECK(Near(p.own.weight, 0.5f) && Near(p.own.clouds, 0.8f) && Near(p.own.rain, 0.6f) && Near(p.own.fog, 0.1f) && p.own.lightning == 1.f &&
          Near(p.own.wind, 12.f));
    // 近づける: 初めはすぐ。地域の外へ出るときは割合だけ。外から入ったときは量はすぐ (割合だけなめらかに)。
    weather::OwnWeather own;
    ApproachOwn(own, p.own, 0.016f, true);
    CHECK(own.weight == p.own.weight && own.clouds == p.own.clouds);
    ApproachOwn(own, {0.f, 0.f, 0.f, 0.f, 0.f, 0.f}, 2.f, false);
    CHECK(Near(own.weight, 0.5f * 0.3679f) && own.clouds == p.own.clouds);
    weather::OwnWeather outside;
    ApproachOwn(outside, {1.f, 0.3f, 0.2f, 0.f, 0.f, 5.f}, 0.016f, false);
    CHECK(outside.weight > 0.f && outside.weight < 0.05f && outside.clouds == 0.3f && outside.rain == 0.2f);

    int id = 0;
    Scene sc = RegionScene(id);
    RuntimeRegistry reg;
    climate::RegisterRuntime(reg);
    weather_x_climate::RegisterRuntime(reg);
    const auto places = reg.Contributions<weather::WeatherPlaceInfo>(weather::kWeatherPlacePoint);
    CHECK(places.size() == 1 && places[0].item->at);
    weather::WeatherPlace here, away;
    places[0].item->at(sc, {0, 0, 0}, 0, here);
    places[0].item->at(sc, {100, 0, 0}, 0, away);
    CHECK(Near(here.own.weight, 1) && Near(here.own.clouds, 0.9f) && Near(here.own.rain, 0.7f) && away.own.weight == 0.f);
    weather::WeatherPlace grid[3];
    places[0].item->grid(sc, {50, 0, 0}, 50.f, 1, grid);
    CHECK(Near(grid[0].own.weight, 0.f));
    places[0].item->grid(sc, {0, 0, 0}, 50.f, 1, grid);
    CHECK(Near(grid[0].own.rain, 0.7f));
    // 降る量の一番多いもの: 地域の降水量 (湿り気の倍率の一番大きい分まで)。
    CHECK(places[0].item->mostLocal && places[0].item->mostLocal(sc) > 0.99f);

    // あとの時刻 (天気予報): 晴れと雨の 2 行 (1 分ずつ)。その時刻の行の天気。
    ClimateMap& map = *sc.Setting<ClimateMap>();
    map.regions[0].forecast = {Row("晴れ", 1, 1, 0, 0), Row("雨", 1, 1, 90, 70)};
    map.regions[0].changeSeconds = 0;
    for (double t = 30; t < 1200; t += 60) {
        const ForecastStep s = ForecastStepAt(map.regions[0], t);
        places[0].item->at(sc, {0, 0, 0}, t, here);
        CHECK(Near(here.own.rain, map.regions[0].forecast[static_cast<size_t>(s.entry)].precipitation / 100.f));
    }
    CHECK(ClimateField(sc, 90).Clock() == 90.0);

    // システム: 気候の時計 (ゲームの時間) と、カメラのいる所の土地の天気。
    const int cam = sc.Create("カメラ");
    sc.AddComponent(cam, reflect::TypeOf<space3d::Transform>());
    game_production::SystemContext ctx{sc, 0.5f};
    ctx.time = 600;
    ctx.camera = static_cast<uint64_t>(cam);
    for (const auto& sys : reg.Contributions<game_production::SystemInfo>(game_production::kSystemPoint)) sys.item->run(ctx);
    CHECK(map.clock == 600.5);
    const weather::Weather& w = *sc.Setting<weather::Weather>();
    const ForecastStep now = ForecastStepAt(map.regions[0], 600.5);
    CHECK(Near(w.placeOwn.weight, 1) && Near(w.placeOwn.rain, map.regions[0].forecast[static_cast<size_t>(now.entry)].precipitation / 100.f));

    // 空の雲の地図: 地域の所のマスは土地の天気 (割合・雲・降る量)、外は 0。
    map.regions[0].forecast = {Row("雨", 1, 5, 90, 70)};
    weather::PlaceClouds cm;
    places[0].item->clouds(sc, {0, 0, 0}, cm);
    constexpr size_t n = weather::kCloudMapCells;
    CHECK(cm.rains.size() == n * n && cm.owns.size() == n * n && cm.ownClouds.size() == n * n && cm.ownRains.size() == n * n);
    if (cm.rains.size() != n * n || cm.owns.size() != n * n || cm.ownClouds.size() != n * n || cm.ownRains.size() != n * n) return;
    const size_t center = (n / 2) * n + n / 2;
    CHECK(Near(cm.owns[center], 1) && Near(cm.ownClouds[center], 0.9f) && Near(cm.ownRains[center], 0.7f) && cm.owns[0] == 0.f);
    CHECK(Near(weather::PlaceFallsAt(cm, center), 0.7f) && weather::PlaceFallsAt(cm, 0) == 0.f);
    // 空: 地域のマスは雨雲 (降るマス)、外はシーン全体 (降水量 0: 雨雲なし)。
    const game_x_3d::SkyWeather sky = weather::SkyWeatherOf(w, 0, &cm);
    CHECK(sky.cloudRains.size() == n * n && sky.cloudRains[center] > 0.5f && sky.cloudRains[0] == 0.f);
    CHECK(sky.cloudCovers[center] > sky.cloudCovers[0]);
    // 天気の地域も雲も雨雲も無い地図: 地図は空。
    map.regions.clear();
    places[0].item->clouds(sc, {0, 0, 0}, cm);
    CHECK(cm.owns.empty() && cm.rains.empty());
}

// スクリプト: 天候の部品の版 3 (rm::Sky::WeatherAt)。版 2 も残る。
RM_TEST(Climate_ScriptWeatherAt) {
    int id = 0;
    Scene sc = RegionScene(id);
    RuntimeRegistry reg;
    climate::RegisterRuntime(reg);
    weather::RegisterRuntime(reg);
    weather_x_climate::RegisterRuntime(reg);
    const std::vector<game_production::ScriptApiPart> parts = game_production::ScriptApiParts(reg);
    CHECK(game_production::FindScriptApiPart(parts, RM_PART_WEATHER, RM_PART_WEATHER_VERSION) != nullptr);
    const auto* api = static_cast<const RmWeatherApi3*>(game_production::FindScriptApiPart(parts, RM_PART_WEATHER, RM_PART_WEATHER_VERSION3));
    CHECK(api != nullptr && api->at != nullptr);
    if (!api) return;
    game_production::ScriptWorld world;
    world.scene = &sc;
    world.registry = &reg;
    RmWeatherHere out{};
    const float inside[3] = {0, 0, 0}, outside[3] = {100, 0, 0};
    CHECK(api->at(&world, inside, 0, &out) == 1);
    CHECK(Near(out.land, 1) && Near(out.clouds, 90, 0.05f) && Near(out.rain, 70, 0.05f) && out.snow == 0.f);
    CHECK(api->at(&world, outside, 0, &out) == 1);
    CHECK(out.land == 0.f && out.rain == 0.f && Near(out.clouds, sc.Setting<weather::Weather>()->cloudAmount, 0.05f));
    // 寒い所は雪 (シーン全体の気温を下げる)。
    sc.Setting<ClimateSettings>()->temperature = -10;
    CHECK(api->at(&world, inside, 0, &out) == 1 && out.rain == 0.f && Near(out.snow, 70, 0.05f));
    // 天候が無い・場所が無い: 0。
    CHECK(api->at(&world, nullptr, 0, &out) == 0);
    Scene bare;
    game_production::ScriptWorld none;
    none.scene = &bare;
    CHECK(api->at(&none, inside, 0, &out) == 0);
}
