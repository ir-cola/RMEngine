// プラグイン 天候 (weather/runtime) のテスト: 天候ごとに空・雷・フェード・風・濡れ・降るものがどう
// 決まるか、シェーダーがコンパイルできるか (D3DCompile、描くときと同じやり方) を調べる。3D 空間のも使う。

#include "Test.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/Sky.h"
#include "core/reflect/Data.h"
#include "rm_engine/space3d/runtime/Lighting.h"
#include "rm_engine/space3d/runtime/RendererShaders.h"
#include "rm_engine/space3d/runtime/SkyShader.h"
#include "rm_engine/space3d/runtime/View.h"
#include "rm_engine/weather/runtime/Falling.h"
#include "rm_engine/weather/runtime/Lightning.h"
#include "rm_engine/weather/runtime/RainShafts.h"
#include "rm_engine/weather/runtime/Weather.h"
#include "rm_engine/weather/runtime/WeatherBlocks.h"

#include <Windows.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#pragma comment(lib, "d3dcompiler.lib")

using namespace rm;
using namespace rm::weather;
using game_x_3d::LookOf;
using game_x_3d::Sky;
using game_x_3d::SkyKind;
using game_x_3d::SkyLook;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
bool Near(Vec3 a, Vec3 b, float eps = 1e-3f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }

bool Compiles(const std::string& hlsl, const char* entry, const char* target, std::string* error = nullptr) {
    Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
    const HRESULT hr = D3DCompile(hlsl.data(), hlsl.size(), "weather", nullptr, nullptr, entry, target, D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors);
    if (FAILED(hr) && error && errors) *error = static_cast<const char*>(errors->GetBufferPointer());
    return SUCCEEDED(hr);
}

Weather Of(WeatherPreset preset) {
    Weather w;
    ApplyPreset(w, preset);
    return w;
}

// 天候 `w` のときの `hour` 時の地球の空 (絵が見せるとおり。空は 天候 に尋ねる)。
SkyLook LookWith(float hour, const Weather& w, double seconds = 0) {
    Sky s;
    s.kind = SkyKind::Earth;
    s.hour = hour;
    return LookOf(s, seconds, SkyWeatherOf(w, seconds));
}

}  // namespace

// テンプレートは量をまとめて決める (風の向きは変えない)。新しい版の値は何もしない。
RM_TEST(Weather_Presets) {
    Weather w;
    w.windDirection = 45;
    ApplyPreset(w, WeatherPreset::Storm);
    CHECK(w.cloudAmount == 100.f && w.precipitation == 100.f && !w.snowing && w.lightning && w.windStrength > 15.f && w.windDirection == 45.f && w.fogAmount > 0.f);
    ApplyPreset(w, WeatherPreset::Clear);
    CHECK(w.cloudAmount == 0.f && w.precipitation == 0.f && !w.lightning && w.windStrength < 2.f && w.fogAmount == 0.f);
    ApplyPreset(w, WeatherPreset::Foggy);
    CHECK(w.fogAmount >= 50.f && w.precipitation == 0.f);
    ApplyPreset(w, WeatherPreset::HeavySnow);
    CHECK(w.snowing && w.precipitation == 80.f);
    const Weather before = w;
    ApplyPreset(w, static_cast<WeatherPreset>(99));
    CHECK(w.cloudAmount == before.cloudAmount && w.precipitation == before.precipitation);
    // 弱い雨から強い雨へ、雨は増えるだけ。どのテンプレートもそうなる (13)。
    float last = -1;
    for (const WeatherPreset p : {WeatherPreset::Sprinkle, WeatherPreset::Drizzle, WeatherPreset::Rain, WeatherPreset::Downpour, WeatherPreset::Storm}) {
        CHECK(Of(p).precipitation > last && !Of(p).snowing);
        last = Of(p).precipitation;
    }
    CHECK(reflect::TypeOf<Weather>().fields.size() > 0 && kWeatherPresets == 13);
    // 量は 10 分の 1 の単位で持つ (インスペクターは "12.3" と見せ、それ以下は切り捨てる)。
    const reflect::FieldDesc* rain = nullptr;
    for (const reflect::FieldDesc& f : reflect::TypeOf<Weather>().fields) {
        if (std::string_view(f.name) == "precipitation") rain = &f;
    }
    CHECK(rain && rain->decimals == 1 && reflect::SanitizeNumber(*rain, 33.37, 0) == 33.3 && reflect::FormatNumber(*rain, 33.37) == "33.3");
    CHECK(rain && reflect::SanitizeNumber(*rain, 120, 0) == 100);
}

// 天候が空に伝えること: 雲が少ないと快晴 (太陽はほとんど陰らない)、多いとくもり。雨が降ると雲が
// 暗くなって雨雲になる (雲が少なくても雲が出る)。雪の雲は白っぽく、かすんでいる。
RM_TEST(Weather_SkyLook) {
    const SkyLook noon = LookWith(12, Of(WeatherPreset::Fair));
    const SkyLook rain = LookWith(12, Of(WeatherPreset::Rain));
    CHECK(rain.lightStrength < noon.lightStrength * 0.5f);
    CHECK(rain.constants.param[1][0] > noon.constants.param[1][0]);
    Weather thin, thick;
    thin.cloudAmount = 10;
    thick.cloudAmount = 100;
    CHECK(LookWith(12, thick).constants.param[1][0] > LookWith(12, thin).constants.param[1][0]);
    CHECK(LookWith(12, thick).lightStrength < LookWith(12, thin).lightStrength);
    CHECK(LookWith(12, thin).lightStrength > noon.lightStrength * 0.95f);  // (雲が少ない: 太陽はそのまま)
    Weather none;
    none.cloudAmount = 0;
    CHECK(Near(LookWith(12, none).constants.param[1][0], 0.f));
    CHECK(LookWith(12, Of(WeatherPreset::Cloudy)).lightStrength < noon.lightStrength * 0.7f);
    CHECK(rain.lightStrength < noon.lightStrength * 0.35f && rain.ambientSky.b < noon.ambientSky.b * 0.7f);
    // 雨は雲を暗くする: 同じ雲で雨が多いほど暗い。晴れた空に雨を降らせると雲が出る。
    Weather grey = Of(WeatherPreset::Cloudy), raining = grey;
    raining.precipitation = 60;
    CHECK(SkyWeatherOf(raining, 0).dark > SkyWeatherOf(grey, 0).dark + 0.2f);
    Weather sudden;
    sudden.cloudAmount = 0;
    sudden.precipitation = 50;
    CHECK(SkyWeatherOf(sudden, 0).cover > 0.7f);
    // 雪: 雨の雲より白っぽく、かすんでいる。
    CHECK(SkyWeatherOf(Of(WeatherPreset::Snow), 0).dark < SkyWeatherOf(Of(WeatherPreset::Rain), 0).dark);
    CHECK(SkyWeatherOf(Of(WeatherPreset::Snow), 0).haze > SkyWeatherOf(Of(WeatherPreset::Cloudy), 0).haze);
    // 天候 が何もない快晴の空は 晴れ とほぼ同じ (20)。
    Sky plain;
    plain.kind = SkyKind::Earth;
    plain.hour = 12;
    CHECK(Near(LookOf(plain, 0).lightStrength, noon.lightStrength, 0.05f));
    // 降るもの: 頼まれた量だけ (/ 100)。頼まれなければ降らない。
    CHECK(Near(RainNow(NowOf(Of(WeatherPreset::Rain))), 0.5f) && SnowNow(NowOf(Of(WeatherPreset::Rain))) == 0.f);
    CHECK(Near(SnowNow(NowOf(Of(WeatherPreset::Blizzard))), 1.f) && RainNow(NowOf(Of(WeatherPreset::Blizzard))) == 0.f);
    CHECK(RainNow(NowOf(thick)) == 0.f && SnowNow(NowOf(thick)) == 0.f);
    // 降水量 は 1 つ: 雨、または 雪にする なら雪。両方は降らない。
    Weather off = Of(WeatherPreset::Snow);
    off.snowing = false;
    CHECK(SnowNow(NowOf(off)) == 0.f && Near(RainNow(NowOf(off)), 0.5f));
    for (int k = 0; k <= 100; ++k) {
        const float x = static_cast<float>(k) / 100.f;
        CHECK(std::min(RainShare(x), SnowShare(x)) == 0.f);  // (両方は降らない)
    }
    CHECK(RainShare(0) == 1.f && SnowShare(1) == 1.f && RainShare(0.49f) > 0.1f && RainShare(0.49f) < 0.2f && Near(SnowShare(0.5f), 0.15f));  // (霧雨、そして小雪)
    // 霧: 霧の量 (100 で数 m 先まで、50 で 20 m ほど先まで見える)。土砂降りや吹雪ではさらに濃い。
    CHECK(FogOf(NowOf(Of(WeatherPreset::Fair))) == 0.f);
    Weather misty;
    misty.fogAmount = 100;
    CHECK(Near(FogOf(NowOf(misty)), 0.5f) && std::exp(-FogOf(NowOf(misty)) * 5.f) < 0.1f);
    misty.fogAmount = 50;
    CHECK(std::exp(-FogOf(NowOf(misty)) * 20.f) < 0.1f && std::exp(-FogOf(NowOf(misty)) * 5.f) > 0.5f);
    Weather downpour = Of(WeatherPreset::Downpour), calm = downpour;
    calm.fogAmount = 0;
    CHECK(FogOf(NowOf(calm)) > 0.f && FogOf(NowOf(downpour)) > FogOf(NowOf(calm)));  // (自分の霧と、霧の量 も)
    CHECK(FogOf(NowOf(Of(WeatherPreset::Storm))) > FogOf(NowOf(downpour)));
    // どしゃぶり (テンプレート) は 20 m 先がよく見え、300 m 先はほとんどかすむ (前は 30 m 先で灰色の切り抜き - 2026-12-09)。
    CHECK(std::exp(-FogOf(NowOf(downpour)) * 20.f) > 0.75f && std::exp(-FogOf(NowOf(downpour)) * 300.f) < 0.1f);
    // 嵐・吹雪 (テンプレート) も 10 m 先は半分より見える。
    CHECK(std::exp(-FogOf(NowOf(Of(WeatherPreset::Storm))) * 10.f) > 0.6f && std::exp(-FogOf(NowOf(Of(WeatherPreset::Blizzard))) * 10.f) > 0.4f);
    CHECK(std::exp(-FogOf(NowOf(calm)) * 40.f) > 0.6f);  // (降る量 80 の雨だけ)
    // 色: 薄い。雨では暗く、雪では白い。
    const Color light{1, 1, 1, 1};
    const Color fair = FogColorOf(NowOf(misty), light), rainy = FogColorOf(NowOf(downpour), light), snowy = FogColorOf(NowOf(Of(WeatherPreset::Snow)), light);
    CHECK(rainy.r < fair.r - 0.1f && snowy.r > fair.r + 0.1f && rainy.b > rainy.r);
    // Play の前 (と止めた後) の 濡れ: 雨でも雪でも無い (Play の跡を残さない - 2026-11-22)。
    CHECK(WetNow(Of(WeatherPreset::Rain)).empty() && WetNow(Of(WeatherPreset::Fair)).empty() && WetNow(Of(WeatherPreset::Snow)).empty());
    CHECK(SnowCoverNow(Of(WeatherPreset::Snow)) == 0.f);
}

