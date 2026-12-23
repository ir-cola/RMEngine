#include "rm_engine/weather_x_climate/runtime/Register.h"

#include "base/Json.h"
#include "base/Profiler.h"
#include "core/reflect/Data.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Replay.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/Ground.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/weather/runtime/Weather.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace rm::weather_x_climate {

namespace {

// 1 点の降り方 (その場所の気温・湿り気と、流れてきた雲・雨雲)。
weather::WeatherPlace PlaceHere(const climate::ClimateField& field, Vec2 drift, Vec3 at) {
    climate::ClimateHere here = field.At(at);
    DriftedClouds(field, {at.x, at.z}, drift, here);
    return PlaceOf(here);
}

// 天候の口: カメラのまわりの格子の降り方 (気候のエリアは 1 回だけ集める)。
void Grid(const game_production::Scene& scene, Vec3 center, float step, int count, weather::WeatherPlace* out) {
    if (!out || count <= 0) return;
    const climate::ClimateField field(scene);
    const Vec2 drift = CloudDriftOf(scene);
    const float half = static_cast<float>(count - 1) * 0.5f;
    for (int z = 0; z < count; ++z) {
        for (int x = 0; x < count; ++x) {
            const Vec3 at{center.x + (static_cast<float>(x) - half) * step, center.y, center.z + (static_cast<float>(z) - half) * step};
            out[z * count + x] = PlaceHere(field, drift, at);
        }
    }
}

float MostLocal(const game_production::Scene& scene) { return MostLocalOf(scene); }

// 地域の今の天気 (地図の時計で。Regions() の並び)。
std::vector<climate::RegionWeather> RegionsNowOf(const climate::PaintTables& tables, const climate::ClimateMap& map) {
    const double clock = std::isfinite(map.clock) ? std::max(map.clock, 0.0) : 0.0;
    std::vector<climate::RegionWeather> now(tables.Regions().size());
    for (size_t i = 0; i < now.size(); ++i) climate::ForecastAt(tables.Regions()[i], clock, now[i]);
    return now;
}

// 空の雲の地図の、土地の天気 (天気の地域)。地域の割合の格子は、地図の中身と最初のマスで作り置く (新しく使ったものが前、
// 4 つまで)。今の天気は毎回 (天気予報で変わる)。
void OwnClouds(weather::PlaceClouds& out, const std::shared_ptr<const climate::PaintTables>& tables, const climate::ClimateMap& map, Vec3 eye) {
    if (!tables || !tables->HasRegions()) {
        out.owns.clear();
        out.ownClouds.clear();
        out.ownRains.clear();
        return;
    }
    constexpr double cell = weather::kCloudMapCell;
    const auto first = [](float at) {
        const double i = std::isfinite(at) ? std::floor(static_cast<double>(at) / cell) : 0.0;
        return static_cast<int64_t>(std::clamp(i, -1e9, 1e9)) - weather::kCloudMapCells / 2;
    };
    const int64_t gx = first(eye.x), gz = first(eye.z);
    struct Entry {
        std::shared_ptr<const climate::PaintTables> tables;
        std::shared_ptr<const RegionGrid> grid;
    };
    static std::mutex lock;
    static std::vector<Entry> recent;
    std::shared_ptr<const RegionGrid> grid;
    {
        std::scoped_lock hold(lock);
        for (size_t i = 0; i < recent.size(); ++i) {
            if (recent[i].tables != tables || recent[i].grid->x != gx || recent[i].grid->z != gz) continue;
            std::rotate(recent.begin(), recent.begin() + static_cast<std::ptrdiff_t>(i), recent.begin() + static_cast<std::ptrdiff_t>(i) + 1);
            grid = recent.front().grid;
            break;
        }
    }
    if (!grid) {
        grid = std::make_shared<const RegionGrid>(RegionGridFor(tables.get(), eye));
        std::scoped_lock hold(lock);
        recent.insert(recent.begin(), Entry{tables, grid});
        if (recent.size() > 4) recent.pop_back();
    }
    OwnCloudsFor(out, *grid, RegionsNowOf(*tables, map));
}

// 天候の口: 空に描く雲の地図 (空を描くたび、ビューごとに呼ぶ)。地図の中身は、塗った地図 (その表) と最初のマス
// (CloudCornerOf) だけで決まるので、作り置く (新しく使ったものが前、4 つまで)。毎回作ると 128 x 128 マスで
// 0.3 ms ほど、そのうえ中身が変わるたびに天候が雨雲を広げ直す (5 ms ほど) - 2026-12-09。
void Clouds(const game_production::Scene& scene, Vec3 eye, weather::PlaceClouds& out) {
    const climate::ClimateMap* paint = scene.Setting<climate::ClimateMap>();
    std::shared_ptr<const climate::PaintTables> tables = paint ? climate::PaintTablesOf(*paint) : nullptr;
    const Vec2 drift = CloudDriftOf(scene);
    if (!tables || !(tables->HasClouds() || tables->HasRain() || tables->HasRegions()) || !std::isfinite(eye.x) || !std::isfinite(eye.z)) {
        out = weather::PlaceClouds{};
        return;
    }
    const CloudCorner corner = CloudCornerOf(eye, drift);
    struct Entry {
        std::shared_ptr<const climate::PaintTables> tables;  // (持っておく: 同じ番地に別の表ができない)
        CloudCorner corner;
        std::shared_ptr<const weather::PlaceClouds> map;
    };
    static std::mutex lock;
    static std::vector<Entry> recent;
    static std::atomic<uint64_t> serial{0};
    std::shared_ptr<const weather::PlaceClouds> map;
    {
        std::scoped_lock hold(lock);
        for (size_t i = 0; i < recent.size(); ++i) {
            if (recent[i].tables != tables || !(recent[i].corner == corner)) continue;
            std::rotate(recent.begin(), recent.begin() + static_cast<std::ptrdiff_t>(i), recent.begin() + static_cast<std::ptrdiff_t>(i) + 1);
            map = recent.front().map;
            break;
        }
    }
    if (!map) {
        auto made = std::make_shared<weather::PlaceClouds>();
        CloudMapFor(*made, climate::ClimateField(scene), eye, drift);
        made->key = ++serial;
        map = made;
        std::scoped_lock hold(lock);
        recent.insert(recent.begin(), Entry{tables, corner, map});
        if (recent.size() > 4) recent.pop_back();
    }
    const size_t count = map->rains.size();
    if (out.key != map->key || out.shares.size() != count || out.amounts.size() != count || out.rains.size() != count) {
        out.shares = map->shares;
        out.amounts = map->amounts;
        out.rains = map->rains;
        out.snows.clear();
        out.key = map->key;
    }
    out.firstX = map->firstX - map->driftX + drift.x;
    out.firstZ = map->firstZ - map->driftZ + drift.y;
    out.driftX = drift.x;
    out.driftZ = drift.y;
    OwnClouds(out, tables, *paint, eye);  // (土地の天気: マスの今の場所で。毎回)
}

void Cells(weather::Weather& w, const game_production::Scene& scene, const RuntimeRegistry* registry, const game_production::AssetAccess* assets, Vec3 eye,
           float cell);

// 天候の口: 雲の地図の降るマスの雪の割合 (遠くの雨の幕)。地面の高さに答える者がいれば、降るマスの真ん中の地面の高さで
// 気温を聞く (Cells と同じ。地面の無いマスは一番近い地面のあるマスの高さ: CellHeights)。いない: カメラの高さ (Grid と同じ)。
// 地面は降るマスだけ聞く (地図は 128 x 128 マス: 全部は聞かない)。
void CloudSnows(weather::PlaceClouds& map, const game_production::Scene& scene, const RuntimeRegistry* registry,
                const game_production::AssetAccess* assets, Vec3 eye) {
    constexpr int n = weather::kCloudMapCells;
    constexpr float cell = weather::kCloudMapCell;
    const climate::ClimateField field(scene);
    const size_t count = size_t{n} * n;
    if (map.rains.size() != count || !game_x_3d::HasGround(registry)) {
        CloudSnowsFor(map, n, cell, field, {}, eye.y);
        return;
    }
    std::vector<Vec2> xz;
    std::vector<size_t> which;
    for (size_t k = 0; k < count; ++k) {
        if (!(weather::PlaceFallsAt(map, k) > 0)) continue;
        xz.push_back({map.firstX + static_cast<float>(k % n) * cell, map.firstZ + static_cast<float>(k / n) * cell});
        which.push_back(k);
    }
    if (xz.empty()) {
        CloudSnowsFor(map, n, cell, field, {}, eye.y);
        return;
    }
    std::vector<std::optional<game_x_3d::GroundHere>> ground(xz.size());
    game_x_3d::GroundAt(registry, scene, assets, xz, ground);
    std::vector<std::optional<float>> heights(count);
    for (size_t i = 0; i < which.size(); ++i) {
        if (ground[i]) heights[which[i]] = ground[i]->height;
    }
    const float base = std::isfinite(field.Settings().baseHeight) ? field.Settings().baseHeight : 0.f;
    const std::vector<float> y = CellHeights(heights, n, base);
    CloudSnowsFor(map, n, cell, field, y, eye.y);
}

// 天候の口: 場所 `at` の `later` 秒あとの降り方 (スクリプトの rm::Sky::WeatherAt。天気の地域はその時の天気予報)。
void PlaceAt(const game_production::Scene& scene, Vec3 at, double later, weather::WeatherPlace& out) {
    const climate::ClimateField field(scene, later);
    out = PlaceHere(field, CloudDriftOf(scene), at);
}

// 天候の口: Cells の答えの印。Cells が読む物の全部: 気候の設定・気候エリアと置き場所 (欄の全部を文字にして混ぜる: 欄を足しても
// 漏れない)・気候の地図・雲を運んだ風・地面の印。地面が印を出さなければ 0 (分からない)。
uint64_t CellsStamp(const game_production::Scene& scene, const RuntimeRegistry* registry, const game_production::AssetAccess* assets) {
    uint64_t ground = 0;
    if (game_x_3d::HasGround(registry)) {
        const std::optional<uint64_t> stamp = game_x_3d::GroundStamp(registry, scene, assets);
        if (!stamp) return 0;
        ground = *stamp;
    }
    const climate::ClimateField field(scene);
    // 塗った地図の表の番号: 同じ中身の地図は同じ表。(表は持っておく: 同じ番地に別の表ができない)
    uint64_t paint = 0;
    if (field.Paint()) {
        static std::mutex lock;
        static std::vector<std::pair<std::shared_ptr<const climate::PaintTables>, uint64_t>> recent;  // (新しく使ったものが前、4 つまで)
        static uint64_t serial = 0;
        std::scoped_lock hold(lock);
        auto it = std::find_if(recent.begin(), recent.end(), [&](const auto& r) { return r.first == field.Paint(); });
        if (it == recent.end()) {
            recent.insert(recent.begin(), {field.Paint(), ++serial});
            if (recent.size() > 4) recent.pop_back();
        } else {
            std::rotate(recent.begin(), it, it + 1);
        }
        paint = recent.front().second;
    }
    uint64_t h = game_production::HashText({});
    const auto mix = [&h](const auto& v) {
        static_assert(std::is_trivially_copyable_v<std::remove_cvref_t<decltype(v)>>);
        h = game_production::HashText({reinterpret_cast<const char*>(&v), sizeof v}, h);
    };
    const auto part = [&h](const auto& v) { h = game_production::HashText(json::Write(reflect::Save(v), false), h); };
    mix(ground);
    mix(paint);
    mix(field.HasRegions() ? field.Clock() : 0.0);
    const Vec2 drift = CloudDriftOf(scene);
    mix(drift.x);
    mix(drift.y);
    part(field.Settings());
    for (const climate::ClimateField::Zone3D& z : field.Zones3D()) {
        mix(z.world);
        part(z.zone);
    }
    return h ? h : 1;
}

const weather::WeatherPlaceInfo kPlace{&Grid, &MostLocal, &Clouds, &Cells, &CloudSnows, &PlaceAt, &CellsStamp};

// Cells のマスの地面の高さ (CellHeights の後)。地図の左下のマス・マスの大きさ・基準の高さ・地面の答えの印 (GroundStamp) が前と
// 同じなら前の物 (カメラが 1 マスをまたぐか、地形が変わったときだけ 64 x 64 点を聞く: docs/FIX_LIST.md 1-b の 7)。作り置きは
// シーンとマスの大きさごとに 1 つ (Play の地図とエディターの見本で 2 つ + 余り)。
std::vector<float> CellGroundHeights(const game_production::Scene& scene, const RuntimeRegistry* registry, const game_production::AssetAccess* assets,
                                     int firstX, int firstZ, float cell, float base, std::span<const Vec2> xz) {
    struct Kept {
        const game_production::Scene* scene = nullptr;
        const RuntimeRegistry* registry = nullptr;
        int firstX = 0, firstZ = 0;
        float cell = 0, base = 0;
        uint64_t stamp = 0;
        std::vector<float> heights;
    };
    static std::mutex lock;
    static std::vector<Kept> kept;
    const std::optional<uint64_t> stamp = game_x_3d::GroundStamp(registry, scene, assets);
    auto same = [&](const Kept& k) {
        return k.scene == &scene && k.registry == registry && k.firstX == firstX && k.firstZ == firstZ && k.cell == cell && k.base == base && k.stamp == *stamp;
    };
    if (stamp) {
        std::scoped_lock hold(lock);
        for (const Kept& k : kept) {
            if (same(k) && k.heights.size() == xz.size()) return k.heights;
        }
    }
    RM_PROFILE("天候 × 気候: マスの地面の高さ", profile::Category::Systems);
    std::vector<std::optional<game_x_3d::GroundHere>> ground(xz.size());
    game_x_3d::GroundAt(registry, scene, assets, xz, ground);
    std::vector<std::optional<float>> heights(ground.size());
    for (size_t i = 0; i < ground.size(); ++i) {
        if (ground[i]) heights[i] = ground[i]->height;
    }
    std::vector<float> y = CellHeights(heights, weather::kWetMapCells, base);
    if (stamp) {
        std::scoped_lock hold(lock);
        std::erase_if(kept, [&](const Kept& k) { return k.scene == &scene && k.registry == registry && k.cell == cell; });
        kept.insert(kept.begin(), Kept{&scene, registry, firstX, firstZ, cell, base, *stamp, y});
        if (kept.size() > 3) kept.pop_back();
    }
    return y;
}

// 濡れと積雪の地図のマス (Weather::placeCells。1 マス `cell` m)。地面の高さに答える者 (ゲーム制作 × 3D の口 ground: 地形) が
// いれば、マスの真ん中の地面の高さで気温を聞く (山の上だけ雪: docs/TERRAIN.md 5-6)。地面の無いマスは一番近い地面のあるマスの
// 高さ (CellHeights。カメラの高さは使わない)。答える者がいない: 今までどおりカメラの高さ (PlaceCellsFor と同じ)。Play の間
// (RunPlace) と、エディターの「はじめから積もっている雪」の見本 (天候の口の cells) が使う。
void Cells(weather::Weather& w, const game_production::Scene& scene, const RuntimeRegistry* registry, const game_production::AssetAccess* assets, Vec3 eye,
           float cell) {
    if (!(std::isfinite(cell) && cell > 0)) cell = weather::kWetMapCell;
    if (!game_x_3d::HasGround(registry)) {
        weather::PlaceCellsFor(w, scene, eye, kPlace, cell);
        return;
    }
    constexpr int n = weather::kWetMapCells;
    weather::WetMapFirst(eye, w.placeFirstX, w.placeFirstZ, cell);
    std::vector<Vec2> xz(size_t{n} * n);
    for (int z = 0; z < n; ++z) {
        for (int x = 0; x < n; ++x) {
            xz[static_cast<size_t>(z) * n + x] = {(static_cast<float>(w.placeFirstX + x) + 0.5f) * cell, (static_cast<float>(w.placeFirstZ + z) + 0.5f) * cell};
        }
    }
    const climate::ClimateField field(scene);
    const float base = std::isfinite(field.Settings().baseHeight) ? field.Settings().baseHeight : 0.f;
    const std::vector<float> y = CellGroundHeights(scene, registry, assets, w.placeFirstX, w.placeFirstZ, cell, base, xz);
    const Vec2 drift = CloudDriftOf(scene);
    RM_PROFILE("天候 × 気候: マスの降り方", profile::Category::Systems);
    w.placeCells.assign(xz.size(), weather::WeatherPlace{});
    for (size_t i = 0; i < xz.size() && i < y.size(); ++i) {
        w.placeCells[i] = PlaceHere(field, drift, {xz[i].x, y[i], xz[i].y});
    }
}

// システム: Play の間、ゲームのカメラのいる所の降り方を、天候の今の天候に (天候のシステムの前)。
// カメラのまわりの地図のマスごとの降り方も (天候が場所ごとの濡れと積雪を進める)。
void RunPlace(game_production::SystemContext& ctx) {
    weather::Weather* w = ctx.scene.Setting<weather::Weather>();
    if (!w) return;
    RM_PROFILE("天候 × 気候: 場所の降り方", profile::Category::Systems);
    game_production::Pose pose;
    Vec3 at{0, 0, 0};
    if (ctx.camera > 0 && ctx.camera <= static_cast<uint64_t>(std::numeric_limits<int>::max()) &&
        game_x_3d::Pose3D(ctx.scene, static_cast<int>(ctx.camera), pose)) {
        at = pose.position;
    }
    const climate::ClimateField field(ctx.scene);
    const float dt = std::isfinite(ctx.dt) ? std::max(ctx.dt, 0.f) : 0.f;
    climate::ClimateHere here = field.At(at);
    DriftedClouds(field, {at.x, at.z}, {w->driftX, w->driftZ}, here);
    const weather::WeatherPlace to = PlaceOf(here);
    const bool first = !(std::isfinite(w->placeSnow) && w->placeSnow >= 0);
    ApproachOwn(w->placeOwn, to.own, dt, first);
    Approach(w->placeSnow, w->placeMore, w->placeLocal, to, dt);
    Cells(*w, ctx.scene, ctx.registry, ctx.assets, at, weather::kWetMapCell);
    if (field.HasClouds()) {
        ApproachClouds(w->placeClouds, w->placeCloudShare, here.cloudWeight, here.cloudAmount, dt);
    } else {
        w->placeClouds = -1;
        w->placeCloudShare = 0;
    }
}

}  // namespace

