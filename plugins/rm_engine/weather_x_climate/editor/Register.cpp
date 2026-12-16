#include "rm_engine/weather_x_climate/editor/Register.h"

#include "editor/lang/Lang.h"
#include "rm_engine/climate/editor/ClimatePages.h"
#include "rm_engine/game_production/editor/SceneSettingLook.h"
#include "rm_engine/weather/runtime/Weather.h"

#include <vector>

namespace rm::weather_x_climate {

namespace {

// 天気の地域の天気予報に足す行: 天候のテンプレート (快晴 ... 吹雪) ごとに、その量を写したもの (ApplyPreset と同じ量。
// 雪のテンプレートも降水量として: 雨か雪かはその場所の気温)。
std::vector<climate::ForecastWeather> ForecastRows() {
    std::vector<climate::ForecastWeather> rows;
    const reflect::EnumDesc* kinds = reflect::FindEnum(typeid(weather::WeatherPreset));
    if (!kinds) return rows;
    for (const reflect::EnumItem& item : kinds->items) {
        weather::Weather w;
        weather::ApplyPreset(w, static_cast<weather::WeatherPreset>(item.value));
        climate::ForecastWeather f;
        f.name = item.label;
        f.clouds = w.cloudAmount;
        f.precipitation = w.precipitation;
        f.fog = w.fogAmount;
        f.lightning = w.lightning;
        f.wind = w.windStrength;
        rows.push_back(std::move(f));
    }
    return rows;
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    // 気候のタブの「天候」: シーンの天気 (雲・降水量・霧・雷・風。テンプレートの行も)。
    static const climate::ClimatePageInfo kWeather{editor::TrKey(L"天候"), &reflect::TypeOf<weather::Weather>};
    registry.Contribute(climate::kClimatePagePoint, kWeather);
    // 天候の「雪にする」は出さない: 雨か雪かは、その場所の気温 (気候の地図・インスペクターの気候) で決まる。
    static const game_production::SceneSettingHide kSnowing{&reflect::TypeOf<weather::Weather>, "snowing"};
    registry.Contribute(game_production::kSceneSettingHidePoint, kSnowing);
    // 気候のタブの層「天気」: 天気の地域の天気予報に、天候のテンプレートの天気を足す行。
    static const climate::ForecastPresetInfo kForecast{&ForecastRows};
    registry.Contribute(climate::kForecastPresetPoint, kForecast);
}

}  // namespace rm::weather_x_climate