// 稲妻 (Lightning.h、2026-11-26): 空の閃光と同じ時に起き、光ってから kBoltLife 秒で消える。明るさは強く光る →
// 暗く → もう一度 → 残光。形は雲の下から地面までつながった幹と、細く暗い枝。場所はカメラから遠すぎず近すぎない。
// 遠くの雨の幕: 降る所だけ・近すぎる所と遠すぎる所は無し・遠い順・カメラの方を向いて風下へ傾く・シェーダー。
RM_TEST(Weather_RainShafts) {
    constexpr int n = 8;
    constexpr float cell = 24.f;
    PlaceClouds map;
    map.firstX = 0, map.firstZ = 0;
    map.rains.assign(n * n, 0.f);
    map.rains[0] = 1.f;           // (0, 0): カメラの真下 -> 近すぎる (雨粒が見える)
    map.rains[2 * n + 5] = 0.6f;  // (120, 48)
    map.rains[6 * n + 1] = 0.3f;  // (24, 144)
    map.rains[7 * n + 7] = 0.01f; // 少なすぎる
    std::vector<RainShaft> shafts;
    RainShaftsOf(map, n, cell, {0, 2, 0}, shafts);
    CHECK(shafts.size() == 2);
    if (shafts.size() == 2) {
        CHECK(shafts[0].x == 24.f && shafts[0].z == 144.f && Near(shafts[0].rain, 0.3f));  // 遠いほうが先
        CHECK(shafts[1].x == 120.f && shafts[1].z == 48.f && Near(shafts[1].rain, 0.6f) && shafts[1].width > cell);
    }
    // ずれた地図でも、同じ所は同じ模様。
    PlaceClouds moved = map;
    moved.firstX = -cell;
    moved.rains.assign(n * n, 0.f);
    moved.rains[2 * n + 6] = 0.6f;  // (同じ x 120)
    std::vector<RainShaft> again;
    RainShaftsOf(moved, n, cell, {0, 2, 0}, again);
    CHECK(again.size() == 1 && shafts.size() == 2 && again[0].seed == shafts[1].seed);
    // 雪の割合 (地図の snows: 並びは rains と同じ)。空・数が合わない: 雨。
    CHECK(shafts.size() == 2 && shafts[0].snow == 0.f && shafts[1].snow == 0.f && shafts[0].fade == 1.f);
    {
        PlaceClouds snowy = map;
        snowy.snows.assign(n * n, 0.f);
        snowy.snows[6 * n + 1] = 1.f;   // (24, 144): 雪
        snowy.snows[2 * n + 5] = 0.4f;  // (120, 48): みぞれ
        std::vector<RainShaft> s;
        RainShaftsOf(snowy, n, cell, {0, 2, 0}, s);
        CHECK(s.size() == 2 && s[0].snow == 1.f && Near(s[1].snow, 0.4f));
        snowy.snows.pop_back();
        RainShaftsOf(snowy, n, cell, {0, 2, 0}, s);
        CHECK(s.size() == 2 && s[0].snow == 0.f && s[1].snow == 0.f);
    }
    // 板の数の上限で切ると、切った遠さの近くは薄れる (近い所はそのまま)。
    {
        constexpr int big = 64;
        PlaceClouds wide;
        wide.firstX = -32 * cell, wide.firstZ = -32 * cell;
        wide.rains.assign(big * big, 0.03f);  // (小雨: 手前の降るマスで薄れない)
        std::vector<RainShaft> s;
        RainShaftsOf(wide, big, cell, {0, 2, 0}, s);
        CHECK(s.size() == kMostShafts);
        if (s.size() == kMostShafts) CHECK(s.front().fade < 0.05f && s.back().fade == 1.f);  // (遠い順: 先頭が一番遠い)
    }
    // 広い雨の所を外から見る: 奥の板は手前の降るマスの数で薄れ、消える (灰色の壁にならない)。小雨のマスはほとんど数えない。
    {
        PlaceClouds row = map;
        row.rains.assign(n * n, 0.f);
        for (int i = 1; i < n; ++i) row.rains[i] = 1.f;  // (24, 0) .. (168, 0)
        std::vector<RainShaft> s;
        RainShaftsOf(row, n, cell, {0, 2, 0}, s);
        CHECK(s.size() == 6);  // (168: 手前に 6 マス - 消える)
        if (s.size() == 6) {
            CHECK(s.back().x == 24.f && s.back().fade == 1.f && s[2].x == 96.f && s[2].fade == 1.f);  // (手前に 3 マスまで: そのまま)
            CHECK(s[1].x == 120.f && s[1].fade < 0.9f && s[1].fade > 0.5f && s[0].x == 144.f && s[0].fade < 0.3f && s[0].fade < s[1].fade);
        }
        for (int i = 1; i < 5; ++i) row.rains[i] = 0.1f;  // (手前が小雨: 奥の大雨は見える)
        RainShaftsOf(row, n, cell, {0, 2, 0}, s);
        CHECK(s.size() == 7 && !s.empty() && s.front().x == 168.f && s.front().fade == 1.f);
    }
    PlaceClouds distant = map;
    distant.firstX = kShaftReach + 100;
    RainShaftsOf(distant, n, cell, {0, 2, 0}, again);
    CHECK(again.empty());
    map.rains.pop_back();
    RainShaftsOf(map, n, cell, {0, 2, 0}, again);
    CHECK(again.empty());
    // 板: カメラの方を向き (横の向きはカメラへの向きに直角)、下から上へ、上は風上へずれる。
    const RainShaft one{100, 0, 20, 0.5f, 7};
    std::vector<ShaftVertex> quads;
    ShaftQuads(std::span<const RainShaft>(&one, 1), {0, 2, 0}, -10, 170, {0, 0}, quads);
    CHECK(quads.size() == 6);
    CHECK(Near(quads[0].position, {100, -10, 10}) && Near(quads[1].position, {100, -10, -10}) && Near(quads[2].position, {100, 170, -10}));
    CHECK(quads[2].v == 1.f && quads[0].v == 0.f && Near(quads[0].away, 100) && Near(quads[0].alpha, ShaftLookOf(0.5f, 0).alpha));
    CHECK(quads[0].snow == 0.f && Near(quads[0].tone, ShaftLookOf(0.5f, 0).tone));
    ShaftQuads(std::span<const RainShaft>(&one, 1), {0, 2, 0}, -10, 170, {9, 0}, quads);
    CHECK(Near(quads[2].position.x, 100 - 180) && Near(quads[1].position.x, 100));  // (風 9 m/s、高さ 180 m: 180 m 風上へ)
    // 雪の幕: ゆっくり落ちるので風下へ大きく流れる。薄く、明るい。上限で切った所の近くは薄れる (fade)。
    RainShaft flake = one;
    flake.snow = 1;
    flake.fade = 0.5f;
    ShaftQuads(std::span<const RainShaft>(&flake, 1), {0, 2, 0}, -10, 170, {4, 0}, quads);
    CHECK(Near(quads[2].position.x, 100 - 4 * 180 / kSnowShaftFall) && quads[0].snow == 1.f);
    CHECK(Near(quads[0].alpha, ShaftLookOf(0.5f, 1).alpha * 0.5f) && Near(quads[0].tone, ShaftLookOf(0.5f, 1).tone));
    CHECK(Compiles(kRainShaftHlsl, "ShaftVS", "vs_4_0") && Compiles(kRainShaftHlsl, "ShaftPS", "ps_4_0"));
    // 見た目: 小雨は大雨よりずっと薄い (降る量の 2 乗)。強い雨ほど暗い。雪は同じ量で雨より薄く、明るい。みぞれは間。
    const ShaftLook light = ShaftLookOf(0.1f, 0), heavy = ShaftLookOf(1, 0), snowy = ShaftLookOf(1, 1), sleet = ShaftLookOf(1, 0.5f);
    CHECK(light.alpha < heavy.alpha * 0.05f && light.alpha > 0 && Near(heavy.alpha, kRainShaftAlpha));
    CHECK(heavy.tone < light.tone && heavy.tone < 1.f && snowy.tone > 1.f);
    CHECK(snowy.alpha < heavy.alpha && sleet.alpha < heavy.alpha && sleet.alpha > snowy.alpha && sleet.tone > heavy.tone && sleet.tone < snowy.tone);
    CHECK(ShaftLookOf(0, 1).alpha == 0.f && ShaftLookOf(NAN, NAN).alpha == 0.f && ShaftLookOf(5, 0).alpha == heavy.alpha && ShaftLookOf(1, NAN).tone == heavy.tone);
    // 隣のマスの板 (幅 2 マス、横の濃さ 1 - smoothstep(0, 1, |u|): シェーダーと同じ) を足すと、どこでも同じ濃さ
    // (等間隔の縦の帯にならない)。
    float least = 10, most = 0;
    for (int k = 0; k <= 20; ++k) {
        const float p = static_cast<float>(k) / 20.f;  // (マスの真ん中 0 .. 隣の真ん中 1)
        float sum = 0;
        for (int m = -2; m <= 2; ++m) {
            const float u = (p - static_cast<float>(m)) / (kShaftWidthCells * 0.5f);
            const float t = std::min(std::fabs(u), 1.f);
            sum += 1 - t * t * (3 - 2 * t);
        }
        least = std::min(least, sum), most = std::max(most, sum);
    }
    CHECK(most - least < 0.01f && Near(least, 1.f, 0.01f));
}