Vec2 CloudDriftOf(const game_production::Scene& scene) {
    const weather::Weather* w = scene.Setting<weather::Weather>();
    if (!w || !std::isfinite(w->driftX) || !std::isfinite(w->driftZ)) return {0, 0};
    return {w->driftX, w->driftZ};
}

void DriftedClouds(const climate::ClimateField& field, Vec2 xz, Vec2 drift, climate::ClimateHere& here) {
    const Vec2 from{xz.x - drift.x, xz.y - drift.y};
    field.CloudsAt(from, -1.f, here.cloudWeight, here.cloudAmount);
    field.RainAt(from, climate::kRainHalf, here.rainWeight, here.rainAmount);
}

float SnowShareOf(float celsius) {
    if (!std::isfinite(celsius)) return 0.f;
    const float t = std::clamp((2.f - celsius) / 3.f, 0.f, 1.f);  // (+2 ℃: 0 .. -1 ℃: 1)
    return t * t * (3.f - 2.f * t);
}

float MoreOf(float humidity) {
    const float h = std::isfinite(humidity) ? std::clamp(humidity, 0.f, 100.f) : 50.f;
    return h <= 50.f ? h / 50.f : 1.f + (h - 50.f) / 50.f * (weather::kPlaceMostMore - 1.f);
}

