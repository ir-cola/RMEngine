#include "rm_engine/weather/runtime/Weather.h"

#include "rm_engine/game_production/runtime/ScreenColor.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/weather/runtime/Falling.h"
#include "rm_engine/weather/runtime/Lightning.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>

namespace rm::weather {

namespace {

constexpr float kDegrees = std::numbers::pi_v<float> / 180.f;

float Smooth(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}
float Lerp(float a, float b, float t) { return a + (b - a) * t; }

float Unit(float percent) { return std::isfinite(percent) ? std::clamp(percent / 100.f, 0.f, 1.f) : 0.f; }

Vec3 TurnY(Vec3 d, float degrees) {
    const float c = std::cos(degrees * kDegrees), s = std::sin(degrees * kDegrees);
    return {c * d.x + s * d.z, d.y, -s * d.x + c * d.z};
}

}  // namespace

void ApplyPreset(Weather& w, WeatherPreset preset) {
    struct Look {
        float clouds, precipitation;
        bool snowing;
        float fog;
        bool lightning;
        float wind;
    };
    // (雲の量, 降水量, 雪にする, 霧の量, 雷, 風の強さ)
    static constexpr Look kLooks[kWeatherPresets] = {
        // (霧の量は降る雨と雪の霧 (FogOf) に足される。2026-12-09 に どしゃぶり 25 → 5・嵐 40 → 15・大雪 25 → 8・吹雪 50 → 25:
        //  前は 20 〜 30 m 先の木や丘が灰色の平らな切り抜きになった - 画面で確かめた)
        {0, 0, false, 0, false, 1},       // 快晴
        {20, 0, false, 0, false, 2},      // 晴れ
        {75, 0, false, 0, false, 3},      // くもり
        {60, 0, false, 60, false, 0.5f},  // 霧
        {65, 6, false, 0, false, 2},      // ぽつぽつ雨
        {80, 22, false, 5, false, 2},     // 小雨
        {90, 50, false, 10, false, 4},    // 雨
        {100, 80, false, 5, false, 7},    // どしゃぶり
        {100, 100, false, 15, true, 22},  // 嵐
        {70, 20, true, 5, false, 1},      // 小雪
        {85, 50, true, 10, false, 2},     // 雪
        {100, 80, true, 8, false, 4},     // 大雪
        {100, 100, true, 25, false, 18},  // 吹雪
    };
    const int k = static_cast<int>(preset);
    if (k < 0 || k >= kWeatherPresets) return;
    const Look& l = kLooks[k];
    w.cloudAmount = l.clouds;
    w.precipitation = l.precipitation;
    w.snowing = l.snowing;
    w.fogAmount = l.fog;
    w.lightning = l.lightning;
    w.windStrength = l.wind;
}

float SnowInOf(const Weather& w) {
    if (!w.wetCounted) return w.snowing ? 1.f : 0.f;
    return std::isfinite(w.snowIn) ? std::clamp(w.snowIn, 0.f, 1.f) : 0.f;
}

float RainShare(float x) { return x < 0.5f ? 1 - 0.85f * Smooth(0.f, 0.5f, x) : 0.f; }
float SnowShare(float x) { return x >= 0.5f ? 0.15f + 0.85f * Smooth(0.5f, 1.f, x) : 0.f; }

void PlacedShare(float precipitation, const WeatherPlace& place, float& rain, float& snow) {
    const float p = std::isfinite(precipitation) ? std::clamp(precipitation, 0.f, 1.f) : 0.f;
    const float s = std::isfinite(place.snow) ? std::clamp(place.snow, 0.f, 1.f) : 0.f;
    const float more = std::isfinite(place.more) ? std::clamp(place.more, 0.f, 4.f) : 1.f;
    const float local = std::isfinite(place.local) ? std::clamp(place.local, 0.f, 1.f) : 0.f;
    // 土地の天気 (段階 3): その土地の降水量へ、weight の分だけ寄せる。
    const float own = std::isfinite(place.own.weight) ? std::clamp(place.own.weight, 0.f, 1.f) : 0.f;
    const float ownRain = std::isfinite(place.own.rain) ? std::clamp(place.own.rain, 0.f, 1.f) : 0.f;
    const float land = p + (ownRain - p) * own;
    const float amount = std::max(std::min(land * more, 1.f), local);
    rain = amount * (1 - s);
    snow = amount * s;
}

float SnowMostOf(const Weather& w) { return std::isfinite(w.snowDepthCm) ? std::clamp(w.snowDepthCm / 100.f, 0.f, kMostSnowDepth) : 0.f; }

void ApplyOwn(WeatherNow& n, const OwnWeather& own, float windDegrees) {
    const float k = std::isfinite(own.weight) ? std::clamp(own.weight, 0.f, 1.f) : 0.f;
    if (!(k > 0)) return;
    auto unit = [](float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f; };
    n.clouds = Lerp(n.clouds, unit(own.clouds), k);
    n.fog = Lerp(n.fog, unit(own.fog), k);
    n.lightning = Lerp(n.lightning, unit(own.lightning), k);
    // 風: 向きはそのまま (シーン全体の風の向き)、強さだけ土地の風へ。
    const float strength = std::sqrt(n.windX * n.windX + n.windZ * n.windZ);
    const float to = Lerp(std::isfinite(strength) ? strength : 0.f, std::isfinite(own.wind) ? std::clamp(own.wind, 0.f, 100.f) : 0.f, k);
    if (strength > 1e-4f) {
        n.windX *= to / strength;
        n.windZ *= to / strength;
    } else {
        const Vec3 wind = WindOf(windDegrees, to);
        n.windX = wind.x;
        n.windZ = wind.z;
    }
}

namespace {

// フィールドの言う天候 (シーン全体。場所の分は入れない: 雨と雪は 雪にする で分ける)。
WeatherNow FieldsOf(const Weather& w) {
    WeatherNow n;
    const float p = Unit(w.precipitation), x = SnowInOf(w);
    n.clouds = Unit(w.cloudAmount);
    n.rain = p * RainShare(x);
    n.snow = p * SnowShare(x);
    n.fog = Unit(w.fogAmount);
    n.snowSpeed = std::isfinite(w.snowSpeedCm) ? std::clamp(w.snowSpeedCm, 0.f, 1000.f) / 100.f / 60.f : 0.f;
    const Vec3 wind = WindOf(w.windDirection, w.windStrength);
    n.windX = wind.x;
    n.windZ = wind.z;
    n.lightning = w.lightning ? 1.f : 0.f;
    return n;
}

// フィールドの天候の今 (フェードの途中: 始まり fadeFrom から緩急つきで)。
WeatherNow FieldsNowOf(const Weather& w) {
    WeatherNow to = FieldsOf(w);
    if (!(w.fadeSeconds > 0) || !(w.fadeElapsed < w.fadeSeconds)) return to;
    const float t = Smooth(0.f, 1.f, std::max(w.fadeElapsed, 0.f) / w.fadeSeconds);  // 緩急つき
    const WeatherNow& a = w.fadeFrom;
    to.clouds = Lerp(a.clouds, to.clouds, t);
    to.rain = Lerp(a.rain, to.rain, t);
    to.snow = Lerp(a.snow, to.snow, t);
    to.fog = Lerp(a.fog, to.fog, t);
    to.windX = Lerp(a.windX, to.windX, t);  // (風はベクトルとして混ぜる: 近い回り方で向きが変わる)
    to.windZ = Lerp(a.windZ, to.windZ, t);
    to.lightning = Lerp(a.lightning, to.lightning, t);
    return to;
}

// フィールドの天候 `n` (降水量 `p`: 0 .. 1) に場所の分を入れる: カメラのいる所の土地の天気 (どちらにも)、`place` のときは
// カメラのいる所の塗った雲と、場所の降り方 (雨と雪の分け方。`place` のときは倍率 (湿り気) と雨雲も)。場所の降り方が
// 無い: 雨と雪は n のまま。
void ApplyPlace(WeatherNow& n, const Weather& w, float p, bool place, const WeatherPlace* here) {
    // 場所の降り方 (つなぎが書いた、カメラのいる所。まだ書いていない Play の前は `here`)。
    const bool written = std::isfinite(w.placeSnow) && w.placeSnow >= 0;
    WeatherPlace at;
    if (written) {
        at = {w.placeSnow, w.placeMore, w.placeLocal, w.placeOwn};
    } else if (here) {
        at = *here;
    }
    if (written || here) ApplyOwn(n, at.own, w.windDirection);  // (土地の天気が下: 塗った雲はその上)
    // 場所ごとの雲 (つなぎが書いた、カメラのいる所の塗った雲): 塗った割合の分だけその量へ。
    if (place && std::isfinite(w.placeClouds) && w.placeClouds >= 0 && std::isfinite(w.placeCloudShare)) {
        const float share = std::clamp(w.placeCloudShare, 0.f, 1.f);
        n.clouds += (Unit(w.placeClouds) - n.clouds) * share;
    }
    if (!written && !here) return;
    if (!place) {
        // シーン全体の空: カメラのいる所の倍率 (湿り気) と雨雲は入れない (砂漠に入っても空全体の雨雲は薄れない)。
        at.more = 1;
        at.local = 0;
    }
    // その割合で雨と雪に分ける (みぞれは両方)。
    PlacedShare(p, at, n.rain, n.snow);
}

}  // namespace

WeatherNow TargetOf(const Weather& w, bool place, const WeatherPlace* here) {
    WeatherNow n = FieldsOf(w);
    ApplyPlace(n, w, Unit(w.precipitation), place, here);
    return n;
}

WeatherNow NowOf(const Weather& w, bool place, const WeatherPlace* here) {
    // フィールドどうしをフェードで混ぜてから、場所の分 (塗った雲・雨雲・湿り気・土地の天気) を今いる所のもので入れる
    // (雨雲の下で始めたフェードが、雨雲の無い所にまで雨を降らせない)。
    WeatherNow n = FieldsNowOf(w);
    ApplyPlace(n, w, PrecipitationNow(w), place, here);
    return n;
}

WeatherNow NowAt(const Weather& w, const WeatherPlace& place) {
    WeatherNow n = FieldsNowOf(w);
    ApplyOwn(n, place.own, w.windDirection);
    if (std::isfinite(place.cloudShare) && place.cloudShare > 0) {
        n.clouds += ((std::isfinite(place.clouds) ? std::clamp(place.clouds, 0.f, 1.f) : 0.f) - n.clouds) * std::clamp(place.cloudShare, 0.f, 1.f);
    }
    PlacedShare(PrecipitationNow(w), place, n.rain, n.snow);
    return n;
}

bool HerePlaceOf(const Weather& w, const game_production::Scene& scene, Vec3 eye, const WeatherPlaceInfo& info, WeatherPlace& out) {
    if (!info.grid || (std::isfinite(w.placeSnow) && w.placeSnow >= 0)) return false;
    const Vec3 at{std::isfinite(eye.x) ? eye.x : 0.f, std::isfinite(eye.y) ? eye.y : 0.f, std::isfinite(eye.z) ? eye.z : 0.f};
    info.grid(scene, at, 0.f, 1, &out);  // (1 点: その場所)
    return true;
}

float PrecipitationNow(const Weather& w) {
    const float p = Unit(w.precipitation);
    if (!(w.fadeSeconds > 0) || !(w.fadeElapsed < w.fadeSeconds)) return p;
    const float t = Smooth(0.f, 1.f, std::max(w.fadeElapsed, 0.f) / w.fadeSeconds);
    return Lerp(std::clamp(w.fadeFrom.rain + w.fadeFrom.snow, 0.f, 1.f), p, t);
}

void BeginFade(Weather& w, float seconds) {
    w.fadeFrom = FieldsNowOf(w);  // (フィールドの天気: 場所の分 (土地の天気も) は NowOf があとで入れる)
    w.fadeSeconds = std::isfinite(seconds) && seconds > 0 ? seconds : 0.f;
    w.fadeElapsed = 0;
}

float RainNow(const WeatherNow& w) { return std::isfinite(w.rain) ? std::clamp(w.rain, 0.f, 1.f) : 0.f; }
float SnowNow(const WeatherNow& w) { return std::isfinite(w.snow) ? std::clamp(w.snow, 0.f, 1.f) : 0.f; }

float FogOf(const WeatherNow& w) {
    // 霧の量: 100 で 1 m につき 0.5 (5 m 先で 12 分の 1 になる)、50 で 0.125 (20 m 先で
    // 12 分の 1 になる)。55 あたりからのどしゃぶりと吹雪は、これに足される: 降る量 100 の雨だけで 120 m ほど先、
    // 雪だけで 60 m ほど先が 12 分の 1 (降る量 80 の雨だけなら 80 m ほど先が半分かすむ)。
    // (2026-12-09: 前は雨 0.2・雪 0.15 で、どしゃぶりの 30 m 先が灰色の切り抜きになった - 画面で確かめた)
    const float fog = std::isfinite(w.fog) ? std::clamp(w.fog, 0.f, 1.f) : 0.f;
    const float rain = Smooth(0.55f, 1.f, RainNow(w)), snow = Smooth(0.5f, 1.f, SnowNow(w));
    return 0.5f * fog * fog + 0.02f * rain * std::sqrt(rain) + 0.04f * snow * std::sqrt(snow);
}

Color FogColorOf(const WeatherNow& w, Color light) {
    // 晴れやくもりでは淡く、雨では暗く灰色に (少し青く)、雪では白く。
    const float rain = Smooth(0.f, 0.3f, RainNow(w)), snow = Smooth(0.f, 0.3f, SnowNow(w));
    const float k = 0.55f - 0.22f * rain + 0.2f * snow;
    return {light.r * k, light.g * k, light.b * (k + 0.04f * rain), 1};
}

Vec3 WindOf(float directionDegrees, float strength) {
    if (!std::isfinite(directionDegrees) || !(strength > 0) || !std::isfinite(strength)) return {0, 0, 0};
    // 0: 正面 (+Z)、+ は左 (-X へ)。左手系 (2026-11-20 から): 前の右手系の向きを Z で写したもの。
    const Vec3 r = TurnY(Vec3{0, 0, -1}, directionDegrees);
    const Vec3 d{r.x, r.y, -r.z};
    return {d.x * strength, 0, d.z * strength};
}

namespace {

// 雨や雪が降ると、頼んだ雲が少なくても雲が出る。降る量は雨と雪を足したもの (みぞれで雲が薄れない)。
float CoverOf(const WeatherNow& n) {
    const float c = std::clamp(n.clouds, 0.f, 1.f), falls = std::min(RainNow(n) + SnowNow(n), 1.f);
    return std::max(c, Smooth(0.f, 0.15f, falls) * (0.75f + 0.25f * falls));
}

}  // namespace

float SkyCoverOf(const Weather& w) { return CoverOf(NowOf(w, false)); }

bool LightningIn(const WeatherNow& n) { return n.lightning > 0.5f && CoverOf(n) > 0.5f; }

bool LightningOn(const Weather& w) { return LightningIn(NowOf(w, false)); }  // (「雷」と、カメラのいる所の土地の天気の雷)

void SpreadMax(std::span<const float> in, int cells, float reach, std::vector<float>& out) {
    out.clear();
    if (cells <= 0 || in.size() != static_cast<size_t>(cells) * static_cast<size_t>(cells)) return;
    const int r = std::isfinite(reach) && reach > 0 ? static_cast<int>(std::ceil(reach)) : 0;
    std::vector<float> fall(static_cast<size_t>(r) + 1, 1.f);
    for (int d = 1; d <= r; ++d) fall[static_cast<size_t>(d)] = 1 - Smooth(0.f, reach, static_cast<float>(d));
    // 値のあるマスから、まわり r マスへ配る (0 のマスは何も配らない: 雨雲の少ない地図はすぐ終わる。結果は、
    // まわり r マスの最大を集めるのと同じ)。
    auto pass = [&](const std::vector<float>& from, std::vector<float>& to, bool rows) {
        to.assign(from.size(), 0.f);
        auto at = [&](int a, int b) { return rows ? static_cast<size_t>(a) * cells + static_cast<size_t>(b) : static_cast<size_t>(b) * cells + static_cast<size_t>(a); };
        for (int a = 0; a < cells; ++a) {
            for (int c = 0; c < cells; ++c) {
                const float v = from[at(a, c)];
                if (!(v > 0)) continue;
                const int lo = std::max(c - r, 0), hi = std::min(c + r, cells - 1);
                for (int b = lo; b <= hi; ++b) {
                    float& to1 = to[at(a, b)];
                    to1 = std::max(to1, v * fall[static_cast<size_t>(std::abs(b - c))]);
                }
            }
        }
    };
    std::vector<float> first(in.begin(), in.end());
    for (float& v : first) v = std::isfinite(v) ? std::max(v, 0.f) : 0.f;
    std::vector<float> across;
    pass(first, across, true);
    pass(across, out, false);
}

void NearestDistance(std::span<const float> in, int cells, float reach, std::vector<float>& out) {
    out.clear();
    if (cells <= 0 || in.size() != static_cast<size_t>(cells) * static_cast<size_t>(cells)) return;
    constexpr float kFar = std::numeric_limits<float>::infinity();
    const float most = std::isfinite(reach) && reach > 0 ? reach : 0.f;
    const int r = static_cast<int>(std::ceil(most));
    const size_t n = static_cast<size_t>(cells);
    // 距離の 2 乗 = min (縦の差の 2 乗 + その行で一番近いマスまでの横の差の 2 乗): 横、縦の順に (正確な距離)。
    // どちらも、塗ったマス (届くマス) から、まわり r マスへ配る (塗っていない所は何もしない: 雨雲の少ない地図はすぐ終わる)。
    std::vector<float> across(in.size(), kFar);
    for (int z = 0; z < cells; ++z) {
        for (int c = 0; c < cells; ++c) {
            const float v = in[static_cast<size_t>(z) * n + static_cast<size_t>(c)];
            if (!(std::isfinite(v) && v > 0)) continue;
            for (int x = std::max(c - r, 0); x <= std::min(c + r, cells - 1); ++x) {
                float& a = across[static_cast<size_t>(z) * n + static_cast<size_t>(x)];
                a = std::min(a, static_cast<float>((x - c) * (x - c)));
            }
        }
    }
    std::vector<float> best(in.size(), kFar);
    for (int c = 0; c < cells; ++c) {
        for (int x = 0; x < cells; ++x) {
            const float a = across[static_cast<size_t>(c) * n + static_cast<size_t>(x)];
            if (!std::isfinite(a)) continue;
            for (int z = std::max(c - r, 0); z <= std::min(c + r, cells - 1); ++z) {
                float& b = best[static_cast<size_t>(z) * n + static_cast<size_t>(x)];
                b = std::min(b, static_cast<float>((z - c) * (z - c)) + a);
            }
        }
    }
    out.assign(in.size(), kFar);
    for (size_t k = 0; k < out.size(); ++k) {
        const float distance = std::sqrt(best[k]);
        if (distance <= most) out[k] = distance;
    }
}

namespace {

// 格子の点 (x, z) ごとに決まった 0 .. 1 (同じ点はいつも同じ)。
float LatticeValue(int x, int z) {
    uint32_t h = static_cast<uint32_t>(x) * 0x8DA6B343u ^ static_cast<uint32_t>(z) * 0xD8163841u ^ 0x2C1B3C6Du;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
}

// 値ノイズ (0 .. 1): 格子の点の値を、なめらかにつなぐ。
float ValueNoise(float x, float z) {
    if (!(std::fabs(x) < 1e6f) || !(std::fabs(z) < 1e6f)) return 0.5f;  // (数でない・遠すぎる: 真ん中)
    const float fx = std::floor(x), fz = std::floor(z);
    const int ix = static_cast<int>(fx), iz = static_cast<int>(fz);
    const float tx = Smooth(0.f, 1.f, x - fx), tz = Smooth(0.f, 1.f, z - fz);
    const float a = Lerp(LatticeValue(ix, iz), LatticeValue(ix + 1, iz), tx);
    const float b = Lerp(LatticeValue(ix, iz + 1), LatticeValue(ix + 1, iz + 1), tx);
    return Lerp(a, b, tz);
}

}  // namespace

float RainCloudReach(float x, float z) {
    const float k = ValueNoise(x / kRainCloudReachScale, z / kRainCloudReachScale);
    return kRainCloudSpreadLeast + (kRainCloudSpreadMost - kRainCloudSpreadLeast) * std::clamp(k, 0.f, 1.f);
}

float RainCloudThick(float distance, float reach) {
    if (std::isnan(distance) || std::isnan(reach)) return 0.f;
    if (distance <= 0) return 1.f;
    if (!(reach > 0) || !(distance < reach)) return 0.f;
    return 1 - Smooth(0.f, reach, distance);
}

void CloudSpreadOf(const PlaceClouds& clouds, CloudSpread& out) {
    out.any = false;
    out.spread.clear();
    out.halo.clear();
    out.thick.clear();
    constexpr size_t kCount = static_cast<size_t>(kCloudMapCells) * kCloudMapCells;
    if (clouds.rains.size() != kCount) return;
    // 描いた雨雲: 雨雲は場所ごとの幅で広げて外ほど薄く、そのまわりには白い雲 (雨雲に近いほど少し暗い)。
    // 空の雲だけ: 降る雨・濡れ・積雪はこの地図を読まない (広げない clouds.rains の元の地図: つなぎ 天候 × 気候)。
    auto unit = [](float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f; };
    std::vector<float> local(kCount), there(kCount), distance;
    for (size_t k = 0; k < kCount; ++k) {
        local[k] = unit(clouds.rains[k]);
        there[k] = Smooth(0.f, 0.15f, local[k]);  // (小雨でも、まわりの雲は増える)
        out.any = out.any || local[k] > 0;
    }
    if (!out.any) return;
    SpreadMax(local, kCloudMapCells, kRainCloudSpreadMost / kCloudMapCell, out.spread);
    SpreadMax(there, kCloudMapCells, kRainHaloSpread / kCloudMapCell, out.halo);
    NearestDistance(local, kCloudMapCells, kRainCloudSpreadMost / kCloudMapCell, distance);
    // 広げる幅のノイズは気候の地図の場所で (雨雲といっしょに風で動く。カメラが動いても変わらない)。
    const float driftX = std::isfinite(clouds.driftX) ? clouds.driftX : 0.f, driftZ = std::isfinite(clouds.driftZ) ? clouds.driftZ : 0.f;
    out.thick.assign(kCount, 0.f);
    constexpr size_t side = static_cast<size_t>(kCloudMapCells);
    for (size_t k = 0; k < kCount; ++k) {
        if (!std::isfinite(distance[k])) continue;
        const float x = clouds.firstX + static_cast<float>(k % side) * kCloudMapCell - driftX;
        const float z = clouds.firstZ + static_cast<float>(k / side) * kCloudMapCell - driftZ;
        out.thick[k] = RainCloudThick(distance[k] * kCloudMapCell, RainCloudReach(x, z));
    }
}

game_x_3d::SkyWeather SkyWeatherOf(const Weather& w, double seconds, const PlaceClouds* clouds, const WeatherPlace* here, const CloudSpread* spread) {
    // 雨は雲を暗い雨雲にし、雪の雲は淡くかすむ。雲が多いと太陽が暗くなる。
    const auto coverOf = [](const WeatherNow& n) { return CoverOf(n); };
    const WeatherNow scene = NowOf(w, false, here);  // シーン全体: 空の雲・暗さ・雨雲 (場所ごとのものは地図で)
    const WeatherNow now = NowOf(w, true, here);     // カメラのいる所: 日の光の弱まり・もや
    const float r = RainNow(scene), sn = SnowNow(scene);
    const float cover = coverOf(scene), coverHere = coverOf(now);
    const float rHere = RainNow(now), snHere = SnowNow(now);
    game_x_3d::SkyWeather s;
    s.cover = cover;
    s.dark = std::clamp((0.15f * cover + 0.45f * Smooth(0.45f, 1.f, cover) + 0.5f * r * (0.5f + 0.5f * cover)) * (1 - 0.35f * sn), 0.f, 1.f);
    s.haze = std::clamp(0.02f + 0.15f * coverHere * coverHere + 0.45f * rHere * rHere + 0.5f * snHere + 0.6f * std::clamp(now.fog, 0.f, 1.f), 0.f, 1.f);
    s.through = std::clamp(1 - 0.75f * Smooth(0.3f, 1.f, coverHere) - 0.35f * rHere - 0.15f * snHere, 0.06f, 1.f);
    s.rain = std::clamp(r + sn, 0.f, 1.f);  // 雨雲 (降るものの上)
    s.snow = r + sn > 0 ? std::clamp(sn / (r + sn), 0.f, 1.f) : 0.f;
    // 雷: ときどき光る (稲妻と同じ時: Lightning.h)。時間が進んでいる間だけ。
    if (LightningIn(scene)) {
        // 空の光は遊ぶ人の「点滅・フラッシュ」で弱める (プラグイン「アクセシビリティ」。入っていなければ 1)。
        if (const auto strike = StrikeAt(seconds)) s.flash = strike->strength * FlashGlow(strike->age) * game_production::FlashScale();
    }
    s.driftX = w.driftX;
    s.driftZ = w.driftZ;
    s.windX = now.windX;
    s.windZ = now.windZ;
    // 場所ごとの雲と雨雲 (つなぎ 天候 × 気候 の地図): 空がその向きの雲を描く。塗っていないマスは
    // シーン全体と同じ値 (割合 0・降る量 0 なら cover / rain そのもの)。
    constexpr size_t kCount = static_cast<size_t>(kCloudMapCells) * kCloudMapCells;
    if (clouds && clouds->shares.size() == kCount && clouds->amounts.size() == kCount && clouds->rains.size() == kCount &&
        std::isfinite(clouds->firstX) && std::isfinite(clouds->firstZ)) {
        auto unit = [](float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f; };
        s.cloudCovers.resize(kCount);
        s.cloudRains.resize(kCount);
        s.cloudNears.assign(kCount, 0.f);
        s.cloudRainThicks.assign(kCount, s.rain > 0 ? 1.f : 0.f);  // (シーン全体が降る: どこも雨雲)
        // 雨雲の広がり (重い所): 作り置きがあればそれ、無ければここで作る。
        CloudSpread made;
        const bool fits = spread && (!spread->any || (spread->spread.size() == kCount && spread->halo.size() == kCount && spread->thick.size() == kCount));
        if (!fits) CloudSpreadOf(*clouds, made);
        const CloudSpread& c = fits ? *spread : made;
        // 土地の天気 (天気の地域。段階 3): マスごとに、フィールドの天気からその土地の雲と降水量へ (カメラのいる所の土地の
        // 天気は入れない: マスの土地のもの)。土地の天気の無い地図: どのマスも空全体の値 (今までどおり)。
        const bool owned = clouds->owns.size() == kCount && clouds->ownClouds.size() == kCount && clouds->ownRains.size() == kCount;
        const WeatherNow bare = owned ? FieldsNowOf(w) : WeatherNow{};
        const float bareFalls = owned ? PrecipitationNow(w) : 0.f;
        for (size_t k = 0; k < kCount; ++k) {
            float cellCover = cover, cellRain = s.rain;
            if (owned) {
                const float ow = unit(clouds->owns[k]);
                WeatherNow n = bare;
                n.clouds = Lerp(bare.clouds, unit(clouds->ownClouds[k]), ow);
                n.rain = Lerp(bareFalls, unit(clouds->ownRains[k]), ow);
                n.snow = 0;
                cellCover = CoverOf(n);
                cellRain = n.rain;
                s.cloudRainThicks[k] = cellRain > 0 ? 1.f : 0.f;
            }
            const float base = cellCover + (unit(clouds->amounts[k]) - cellCover) * unit(clouds->shares[k]);
            const float nearby = c.any ? c.halo[k] : 0.f;
            s.cloudCovers[k] = std::max(base, kRainHaloCover * nearby);
            s.cloudRains[k] = std::max(cellRain, c.any ? c.spread[k] : 0.f);
            s.cloudNears[k] = nearby;
            if (c.any) s.cloudRainThicks[k] = std::max(s.cloudRainThicks[k], c.thick[k]);
        }
        s.cloudCells = kCloudMapCells;
        s.cloudCell = kCloudMapCell;
        s.cloudFirstX = clouds->firstX;
        s.cloudFirstZ = clouds->firstZ;
    }
    return s;
}

namespace {

// 今降っている、濡らすもの (雨: 最後は全部。雪: 溶ける所で少し)。それぞれについて、降る向き、
// 濡らす程度の上限とその速さ (1 秒あたり)、覆いの下へしみこむ距離の上限とその速さ
// (1 秒あたりのメートル) を持つ。
struct Wetting {
    Vec3 way;
    float most, speed;
    float seepMost, seepSpeed;
};
std::vector<Wetting> WettingNow(const WeatherNow& now) {
    std::vector<Wetting> out;
    const Vec3 wind{now.windX, 0, now.windZ};
    // 雨: 最後は全部濡れる。強く降るほど早い (RainWetSpeed: どしゃぶりで 25 秒ほど、霧雨で 1 分半ほど)。
    // 覆いの下へしみこむ: どしゃぶりは 2 分足らずで 1 m、霧雨は 7 分ほどで (2026-11-20)。
    if (const float rain = RainNow(now); rain > 0) {
        out.push_back({FallDirection(Precipitation::Kind::Rain, wind), 1.f, RainWetSpeed(rain), kSeepRain, 0.002f + rain * 0.008f});
    }
    // 雪: 溶ける所で少し濡れる。ゆっくりで (2026-11-19)、しみこむ距離も短い。
    if (const float snow = SnowNow(now); snow > 0) {
        out.push_back({FallDirection(Precipitation::Kind::Snow, wind), kSnowWet, 0.002f + snow * 0.012f, kSeepSnow, 0.001f + snow * 0.003f});
    }
    return out;
}

}  // namespace

float RainWetSpeed(float rain) {
    // 弱い雨ほど前より少し速く (2026-11-22)、どしゃぶり (1) は前と同じ 0.04。
    const float r = std::isfinite(rain) ? std::clamp(rain, 0.f, 1.f) : 0.f;
    return 0.006f + 0.034f * std::pow(r, 0.75f);
}

namespace {

float Finite0(float v) { return std::isfinite(v) ? std::max(v, 0.f) : 0.f; }
float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// 濡れきった所が乾くまでの秒 (日なた・日陰)。
constexpr float kSunDry = 90.f, kShadeDry = 300.f;

// `way` とみなせる向き (kWetWayDegrees 以内) の番号 (無い: -1)。
int WayFor(std::span<const WetWay> ways, Vec3 way) {
    const float close = std::cos(kWetWayDegrees * kDegrees);
    for (size_t k = 0; k < ways.size() && k < kWetWays; ++k) {
        if (Dot(ways[k].way, way) >= close) return static_cast<int>(k);
    }
    return -1;
}

// 今の濡らすもの (`wetting`: どこかで降っているもの) の向きを `ways` に用意し、しみこみを進める。
// 新しい向きの入る所がないときは、一番濡れていない向き (`totals`: 向きごとの濡れと積雪の合計) に代わる
// (このフレームで使う向きは除く)。代わった向き・新しい向きは `fresh` に (その濡れは 0 から)。
void PrepareWays(std::vector<WetWay>& ways, const std::vector<Wetting>& wetting, float dt, std::array<float, kWetWays> totals,
                 std::array<bool, kWetWays>& fresh) {
    fresh.fill(false);
    std::array<bool, kWetWays> used{};
    for (const Wetting& w : wetting) {
        int k = WayFor(ways, w.way);
        if (k < 0) {
            if (ways.size() < kWetWays) {
                ways.push_back({w.way, 0, 0});
                k = static_cast<int>(ways.size()) - 1;
            } else {
                for (size_t j = 0; j < kWetWays; ++j) {
                    if (!used[j] && (k < 0 || totals[j] < totals[static_cast<size_t>(k)])) k = static_cast<int>(j);
                }
                if (k < 0) continue;
                ways[static_cast<size_t>(k)] = {w.way, 0, 0};
            }
            fresh[static_cast<size_t>(k)] = true;
            totals[static_cast<size_t>(k)] = 0;
        }
        used[static_cast<size_t>(k)] = true;
        WetWay& it = ways[static_cast<size_t>(k)];
        if (it.seep < w.seepMost) it.seep = std::min(w.seepMost, it.seep + dt * w.seepSpeed);
    }
}

// 1 つの場所の濡れと積雪 (`levels`: `ways` と同じ並び) を、その場所の今の天候 `now` で `dt` 進める
// (向きは PrepareWays が用意したもの)。作れる分まで濡れ、雨や雪が降っている間は何も乾かない。積雪は
// 全部の向きまとめて StepSnowCover のとおりに動かす - 降ったものは降る向きに入り、溶けるものは全部の
// 向きから同じだけ引く。
void StepLevels(std::span<const WetWay> ways, WetLevel* levels, const WeatherNow& now, float dt, float snowMost) {
    const size_t count = std::min(ways.size(), kWetWays);
    float snowBefore = 0;
    for (size_t k = 0; k < count; ++k) snowBefore += Finite0(levels[k].snow);
    const float snowAfter = StepSnowCover(snowBefore, now, snowMost, dt);
    const std::vector<Wetting> wetting = WettingNow(now);
    for (const Wetting& w : wetting) {
        const int k = WayFor(ways, w.way);
        if (k < 0) continue;
        for (float* level : {&levels[k].sun, &levels[k].shade}) {
            if (*level < w.most) *level = std::min(w.most, *level + dt * w.speed);
        }
    }
    if (wetting.empty()) {
        for (size_t k = 0; k < count; ++k) {
            levels[k].sun = std::max(0.f, levels[k].sun - dt / kSunDry);
            levels[k].shade = std::max(0.f, levels[k].shade - dt / kShadeDry);
        }
    }
    if (snowAfter > snowBefore && SnowNow(now) > 0) {
        const int k = WayFor(ways, FallDirection(Precipitation::Kind::Snow, {now.windX, 0, now.windZ}));
        if (k >= 0) levels[k].snow = Finite0(levels[k].snow) + (snowAfter - snowBefore);
    } else if (snowAfter < snowBefore) {
        const float keep = snowBefore > 0 ? snowAfter / snowBefore : 0.f;
        for (size_t k = 0; k < count; ++k) levels[k].snow = Finite0(levels[k].snow) * keep;
    }
}

bool Dry(const WetLevel& l) { return l.sun <= 0 && l.shade <= 0 && !(l.snow > 0); }

}  // namespace

WetKeep WetKeepOf(const WetWay& way, const WeatherNow& now) {
    WetKeep keep;
    for (const Wetting& w : WettingNow(now)) {
        if (WayFor(std::span(&way, 1), w.way) < 0) continue;
        const float raw = std::max(Finite0(way.sun), Finite0(way.shade));
        const float level = raw > 0 ? std::max(raw, 0.02f) : 1.f;  // (0: カメラの所はまだ濡れていない - 濡れきった所として)
        keep.rise = std::max(keep.rise, w.speed / level);
        keep.fall = 1 / kShadeDry / level;
        if (raw > 0 && raw < w.most) keep.swell = std::max(keep.swell, w.speed / level);
    }
    return keep;
}

void StepWet(std::vector<WetWay>& ways, const WeatherNow& now, float dt, float snowMost) {
    dt = std::isfinite(dt) ? std::max(dt, 0.f) : 0.f;
    // シーン全体で 1 つの場所: 向きの濡れと積雪が、その場所の値。
    std::array<float, kWetWays> totals{};
    for (size_t k = 0; k < ways.size() && k < kWetWays; ++k) totals[k] = ways[k].sun + ways[k].shade + ways[k].snow;
    std::array<bool, kWetWays> fresh{};
    const std::vector<Wetting> wetting = WettingNow(now);
    PrepareWays(ways, wetting, dt, totals, fresh);
    WetCell levels{};
    for (size_t k = 0; k < ways.size() && k < kWetWays; ++k) levels[k] = {ways[k].sun, ways[k].shade, ways[k].snow};
    StepLevels(ways, levels.data(), now, dt, snowMost);
    for (size_t k = 0; k < ways.size() && k < kWetWays; ++k) {
        ways[k].sun = levels[k].sun;
        ways[k].shade = levels[k].shade;
        ways[k].snow = levels[k].snow;
    }
    if (wetting.empty()) std::erase_if(ways, [](const WetWay& w) { return Dry({w.sun, w.shade, w.snow}); });
}

namespace {

// 地図の 1 マス (m。おかしな値: kWetMapCell)。
float CellOf(float cell) { return std::isfinite(cell) && cell > 0 ? cell : kWetMapCell; }

}  // namespace

void WetMapFirst(Vec3 eye, int& firstX, int& firstZ, float cell) {
    cell = CellOf(cell);
    auto first = [cell](float v) {
        const float c = std::isfinite(v) ? std::clamp(std::floor(v / cell), -1e8f, 1e8f) : 0.f;
        return static_cast<int>(c) - kWetMapCells / 2;
    };
    firstX = first(eye.x);
    firstZ = first(eye.z);
}

void PlaceCellsFor(Weather& w, const game_production::Scene& scene, Vec3 eye, const WeatherPlaceInfo& info, float cell) {
    if (!info.grid) return;
    cell = CellOf(cell);
    WetMapFirst(eye, w.placeFirstX, w.placeFirstZ, cell);
    // (一辺が偶数: 真ん中は最初のマスから kWetMapCells / 2 マスの角。点はマスの真ん中)
    const Vec3 center{static_cast<float>(w.placeFirstX + kWetMapCells / 2) * cell, std::isfinite(eye.y) ? eye.y : 0.f,
                      static_cast<float>(w.placeFirstZ + kWetMapCells / 2) * cell};
    w.placeCells.assign(size_t{kWetMapCells} * kWetMapCells, WeatherPlace{});
    info.grid(scene, center, cell, kWetMapCells, w.placeCells.data());
}

void MoveWetMap(WetMap& map, std::span<const WetWay> ways, int firstX, int firstZ) {
    const size_t n = size_t{kWetMapCells};
    if (map.cells.size() != n * n) {
        WetCell start{};
        for (size_t k = 0; k < ways.size() && k < kWetWays; ++k) start[k] = {ways[k].sun, ways[k].shade, ways[k].snow};
        map.cells.assign(n * n, start);
        map.firstX = firstX;
        map.firstZ = firstZ;
        return;
    }
    if (firstX == map.firstX && firstZ == map.firstZ) return;
    std::vector<WetCell> moved(n * n);
    const long long last = kWetMapCells - 1;
    for (long long z = 0; z < kWetMapCells; ++z) {
        const long long fromZ = std::clamp(z + firstZ - map.firstZ, 0LL, last);
        for (long long x = 0; x < kWetMapCells; ++x) {
            const long long fromX = std::clamp(x + firstX - map.firstX, 0LL, last);
            moved[static_cast<size_t>(z) * n + static_cast<size_t>(x)] = map.cells[static_cast<size_t>(fromZ) * n + static_cast<size_t>(fromX)];
        }
    }
    map.cells = std::move(moved);
    map.firstX = firstX;
    map.firstZ = firstZ;
}

void StepWetMap(WetMap& map, std::vector<WetWay>& ways, std::span<const WeatherPlace> places, const WeatherNow& now, float precipitation, float dt,
                float snowMost, Vec3 eye) {
    dt = std::isfinite(dt) ? std::max(dt, 0.f) : 0.f;
    if (map.cells.empty() || places.size() != map.cells.size()) return;
    // マスごとの今の天候 (雨と雪だけが場所で変わる) と、どこかで降っている一番多いもの (向きとしみこみ)。
    std::vector<WeatherNow> here(map.cells.size(), now);
    WeatherNow most = now;
    most.rain = most.snow = 0;
    for (size_t i = 0; i < here.size(); ++i) {
        PlacedShare(precipitation, places[i], here[i].rain, here[i].snow);
        most.rain = std::max(most.rain, here[i].rain);
        most.snow = std::max(most.snow, here[i].snow);
    }
    std::array<float, kWetWays> totals{};
    for (const WetCell& c : map.cells) {
        for (size_t k = 0; k < kWetWays; ++k) totals[k] = std::max(totals[k], c[k].sun + c[k].shade + c[k].snow);
    }
    std::array<bool, kWetWays> fresh{};
    const std::vector<Wetting> wetting = WettingNow(most);
    PrepareWays(ways, wetting, dt, totals, fresh);
    for (size_t i = 0; i < map.cells.size(); ++i) {
        WetCell& c = map.cells[i];
        for (size_t k = 0; k < kWetWays; ++k) {
            if (fresh[k] || k >= ways.size()) c[k] = {};
        }
        StepLevels(ways, c.data(), here[i], dt, snowMost);
    }
    if (wetting.empty()) {
        // 全部のマスで乾いて溶けた向きは消す (マスの並びも詰める)。
        for (size_t k = std::min(ways.size(), kWetWays); k-- > 0;) {
            const bool dry = std::all_of(map.cells.begin(), map.cells.end(), [k](const WetCell& c) { return Dry(c[k]); });
            if (!dry) continue;
            ways.erase(ways.begin() + static_cast<std::ptrdiff_t>(k));
            for (WetCell& c : map.cells) {
                std::move(c.begin() + static_cast<std::ptrdiff_t>(k) + 1, c.end(), c.begin() + static_cast<std::ptrdiff_t>(k));
                c.back() = {};
            }
        }
    }
    // スクリプトが読む濡れと積雪 (rm::Sky::Wetness など): カメラのいるマス。
    if (const WetCell* at = WetCellAt(map, eye.x, eye.z)) {
        for (size_t k = 0; k < ways.size() && k < kWetWays; ++k) {
            ways[k].sun = (*at)[k].sun;
            ways[k].shade = (*at)[k].shade;
            ways[k].snow = (*at)[k].snow;
        }
    }
}

const WetCell* WetCellAt(const WetMap& map, float x, float z) {
    const size_t n = size_t{kWetMapCells};
    if (map.cells.size() != n * n) return nullptr;
    auto index = [cell = CellOf(map.cell)](float v, int first) {
        const float c = std::isfinite(v) ? std::floor(v / cell) - static_cast<float>(first) : 0.f;
        return static_cast<size_t>(std::clamp(c, 0.f, static_cast<float>(kWetMapCells - 1)));
    };
    return &map.cells[index(z, map.firstZ) * n + index(x, map.firstX)];
}

namespace {

float CellSnow(const WetCell& c) {
    float all = 0;
    for (const WetLevel& l : c) all += Finite0(l.snow);
    return all;
}

}  // namespace

float WetMapMostSnow(const WetMap& map) {
    float most = 0;
    for (const WetCell& c : map.cells) most = std::max(most, CellSnow(c));
    return most;
}

float WetMapMostSnowNear(const WetMap& map, float x, float z, float reach) {
    const size_t n = size_t{kWetMapCells};
    if (map.cells.size() != n * n) return 0;
    const float r = std::isfinite(reach) ? std::max(reach, 0.f) : 0.f;
    // (地図の外は一番近いマス: WetCellAt と同じ)
    auto cell = [size = CellOf(map.cell)](float v, int first) {
        const float c = std::isfinite(v) ? std::floor(v / size) - static_cast<float>(first) : 0.f;
        return static_cast<size_t>(std::clamp(c, 0.f, static_cast<float>(kWetMapCells - 1)));
    };
    const size_t x0 = cell(x - r, map.firstX), x1 = cell(x + r, map.firstX);
    const size_t z0 = cell(z - r, map.firstZ), z1 = cell(z + r, map.firstZ);
    float most = 0;
    for (size_t j = z0; j <= z1; ++j) {
        for (size_t i = x0; i <= x1; ++i) most = std::max(most, CellSnow(map.cells[j * n + i]));
    }
    return most;
}

WetMapInfo WetMapInfoOf(const WetMap& map) {
    if (map.cells.size() != size_t{kWetMapCells} * kWetMapCells) return {};
    const float cell = CellOf(map.cell);
    return {static_cast<float>(map.firstX) * cell, static_cast<float>(map.firstZ) * cell, cell, static_cast<float>(kWetMapCells)};
}

std::vector<float> WetMapTexels(const WetMap& map) {
    const size_t n = size_t{kWetMapCells};
    if (map.cells.size() != n * n) return {};
    std::vector<float> out(n * 3 * n * 4, 0.f);
    for (size_t z = 0; z < n; ++z) {
        for (size_t x = 0; x < n; ++x) {
            const WetCell& c = map.cells[z * n + x];
            for (size_t k = 0; k < kWetWays; ++k) {
                out[(z * 3 * n + x) * 4 + k] = std::isfinite(c[k].sun) ? std::clamp(c[k].sun, 0.f, 1.f) : 0.f;
                out[(z * 3 * n + n + x) * 4 + k] = std::isfinite(c[k].shade) ? std::clamp(c[k].shade, 0.f, 1.f) : 0.f;
                out[(z * 3 * n + 2 * n + x) * 4 + k] = std::isfinite(c[k].snow) ? std::clamp(c[k].snow, 0.f, kMostSnowDepth) : 0.f;
            }
        }
    }
    return out;
}

namespace {

// 雪の降る向きの番号 (無ければ足す。入る所が無い: -1)。
int SnowWay(std::vector<WetWay>& ways, const WeatherNow& now) {
    const Vec3 way = FallDirection(Precipitation::Kind::Snow, {now.windX, 0, now.windZ});
    int k = WayFor(ways, way);
    if (k < 0 && ways.size() < kWetWays) {
        WetWay fresh;
        fresh.way = way;
        ways.push_back(fresh);
        k = static_cast<int>(ways.size()) - 1;
    }
    return k;
}

}  // namespace

void StartSnow(std::vector<WetWay>& ways, const WeatherNow& now, float most) {
    most = std::isfinite(most) ? std::clamp(most, 0.f, kMostSnowDepth) : 0.f;
    if (!(SnowNow(now) > 0) || !(most > 0)) return;
    if (const int k = SnowWay(ways, now); k >= 0) ways[static_cast<size_t>(k)].snow = std::max(Finite0(ways[static_cast<size_t>(k)].snow), most);
}

void StartSnowMap(WetMap& map, std::vector<WetWay>& ways, std::span<const WeatherPlace> places, const WeatherNow& now, float precipitation,
                  float most) {
    most = std::isfinite(most) ? std::clamp(most, 0.f, kMostSnowDepth) : 0.f;
    if (!(most > 0) || map.cells.empty() || places.size() != map.cells.size()) return;
    bool any = false;
    for (const WeatherPlace& p : places) {
        float rain = 0, snow = 0;
        PlacedShare(precipitation, p, rain, snow);
        any = any || snow > 0;
    }
    if (!any) return;
    const int k = SnowWay(ways, now);
    if (k < 0) return;
    for (size_t i = 0; i < map.cells.size(); ++i) {
        float rain = 0, snow = 0;
        PlacedShare(precipitation, places[i], rain, snow);
        if (!(snow > 0)) continue;
        WetLevel& l = map.cells[i][static_cast<size_t>(k)];
        l.snow = std::max(Finite0(l.snow), most * snow / (rain + snow));
    }
}

const WetMap* WetMapNow(const Weather& w) { return w.wetCounted && !w.wetMap.cells.empty() ? &w.wetMap : nullptr; }

float WetnessOf(const std::vector<WetWay>& ways) {
    float most = 0;
    for (const WetWay& w : ways) most = std::max(most, w.sun);
    return most;
}

std::vector<WetWay> WetNow(const Weather& w) { return w.wetCounted ? w.wetWays : std::vector<WetWay>{}; }

float StepSnowCover(float cover, const WeatherNow& now, float most, float dt) {
    dt = std::isfinite(dt) ? std::max(dt, 0.f) : 0.f;
    most = std::isfinite(most) ? std::clamp(most, 0.f, kMostSnowDepth) : 0.f;
    cover = std::isfinite(cover) ? std::clamp(cover, 0.f, most) : 0.f;
    if (const float rate = SnowFallRate(now); rate > 0) {
        return std::min(most, cover + dt * rate);  // (降る量に比例: 量 0.5 なら量 1 の半分)
    }
    return std::max(0.f, cover - dt * (0.0002f + RainNow(now) * 0.002f));
}

float SnowFallRate(const WeatherNow& now) { return SnowNow(now) * (std::isfinite(now.snowSpeed) ? std::max(now.snowSpeed, 0.f) : 0.f); }

float SnowCoverNow(const Weather& w) {
    float all = 0;
    for (const WetWay& way : WetNow(w)) all += std::isfinite(way.snow) ? std::max(way.snow, 0.f) : 0.f;
    return all;
}

void RunWeather(game_production::SystemContext& ctx) {
    Weather* w = ctx.scene.Setting<Weather>();
    if (!w) return;
    const float dt = std::isfinite(ctx.dt) ? std::max(ctx.dt, 0.f) : 0.f;
    if (w->fadeSeconds > 0 && w->fadeElapsed < w->fadeSeconds) w->fadeElapsed = std::min(w->fadeElapsed + dt, w->fadeSeconds);
    if (!w->wetCounted) w->snowIn = w->snowing ? 1.f : 0.f;  // (エディターで見えていた状態から。そのあとゆっくり変わる)
    // 雪にする: 雨から雪へ (または戻る) 約 5 秒かけて変わる。
    const float snowTo = w->snowing ? 1.f : 0.f, snowFrom = std::isfinite(w->snowIn) ? std::clamp(w->snowIn, 0.f, 1.f) : snowTo;
    w->snowIn = snowFrom < snowTo ? std::min(snowTo, snowFrom + dt / 5.f) : std::max(snowTo, snowFrom - dt / 5.f);
    const WeatherNow now = NowOf(*w);
    if (!w->wetCounted) {
        w->wetWays.clear();  // (ゲームは乾いて始まり、雪は降るにつれて積もる - 2026-11-19 / 20。はじめから積もっている: 下で置く)
        w->wetMap = {};
        w->wetCounted = true;
        w->snowStartPending = w->snowFromStart;
    }
    if (w->placeCells.size() == size_t{kWetMapCells} * kWetMapCells) {
        // 場所ごと (答える者が今のフレームのマスを書いた): 地図をカメラのまわりへずらし、マスごとに進める。
        MoveWetMap(w->wetMap, w->wetWays, w->placeFirstX, w->placeFirstZ);
        if (w->snowStartPending) StartSnowMap(w->wetMap, w->wetWays, w->placeCells, now, PrecipitationNow(*w), SnowMostOf(*w));
        w->snowStartPending = false;
        const Vec3 eye{static_cast<float>(w->placeFirstX + kWetMapCells / 2) * kWetMapCell, 0,
                       static_cast<float>(w->placeFirstZ + kWetMapCells / 2) * kWetMapCell};
        StepWetMap(w->wetMap, w->wetWays, w->placeCells, now, PrecipitationNow(*w), dt, SnowMostOf(*w), eye);
    } else {
        w->wetMap = {};  // (答える者がいない: シーン全体で 1 つ)
        if (w->snowStartPending) StartSnow(w->wetWays, now, SnowMostOf(*w));
        w->snowStartPending = false;
        StepWet(w->wetWays, now, dt, SnowMostOf(*w));
    }
    w->placeCells.clear();  // (次のフレームも、答える者が書く)
    w->driftX = std::fmod(w->driftX + now.windX * dt, kDriftWrap);
    w->driftZ = std::fmod(w->driftZ + now.windZ * dt, kDriftWrap);
}

}  // namespace rm::weather