RM_TEST(Weather_LightningBolt) {
    // 起きる時: 空が光っている時は、いつも稲妻も見えている (同じ数から決まる)。
    Weather storm = Of(WeatherPreset::Storm);
    CHECK(LightningOn(storm) && !LightningOn(Of(WeatherPreset::Clear)));
    int strikes = 0;
    for (int k = 1; k < 4000; ++k) {
        const double t = k * 0.05;
        const auto s = StrikeAt(t);
        const float flash = SkyWeatherOf(storm, t).flash;
        if (flash > 0) CHECK(s && Near(flash, s->strength * FlashGlow(s->age)));
        if (s) {
            ++strikes;
            CHECK(s->age >= 0 && s->age < kBoltLife && s->strength >= 0.5f && s->strength <= 1.f);
            // 同じ時間なら同じ稲妻。少し後でも、消えるまでは同じ稲妻 (年だけ進む)。
            const auto again = StrikeAt(t);
            CHECK(again && again->seed == s->seed && again->age == s->age);
            if (s->age + 0.02f < kBoltLife) {
                const auto later = StrikeAt(t + 0.02);
                CHECK(later && later->seed >= s->seed);
            }
        }
    }
    CHECK(strikes > 20 && strikes < 3000);
    CHECK(!StrikeAt(0) && !StrikeAt(-1));
    // 明るさ: 落ちた瞬間が一番明るく、一度暗くなり、もう一度光ってから残光で消える。
    CHECK(BoltGlow(0) == 1 && BoltGlow(0.07f) < BoltGlow(0.12f) && BoltGlow(0.12f) > BoltGlow(0.3f) && BoltGlow(0.3f) > BoltGlow(0.6f));
    CHECK(BoltGlow(0.6f) > 0 && BoltGlow(kBoltLife) == 0 && BoltGlow(-0.1f) == 0);
    CHECK(FlashGlow(0) == 1 && FlashGlow(0.45f) == 0 && FlashGlow(0.3f) < BoltGlow(0.3f) + 0.3f);
    // 場所: 地面に、カメラから kBoltNear .. kBoltFar。上の端は雲の下 (地面から kBoltHeight)。
    for (uint32_t seed = 1; seed < 200; ++seed) {
        Vec3 top, bottom;
        BoltPlace(seed, {10, 2, -5}, 0, top, bottom);
        const float d = std::sqrt((bottom.x - 10) * (bottom.x - 10) + (bottom.z + 5) * (bottom.z + 5));
        CHECK(d >= kBoltNear - 0.01f && d <= kBoltFar + 0.01f && bottom.y == 0 && Near(top.y, kBoltHeight));
    }
    // 形: 幹は top から bottom へつながる (128 本)。ぶれは長さの 3 割より小さい。枝は 2 〜 4 本で、細く暗い。
    const Vec3 top{0, 260, 0}, bottom{30, 0, 200};
    const std::vector<BoltSegment> path = BoltPath(7, top, bottom);
    CHECK(path.size() > 128);
    bool joined = Near(path[0].a.x, top.x) && Near(path[0].a.y, top.y) && Near(path[127].b.x, bottom.x) && Near(path[127].b.z, bottom.z);
    const float len = std::sqrt(30.f * 30.f + 260.f * 260.f + 200.f * 200.f);
    bool hugsLine = true;
    for (size_t i = 0; i < 128; ++i) {
        if (i > 0) joined = joined && path[i].a.x == path[i - 1].b.x && path[i].a.y == path[i - 1].b.y && path[i].a.z == path[i - 1].b.z;
        // 線 top-bottom からの距離
        const Vec3 p = path[i].b;
        const Vec3 d{bottom.x - top.x, bottom.y - top.y, bottom.z - top.z};
        const Vec3 q{p.x - top.x, p.y - top.y, p.z - top.z};
        const Vec3 c{q.y * d.z - q.z * d.y, q.z * d.x - q.x * d.z, q.x * d.y - q.y * d.x};
        hugsLine = hugsLine && std::sqrt(c.x * c.x + c.y * c.y + c.z * c.z) / len < 0.3f * len;
        CHECK(path[i].width == 1 && path[i].glow == 1);
    }
    CHECK(joined && hugsLine);
    const size_t twigs = path.size() - 128;
    CHECK(twigs % 32 == 0 && twigs / 32 >= 2 && twigs / 32 <= 4);
    bool thin = true;
    for (size_t i = 128; i < path.size(); ++i) thin = thin && path[i].width < 1 && path[i].glow < 1 && path[i].glow > 0;
    CHECK(thin);
    // 同じ種なら同じ形、違う種なら違う形。
    const std::vector<BoltSegment> same = BoltPath(7, top, bottom), other = BoltPath(8, top, bottom);
    CHECK(same.size() == path.size() && same[60].b.x == path[60].b.x && other[60].b.x != path[60].b.x);
    CHECK(BoltPath(1, top, top).empty());
    // 帯: 1 本につき 12 個の頂点 (芯とにじみ)。カメラの方を向く (帯の横の向きは見る向きと直角)。
    std::vector<BoltVertex> verts;
    const Vec3 eye{0, 2, -50};
    BoltRibbons(path, eye, 1.4f, 10.f, verts);
    CHECK(verts.size() == path.size() * 12);
    const Vec3 side{verts[1].position.x - verts[0].position.x, verts[1].position.y - verts[0].position.y, verts[1].position.z - verts[0].position.z};
    const Vec3 mid{(path[0].a.x + path[0].b.x) / 2 - eye.x, (path[0].a.y + path[0].b.y) / 2 - eye.y, (path[0].a.z + path[0].b.z) / 2 - eye.z};
    const float sideLen = std::sqrt(side.x * side.x + side.y * side.y + side.z * side.z);
    const float midLen = std::sqrt(mid.x * mid.x + mid.y * mid.y + mid.z * mid.z);
    CHECK(Near(sideLen, 1.4f) && std::fabs(side.x * mid.x + side.y * mid.y + side.z * mid.z) / (sideLen * midLen) < 1e-3f);
    CHECK(verts[0].across == -1 && verts[1].across == 1 && verts[6].light < verts[0].light);
}

// 雷: ときどき光る。時間が進んでいるときだけ (雲が多いときだけ)。
RM_TEST(Weather_Lightning) {
    Weather storm = Of(WeatherPreset::Storm);
    int flashes = 0, dark = 0;
    for (int k = 1; k < 4000; ++k) {
        const game_x_3d::SkyWeather w = SkyWeatherOf(storm, k * 0.125);
        if (w.flash > 0) {
            ++flashes;
            CHECK(w.flash <= 1.f && LookWith(12, storm, k * 0.125).constants.param[1][3] == w.flash);
        } else {
            ++dark;
        }
    }
    CHECK(flashes > 20 && dark > flashes * 10);
    CHECK(SkyWeatherOf(storm, 0).flash == 0.f);
    Weather fair = Of(WeatherPreset::Fair);
    fair.lightning = true;
    bool any = false;
    for (int k = 1; k < 4000; ++k) any = any || SkyWeatherOf(fair, k * 0.125).flash > 0;
    CHECK(!any);
}

// 天候のフェード (スクリプトの rm::Sky::SetWeather ...): その時点の天候から目標の天候へ、
// なめらかに変える。別のフェードの途中で始めたら、そのフェードが来た所から始める。
RM_TEST(Weather_Fade) {
    Weather sky = Of(WeatherPreset::Fair);
    CHECK(Near(NowOf(sky).clouds, 0.2f) && NowOf(sky).rain == 0.f);
    BeginFade(sky, 10);
    ApplyPreset(sky, WeatherPreset::Storm);
    CHECK(RainNow(NowOf(sky)) == 0.f && Near(NowOf(sky).clouds, 0.2f));  // (始まっていない: まだ快晴)
    sky.fadeElapsed = 5;
    const WeatherNow half = NowOf(sky);
    CHECK(Near(half.clouds, 0.6f) && Near(half.rain, 0.5f));
    sky.fadeElapsed = 1;
    CHECK(NowOf(sky).rain < 0.1f);  // (なめらか: 最初はゆっくり)
    sky.fadeElapsed = 5;
    const float midCover = SkyWeatherOf(sky, 0).cover;
    CHECK(midCover > SkyWeatherOf(Of(WeatherPreset::Fair), 0).cover && midCover <= SkyWeatherOf(Of(WeatherPreset::Storm), 0).cover);
    sky.fadeElapsed = 10;
    CHECK(Near(RainNow(NowOf(sky)), 1.f) && Near(NowOf(sky).clouds, 1.f));
    // 別のフェードの途中で始めたフェードは、そのフェードが来た所から始まる (飛ばない)。
    sky.fadeElapsed = 5;
    const WeatherNow before = NowOf(sky);
    BeginFade(sky, 4);
    ApplyPreset(sky, WeatherPreset::Clear);
    const WeatherNow after = NowOf(sky);
    CHECK(Near(after.clouds, before.clouds) && Near(after.rain, before.rain));
    // 0 秒: すぐに変わる。
    Weather now = Of(WeatherPreset::Fair);
    BeginFade(now, 0);
    now.cloudAmount = 75;
    CHECK(Near(NowOf(now).clouds, 0.75f));
}

// 雨雲の下で始めたフェード (SetWeather(快晴) ...) は、始まりに雨雲の雨を持ち込まない: 雨雲の無い所には降らない。
RM_TEST(Weather_FadeUnderRainCloudStaysThere) {
    Weather sky = Of(WeatherPreset::Clear);
    sky.placeSnow = 0;
    sky.placeMore = 1;
    sky.placeLocal = 0.8f;  // (カメラのいる所に雨雲)
    BeginFade(sky, 10);
    ApplyPreset(sky, WeatherPreset::Clear);
    sky.fadeElapsed = 2;
    CHECK(Near(RainNow(NowOf(sky)), 0.8f));  // 雨雲の下: 雨雲の雨のまま
    CHECK(RainNow(NowOf(sky, false)) == 0.f);  // シーン全体: 降らない
    sky.placeLocal = 0;  // (雨雲の無い所へ)
    CHECK(RainNow(NowOf(sky)) == 0.f);
}

// 風: 向き (0 で正面の -Z、+ で左) と強さをベクトルで持つ。雲の流れと雨粒の傾きは風で決まる。
// フェードは風を短いほうの回りで回す。Play 中は、流れが積み重なり、フェードが進み、雨が濡らし、
// 雪にする は約 10 秒かけて入ってくる。
RM_TEST(Weather_Wind) {
    CHECK(Near(WindOf(0, 2), {0, 0, 2}));  // (0: 前 = +Z)
    CHECK(Near(WindOf(90, 1), {-1, 0, 0}));
    CHECK(Near(WindOf(-90, 3), {3, 0, 0}));
    CHECK(Near(WindOf(45, 0), {0, 0, 0}) && Near(WindOf(45, -1), {0, 0, 0}));
    Weather sky = Of(WeatherPreset::Rain);
    sky.windDirection = -90;
    sky.windStrength = 10;
    const game_x_3d::SkyWeather sw = SkyWeatherOf(sky, 0);
    CHECK(Near(sw.windX, 10) && Near(sw.windZ, 0));
    CHECK(FallDirection(Precipitation::Kind::Rain, {sw.windX, 0, sw.windZ}).x > 0.3f);  // (雨粒が風で傾く)
    Weather turn = Of(WeatherPreset::Fair);
    turn.windDirection = 350;
    turn.windStrength = 5;
    BeginFade(turn, 2);
    turn.windDirection = 10;
    turn.fadeElapsed = 1;
    const WeatherNow mid = NowOf(turn);
    CHECK(mid.windZ > 4.5f && std::fabs(mid.windX) < 0.1f);
    game_production::Scene scene;
    scene.SetSettingTypes({&reflect::TypeOf<Weather>()});
    Weather& s = *scene.Setting<Weather>();
    s.precipitation = 50;
    s.windDirection = 90;
    s.windStrength = 4;
    game_production::SystemContext ctx{scene, 0.5f};
    RunWeather(ctx);
    CHECK(Near(s.driftX, -2.f) && Near(s.driftZ, 0.f));
    const float wet = 0.5f * RainWetSpeed(0.5f);
    CHECK(s.wetCounted && s.wetWays.size() == 1 && Near(s.wetWays[0].sun, wet));  // (Play は乾いた所から始まる: 雨が降るほど濡れる - 0.5 秒)
    s.precipitation = 0;
    RunWeather(ctx);
    CHECK(s.wetWays.size() == 1 && s.wetWays[0].sun < wet && s.wetWays[0].sun > wet - 0.01f);  // ゆっくり乾く
    CHECK(s.wetWays[0].shade > s.wetWays[0].sun);                                       // 日陰は遅い
    CHECK(WetNow(s).size() == 1 && Near(WetNow(s)[0].sun, s.wetWays[0].sun));
    BeginFade(s, 1);
    s.cloudAmount = 90;
    RunWeather(ctx);
    CHECK(Near(s.fadeElapsed, 0.5f));
    RunWeather(ctx);
    RunWeather(ctx);
    CHECK(Near(s.fadeElapsed, 1.f) && Near(NowOf(s).clouds, 0.9f));
    // 雪にする: 雨が弱まり、それから雪になる。約 5 秒かける (エディターはすぐに見せる)。戻すときも
    // 同じ道をたどる。
    Weather editor;
    editor.precipitation = 50;
    editor.snowing = true;
    CHECK(SnowInOf(editor) == 1.f && Near(SnowNow(NowOf(editor)), 0.5f) && RainNow(NowOf(editor)) == 0.f);
    s.precipitation = 50;
    s.snowing = true;
    RunWeather(ctx);
    CHECK(Near(s.snowIn, 0.1f) && RainNow(NowOf(s)) > 0.f && RainNow(NowOf(s)) < 0.5f && SnowNow(NowOf(s)) == 0.f);  // (雨が弱まる)
    for (int k = 0; k < 4; ++k) RunWeather(ctx);
    CHECK(Near(s.snowIn, 0.5f) && RainNow(NowOf(s)) == 0.f && Near(SnowNow(NowOf(s)), 0.075f));  // (今は小雪)
    for (int k = 0; k < 10; ++k) RunWeather(ctx);
    CHECK(s.snowIn == 1.f && Near(SnowNow(NowOf(s)), 0.5f) && RainNow(NowOf(s)) == 0.f);
    s.snowing = false;
    RunWeather(ctx);
    CHECK(Near(s.snowIn, 0.9f) && SnowNow(NowOf(s)) > 0.f && RainNow(NowOf(s)) == 0.f);
}