weather::WeatherPlace PlaceOf(const climate::ClimateHere& c) {
    const float weight = std::isfinite(c.rainWeight) ? std::clamp(c.rainWeight, 0.f, 1.f) : 0.f;
    const float amount = std::isfinite(c.rainAmount) ? std::clamp(c.rainAmount, 0.f, 100.f) : 0.f;
    weather::WeatherPlace p{SnowShareOf(c.temperature), MoreOf(c.humidity), weight * amount / 100.f};
    auto unit = [](float percent) { return std::isfinite(percent) ? std::clamp(percent / 100.f, 0.f, 1.f) : 0.f; };
    p.own.weight = std::isfinite(c.weatherWeight) ? std::clamp(c.weatherWeight, 0.f, 1.f) : 0.f;
    p.own.clouds = unit(c.weather.clouds);
    p.own.rain = unit(c.weather.precipitation);
    p.own.fog = unit(c.weather.fog);
    p.own.lightning = std::isfinite(c.weather.lightning) ? std::clamp(c.weather.lightning, 0.f, 1.f) : 0.f;
    p.own.wind = std::isfinite(c.weather.wind) ? std::clamp(c.weather.wind, 0.f, 100.f) : 0.f;
    p.cloudShare = std::isfinite(c.cloudWeight) ? std::clamp(c.cloudWeight, 0.f, 1.f) : 0.f;
    p.clouds = unit(c.cloudAmount);
    return p;
}

