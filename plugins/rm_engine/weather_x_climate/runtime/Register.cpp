#include "rm_engine/weather_x_climate/runtime/Register.h"

#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/Ground.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/weather/runtime/Weather.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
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

void Clouds(const game_production::Scene& scene, Vec3 eye, weather::PlaceClouds& out) {
    CloudMapFor(out, climate::ClimateField(scene), eye, CloudDriftOf(scene));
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
        if (!(map.rains[k] > 0)) continue;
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

const weather::WeatherPlaceInfo kPlace{&Grid, &MostLocal, &Clouds, &Cells, &CloudSnows};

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
    std::vector<std::optional<game_x_3d::GroundHere>> ground(xz.size());
    game_x_3d::GroundAt(registry, scene, assets, xz, ground);
    std::vector<std::optional<float>> heights(ground.size());
    for (size_t i = 0; i < ground.size(); ++i) {
        if (ground[i]) heights[i] = ground[i]->height;
    }
    const climate::ClimateField field(scene);
    const float base = std::isfinite(field.Settings().baseHeight) ? field.Settings().baseHeight : 0.f;
    const std::vector<float> y = CellHeights(heights, n, base);
    const Vec2 drift = CloudDriftOf(scene);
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
    Approach(w->placeSnow, w->placeMore, w->placeLocal, PlaceOf(here), dt);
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
    return {SnowShareOf(c.temperature), MoreOf(c.humidity), weight * amount / 100.f};
}

float MostLocalOf(const game_production::Scene& scene) {
    const climate::ClimateMap* map = scene.Setting<climate::ClimateMap>();
    if (!map) return 0.f;
    const auto tables = climate::PaintTablesOf(*map);
    return tables ? std::clamp(tables->MostRain() / 100.f, 0.f, 1.f) : 0.f;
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

void CloudMapFor(weather::PlaceClouds& out, const climate::ClimateField& field, Vec3 eye, Vec2 drift) {
    out.shares.clear();
    out.amounts.clear();
    out.rains.clear();
    out.snows.clear();  // (雪の割合は cloudSnows が書く)
    if (!(field.HasClouds() || field.HasRain()) || !std::isfinite(eye.x) || !std::isfinite(eye.z)) return;
    constexpr int n = weather::kCloudMapCells;
    constexpr float cell = weather::kCloudMapCell;
    const float firstX = (std::floor(eye.x / cell) - static_cast<float>(n / 2) + 0.5f) * cell;
    const float firstZ = (std::floor(eye.z / cell) - static_cast<float>(n / 2) + 0.5f) * cell;
    out.firstX = firstX;
    out.firstZ = firstZ;
    out.shares.assign(size_t{n} * n, 0.f);
    out.amounts.assign(size_t{n} * n, 0.f);
    out.rains.assign(size_t{n} * n, 0.f);
    for (int z = 0; z < n; ++z) {
        for (int x = 0; x < n; ++x) {
            const Vec2 at{firstX + static_cast<float>(x) * cell - drift.x, firstZ + static_cast<float>(z) * cell - drift.y};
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
        if (!(map.rains[k] > 0)) continue;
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

void RegisterRuntime(RuntimeRegistry& registry) {
    registry.Contribute(weather::kWeatherPlacePoint, kPlace);
    static const game_production::SystemInfo kSystem{"天候 × 気候", game_production::SystemPhase::Frame, -1, &RunPlace};
    registry.Contribute(game_production::kSystemPoint, kSystem);
}

}  // namespace rm::weather_x_climate

RM_RUNTIME_ENTRY(rm_engine, weather_x_climate, rm::weather_x_climate::RegisterRuntime)