// 濡れ: 雨が降った方向ごとに持つ。雨の間は早く濡れる。雨が届いた所は雨の間は濡れたまま
// (風が回ると別の方向になる)。ゲーム内の時間でゆっくり乾き、日陰はもっと遅い。
// 雪は溶ける所を少しずつ濡らす (最大 kSnowWet)。降っている間は何も乾かない。雨と雪が同じように
// 降る (風なし) ときは 1 つの方向で、濡れの強いほうに合わせて濡れる。
RM_TEST(Weather_SnowWets) {
    WeatherNow snowy;
    snowy.snow = 0.5f;
    std::vector<WetWay> s;
    StepWet(s, snowy, 1);  // (1 秒に 0.002 + 0.5 x 0.012)
    CHECK(s.size() == 1 && Near(s[0].sun, 0.008f) && Near(s[0].way, {0, -1, 0}));
    CHECK(Near(s[0].seep, 0.0025f));  // (覆われた所の下へしみる: 1 秒に 0.001 + 0.5 x 0.003 m)
    StepWet(s, snowy, 1000);
    CHECK(Near(s[0].sun, kSnowWet) && Near(s[0].shade, kSnowWet) && Near(s[0].seep, kSeepSnow));
    std::vector<WetWay> rained = {{{0, -1, 0}, 1, 1}};
    StepWet(rained, snowy, 100);
    CHECK(Near(rained[0].sun, 1.f));  // (雪の間も雨の濡れは残る)
    WeatherNow both = snowy;
    both.rain = 1;
    std::vector<WetWay> mixed;
    StepWet(mixed, both, 1000);
    CHECK(mixed.size() == 1 && Near(mixed[0].sun, 1.f) && Near(mixed[0].seep, kSeepRain));  // (同じ向き: 強いほうに合わせる)
    WeatherNow fair;
    StepWet(s, fair, 9);
    CHECK(Near(s[0].sun, kSnowWet - 0.1f));  // (雨のときと同じように乾く)
}

// 積雪: 雪が降る間は深くなり、積もる高さ まで。やむと溶ける (雨では速い)。エディターは積もった状態を見せる。
RM_TEST(Weather_SnowCover) {
    CHECK(Near(WeatherNow{}.snowSpeed, 0.2f / 60.f) && Weather{}.snowSpeedCm == 20.f);  // (既定: 量 1 で 1 分に 20 cm)
    Weather fast;
    fast.snowSpeedCm = 60;
    fast.precipitation = 50;
    fast.snowing = true;
    CHECK(Near(SnowFallRate(NowOf(fast)), 0.3f / 60.f));  // (降る量に比例: 50 で半分)
    fast.snowSpeedCm = std::nanf("");
    CHECK(SnowFallRate(NowOf(fast)) == 0.f);
    WeatherNow snowy;
    snowy.snow = 1;
    snowy.snowSpeed = 0.025f / 60.f;  // (下は 1 分に 2.5 cm として確かめる)
    float cover = StepSnowCover(0, snowy, 0.24f, 60);  // (量 1: 1 分に 2.5 cm - 積もる高さに関係なく)
    CHECK(Near(cover, 0.025f) && Near(StepSnowCover(0, snowy, 1.f, 60), 0.025f));
    cover = StepSnowCover(cover, snowy, 0.24f, 1000);
    CHECK(Near(cover, 0.24f));  // それ以上にはならない
    CHECK(Near(StepSnowCover(cover, snowy, 0.1f, 1), 0.1f));  // (下げたら: すぐに)
    WeatherNow light = snowy;
    light.snow = 0.5f;
    CHECK(Near(StepSnowCover(0, light, 0.24f, 60), 0.0125f));  // 弱い雪: 降る量に比べて遅い
    WeatherNow fair;
    CHECK(Near(StepSnowCover(0.24f, fair, 0.24f, 60), 0.228f));  // 溶ける: 1 分に 1 cm ほど
    WeatherNow rain;
    rain.rain = 1;
    CHECK(Near(StepSnowCover(0.24f, rain, 0.24f, 60), 0.108f));  // 雨では速い
    CHECK(StepSnowCover(0.01f, fair, 0.24f, 1000) == 0.f);
    CHECK(StepSnowCover(std::nanf(""), snowy, 0.24f, 1) >= 0.f && StepSnowCover(0, snowy, 99.f, 1e9f) == kMostSnowDepth);
    CHECK(StepSnowCover(0.1f, snowy, 0.24f, std::nanf("")) == 0.1f);
    CHECK(Near(SnowFallRate(snowy), 0.025f / 60.f) && Near(SnowFallRate(light), 0.0125f / 60.f) && SnowFallRate(fair) == 0.f);  // (足跡も同じ速さで埋まる)
    // 方向ごとの層で分け合う: 降るものは降る方向に入る (風で斜めなら、その方向だけの層)。
    // 溶けるものはどの層からも同じだけ引く。
    std::vector<WetWay> ways;
    StepWet(ways, snowy, 240, 0.24f);
    CHECK(ways.size() == 1 && Near(ways[0].snow, 0.1f) && Near(ways[0].way, {0, -1, 0}));
    WeatherNow windy = snowy;
    windy.windX = 3;
    StepWet(ways, windy, 120, 0.24f);
    CHECK(ways.size() == 2 && Near(ways[0].snow, 0.1f) && Near(ways[1].snow, 0.05f) && ways[1].way.x > 0.3f);
    StepWet(ways, windy, 1000, 0.24f);
    CHECK(Near(ways[0].snow + ways[1].snow, 0.24f));  // (全部で: 積もる高さ を超えない)
    const float before0 = ways[0].snow, before1 = ways[1].snow;
    StepWet(ways, fair, 60, 0.24f);
    CHECK(Near(ways[0].snow + ways[1].snow, 0.228f) && Near(ways[0].snow / before0, ways[1].snow / before1));
    StepWet(ways, fair, 100000, 0.24f);
    CHECK(ways.empty());  // (乾いて溶けた: 消える)
    // 絵が見せるとおり: エディター (Play の前と止めた後) は積もっていない、Play は数えたとおり。
    Weather w;
    w.snowing = true;
    w.precipitation = 50;
    w.windStrength = 0;
    CHECK(w.snowDepthCm == 10.f);  // (最初は 10 cm: 足跡が分かる深さ)
    w.snowDepthCm = 34;  // (cm)
    CHECK(Near(SnowMostOf(w), 0.34f) && SnowCoverNow(w) == 0.f);
    w.snowDepthCm = 5000;
    CHECK(SnowMostOf(w) == kMostSnowDepth);  // (多くて 10 m)
    w.snowDepthCm = -3;
    CHECK(SnowMostOf(w) == 0.f);
    w.snowDepthCm = 34;
    w.snowing = false;
    CHECK(SnowCoverNow(w) == 0.f);
    w.wetCounted = true;
    w.wetWays = {{{0, -1, 0}, 0, 0, 0, 0.05f}};
    CHECK(Near(SnowCoverNow(w), 0.05f));
    // 積もった雪: 目の真下に向けた 1 つの格子を、マスの整数個で。どの方向の雪も向きの地図も使う。
    const WetWay lying[2] = {{{0, -1, 0}, 0, 0, 0, 0.02f}, {space3d::Normalize(Vec3{1, -2, 0}), 0, 0, 0, 0.01f}};
    const int maps[2] = {3, 5};
    const SnowLayerConstants k = SnowLayerOf({10.1f, 3, -7.3f}, lying, maps, 6, 7, true);
    CHECK(Near(k.grid[2], kSnowCell) && k.grid[3] == static_cast<float>(kSnowCells) && k.info[0] == 6.f && Near(k.info[1], 3.f));
    CHECK(Near(k.grid[0] + kSnowCell * kSnowCells * 0.5f, std::floor(10.1f / kSnowCell) * kSnowCell));
    CHECK(Near(k.grid[1] + kSnowCell * kSnowCells * 0.5f, std::floor(-7.3f / kSnowCell) * kSnowCell));
    CHECK(SnowLayerOf({10.1f + kSnowCell * 0.1f, 3, -7.3f}, lying, maps, 6, 7, true).grid[0] == k.grid[0]);  // (格子は泳がない)
    CHECK(k.snow[0][0] == 0.02f && k.snow[0][1] == 3.f && k.snow[1][0] == 0.01f && k.snow[1][1] == 5.f && k.snow[2][1] == -1.f);
    CHECK(k.trail[3] == static_cast<float>(kTrailCells) && k.trailMore[0] == 7.f);
    CHECK(SnowLayerOf({10.1f, 3, -7.3f}, lying, maps, 6, 7, false).trail[3] == 0.f);  // (エディターに足跡はない)
    // 取っておいた面を使えるのは、格子・雪・地図・足跡が同じ間 (カメラの高さと、1 マスより小さい動きは関係ない)。
    CHECK(SameSnow(k, SnowLayerOf({10.1f + kSnowCell * 0.1f, 8, -7.3f}, lying, maps, 6, 7, true)));
    CHECK(!SameSnow(k, SnowLayerOf({10.1f + kSnowCell, 3, -7.3f}, lying, maps, 6, 7, true)));
    CHECK(!SameSnow(k, SnowLayerOf({10.1f, 3, -7.3f}, lying, maps, 5, 7, true)) && !SameSnow(k, SnowLayerOf({10.1f, 3, -7.3f}, lying, maps, 6, 8, true)));
    // 足跡の枠: 目のまわりをマスの整数個で。上向きの線は目よりかなり下から始まる。
    const SnowTrailConstants t = SnowTrailOf({10.1f, 3, -7.3f}, 7, 0.01f, 6);
    CHECK(Near(t.trail[0], std::floor(10.1f / kTrailCell) - kTrailCells / 2) && Near(t.trail[1], std::floor(-7.3f / kTrailCell) - kTrailCells / 2));
    CHECK(Near(t.trail[2], kTrailCell) && t.more[0] == 7.f && Near(t.more[1], 0.01f) && t.more[2] < 3.f - 50.f && t.more[3] == 6.f);
}