float MostLocalOf(const game_production::Scene& scene) {
    const climate::ClimateMap* map = scene.Setting<climate::ClimateMap>();
    if (!map) return 0.f;
    const auto tables = climate::PaintTablesOf(*map);
    if (!tables) return 0.f;
    float most = std::clamp(tables->MostRain() / 100.f, 0.f, 1.f);
    // 土地の天気の雨 (今の天気予報で一番多い地域。湿り気の倍率の一番大きいぶんまで)。
    for (const climate::RegionWeather& r : RegionsNowOf(*tables, *map)) {
        most = std::max(most, std::clamp(r.precipitation / 100.f * weather::kPlaceMostMore, 0.f, 1.f));
    }
    return most;
}

void ApproachValue(float& value, float to, float dt) {
    const float k = 1.f - std::exp(-(std::isfinite(dt) ? std::max(dt, 0.f) : 0.f) / 2.f);
    value += (to - value) * k;
}

void Approach(float& placeSnow, float& placeMore, float& placeLocal, const weather::WeatherPlace& to, float dt) {
    if (!std::isfinite(placeSnow) || placeSnow < 0 || !std::isfinite(placeMore) || !std::isfinite(placeLocal)) {
        placeSnow = to.snow;
        placeMore = to.more;
        placeLocal = to.local;
        return;
    }
    ApproachValue(placeSnow, to.snow, dt);
    ApproachValue(placeMore, to.more, dt);
    ApproachValue(placeLocal, to.local, dt);
}

void ApproachOwn(weather::OwnWeather& own, const weather::OwnWeather& to, float dt, bool first) {
    auto finite = [](const weather::OwnWeather& o) {
        return std::isfinite(o.weight) && std::isfinite(o.clouds) && std::isfinite(o.rain) && std::isfinite(o.fog) && std::isfinite(o.lightning) &&
               std::isfinite(o.wind);
    };
    if (first || !finite(own)) {
        own = to;
        return;
    }
    // 天気の量は地域にいるときだけ動かす (地域の外の量は意味が無い)。ほとんど外にいた所から入ったときは、すぐにその天気
    // (割合だけがなめらかに上がる: 量まで 0 から上げると、二重にゆっくりになる)。
    const bool outside = !(own.weight > 1e-3f);
    ApproachValue(own.weight, to.weight, dt);
    if (!(to.weight > 0)) return;
    if (outside) {
        own = {own.weight, to.clouds, to.rain, to.fog, to.lightning, to.wind};
        return;
    }
    ApproachValue(own.clouds, to.clouds, dt);
    ApproachValue(own.rain, to.rain, dt);
    ApproachValue(own.fog, to.fog, dt);
    ApproachValue(own.lightning, to.lightning, dt);
    ApproachValue(own.wind, to.wind, dt);
}