RM_TEST(Weather_Wetness) {
    WeatherNow rain;
    rain.rain = 0.25f;
    WeatherNow fair;
    // 濡れる速さ: どしゃぶりは前と同じ (1 秒に 0.04 = 25 秒)、弱い雨は前 (0.004 + 量 x 0.036) より少し速い。
    CHECK(Near(RainWetSpeed(1), 0.04f) && RainWetSpeed(0) > 0.004f && RainWetSpeed(0) < 0.008f);
    for (const float r : {0.05f, 0.1f, 0.25f, 0.5f, 0.75f}) CHECK(RainWetSpeed(r) > 0.004f + r * 0.036f && RainWetSpeed(r) < 0.04f);
    const float s1 = RainWetSpeed(0.25f);
    std::vector<WetWay> ways;
    StepWet(ways, rain, 1);
    CHECK(ways.size() == 1 && Near(ways[0].sun, s1) && Near(ways[0].shade, s1) && Near(ways[0].way, {0, -1, 0}));
    CHECK(Near(ways[0].seep, 0.004f));  // (覆われた所の下へしみる: 1 秒に 0.002 + 0.25 x 0.008 m)
    StepWet(ways, rain, 100);
    CHECK(Near(ways[0].sun, 1.f));  // 弱い雨でも、最後は全部が濡れる
    CHECK(Near(ways[0].seep, 0.404f));  // (まだ奥へしみている)
    StepWet(ways, rain, 1000);
    CHECK(Near(ways[0].seep, kSeepRain));
    WeatherNow downpour = rain;
    downpour.rain = 1;
    std::vector<WetWay> fast;
    StepWet(fast, downpour, 1);
    CHECK(Near(fast[0].sun, 0.04f) && fast[0].sun > s1 * 2);  // (強い雨ほど早い: 1 秒に 0.04)
    // 地面が覚える濡れ (WetKeepOf): 濡れきった所では、当たる所は濡れる速さで増え、覆われた所は日陰の速さ (300 秒) で減る。
    {
        const WetKeep full = WetKeepOf(ways[0], rain);
        CHECK(Near(full.rise, s1) && Near(full.fall, 1.f / 300) && full.swell == 0);
        CHECK(WetKeepOf(ways[0], fair).rise == 0 && WetKeepOf(ways[0], fair).fall == 0);  // (やんだら: 向きの濡れのほうが乾く)
        WetWay half = ways[0];
        half.sun = half.shade = 0.5f;
        const WetKeep k = WetKeepOf(half, rain);
        CHECK(Near(k.rise, s1 * 2) && Near(k.fall, 2.f / 300) && Near(k.rise, k.swell));  // (ずっと当たる所は 1 のまま)
        half.way = {1, 0, 0};
        CHECK(WetKeepOf(half, rain).rise == 0);  // (今の雨の向きではない)
    }
    // 風が回る: 別の方向になる。最初の方向は、雨の間は濡れたままになる。
    WeatherNow windy = rain;
    windy.windX = 10;
    StepWet(ways, windy, 2);
    CHECK(ways.size() == 2 && Near(ways[0].sun, 1.f) && Near(ways[1].sun, 2 * s1) && ways[1].way.x > 0.3f);
    // 少しの風 (kWetWayDegrees 以内): 同じ方向。
    WeatherNow breeze = rain;
    breeze.windX = 0.5f;
    StepWet(ways, breeze, 1);
    CHECK(ways.size() == 2);
    // 雨が弱まる: 降っている間は何も乾かない。
    WeatherNow drizzle = rain;
    drizzle.rain = 0.05f;
    StepWet(ways, drizzle, 50);
    CHECK(Near(ways[0].sun, 1.f) && Near(ways[1].sun, 2 * s1));
    // やむ: ゲーム内の時間で乾く。日陰は遅い。乾いたら消える。
    StepWet(ways, fair, 9);
    CHECK(Near(ways[0].sun, 0.9f) && Near(ways[0].shade, 0.97f) && Near(ways[0].seep, kSeepRain));  // (しみた分: 乾く間は残る)
    StepWet(ways, fair, 0);  // (止まっている: 時間が進まず、乾かない)
    CHECK(Near(ways[0].sun, 0.9f));
    StepWet(ways, fair, 100);
    CHECK(ways.size() == 1 && ways[0].sun == 0.f && ways[0].shade > 0.f);  // (2 つ目の方向: 日陰も乾いて消える)
    StepWet(ways, fair, 1000);
    CHECK(ways.empty());
    // 多くて kWetWays: 新しい方向は、いちばん濡れていない方向の場所に入る。
    for (int k = 0; k < 6; ++k) {
        WeatherNow w = rain;
        w.windX = static_cast<float>(k) * 6.f;
        StepWet(ways, w, 1);
    }
    CHECK(ways.size() == kWetWays);
    CHECK(Near(WetnessOf(ways), 2 * s1) && WetnessOf({}) == 0.f);  // (24 と 30 m/s: kWetWayDegrees 以内 - 方向は 1 つで、濡れは 2 倍)
}

// 降るもの: 量から数、風でのたどる向き、濡れ が受け取る数。
RM_TEST(Weather_Falling) {
    Precipitation snow;
    snow.kind = Precipitation::Kind::Snow;
    snow.amount = 1;
    CHECK(PrecipitationCount(snow) == kMaxSnowflakes);
    Precipitation rain;
    rain.amount = 0.5f;
    CHECK(PrecipitationCount(rain) == static_cast<uint32_t>(std::pow(0.5f, 1.4f) * kMaxRaindrops + 0.5f));  // (半分より少ない: 弱い雨は数粒)
    rain.amount = 0.05f;
    CHECK(PrecipitationCount(rain) < kMaxRaindrops / 50);
    rain.amount = 7;
    CHECK(PrecipitationCount(rain) == kMaxRaindrops);
    CHECK(Near(FallDirection(Precipitation::Kind::Rain, {0, 0, 0}), {0, -1, 0}));
    const Vec3 slant = FallDirection(Precipitation::Kind::Snow, {0, 0, -4});
    CHECK(slant.z < -0.7f && Near(slant.x * slant.x + slant.y * slant.y + slant.z * slant.z, 1.f));  // 雪: 軽く、遠くまで流れる
    // 面に渡す数: まず数、それから方向ごとの sun / shade / 地図。
    const WetWay ways[2] = {{{0, -1, 0}, 0.5f, 0.75f, 0.6f}, {{1, 0, 0}, 2.f, 0.1f}};
    const int maps[2] = {3, -1};
    const std::vector<float> d = WetSurfaceData(ways, maps);
    CHECK(d.size() == 4 * (2 + 2 * kWetWays) && d[0] == 2.f);
    CHECK(d[4] == 0.5f && d[5] == 0.75f && d[6] == 3.f && d[7] == 0.6f && d[8] == 1.f && d[10] == -1.f && d[11] == 0.f);  // (clamped to 1; w: しみこみ)
    CHECK(d.size() <= 4 * space3d::kSurfaceData);
    CHECK(d[20] == 0.f && d[39] == 0.f);  // (方向ごとの雪: なし。場所ごとの地図: なし)
    const WetWay snowy[1] = {{{0, -1, 0}, 0, 0, 0, 0.25f}};
    CHECK(WetSurfaceData(snowy, maps)[20] == 0.25f);
    const std::vector<float> placed = WetSurfaceData(snowy, maps, {-64, 2, 2, 64});  // (surfaceData[9]: 地図の角・1 マス・マス数)
    CHECK(placed[36] == -64.f && placed[37] == 2.f && placed[38] == 2.f && placed[39] == 64.f);
    CHECK(SnowLayerOf({0, 0, 0}, snowy, maps, 6, 1, false, {-64, 2, 2, 64}).place[3] == 64.f && SnowLayerOf({0, 0, 0}, snowy, maps, 6, 1, false).place[3] == 0.f);
}

// 向きの地図は同じ向きなら 1 枚 (降る雪と積もる雪: docs/FIX_LIST.md 1)。少しでも違う向き (kSameMapWay より大きい) は別。
RM_TEST(Weather_MapForWaySharesTheSameWay) {
    std::vector<Vec3> ways;
    const Vec3 snow = FallDirection(Precipitation::Kind::Snow, {2, 0, 0}), rain = FallDirection(Precipitation::Kind::Rain, {2, 0, 0});
    CHECK(MapForWay(ways, snow) == 0);
    CHECK(MapForWay(ways, rain) == 1);
    CHECK(MapForWay(ways, {0, -1, 0}) == 2);
    CHECK(MapForWay(ways, snow) == 0 && MapForWay(ways, {0, -1, 0}) == 2 && ways.size() == 3);
    // (0.05 度: 同じ。1 度: 別)
    const float tiny = 0.05f * 3.14159265f / 180.f, one = 1.f * 3.14159265f / 180.f;
    CHECK(MapForWay(ways, {std::sin(tiny), -std::cos(tiny), 0}) == 2 && ways.size() == 3);
    CHECK(MapForWay(ways, {std::sin(one), -std::cos(one), 0}) == 3 && ways.size() == 4);
}

// 粒の角の番号: 1 粒 4 つの角を、前と同じ 2 つの三角形 (0-1-2 と 0-2-3) に。粒どうしは重ならない。
RM_TEST(Weather_FallQuadIndicesMakeTwoTriangles) {
    CHECK(FallQuadIndices(0).empty());
    const std::vector<uint32_t> two = FallQuadIndices(2);
    CHECK((two == std::vector<uint32_t>{0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7}));
    const std::vector<uint32_t> most = FallQuadIndices(kMostFallQuads);
    CHECK(most.size() == static_cast<size_t>(kMostFallQuads) * 6);
    CHECK(most.back() == kMostFallQuads * 4 - 1);
    static_assert(kMostFallQuads >= kMaxRaindrops && kMostFallQuads >= kMaxSnowflakes);
}

// 当たる形: 動く物 (と、その子孫) は順に並んでいなくても見つかる (並べて二分探索)。
RM_TEST(Weather_BlocksFindManyMovers) {
    game_production::Scene scene;
    std::vector<int> ids;
    for (int i = 0; i < 50; ++i) ids.push_back(scene.Create("箱"));
    const int child = scene.Create("子", ids[7]);
    const std::vector<int> movers{ids[40], ids[7], ids[3], ids[22]};
    const char mesh = 0;
    const auto* shape = reinterpret_cast<const space3d::GpuMesh*>(&mesh);
    const space3d::Mat4 world{};
    std::vector<space3d::MapShape> out;
    WeatherBlocksOf(scene, movers, [&](int) { return &world; }, [&](int) { return shape; }, out);
    CHECK(out.size() == 51);
    if (out.size() != 51) return;
    int moving = 0;
    for (const space3d::MapShape& m : out) moving += m.moving ? 1 : 0;
    CHECK(moving == 5);  // (4 つと、動く親の子)
    CHECK(out[50].moving && out[7].moving && out[3].moving && !out[4].moving);
    (void)child;
}

namespace {

// 地図の左半分 (x が小さい 32 列) が雨、右半分が雪の降り方 (降る量はそのまま)。
std::vector<WeatherPlace> HalfAndHalf() {
    std::vector<WeatherPlace> out(size_t{kWetMapCells} * kWetMapCells);
    for (size_t i = 0; i < out.size(); ++i) out[i] = {i % kWetMapCells < kWetMapCells / 2 ? 0.f : 1.f, 1.f};
    return out;
}

// 天候の口の代わり: x が 0 より小さい所は雨、それ以外は雪。最後に聞かれた真ん中も覚える。
Vec3 gAskedCenter{};
void FakeGrid(const game_production::Scene&, Vec3 center, float step, int count, WeatherPlace* out) {
    gAskedCenter = center;
    const float half = static_cast<float>(count - 1) * 0.5f;
    for (int z = 0; z < count; ++z) {
        for (int x = 0; x < count; ++x) out[z * count + x] = {center.x + (static_cast<float>(x) - half) * step < 0 ? 0.f : 1.f, 1.f};
    }
}

}  // namespace

// 雪片の止まる高さ: カメラのまわりで一番深い積雪 (地図全体の一番深い所ではない)。
RM_TEST(Weather_WetMapMostSnowNear) {
    WetMap map;
    std::vector<WetWay> ways;
    MoveWetMap(map, ways, -32, -32);  // (-64 .. 64 m)
    const size_t n = kWetMapCells;
    map.cells[57 * n + 57][0].snow = 0.5f;  // (50, 50) の深い雪
    map.cells[32 * n + 33][1].snow = 0.1f;  // (3, 0) の浅い雪
    CHECK(Near(WetMapMostSnow(map), 0.5f));
    CHECK(Near(WetMapMostSnowNear(map, 0, 0, 18), 0.1f));
    CHECK(Near(WetMapMostSnowNear(map, 50, 50, 1), 0.5f));
    CHECK(WetMapMostSnowNear(map, -40, -40, 5) == 0.f);
    CHECK(WetMapMostSnowNear(WetMap{}, 0, 0, 5) == 0.f);
}