void ApproachClouds(float& placeClouds, float& placeShare, float weight, float amount, float dt) {
    weight = std::isfinite(weight) ? std::clamp(weight, 0.f, 1.f) : 0.f;
    amount = std::isfinite(amount) ? std::clamp(amount, 0.f, 100.f) : 0.f;
    if (!std::isfinite(placeClouds) || placeClouds < 0 || !std::isfinite(placeShare)) {
        placeClouds = amount;
        placeShare = weight;
        return;
    }
    ApproachValue(placeShare, weight, dt);
    if (weight > 0) ApproachValue(placeClouds, amount, dt);
}

CloudCorner CloudCornerOf(Vec3 eye, Vec2 drift) {
    constexpr double cell = weather::kCloudMapCell, most = 1e9;
    auto first = [&](float at, float moved) {
        const double d = std::isfinite(moved) ? moved : 0.0;
        const double i = std::isfinite(at) ? std::floor((static_cast<double>(at) - d) / cell) : 0.0;
        return static_cast<int64_t>(std::clamp(i, -most, most)) - weather::kCloudMapCells / 2;
    };
    return {first(eye.x, drift.x), first(eye.z, drift.y)};
}

void CloudMapFor(weather::PlaceClouds& out, const climate::ClimateField& field, Vec3 eye, Vec2 drift) {
    out.shares.clear();
    out.amounts.clear();
    out.rains.clear();
    out.snows.clear();  // (雪の割合は cloudSnows が書く)
    out.key = 0;
    if (!(field.HasClouds() || field.HasRain() || field.HasRegions()) || !std::isfinite(eye.x) || !std::isfinite(eye.z)) return;
    constexpr int n = weather::kCloudMapCells;
    constexpr float cell = weather::kCloudMapCell;
    if (!std::isfinite(drift.x) || !std::isfinite(drift.y)) drift = {0, 0};
    const CloudCorner corner = CloudCornerOf(eye, drift);
    // マスの真ん中の、気候の地図の上の場所 (倍精度で: 遠い所でもずれない)。
    auto mid = [](int64_t first, int i) { return static_cast<float>((static_cast<double>(first) + i + 0.5) * cell); };
    out.driftX = drift.x;
    out.driftZ = drift.y;
    out.firstX = mid(corner.x, 0) + drift.x;
    out.firstZ = mid(corner.z, 0) + drift.y;
    out.shares.assign(size_t{n} * n, 0.f);
    out.amounts.assign(size_t{n} * n, 0.f);
    out.rains.assign(size_t{n} * n, 0.f);
    for (int z = 0; z < n; ++z) {
        for (int x = 0; x < n; ++x) {
            const Vec2 at{mid(corner.x, x), mid(corner.z, z)};
            float share = 0, amount = 0, rainShare = 0, rain = 0;
            field.CloudsAt(at, cell * 0.5f, share, amount);
            field.RainAt(at, cell * 0.5f, rainShare, rain);
            const size_t k = static_cast<size_t>(z) * n + static_cast<size_t>(x);
            out.shares[k] = share;
            out.amounts[k] = std::clamp(amount / 100.f, 0.f, 1.f);
            out.rains[k] = std::clamp(rainShare * rain / 100.f, 0.f, 1.f);
        }
    }
}

void CloudSnowsFor(weather::PlaceClouds& map, int n, float cell, const climate::ClimateField& field, std::span<const float> heights, float y) {
    map.snows.clear();
    if (n <= 0 || map.rains.size() != static_cast<size_t>(n) * static_cast<size_t>(n)) return;
    const bool byGround = heights.size() == map.rains.size();
    const float fallback = std::isfinite(y) ? y : 0.f;
    map.snows.assign(map.rains.size(), 0.f);
    for (size_t k = 0; k < map.rains.size(); ++k) {
        if (!(weather::PlaceFallsAt(map, k) > 0)) continue;  // (描いた雨雲と、土地の天気の雨)
        const float h = byGround && std::isfinite(heights[k]) ? heights[k] : fallback;
        const Vec3 at{map.firstX + static_cast<float>(k % static_cast<size_t>(n)) * cell, h,
                      map.firstZ + static_cast<float>(k / static_cast<size_t>(n)) * cell};
        map.snows[k] = SnowShareOf(field.At(at).temperature);
    }
}

std::vector<float> CellHeights(std::span<const std::optional<float>> ground, int n, float none) {
    if (n <= 0 || ground.size() != static_cast<size_t>(n) * static_cast<size_t>(n)) return {};
    std::vector<float> out(ground.size(), std::isfinite(none) ? none : 0.f);
    std::vector<uint8_t> done(ground.size(), 0);
    // 地面のあるマスから、上下左右へ 1 マスずつ広げる (幅優先: 先に届いたマスが一番近い)。
    std::vector<size_t> queue;
    queue.reserve(ground.size());
    for (size_t i = 0; i < ground.size(); ++i) {
        if (!ground[i] || !std::isfinite(*ground[i])) continue;
        out[i] = *ground[i];
        done[i] = 1;
        queue.push_back(i);
    }
    const size_t side = static_cast<size_t>(n);
    for (size_t head = 0; head < queue.size(); ++head) {
        const size_t i = queue[head];
        const size_t x = i % side, z = i / side;
        const size_t next[4] = {x > 0 ? i - 1 : i, x + 1 < side ? i + 1 : i, z > 0 ? i - side : i, z + 1 < side ? i + side : i};
        for (const size_t k : next) {
            if (done[k]) continue;
            done[k] = 1;
            out[k] = out[i];
            queue.push_back(k);
        }
    }
    return out;
}