// エディターの「はじめから積もっている雪」の見本は、粗く広い地図 (1 マス kPreviewWetMapCell m: 512 m 四方。ROADMAP 5: 128 m
// 四方では、遠くの丘が地図の縁の値で塗られた)。マスを探す・描くための地図・最初のマスは、地図の 1 マスで数える。
RM_TEST(Weather_PreviewWetMapCell) {
    static_assert(kPreviewWetMapCell * static_cast<float>(kWetMapCells) >= 512.f);
    int fx = 0, fz = 0;
    WetMapFirst({100.f, 0.f, -100.f}, fx, fz, kPreviewWetMapCell);
    CHECK(fx == 12 - kWetMapCells / 2 && fz == -13 - kWetMapCells / 2);
    WetMapFirst({100.f, 0.f, -100.f}, fx, fz, -1.f);  // (おかしな 1 マス: kWetMapCell)
    CHECK(fx == 50 - kWetMapCells / 2);
    WetMap map;
    map.cell = kPreviewWetMapCell;
    std::vector<WetWay> ways;
    MoveWetMap(map, ways, -32, -32);  // (-256 .. 256 m)
    CHECK(map.cell == kPreviewWetMapCell);
    const size_t n = kWetMapCells;
    map.cells[(32 + 25) * n + (32 + 25)][0].snow = 0.3f;  // (200 .. 208, 200 .. 208) の雪
    CHECK(Near(WetCellAt(map, 204, 204)->at(0).snow, 0.3f) && WetCellAt(map, 196, 204)->at(0).snow == 0.f);
    CHECK(Near(WetMapMostSnowNear(map, 190, 190, 12), 0.3f) && WetMapMostSnowNear(map, 180, 180, 12) == 0.f);
    const WetMapInfo info = WetMapInfoOf(map);
    CHECK(info.x == -256.f && info.z == -256.f && info.cell == kPreviewWetMapCell && info.cells == static_cast<float>(kWetMapCells));
}

// 積雪の格子 (ROADMAP 13): 1 マスに三角形 4 つ - "/" で分けた 2 つ (三角形の番号 & 2 == 0) と "\" で分けた 2 つ。SnowLayerPS は
// 三角形の番号 / 4 をマス (行ごと) とみなし、片方だけを残す。どちらの 2 つもマスをちょうど覆い、同じ向きに回る。
RM_TEST(Weather_SnowLayerIndicesHaveBothDiagonals) {
    constexpr uint32_t cells = 3, side = cells + 1;
    const std::vector<uint32_t> idx = SnowLayerIndices(cells);
    CHECK(idx.size() == size_t{cells} * cells * kSnowLayerIndicesPerCell && kSnowLayerIndicesPerCell == 12);
    const auto point = [&](uint32_t v) { return Vec2{static_cast<float>(v % side), static_cast<float>(v / side)}; };
    for (uint32_t prim = 0; prim * 3 < idx.size(); ++prim) {
        const uint32_t cell = prim / 4, cx = cell % cells, cz = cell / cells;
        const Vec2 a = point(idx[prim * 3]), b = point(idx[prim * 3 + 1]), c = point(idx[prim * 3 + 2]);
        const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        CHECK(area == 1.f);  // (半マス、同じ向き)
        for (const Vec2& p : {a, b, c}) {
            CHECK(p.x >= static_cast<float>(cx) && p.x <= static_cast<float>(cx + 1) && p.y >= static_cast<float>(cz) && p.y <= static_cast<float>(cz + 1));
        }
        const auto has = [&](Vec2 p) { return (a.x == p.x && a.y == p.y) || (b.x == p.x && b.y == p.y) || (c.x == p.x && c.y == p.y); };
        const float x0 = static_cast<float>(cx), z0 = static_cast<float>(cz);
        // この三角形がどちらの対角線を辺に持つか。
        const bool diagonalSlash = has({x0 + 1, z0}) && has({x0, z0 + 1});
        const bool diagonalBackslash = has({x0, z0}) && has({x0 + 1, z0 + 1});
        CHECK((prim & 2) == 0 ? diagonalSlash && !diagonalBackslash : diagonalBackslash && !diagonalSlash);
    }
}

// 場所ごとの濡れと積雪 (段階 2): カメラのまわりのマス目の地図。雪の所だけ積もり、雨の所だけ濡れ、
// 雨の所の雪は溶ける。どこでも同じ降り方なら、シーン全体で 1 つのとき (StepWet) とまったく同じ。
RM_TEST(Weather_WetMap) {
    int fx = 0, fz = 0;
    WetMapFirst({1.f, 5.f, -0.5f}, fx, fz);
    CHECK(fx == -kWetMapCells / 2 && fz == -1 - kWetMapCells / 2);
    WetMapFirst({std::nanf(""), 0, 1e30f}, fx, fz);  // (おかしな数でも落ちない)
    CHECK(fx == -kWetMapCells / 2);
    // 地図が無いとき: 全部のマスが、シーン全体の濡れの値で始まる。
    WetMap map;
    CHECK(WetCellAt(map, 0, 0) == nullptr && WetMapInfoOf(map).cells == 0.f && WetMapTexels(map).empty());
    std::vector<WetWay> ways = {{{0, -1, 0}, 0.5f, 0.6f, 0, 0.02f}};
    MoveWetMap(map, ways, -32, -32);
    CHECK(map.cells.size() == size_t{kWetMapCells} * kWetMapCells && map.firstX == -32);
    CHECK(Near(WetCellAt(map, 10, -20)->at(0).sun, 0.5f) && Near(WetCellAt(map, 10, -20)->at(0).snow, 0.02f) && WetCellAt(map, 10, -20)->at(1).sun == 0.f);
    const WetMapInfo info = WetMapInfoOf(map);
    CHECK(info.x == -64.f && info.z == -64.f && info.cell == kWetMapCell && info.cells == static_cast<float>(kWetMapCells));
    // 雨と雪 (半分ずつ)、風なし: 向きは 1 つ。1 分で、雨の所は濡れ、雪の所は積もる (と、溶けて少し濡れる)。
    map = {};
    ways.clear();
    MoveWetMap(map, ways, -32, -32);
    const std::vector<WeatherPlace> half = HalfAndHalf();
    WeatherNow now;
    now.snowSpeed = 0.025f / 60.f;  // (1 分に 2.5 cm として確かめる)
    StepWetMap(map, ways, half, now, 0.5f, 60, 0.24f, {-10, 0, 0});
    CHECK(ways.size() == 1 && Near(ways[0].way, {0, -1, 0}) && Near(ways[0].seep, kSeepSnow));  // (しみこみ: どこかで降る雨 (0.36 m) と雪の強いほう)
    const WetCell& rainy = *WetCellAt(map, -10, 0);
    const WetCell& snowy = *WetCellAt(map, 10, 0);
    CHECK(Near(rainy[0].sun, std::min(1.f, 60 * RainWetSpeed(0.5f))) && rainy[0].snow == 0.f);
    CHECK(Near(snowy[0].sun, kSnowWet) && Near(snowy[0].snow, 0.0125f));
    CHECK(Near(ways[0].sun, rainy[0].sun) && ways[0].snow == 0.f);  // (スクリプトが読むのはカメラのいるマス: 雨の所)
    CHECK(Near(WetMapMostSnow(map), 0.0125f));
    // 絵: 左から日なた・日陰・積雪のブロック。1 テクセルに向き 4 つ。
    const std::vector<float> texels = WetMapTexels(map);
    const size_t n = kWetMapCells;
    CHECK(texels.size() == n * 3 * n * 4);
    CHECK(Near(texels[(32 * 3 * n + 40) * 4], snowy[0].sun) && Near(texels[(32 * 3 * n + 2 * n + 40) * 4], 0.0125f) && texels[(32 * 3 * n + 2 * n + 10) * 4] == 0.f);
    // 全部が雨になる: 雪の所の雪は溶ける (雨では速い)、そこも濡れる。
    std::vector<WeatherPlace> allRain(half.size(), WeatherPlace{0, 1});
    StepWetMap(map, ways, allRain, now, 0.5f, 60, 0.24f, {10, 0, 0});
    CHECK(WetCellAt(map, 10, 0)->at(0).snow == 0.f && WetCellAt(map, 10, 0)->at(0).sun > kSnowWet);
    // やむ: 全部のマスで乾いたら向きが消える。
    StepWetMap(map, ways, allRain, now, 0.f, 100000, 0.24f, {10, 0, 0});
    CHECK(ways.empty() && WetCellAt(map, -10, 0)->at(0).sun == 0.f);
    // 一時停止 (dt 0): 何も変わらない。
    StepWetMap(map, ways, half, now, 0.5f, 10, 0.24f, {0, 0, 0});
    const float before = WetCellAt(map, 10, 0)->at(0).snow;
    StepWetMap(map, ways, half, now, 0.5f, 0, 0.24f, {0, 0, 0});
    CHECK(before > 0.f && WetCellAt(map, 10, 0)->at(0).snow == before);
    // カメラが動く: 地図がずれ、新しく入るマスは一番近いマスの値。地図の外は一番近いマス。
    MoveWetMap(map, ways, -29, -32);
    CHECK(map.firstX == -29 && Near(WetCellAt(map, -58 + 1, 0)->at(0).snow, 0.f) && Near(WetCellAt(map, 1000, 0)->at(0).snow, before));
    CHECK(WetCellAt(map, -1000, 0) == &map.cells[size_t{kWetMapCells / 2} * kWetMapCells]);
    // どこでも同じ降り方なら、シーン全体で 1 つのとき (StepWet) と同じ: 風が回り、雪と雨が入れ替わっても。
    WetMap same;
    std::vector<WetWay> mapWays, sceneWays;
    MoveWetMap(same, mapWays, 0, 0);
    struct Phase {
        float wind, snow, precipitation, seconds;
    };
    for (const Phase& p : {Phase{0, 0, 0.6f, 30}, Phase{6, 0, 0.6f, 20}, Phase{12, 1, 0.8f, 200}, Phase{18, 0.5f, 0.3f, 40}, Phase{24, 0, 0.5f, 10},
                           Phase{3, 0, 0, 120}}) {
        WeatherNow w;
        w.windX = p.wind;
        const WeatherPlace everywhere{p.snow, 1};
        PlacedShare(p.precipitation, everywhere, w.rain, w.snow);
        const std::vector<WeatherPlace> places(size_t{kWetMapCells} * kWetMapCells, everywhere);
        StepWetMap(same, mapWays, places, w, p.precipitation, p.seconds, 0.24f, {0, 0, 0});
        StepWet(sceneWays, w, p.seconds, 0.24f);
    }
    CHECK(mapWays.size() == sceneWays.size() && !sceneWays.empty());
    for (size_t k = 0; k < sceneWays.size() && k < mapWays.size(); ++k) {
        const WetLevel& at = WetCellAt(same, 50, 50)->at(k);
        CHECK(Near(mapWays[k].way, sceneWays[k].way) && Near(mapWays[k].seep, sceneWays[k].seep));
        CHECK(Near(at.sun, sceneWays[k].sun) && Near(at.shade, sceneWays[k].shade) && Near(at.snow, sceneWays[k].snow));
    }
    // 降り方の数が合わない: 何もしない。
    StepWetMap(same, mapWays, std::span<const WeatherPlace>(half.data(), 10), WeatherNow{}, 1, 10, 0.24f, {});
    CHECK(Near(WetCellAt(same, 50, 50)->at(0).sun, sceneWays[0].sun));
}

// システム 天候: 答える者がマスを書いたフレームは地図で進め (書いたものは使ったら空にする)、書かない
// フレームは地図を捨ててシーン全体で 1 つに戻る。Play の前 (数えていない) は地図も見せない。
RM_TEST(Weather_WetMapRun) {
    game_production::Scene scene;
    scene.SetSettingTypes({&reflect::TypeOf<Weather>()});
    Weather& w = *scene.Setting<Weather>();
    w.precipitation = 50;
    w.windStrength = 0;
    w.placeSnow = 0.5f;
    w.snowFromStart = false;  // (降るにつれて積もる。はじめから積もっている: Weather_SnowFromStart)
    const WeatherPlaceInfo info{&FakeGrid};
    PlaceCellsFor(w, scene, {3.f, 7.f, 1.f}, info);
    CHECK(w.placeCells.size() == size_t{kWetMapCells} * kWetMapCells && w.placeFirstX == 1 - kWetMapCells / 2 && w.placeFirstZ == -kWetMapCells / 2);
    CHECK(Near(gAskedCenter, {2.f, 7.f, 0.f}));  // (地図の真ん中: カメラのいるマスの角。高さはカメラ)
    CHECK(w.placeCells[0].snow == 0.f && w.placeCells[kWetMapCells - 1].snow == 1.f);
    CHECK(WetMapNow(w) == nullptr);  // (Play の前)
    game_production::SystemContext ctx{scene, 30.f};
    RunWeather(ctx);
    CHECK(w.placeCells.empty() && WetMapNow(w) == &w.wetMap);
    CHECK(WetCellAt(w.wetMap, -20, 0)->at(0).snow == 0.f && WetCellAt(w.wetMap, 20, 0)->at(0).snow > 0.f);  // (雪の所だけ積もる)
    CHECK(WetCellAt(w.wetMap, -20, 0)->at(0).sun > WetCellAt(w.wetMap, 20, 0)->at(0).sun);                 // (雨の所がよく濡れる)
    // 一時停止 (timeScale 0: dt 0) では止まる。
    PlaceCellsFor(w, scene, {3.f, 7.f, 1.f}, info);
    const float snow = WetCellAt(w.wetMap, 20, 0)->at(0).snow;
    game_production::SystemContext paused{scene, 0.f};
    RunWeather(paused);
    CHECK(WetCellAt(w.wetMap, 20, 0)->at(0).snow == snow);
    // 答える者がいなくなった: 地図を捨て、シーン全体で 1 つ。
    RunWeather(ctx);
    CHECK(w.wetMap.cells.empty() && WetMapNow(w) == nullptr && !w.wetWays.empty());
    // Play を止めた (数えていない): 次の Play は乾いた所から。
    PlaceCellsFor(w, scene, {3.f, 7.f, 1.f}, info);
    w.wetCounted = false;
    game_production::SystemContext first{scene, 0.f};
    RunWeather(first);
    CHECK(WetMapNow(w) != nullptr && WetMapMostSnow(w.wetMap) == 0.f && WetCellAt(w.wetMap, -20, 0)->at(0).sun == 0.f);
}

// 場所の降り方と空: シーン全体の空 (place false) はカメラのいる所の倍率 (湿り気) で薄れず、みぞれでも雲が
// 減らない (砂漠に入っても雨雲と雷はそのまま)。Play の前は、カメラのいる所の降り方 (here) で雨か雪かが
// 決まり、隠れた「雪にする」は使わない (15 ℃ で「大雪」: 雨の霧)。答える者が書いたら here は使わない。
RM_TEST(Weather_PlaceSky) {
    Weather w = Of(WeatherPreset::Storm);
    w.cloudAmount = 0;
    w.placeSnow = 0;
    w.placeMore = 0.1f;  // (砂漠)
    CHECK(Near(TargetOf(w).rain, 0.1f) && Near(TargetOf(w, false).rain, 1.f) && LightningOn(w));
    w.placeSnow = 0.5f;  // (みぞれ)
    w.placeMore = 1;
    CHECK(Near(TargetOf(w, false).rain, 0.5f) && Near(TargetOf(w, false).snow, 0.5f) && Near(SkyCoverOf(w), 1.f));
    Weather heavy = Of(WeatherPreset::HeavySnow);  // (雪にする: 入り)
    const WeatherPlace warm{0.f, 1.f, 0.f};          // (15 ℃: 雨)
    CHECK(TargetOf(heavy, true, &warm).snow == 0.f && Near(TargetOf(heavy, true, &warm).rain, 0.8f));
    CHECK(FogColorOf(NowOf(heavy, true, &warm), {1, 1, 1, 1}).r < FogColorOf(NowOf(heavy), {1, 1, 1, 1}).r);  // (雪の白い霧ではない)
    heavy.placeSnow = 1;  // (Play: 答える者が書いた)
    CHECK(Near(TargetOf(heavy, true, &warm).snow, 0.8f));
    game_production::Scene scene;
    WeatherPlace here;
    CHECK(!HerePlaceOf(heavy, scene, {5, 0, 0}, WeatherPlaceInfo{&FakeGrid}, here));
    heavy.placeSnow = -1;
    CHECK(HerePlaceOf(heavy, scene, {5, 2, 0}, WeatherPlaceInfo{&FakeGrid}, here) && here.snow == 1.f && Near(gAskedCenter, {5, 2, 0}));
    CHECK(!HerePlaceOf(heavy, scene, {5, 2, 0}, WeatherPlaceInfo{}, here));
}

// 描いた雨雲を空で広げる幅 (2026-12-07): 場所ごとに 150 .. 250 m。同じ所はいつも同じ (フレームごと・カメラが
// 動いても変わらない)、となりへはなめらか、離れた所では違う幅。数でない: 真ん中。
RM_TEST(Weather_RainCloudReach) {
    float least = 1e9f, most = 0;
    for (int i = -40; i <= 40; ++i) {
        for (int j = -40; j <= 40; ++j) {
            const float x = static_cast<float>(i) * 37.f + 0.25f, z = static_cast<float>(j) * 41.f - 3.5f;
            const float r = RainCloudReach(x, z);
            CHECK(r >= kRainCloudSpreadLeast && r <= kRainCloudSpreadMost);
            CHECK(RainCloudReach(x, z) == r);                              // (同じ所: 同じ幅)
            CHECK(std::fabs(RainCloudReach(x + 1.f, z) - r) < 2.f);        // (1 m となり: ほとんど同じ)
            least = std::min(least, r);
            most = std::max(most, r);
        }
    }
    CHECK(most - least > 50.f);  // (場所ごとに違う: 縁に沿って幅が変わる)
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(Near(RainCloudReach(nan, 0), (kRainCloudSpreadLeast + kRainCloudSpreadMost) * 0.5f));
    CHECK(Near(RainCloudReach(1e30f, -1e30f), (kRainCloudSpreadLeast + kRainCloudSpreadMost) * 0.5f));
}

// 広げた雨雲の濃さ: 描いた所は 1、外へなめらかに薄く、幅で 0。
RM_TEST(Weather_RainCloudThick) {
    CHECK(RainCloudThick(0, 200) == 1.f && RainCloudThick(-5, 200) == 1.f);
    CHECK(RainCloudThick(200, 200) == 0.f && RainCloudThick(300, 200) == 0.f);
    CHECK(Near(RainCloudThick(100, 200), 0.5f));
    float before = 1.f;
    for (int d = 10; d < 200; d += 10) {
        const float t = RainCloudThick(static_cast<float>(d), 200);
        CHECK(t < before && t > 0.f);
        before = t;
    }
    CHECK(RainCloudThick(5, 200) > 0.99f && RainCloudThick(195, 200) < 0.01f);  // (縁はなめらか: 段が無い)
    const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(RainCloudThick(inf, 200) == 0.f && RainCloudThick(nan, 200) == 0.f && RainCloudThick(10, 0) == 0.f && RainCloudThick(10, nan) == 0.f);
}

// 一番近い塗ったマスまでの距離 (マスの数): 正確な距離 (斜めも)、reach より遠い・無い: 無限大。
RM_TEST(Weather_NearestDistance) {
    constexpr int n = 15;
    auto at = [](int x, int z) { return static_cast<size_t>(z) * n + static_cast<size_t>(x); };
    std::vector<float> in(n * n, 0.f), out;
    in[at(7, 7)] = 0.4f;
    in[at(8, 7)] = 0.01f;  // (薄くても描いた所)
    NearestDistance(in, n, 5.f, out);
    CHECK(out.size() == in.size());
    CHECK(out[at(7, 7)] == 0.f && out[at(8, 7)] == 0.f);
    CHECK(Near(out[at(7, 10)], 3.f) && Near(out[at(11, 7)], 3.f) && Near(out[at(3, 7)], 4.f));
    CHECK(Near(out[at(3, 10)], 5.f));                         // (7, 7 から 4 横 3 縦: 5)
    CHECK(Near(out[at(10, 10)], std::sqrt(4.f + 9.f)));       // (となりの 8, 7 から 2 横 3 縦)
    CHECK(std::isinf(out[at(0, 0)]) && std::isinf(out[at(14, 7)]));  // (6 マス: reach の外)
    // 何も塗っていない・数でない値: 無限大。数が合わない: 空。
    std::vector<float> none(n * n, 0.f);
    none[3] = std::numeric_limits<float>::quiet_NaN();
    none[4] = -1.f;
    NearestDistance(none, n, 5.f, out);
    CHECK(out.size() == none.size() && std::isinf(out[3]) && std::isinf(out[0]));
    NearestDistance(std::vector<float>(5, 1.f), n, 5.f, out);
    CHECK(out.empty());
}

// 広げる (SpreadMax) と一番近い距離 (NearestDistance) は、値のあるマスから配る (2026-12-09: 速くするため)。まわりを
// 全部集める素直な計算と同じ答え (まばらな地図・混んだ地図・数でない値)。
RM_TEST(Weather_SpreadAndDistanceMatchTheStraightWay) {
    constexpr int n = 23;
    auto at = [](int x, int z) { return static_cast<size_t>(z) * n + static_cast<size_t>(x); };
    auto smooth = [](float a, float b, float x) {
        const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
        return t * t * (3 - 2 * t);
    };
    // 素直な計算 (前の作り方): どのマスも、まわり r マスを全部見る。
    auto spreadStraight = [&](const std::vector<float>& in, float reach) {
        const int r = static_cast<int>(std::ceil(reach));
        std::vector<float> first(in), across(in.size(), 0.f), out(in.size(), 0.f);
        for (float& v : first) v = std::isfinite(v) ? std::max(v, 0.f) : 0.f;
        for (int z = 0; z < n; ++z)
            for (int x = 0; x < n; ++x)
                for (int d = -r; d <= r; ++d)
                    if (x + d >= 0 && x + d < n) across[at(x, z)] = std::max(across[at(x, z)], first[at(x + d, z)] * (1 - smooth(0, reach, static_cast<float>(std::abs(d)))));
        for (int z = 0; z < n; ++z)
            for (int x = 0; x < n; ++x)
                for (int d = -r; d <= r; ++d)
                    if (z + d >= 0 && z + d < n) out[at(x, z)] = std::max(out[at(x, z)], across[at(x, z + d)] * (1 - smooth(0, reach, static_cast<float>(std::abs(d)))));
        return out;
    };
    auto distanceStraight = [&](const std::vector<float>& in, float reach) {
        std::vector<float> out(in.size(), std::numeric_limits<float>::infinity());
        for (int z = 0; z < n; ++z)
            for (int x = 0; x < n; ++x)
                for (int j = 0; j < n; ++j)
                    for (int i = 0; i < n; ++i) {
                        const float v = in[at(i, j)];
                        if (!(std::isfinite(v) && v > 0)) continue;
                        const float d = std::sqrt(static_cast<float>((i - x) * (i - x) + (j - z) * (j - z)));
                        if (d <= reach) out[at(x, z)] = std::min(out[at(x, z)], d);
                    }
        return out;
    };
    uint32_t seed = 12345;
    auto next = [&seed] {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / static_cast<float>(1u << 24);
    };
    for (const float fill : {0.02f, 0.3f, 1.f}) {
        std::vector<float> in(size_t{n} * n, 0.f);
        for (float& v : in) v = next() < fill ? next() : 0.f;
        in[at(3, 4)] = std::numeric_limits<float>::quiet_NaN();
        in[at(5, 6)] = -0.5f;
        for (const float reach : {2.5f, 6.f}) {
            std::vector<float> spread, distance;
            SpreadMax(in, n, reach, spread);
            NearestDistance(in, n, reach, distance);
            const std::vector<float> spreadWant = spreadStraight(in, reach), distanceWant = distanceStraight(in, reach);
            bool same = spread.size() == spreadWant.size() && distance.size() == distanceWant.size();
            for (size_t k = 0; same && k < spread.size(); ++k) {
                same = Near(spread[k], spreadWant[k]) &&
                       (std::isinf(distanceWant[k]) ? std::isinf(distance[k]) : Near(distance[k], distanceWant[k]));
            }
            CHECK(same);
        }
    }
}