RegionGrid RegionGridFor(const climate::PaintTables* tables, Vec3 eye) {
    RegionGrid g;
    if (!tables || !tables->HasRegions() || !std::isfinite(eye.x) || !std::isfinite(eye.z)) return g;
    constexpr int n = weather::kCloudMapCells;
    constexpr double cell = weather::kCloudMapCell;
    const auto first = [](float at) { return static_cast<int64_t>(std::clamp(std::floor(static_cast<double>(at) / cell), -1e9, 1e9)) - n / 2; };
    g.x = first(eye.x);
    g.z = first(eye.z);
    g.n = n;
    g.regions = tables->Regions().size();
    g.weights.assign(size_t{n} * n * g.regions, 0.f);
    std::vector<float> w;
    for (int z = 0; z < n; ++z) {
        for (int x = 0; x < n; ++x) {
            const Vec2 at{static_cast<float>((static_cast<double>(g.x + x) + 0.5) * cell), static_cast<float>((static_cast<double>(g.z + z) + 0.5) * cell)};
            tables->RegionWeights(at, w);
            const size_t base = (static_cast<size_t>(z) * n + static_cast<size_t>(x)) * g.regions;
            for (size_t r = 0; r < g.regions && r < w.size(); ++r) g.weights[base + r] = w[r];
        }
    }
    return g;
}

void OwnCloudsFor(weather::PlaceClouds& map, const RegionGrid& grid, std::span<const climate::RegionWeather> now) {
    map.owns.clear();
    map.ownClouds.clear();
    map.ownRains.clear();
    const size_t count = map.rains.size();
    if (grid.n <= 0 || grid.regions == 0 || now.size() != grid.regions || grid.weights.size() != size_t{static_cast<size_t>(grid.n)} * grid.n * grid.regions ||
        count != size_t{weather::kCloudMapCells} * weather::kCloudMapCells || !std::isfinite(map.firstX) || !std::isfinite(map.firstZ)) {
        return;
    }
    constexpr int n = weather::kCloudMapCells;
    constexpr double cell = weather::kCloudMapCell;
    map.owns.assign(count, 0.f);
    map.ownClouds.assign(count, 0.f);
    map.ownRains.assign(count, 0.f);
    const auto index = [&](float at, int64_t first) {
        const double i = std::floor(static_cast<double>(at) / cell) - static_cast<double>(first);
        return static_cast<size_t>(std::clamp(i, 0.0, static_cast<double>(grid.n - 1)));
    };
    for (int j = 0; j < n; ++j) {
        const size_t gz = index(map.firstZ + static_cast<float>(j) * static_cast<float>(cell), grid.z);
        for (int i = 0; i < n; ++i) {
            const size_t gx = index(map.firstX + static_cast<float>(i) * static_cast<float>(cell), grid.x);
            const float* w = &grid.weights[(gz * static_cast<size_t>(grid.n) + gx) * grid.regions];
            double total = 0, clouds = 0, rain = 0;
            for (size_t r = 0; r < grid.regions; ++r) {
                if (!(w[r] > 0)) continue;
                total += w[r];
                clouds += w[r] * now[r].clouds;
                rain += w[r] * now[r].precipitation;
            }
            if (!(total > 0)) continue;
            const size_t k = static_cast<size_t>(j) * n + static_cast<size_t>(i);
            map.owns[k] = static_cast<float>(std::min(total, 1.0));
            map.ownClouds[k] = static_cast<float>(std::clamp(clouds / total / 100.0, 0.0, 1.0));
            map.ownRains[k] = static_cast<float>(std::clamp(rain / total / 100.0, 0.0, 1.0));
        }
    }
}

void RegisterRuntime(RuntimeRegistry& registry) {
    registry.Contribute(weather::kWeatherPlacePoint, kPlace);
    static const game_production::SystemInfo kSystem{"天候 × 気候", game_production::SystemPhase::Frame, -1, &RunPlace};
    registry.Contribute(game_production::kSystemPoint, kSystem);
}

}  // namespace rm::weather_x_climate

RM_RUNTIME_ENTRY(rm_engine, weather_x_climate, rm::weather_x_climate::RegisterRuntime)