// 空の雨雲の広がり (CloudSpreadOf): 作り置きを渡しても、渡さずにその場で作っても、同じ空。数の合わない作り置きは使わない。
// 雲の流れた分 (driftX) は地図が持つ (広げる幅のノイズは気候の地図の場所: 同じ中身の地図は同じ広がり)。
RM_TEST(Weather_CloudSpreadKept) {
    constexpr size_t count = static_cast<size_t>(kCloudMapCells) * kCloudMapCells;
    PlaceClouds m;
    m.shares.assign(count, 0.f);
    m.amounts.assign(count, 0.f);
    m.rains.assign(count, 0.f);
    m.rains[40 * kCloudMapCells + 50] = 0.6f;
    m.rains[90 * kCloudMapCells + 20] = 0.2f;
    m.firstX = -1000, m.firstZ = 300;
    Weather w;
    CloudSpread spread;
    CloudSpreadOf(m, spread);
    CHECK(spread.any && spread.spread.size() == count && spread.halo.size() == count && spread.thick.size() == count);
    const game_x_3d::SkyWeather made = SkyWeatherOf(w, 0, &m), kept = SkyWeatherOf(w, 0, &m, nullptr, &spread);
    CHECK(made.cloudRains == kept.cloudRains && made.cloudCovers == kept.cloudCovers && made.cloudNears == kept.cloudNears &&
          made.cloudRainThicks == kept.cloudRainThicks);
    CloudSpread wrong = spread;
    wrong.thick.pop_back();
    CHECK(SkyWeatherOf(w, 0, &m, nullptr, &wrong).cloudRainThicks == made.cloudRainThicks);
    // 流れた地図: 中身は同じ・場所は流れた分だけずれる -> 広がりも同じ。
    PlaceClouds moved = m;
    moved.firstX += 37.5f, moved.driftX = 37.5f;
    CloudSpread again;
    CloudSpreadOf(moved, again);
    CHECK(again.thick == spread.thick && again.spread == spread.spread);
    // 雨雲の無い地図: 広げる物は無い。
    PlaceClouds none = m;
    none.rains.assign(count, 0.f);
    CloudSpreadOf(none, again);
    CHECK(!again.any && again.thick.empty());
}

// 遠くの雨の幕の模様の種: 気候の地図の上のマス (場所 - driftX) で決まる。雲が流れて地図の場所がずれても、マスの真ん中が
// 番号ちょうどでも番号 + 0.5 でも (答える者による) 同じ種。
RM_TEST(Weather_RainShaftSeedsFollowTheClouds) {
    constexpr int n = 8;
    constexpr float cell = 24.f;
    PlaceClouds map;
    map.firstX = 12, map.firstZ = 12;  // (マスの真ん中が番号 + 0.5)
    map.rains.assign(n * n, 0.f);
    map.rains[2 * n + 5] = 0.6f;
    std::vector<RainShaft> before, after;
    RainShaftsOf(map, n, cell, {0, 2, 0}, before);
    PlaceClouds moved = map;
    moved.firstX += 17.f, moved.driftX = 17.f;  // (流れた: 同じマスが 17 m 先に)
    RainShaftsOf(moved, n, cell, {0, 2, 0}, after);
    CHECK(before.size() == 1 && after.size() == 1);
    if (before.size() == 1 && after.size() == 1) CHECK(after[0].seed == before[0].seed && Near(after[0].x, before[0].x + 17.f));
    PlaceClouds next = moved;
    next.rains.assign(n * n, 0.f);
    next.rains[2 * n + 6] = 0.6f;  // (となりのマス: 別の種)
    RainShaftsOf(next, n, cell, {0, 2, 0}, after);
    CHECK(after.size() == 1 && before.size() == 1 && after[0].seed != before[0].seed);
}

// はじめから積もっている (既定): Play の最初のフレームで、雪の降る所に積もる高さいっぱいの雪。
// シーン全体でも、場所ごとでも (雨の所には置かない)。雪が降っていなければ置かない。
RM_TEST(Weather_SnowFromStart) {
    CHECK(Weather{}.snowFromStart);
    // シーン全体: 雪にする で降っている。
    {
        game_production::Scene scene;
        scene.SetSettingTypes({&reflect::TypeOf<Weather>()});
        Weather& w = *scene.Setting<Weather>();
        w.precipitation = 50;
        w.snowing = true;
        w.windStrength = 0;
        w.snowDepthCm = 20;
        game_production::SystemContext first{scene, 0.f};
        RunWeather(first);
        CHECK(w.wetWays.size() == 1 && Near(SnowCoverNow(w), 0.2f));
        game_production::SystemContext later{scene, 60.f};
        RunWeather(later);
        CHECK(Near(SnowCoverNow(w), 0.2f));  // (積もる高さを超えない)
        // 雨のときは置かない。
        w.wetCounted = false;
        w.snowing = false;
        RunWeather(first);
        CHECK(SnowCoverNow(w) == 0.f);
    }
    // 場所ごと: 雪の所 (x >= 0) だけ。
    {
        game_production::Scene scene;
        scene.SetSettingTypes({&reflect::TypeOf<Weather>()});
        Weather& w = *scene.Setting<Weather>();
        w.precipitation = 50;
        w.windStrength = 0;
        w.placeSnow = 0.5f;
        w.snowDepthCm = 30;
        PlaceCellsFor(w, scene, {3.f, 7.f, 1.f}, WeatherPlaceInfo{&FakeGrid});
        game_production::SystemContext first{scene, 0.f};
        RunWeather(first);
        CHECK(WetMapNow(w) != nullptr && Near(WetCellAt(w.wetMap, 20, 0)->at(0).snow, 0.3f) && WetCellAt(w.wetMap, -20, 0)->at(0).snow == 0.f);
        CHECK(!w.snowStartPending);
    }
    // 純粋な部分: 雪が降っていなければ何もしない。向きがいっぱいなら置かない。
    std::vector<WetWay> ways;
    WeatherNow fair;
    StartSnow(ways, fair, 0.1f);
    CHECK(ways.empty());
    WeatherNow snowy;
    snowy.snow = 0.5f;
    StartSnow(ways, snowy, 0.1f);
    CHECK(ways.size() == 1 && Near(ways[0].snow, 0.1f));
    StartSnow(ways, snowy, 0.f);
    CHECK(ways.size() == 1 && Near(ways[0].snow, 0.1f));  // (高さ 0: 何もしない)
}

// シェーダーは描くときと同じやり方でコンパイルする: 雨粒と雪片 (3D 空間の 向きの地図 を使う) と、
// ランタイムのモデルを、どの面でも 濡れ の部分あり・なしの両方で。
RM_TEST(Weather_ShadersCompile) {
    std::string error;
    const std::string fall = std::string(space3d::kColorHlsl) + space3d::kDirectionMapHlsl + kFallHlsl;
    CHECK(Compiles(fall, "FallVS", "vs_4_0", &error));
    CHECK(Compiles(fall, "FallPS", "ps_4_0", &error));
    if (!error.empty()) std::printf("%s\n", error.c_str());
    error.clear();
    const std::string plain = space3d::RendererShaderText();
    for (const char* entry : {"MeshPS", "FloorPS", "CopyDepthPS", "LinePS"}) CHECK(Compiles(plain, entry, "ps_4_0", &error));
    for (const char* entry : {"MeshVS", "ShadowVS", "SkinnedMeshVS", "SkinnedShadowVS", "DeformedMeshVS", "DeformedShadowVS", "BundleVS", "PatchVS",
                              "ClearVS", "LineVS"}) {
        CHECK(Compiles(plain, entry, "vs_4_0", &error));
    }
    // 濡れと積雪の面 (Surface: ワールドの位置と、物に付いた模様の場所 ppos・pn) は、モデル・地形 (区画のメッシュ・CDLOD) の
    // どれにも入る。
    const std::string wet = space3d::RendererShaderText(WetSurfaceHlsl());
    for (const char* entry : {"MeshPS", "TerrainPS", "PatchPS"}) CHECK(Compiles(wet, entry, "ps_4_0", &error));
    // (割合を焼ける機械: 雪は焼いた割合だけを読む - space3d::kMapReachDefine)
    const std::string baked = space3d::RendererShaderText(std::string(space3d::kMapReachDefine) + WetSurfaceHlsl());
    for (const char* entry : {"MeshPS", "TerrainPS", "PatchPS"}) CHECK(Compiles(baked, entry, "ps_4_0", &error));
    for (const char* entry : {"MeshVS", "SkinnedMeshVS", "DeformedMeshVS", "BundleVS", "PatchVS"}) CHECK(Compiles(wet, entry, "vs_4_0", &error));
    const std::string layer = space3d::RendererShaderText(WetSurfaceHlsl()) + SnowLayerHlsl(false);
    CHECK(Compiles(layer, "SnowLayerVS", "vs_4_0", &error));
    CHECK(Compiles(layer, "SnowLayerPS", "ps_4_0", &error));
    // (雪の面を取っておく機械)
    const std::string bakedLayer = space3d::RendererShaderText(WetSurfaceHlsl()) + SnowLayerHlsl(true);
    for (const char* entry : {"SnowCornersCS", "SnowPointsCS", "SnowTrianglesCS"}) CHECK(Compiles(bakedLayer, entry, "cs_5_0", &error));
    CHECK(Compiles(bakedLayer, "SnowMeshVS", "vs_5_0", &error));
    CHECK(Compiles(bakedLayer, "SnowMeshPS", "ps_5_0", &error));
    const std::string trail = space3d::RendererShaderText(WetSurfaceHlsl()) + kSnowTrailHlsl;
    CHECK(Compiles(trail, "SnowTrailVS", "vs_4_0", &error));
    CHECK(Compiles(trail, "SnowTrailPS", "ps_4_0", &error));
    // 雪が届く割合を焼く (3D 空間: 向きの地図を描いたとき)。
    CHECK(Compiles(space3d::kReachCsHlsl, "ReachCS", "cs_5_0", &error));
    if (!error.empty()) std::printf("%s\n", error.c_str());
    // コンパイルできない部分は、コンパイルできない (そのときランタイムは自分のを使い続ける)。
    CHECK(!Compiles(space3d::RendererShaderText("void Surface(inout float3 a) { a = ; }"), "MeshPS", "ps_4_0"));
}
