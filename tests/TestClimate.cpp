// 気候 (plugins/rm_engine/climate): エリアの深さと重み・重ね方・高さで冷える・シーンからエリアを集める・
// スクリプトの API。

#include "Test.h"

#include "core/paint/CircleCells.h"

#include <cmath>
#include <vector>

#include "core/reflect/Data.h"
#include "rm_engine/climate/runtime/Climate.h"
#include "rm_engine/climate/runtime/ScriptClimate.h"
#include "rm_engine/climate/runtime/sdk/RMClimateAbi.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/weather/runtime/Weather.h"
#include "rm_engine/weather_x_climate/runtime/Register.h"
#include "core/RuntimeRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

using namespace rm;
using namespace rm::climate;
using game_production::Scene;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}

Scene ClimateScene() {
    Scene s;
    s.SetSettingTypes({&reflect::TypeOf<ClimateSettings>()});
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<ClimateZone>(),
                         &reflect::TypeOf<ClimateZone2D>()});
    return s;
}

}  // namespace

RM_TEST(Climate_DepthAndWeight) {
    const ZoneBody box{ZoneBody::Kind::Box, {10, 5, 20}};
    CHECK(Near(ZoneDepth(box, {0, 0, 0}), 5.f));        // (一番近い縁: 上下)
    CHECK(Near(ZoneDepth(box, {8, 0, 0}), 2.f));
    CHECK(ZoneDepth(box, {11, 0, 0}) < 0);               // 外
    const ZoneBody cyl{ZoneBody::Kind::Cylinder, {10, 50, 0}};
    CHECK(Near(ZoneDepth(cyl, {6, 0, 8}), 0.f) && Near(ZoneDepth(cyl, {3, 0, 4}), 5.f));
    const ZoneBody rect{ZoneBody::Kind::Rect, {4, 2, 0}}, circle{ZoneBody::Kind::Circle, {5, 0, 0}};
    CHECK(Near(ZoneDepth(rect, {1, 0, 999}), 2.f) && Near(ZoneDepth(circle, {3, 4, 0}), 0.f));  // (2D は z を見ない)
    // 重み: 縁で 0、境目の幅で 1、間はなめらか。幅 0: 中なら 1。
    CHECK(ZoneWeight(-1, 10) == 0.f && ZoneWeight(0, 10) == 0.f && ZoneWeight(10, 10) == 1.f && ZoneWeight(50, 10) == 1.f);
    CHECK(Near(ZoneWeight(5, 10), 0.5f) && ZoneWeight(2, 10) < 0.2f && ZoneWeight(8, 10) > 0.8f);
    CHECK(ZoneWeight(0.01f, 0) == 1.f && ZoneWeight(-0.01f, 0) == 0.f && ZoneWeight(NAN, 10) == 0.f);
}

RM_TEST(Climate_BlendByPriority) {
    const ClimateHere outside{15, 50};
    CHECK(Near(Blend(outside, {}).temperature, 15.f));
    // 半分の重みで -5 ℃ のエリア: 間の 5 ℃。湿り気は変えない。
    const ZoneEffect cold{0.5f, 0, true, false, -5, 90};
    CHECK(Near(Blend(outside, {&cold, 1}).temperature, 5.f) && Near(Blend(outside, {&cold, 1}).humidity, 50.f));
    // 優先度の大きいほうが上: 並びの順に関係なく、山頂 (-20 ℃, 優先度 1) が地方 (-5 ℃) の上に重なる。
    const ZoneEffect region{1, 0, true, false, -5, 0}, peak{1, 1, true, true, -20, 80};
    const ZoneEffect a[] = {peak, region}, b[] = {region, peak};
    CHECK(Near(Blend(outside, a).temperature, -20.f) && Near(Blend(outside, b).temperature, -20.f) && Near(Blend(outside, a).humidity, 80.f));
    // 同じ優先度は並びの順 (後ろが上)。
    const ZoneEffect warm{1, 0, true, false, 30, 0};
    const ZoneEffect c[] = {region, warm};
    CHECK(Near(Blend(outside, c).temperature, 30.f));
    // 高さで冷える: 100 m で 0.6 ℃。基準の高さから。
    ClimateSettings s;
    s.baseHeight = 50;
    CHECK(Near(CooledByHeight(10, 150, s), 9.4f) && Near(CooledByHeight(10, 50, s), 10.f) && Near(CooledByHeight(10, -50, s), 10.6f));
    s.lapse = 0;
    CHECK(Near(CooledByHeight(10, 1000, s), 10.f));
}

RM_TEST(Climate_FieldFromScene) {
    Scene s = ClimateScene();
    ClimateSettings& set = *s.Setting<ClimateSettings>();
    set.lapse = 0;
    // 3D: (100, 0, 0) にある 40 m の箱。境目 10 m。
    const int zone = s.Create("寒い所");
    Add<space3d::Transform>(s, zone).position = {100, 0, 0};
    ClimateZone& z = Add<ClimateZone>(s, zone);
    z.size = {40, 40, 40};
    z.border = 10;
    z.temperature = -5;
    const ClimateField f(s);
    CHECK(f.Zones3D().size() == 1 && f.Zones2D().empty());
    CHECK(Near(f.At({0, 0, 0}).temperature, 15.f));     // 外
    CHECK(Near(f.At({100, 0, 0}).temperature, -5.f));   // 真ん中 (縁から 20 m)
    CHECK(Near(f.At({115, 0, 0}).temperature, 5.f));    // 縁から 5 m: 半分
    CHECK(Near(f.At2D({100, 0}).temperature, 15.f));    // (3D のエリアは 2D の場所に効かない)
    // 親の Transform と大きさ: 親を 2 倍にすると、エリアも 2 倍 (80 m) で、親の分だけ動く。
    const int parent = s.Create("地方");
    Add<space3d::Transform>(s, parent).scale = {2, 2, 2};
    const int big = s.Create("大きな所", parent);
    Add<space3d::Transform>(s, big).position = {0, 0, -100};
    Add<ClimateZone>(s, big).border = 0;
    const ClimateField g(s);
    CHECK(Near(g.At({0, 0, -200 + 39}).temperature, -5.f) && Near(g.At({0, 0, -200 + 41}).temperature, 15.f));
    // 切ったエリアは効かない。
    s.Find(zone)->data.active = false;
    CHECK(Near(ClimateField(s).At({100, 0, 0}).temperature, 15.f));
    // 3D は高さで冷える。
    set.lapse = 1;
    CHECK(Near(ClimateField(s).At({0, 200, 0}).temperature, 13.f));
    // 2D: 円のエリア。湿り気だけ変える。
    const int pond = s.Create("池");
    Add<space2d::Transform2D>(s, pond).position = {10, 0};
    ClimateZone2D& p = Add<ClimateZone2D>(s, pond);
    p.shape = ZoneShape2D::Circle;
    p.size = {8, 8};
    p.border = 0;
    p.setTemperature = false;
    p.setHumidity = true;
    p.humidity = 95;
    const ClimateField h(s);
    CHECK(Near(h.At2D({12, 0}).humidity, 95.f) && Near(h.At2D({12, 0}).temperature, 15.f) && Near(h.At2D({15, 0}).humidity, 50.f));
    CHECK(Near(h.At2D({12, 0}).temperature, h.At2D({12, 5000}).temperature));  // (2D は高さで冷えない)
}

RM_TEST(Climate_Script) {
    Scene s = ClimateScene();
    const int zone = s.Create("寒い所");
    Add<space3d::Transform>(s, zone);
    Add<ClimateZone>(s, zone).border = 0;
    game_production::ScriptWorld world;
    world.scene = &s;
    const auto* api = static_cast<const RmClimateApi*>(ScriptClimatePart().table);
    float t = 0, h = 0;
    const float inside[3] = {0, 0, 0}, outside[3] = {500, 0, 0};
    CHECK(api->at(&world, inside, 0, &t, &h) == 1 && Near(t, -5.f) && Near(h, 50.f));
    CHECK(api->at(&world, outside, 0, &t, &h) == 1 && Near(t, 15.f));
    CHECK(api->set(&world, 0, -30) == 1 && api->get(&world, 0, &t) == 1 && Near(t, -30.f));
    CHECK(api->set(&world, 1, 400) == 1 && api->get(&world, 1, &h) == 1 && Near(h, 100.f));  // (0 .. 100 に)
    CHECK(api->set(&world, 9, 1) == 0 && api->set(&world, 0, NAN) == 0);
    CHECK(api->at(nullptr, inside, 0, &t, &h) == 0);
}

// 気候の地図: ランレングス・塗る・消す・縮める・マスの大きさを変える・種類を消す。
RM_TEST(Climate_PaintGrid) {
    const std::vector<int> ids{0, 0, 0, 1, 1, 2, 0};
    CHECK(EncodeRuns(ids) == "0*3,1*2,2,0");
    CHECK(DecodeRuns("0*3,1*2,2,0", 7) == ids);
    CHECK(DecodeRuns("1*2", 4) == (std::vector<int>{1, 1, 0, 0}));       // (足りない分は 0)
    CHECK(DecodeRuns("3*9", 2) == (std::vector<int>{3, 3}));             // (多い分は捨てる)
    CHECK(DecodeRuns("x,-1,2*y,4", 4) == (std::vector<int>{0, 0, 4, 0}));  // (読めない: 0。数の読めない続きは 0 個)
    CHECK(EncodeRuns(std::span<const int>{}).empty() && DecodeRuns("", 2) == (std::vector<int>{0, 0}));
    // 塗る: 4 m のマス。真ん中 (10, 10)、半径 4 m: 真ん中が円に入るマス。
    PaintGrid g;
    CHECK(PaintCircle(g, 4, {10, 10}, 4, 2));
    CHECK(g.At(2, 2) == 2 && g.At(1, 2) == 2 && g.At(3, 2) == 2 && g.At(2, 1) == 2 && g.At(2, 3) == 2);
    CHECK(g.At(1, 1) == 0 && g.At(0, 2) == 0 && g.At(4, 2) == 0 && g.At(99, 99) == 0);  // (マス (1, 1) の真ん中 (6, 6) は 5.7 m 離れている)
    CHECK(!PaintCircle(g, 4, {10, 10}, 4, 2));  // (同じ: 変わらない)
    // 小さい円でも、真ん中のマスは塗る。遠くに塗ると長方形が広がる (前に塗った所はそのまま)。
    CHECK(PaintCircle(g, 4, {-30, 50}, 0.1f, 1) && g.At(-8, 12) == 1 && g.At(2, 2) == 2);
    // 地図に書く: 塗った所だけを囲む長方形。読み直すと同じ。
    ClimateMap map;
    map.cellSize = 4;
    SetPaint(map, g);
    CHECK(map.cellX == -8 && map.cellZ == 1 && map.width == 12 && map.depth == 12);
    const PaintGrid back = PaintOf(map);
    CHECK(back.At(-8, 12) == 1 && back.At(2, 2) == 2 && back.At(0, 5) == 0);
    // 消す: 消した所が端なら、長方形が縮む。全部消すと幅 0。
    PaintGrid e = back;
    CHECK(PaintCircle(e, 4, {-30, 50}, 1, 0));
    SetPaint(map, e);
    CHECK(map.cellX == 1 && map.cellZ == 1 && map.width == 3 && map.depth == 3);
    CHECK(!PaintCircle(e, 4, {500, 500}, 10, 0));  // (塗っていない所を消す: 変わらない)
    PaintGrid none;
    SetPaint(map, none);
    CHECK(map.width == 0 && map.depth == 0 && map.cells.empty() && PaintOf(map).Empty());
    // 壊れた地図 (最初のマスが範囲の外: 幅を足すと int があふれる): 塗っていないものとして読む。
    ClimateMap far;
    far.cellX = 2147483000, far.width = 4, far.depth = 1, far.cells = "1*4";
    CHECK(PaintOf(far).Empty());
    far.cellX = 5;
    CHECK(PaintOf(far).At(5, 0) == 1);
    // マスの大きさを変える: 同じ所が塗られたまま (4 m -> 2 m: 1 マスが 4 マス)。
    PaintGrid one;
    PaintCircle(one, 4, {6, 6}, 0, 3);  // マス (1, 1) = 4..8 m
    const PaintGrid fine = Resample(one, 4, 2);
    CHECK(fine.At(2, 2) == 3 && fine.At(3, 3) == 3 && fine.At(1, 2) == 0 && fine.At(4, 3) == 0);
    const PaintGrid coarse = Resample(fine, 2, 8);  // (8 m のマス (0, 0) の真ん中 = (4, 4) は塗ってある)
    CHECK(coarse.At(0, 0) == 3);
    // 細かくすると表に入りきらない広さ (16 m で 200 マス = 3200 m -> 1 m で 3200 マス) は ResampleFits が断る。
    PaintGrid wide;
    PaintCircle(wide, 16, {8.f, 8.f}, 0, 1);
    PaintCircle(wide, 16, {3192.f, 8.f}, 0, 1);  // (マス 199)
    CHECK(wide.width == 200 && ResampleFits(wide, 16, 2) && !ResampleFits(wide, 16, 1) && ResampleFits(PaintGrid{}, 16, 1));
    CHECK(ResampleFits(wide, 16, 1) == (Resample(wide, 16, 1).At(3199, 0) == 1));  // (入らないと東の端が消える)
    // 種類: 新しい番号・消すとそのマスも消える。
    ClimateMap m2;
    CHECK(m2.kinds.size() == 4 && NewKindId(m2) == 5 && FindKind(m2, 2) && FindKind(m2, 2)->temperature < 0);
    SetPaint(m2, back);
    RemoveKind(m2, 2);
    CHECK(!FindKind(m2, 2) && m2.kinds.size() == 3 && PaintOf(m2).At(2, 2) == 0 && PaintOf(m2).At(-8, 12) == 1);
    // 保存と読み込み: 知らないキーは書き戻す。
    json::Value v = reflect::Save(m2);
    v.Set("future", json::Value(7));
    ClimateMap m3;
    reflect::Unknowns u;
    reflect::Load(m3, v, &u);
    CHECK(m3.cells == m2.cells && m3.kinds.size() == 3 && reflect::Save(m3, &u).Get("future").AsInt() == 7);
}

// 気候の地図の気候: 塗った割合で混ぜる (境目の幅の正方形の中の面積: 積分画像)。エリアはその上。
RM_TEST(Climate_PaintBlend) {
    Scene s = ClimateScene();
    s.SetSettingTypes({&reflect::TypeOf<ClimateSettings>(), &reflect::TypeOf<ClimateMap>()});
    ClimateSettings& set = *s.Setting<ClimateSettings>();
    set.lapse = 0;
    ClimateMap& map = *s.Setting<ClimateMap>();
    map.kinds = {{7, "寒い", {}, -10.f, 80.f}};
    map.cellSize = 2;
    map.border = 8;
    // x = 0 .. 100、z = -50 .. 50 を塗る (左の縁は x = 0)。
    PaintGrid g;
    for (float x = 1; x < 100; x += 2) {
        for (float z = -49; z < 50; z += 2) PaintCircle(g, 2, {x, z}, 0, 7);
    }
    SetPaint(map, g);
    const ClimateField f(s);
    CHECK(Near(f.At({50, 0, 0}).temperature, -10.f) && Near(f.At({50, 0, 0}).humidity, 80.f));  // 真ん中
    CHECK(Near(f.At({-50, 0, 0}).temperature, 15.f) && Near(f.At({-50, 0, 0}).humidity, 50.f));  // 遠く
    CHECK(Near(f.At({0, 0, 0}).temperature, 2.5f));                                              // 縁: 半分
    CHECK(Near(f.At({-4, 0, 0}).temperature, 15.f) && Near(f.At({4, 0, 0}).temperature, -10.f));  // 境目の幅 8 m の外
    CHECK(Near(f.At({2, 0, 0}).temperature, -3.75f));                                             // 縁から 2 m: 3/4 (まっすぐ変わる)
    CHECK(f.At({1, 0, 0}).temperature < f.At({0.5f, 0, 0}).temperature);                           // (マスの中でもなめらか)
    CHECK(Near(f.At({0, 0, 50}).temperature, 15.f + (-10.f - 15.f) * 0.25f));                     // 角: 1/4
    CHECK(Near(f.At2D({50, 0}).temperature, 15.f));                                               // (地図は 3D だけ)
    // 境目 0: マスの縁で切り替わる。
    map.border = 0;
    CHECK(Near(ClimateField(s).At({0.1f, 0, 0}).temperature, -10.f) && Near(ClimateField(s).At({-0.1f, 0, 0}).temperature, 15.f));
    map.border = 8;
    // エリアは地図の上に重なる。湿り気を変えないエリアは、地図の湿り気のまま。
    const int zone = s.Create("暑い所");
    Add<space3d::Transform>(s, zone).position = {50, 0, 0};
    ClimateZone& z = Add<ClimateZone>(s, zone);
    z.size = {10, 10, 10};
    z.border = 0;
    z.temperature = 40;
    const ClimateField h(s);
    CHECK(Near(h.At({50, 0, 0}).temperature, 40.f) && Near(h.At({50, 0, 0}).humidity, 80.f) && Near(h.At({70, 0, 0}).temperature, -10.f));
    // 高さで冷える は地図の気温から。
    set.lapse = 1;
    CHECK(Near(ClimateField(s).At({70, 300, 0}).temperature, -13.f));
    // 表は同じ中身の地図で使い回す。中身が変わると作り直す。
    const auto t1 = PaintTablesOf(map), t2 = PaintTablesOf(map);
    CHECK(t1 && t1 == t2);
    map.kinds[0].temperature = -20;
    CHECK(PaintTablesOf(map) != t1 && Near(ClimateField(s).At({70, 0, 0}).temperature, -20.f));
    // 塗っていない地図 / 地図にない番号: 表なし。
    ClimateMap empty;
    CHECK(!PaintTablesOf(empty));
    map.kinds[0].id = 8;
    CHECK(!PaintTablesOf(map) && Near(ClimateField(s).At({70, 0, 0}).temperature, 15.f));
}

// 天候 × 気候 と気候の地図: 寒い気候を塗った所だけ雪になり、湿り気で降る量が変わる (天候の口はそのまま)。
RM_TEST(Climate_PaintWeather) {
    using namespace rm::weather_x_climate;
    Scene sc = ClimateScene();
    sc.SetSettingTypes({&reflect::TypeOf<ClimateSettings>(), &reflect::TypeOf<ClimateMap>(), &reflect::TypeOf<weather::Weather>()});
    ClimateMap& map = *sc.Setting<ClimateMap>();
    map.cellSize = 2;
    map.border = 0;
    PaintGrid g;
    PaintCircle(g, map.cellSize, {100, 0}, 15, 2);  // 寒冷 (-8 ℃・60 %) を (100, 0) のまわり 15 m に
    SetPaint(map, g);
    RuntimeRegistry reg;
    RegisterRuntime(reg);
    const auto places = reg.Contributions<weather::WeatherPlaceInfo>(weather::kWeatherPlacePoint);
    CHECK(places.size() == 1);
    weather::WeatherPlace grid[9];
    places[0].item->grid(sc, {100, 0, 0}, 30.f, 3, grid);  // (x: 70, 100, 130)
    CHECK(grid[4].snow == 1.f && grid[3].snow == 0.f && grid[5].snow == 0.f);
    CHECK(Near(grid[4].more, MoreOf(60)) && Near(grid[3].more, 1.f));
    // 種類の気温を上げると雨に。
    map.kinds[1].temperature = 10;
    places[0].item->grid(sc, {100, 0, 0}, 30.f, 3, grid);
    CHECK(grid[4].snow == 0.f);
}

// 天候 × 気候: 気温 -> 雪の割合、湿り気 -> 降る量、カメラのいる所へ数秒かけて、天候の今の天候。
RM_TEST(Climate_WeatherPlace) {
    using namespace rm::weather_x_climate;
    CHECK(SnowShareOf(5) == 0.f && SnowShareOf(2) == 0.f && SnowShareOf(-1) == 1.f && SnowShareOf(-20) == 1.f);
    CHECK(Near(SnowShareOf(0.5f), 0.5f) && SnowShareOf(1) < 0.5f && SnowShareOf(0) > 0.5f && SnowShareOf(NAN) == 0.f);  // (みぞれ)
    CHECK(MoreOf(0) == 0.f && Near(MoreOf(25), 0.5f) && Near(MoreOf(50), 1.f) && Near(MoreOf(100), weather::kPlaceMostMore) && Near(MoreOf(75), 1.25f));
    // 近づける: 初めはすぐ。そのあとは 2 秒で 63 %。
    float s = -1, m = 1, l = 0;
    Approach(s, m, l, {1.f, 0.5f, 0.f}, 0.016f);
    CHECK(s == 1.f && m == 0.5f && l == 0.f);
    Approach(s, m, l, {0.f, 1.5f, 1.f}, 2.f);
    CHECK(Near(s, 0.3679f) && Near(m, 1.5f - 0.3679f) && Near(l, 1.f - 0.3679f));
    // 天候の今の天候: 雪の割合で分ける (雪にする は使わない)。降る量は倍率を掛けて 1 まで。
    weather::Weather w;
    w.precipitation = 60;
    w.snowing = false;
    w.placeSnow = 0.25f;
    w.placeMore = 1.f;
    CHECK(Near(weather::NowOf(w).snow, 0.15f) && Near(weather::NowOf(w).rain, 0.45f));
    w.placeMore = 2.f;
    CHECK(Near(weather::NowOf(w).snow + weather::NowOf(w).rain, 1.f));
    w.placeSnow = -1;  // (答える者がいない: 雪にする で)
    CHECK(weather::NowOf(w).snow == 0.f && Near(weather::NowOf(w).rain, 0.6f));
    // 口とシステム: 寒いエリアの真ん中にカメラ。
    Scene sc = ClimateScene();
    sc.SetSettingTypes({&reflect::TypeOf<ClimateSettings>(), &reflect::TypeOf<weather::Weather>()});
    const int cold = sc.Create("雪の山");
    Add<space3d::Transform>(sc, cold).position = {100, 0, 0};
    ClimateZone& z = Add<ClimateZone>(sc, cold);
    z.border = 0;
    z.temperature = -10;
    RuntimeRegistry reg;
    RegisterRuntime(reg);
    const auto places = reg.Contributions<weather::WeatherPlaceInfo>(weather::kWeatherPlacePoint);
    CHECK(places.size() == 1);
    weather::WeatherPlace grid[9];
    places[0].item->grid(sc, {100, 0, 0}, 30.f, 3, grid);  // (x: 70, 100, 130 - 箱は 80 .. 120)
    CHECK(grid[4].snow == 1.f && grid[3].snow == 0.f && grid[5].snow == 0.f && Near(grid[4].more, 1.f));
    const int cam = sc.Create("カメラ");
    Add<space3d::Transform>(sc, cam).position = {100, 0, 0};
    game_production::SystemContext ctx{sc, 0.016f};
    ctx.camera = static_cast<uint64_t>(cam);
    for (const auto& sys : reg.Contributions<game_production::SystemInfo>(game_production::kSystemPoint)) sys.item->run(ctx);
    CHECK(sc.Setting<weather::Weather>()->placeSnow == 1.f);
    // 場所ごとの濡れと積雪 (段階 2): 同じシステムが、カメラのまわりの地図のマスごとの降り方も書く。
    // 天候のシステムがそれで進めると、雪の所だけ積もり、雨の所だけよく濡れる。
    weather::Weather& ww = *sc.Setting<weather::Weather>();
    CHECK(ww.placeCells.size() == size_t{weather::kWetMapCells} * weather::kWetMapCells);
    ww.precipitation = 60;
    ww.windStrength = 0;
    game_production::SystemContext minute{sc, 60.f};
    minute.camera = static_cast<uint64_t>(cam);
    weather::RunWeather(minute);
    const weather::WetMap* map = weather::WetMapNow(ww);
    CHECK(map != nullptr);
    if (map) {
        CHECK(weather::WetCellAt(*map, 100, 0)->at(0).snow > 0.01f && weather::WetCellAt(*map, 60, 0)->at(0).snow == 0.f);
        CHECK(weather::WetCellAt(*map, 60, 0)->at(0).sun > weather::WetCellAt(*map, 100, 0)->at(0).sun);
        CHECK(weather::WetCellAt(*map, 119, 0)->at(0).snow > 0.01f && weather::WetCellAt(*map, 125, 0)->at(0).snow == 0.f);  // (縁が 120 m: 境目 0)
    }
}

// 天候 × 気候: 濡れと積雪の地図のマスの気温を聞く高さ (ROADMAP 5)。地面の無いマスは一番近い地面のあるマスの高さ、どこにも
// 地面が無ければ「基準の高さ」(カメラの高さは使わない)。
RM_TEST(Climate_WetMapCellHeights) {
    using weather_x_climate::CellHeights;
    // 3 x 3: 真ん中だけ地面 (40 m) -> 全部 40 m。
    std::vector<std::optional<float>> g(9);
    g[4] = 40.f;
    std::vector<float> h = CellHeights(g, 3, -5.f);
    CHECK(h.size() == 9 && std::all_of(h.begin(), h.end(), [](float v) { return v == 40.f; }));
    // 左の列が 0 m、右の列が 30 m: 真ん中の列は近いほう (同じ近さはたどった順: 左)。地面のあるマスはそのまま。
    g.assign(9, std::nullopt);
    for (int z = 0; z < 3; ++z) {
        g[static_cast<size_t>(z) * 3] = 0.f;
        g[static_cast<size_t>(z) * 3 + 2] = 30.f;
    }
    h = CellHeights(g, 3, -5.f);
    CHECK(h[0] == 0.f && h[2] == 30.f && h[1] == 0.f && h[8] == 30.f);
    // 4 x 4 の右下の角だけ地面: 遠いマスにも届く。
    std::vector<std::optional<float>> row(16);
    row[15] = 12.f;
    h = CellHeights(row, 4, -5.f);
    CHECK(h.size() == 16 && h[0] == 12.f && h[5] == 12.f);
    // 地面がどこにも無い: 基準の高さ。おかしな数の地面は無いとみなす。数が合わない: 空。
    std::vector<std::optional<float>> none(4);
    none[1] = NAN;
    h = CellHeights(none, 2, -5.f);
    CHECK(h.size() == 4 && std::all_of(h.begin(), h.end(), [](float v) { return v == -5.f; }));
    CHECK(CellHeights(none, 3, 0.f).empty() && CellHeights(none, 0, 0.f).empty());
}

// 雨雲の形のぼかし: 縁から一番遠いマスが濃さ、縁へなめらかに薄くなる。重なった所は濃いほう。
RM_TEST(Climate_RainSoft) {
    const std::vector<Vec2> square{{0, 0}, {20, 0}, {20, 20}, {0, 20}};  // (1 m のマスで 0 .. 19)
    PaintGrid g;
    CHECK(FillShapeSoft(g, 1.f, square, 80.f, 1.f));
    const auto at = [&g](int x, int z) { return CloudsOfCell(g.At(x, z)); };
    CHECK(Near(at(9, 9), 80) && Near(at(10, 10), 80));                         // 真ん中
    CHECK(at(0, 10) >= 1 && at(0, 10) < 5);                                     // 縁 (薄い)
    CHECK(at(0, 10) < at(3, 10) && at(3, 10) < at(6, 10) && at(6, 10) < at(9, 10));  // 真ん中へだんだん濃く
    CHECK(at(0, 10) == at(19, 10) && at(10, 0) == at(10, 19) && at(0, 10) == at(10, 0));  // 縁はどこも同じ
    CHECK(at(-1, 10) == 0 && at(20, 10) == 0);                                  // 外は塗らない
    // ぼかし 0: 縁まで同じ / 半分: 真ん中から半分までは同じ。
    PaintGrid flat;
    FillShapeSoft(flat, 1.f, square, 80.f, 0.f);
    CHECK(CloudsOfCell(flat.At(0, 10)) == 80 && CloudsOfCell(flat.At(9, 9)) == 80);
    PaintGrid half;
    FillShapeSoft(half, 1.f, square, 80.f, 0.5f);
    CHECK(CloudsOfCell(half.At(5, 10)) == 80 && CloudsOfCell(half.At(1, 10)) < 80);
    // 重なった所は濃いほう (薄い形を重ねても変わらない)。濃さ 0 は塗らない。
    CHECK(!FillShapeSoft(flat, 1.f, square, 50.f, 1.f) && CloudsOfCell(flat.At(0, 10)) == 80);
    PaintGrid none;
    CHECK(!FillShapeSoft(none, 1.f, square, 0.f, 1.f) && none.Empty());
    CHECK(!FillShapeSoft(none, 1.f, std::vector<Vec2>{{0, 0}, {NAN, 0}, {1, 1}}, 50.f, 1.f));
    // 雨雲の筆: 真ん中が濃さ、円の縁へ薄く。重ねても薄くならない。
    PaintGrid brush;
    CHECK(PaintCircleSoft(brush, 1.f, {0.5f, 0.5f}, 10.f, 60.f, 1.f));
    const auto bat = [&brush](int x, int z) { return CloudsOfCell(brush.At(x, z)); };
    CHECK(Near(bat(0, 0), 60) && bat(0, 0) > bat(3, 0) && bat(3, 0) > bat(6, 0) && bat(6, 0) > bat(9, 0) && bat(9, 0) >= 0);
    CHECK(bat(3, 0) == bat(-3, 0) && bat(3, 0) == bat(0, 3) && bat(12, 0) == 0);
    CHECK(!PaintCircleSoft(brush, 1.f, {0.5f, 0.5f}, 10.f, 30.f, 1.f) && Near(bat(0, 0), 60));
    PaintGrid flatBrush;
    PaintCircleSoft(flatBrush, 1.f, {0.5f, 0.5f}, 10.f, 60.f, 0.f);
    CHECK(CloudsOfCell(flatBrush.At(9, 0)) == 60 && CloudsOfCell(flatBrush.At(0, 0)) == 60);
    PaintGrid tiny;  // (マスより小さい筆でも真ん中のマスは濃さ)
    CHECK(PaintCircleSoft(tiny, 4.f, {1, 1}, 0.5f, 40.f, 1.f) && CloudsOfCell(tiny.At(0, 0)) == 40);
    // 地図の雨雲の形: 焼くとぼかす (ほかの層の形はぼかさない)。
    ClimateMap map;
    map.cellSize = 1;
    ClimateShape storm;
    storm.layer = MapLayer::Rain;
    storm.rain = 80;
    storm.points = square;
    map.shapes.push_back(storm);
    const PaintGrid baked = BakedOf(map, MapLayer::Rain);
    CHECK(CloudsOfCell(baked.At(9, 9)) == 80 && CloudsOfCell(baked.At(0, 10)) < 5);
    map.shapes[0].soft = 0;
    CHECK(CloudsOfCell(BakedOf(map, MapLayer::Rain).At(0, 10)) == 80);
    // 気候のタブの「見る = 雨」とカーソルの札 (Blend) は、境目の幅 (8 m) でならさない: ぼかし 0 は縁のマスまで濃さのまま、
    // すぐ外は 0 (前は境目の幅の箱でならしていて、ぼかし 0 でも縁が薄く、ぼかしを変えても見た目が変わらなかった)。
    CHECK(map.border == 8.f);
    const auto sharp = PaintTablesOf(map);
    CHECK(sharp != nullptr);
    const ClimateHere edge = sharp->Blend({15, 50}, {0.5f, 10.5f}), out = sharp->Blend({15, 50}, {-0.5f, 10.5f});
    CHECK(Near(edge.rainWeight, 1) && Near(edge.rainAmount, 80) && out.rainWeight == 0.f);
    map.shapes[0].soft = 50;
    const auto softer = PaintTablesOf(map);
    CHECK(softer != nullptr && softer != sharp);
    const ClimateHere softEdge = softer->Blend({15, 50}, {0.5f, 10.5f}), softMid = softer->Blend({15, 50}, {9.5f, 10.5f});
    CHECK(Near(softEdge.rainWeight, 1) && softEdge.rainAmount < 40 && Near(softMid.rainAmount, 80));
    map.shapes[0].layer = MapLayer::Clouds;
    map.shapes[0].clouds = 40;
    map.shapes[0].soft = 100;
    CHECK(CloudsOfCell(BakedOf(map, MapLayer::Clouds).At(0, 10)) == 40);
}

// 気候ビュー: ペンで囲んだ形。中のマス (真ん中が入るもの) がその値になり、筆の塗りの上に重なる。
RM_TEST(Climate_ShapeFill) {
    const std::vector<Vec2> square{{0, 0}, {8, 0}, {8, 8}, {0, 8}};
    CHECK(InsideShape(square, {4, 4}) && !InsideShape(square, {9, 4}) && !InsideShape(std::vector<Vec2>{{0, 0}, {1, 1}}, {0.5f, 0.5f}));
    PaintGrid g;
    CHECK(FillShape(g, 2.f, square, 3));
    CHECK(g.At(0, 0) == 3 && g.At(3, 3) == 3 && g.At(4, 0) == 0 && g.At(-1, 0) == 0);
    CHECK(!FillShape(g, 2.f, square, 3));  // (変わらない)
    // 三角: 斜めの辺の外のマスは入らない。
    PaintGrid t;
    FillShape(t, 1.f, std::vector<Vec2>{{0, 0}, {10, 0}, {0, 10}}, 1);
    CHECK(t.At(0, 0) == 1 && t.At(8, 0) == 1 && t.At(8, 8) == 0 && t.At(4, 4) == 1 && t.At(5, 5) == 0);
    // 3 点より少ない・壊れた点: 何もしない。
    PaintGrid none;
    CHECK(!FillShape(none, 1.f, std::vector<Vec2>{{0, 0}, {1, 0}}, 1) && none.Empty());
    CHECK(!FillShape(none, 1.f, std::vector<Vec2>{{0, 0}, {NAN, 0}, {1, 1}}, 1));

    // 地図: 筆で温帯 (1) を塗った上に、砂漠 (3) の形。焼いたマスと計算。
    ClimateMap map;
    map.cellSize = 2;
    map.border = 0;
    PaintGrid brush;
    PaintCircle(brush, 2, {0, 0}, 20, 1);
    SetPaint(map, brush);
    ClimateShape desert;
    desert.kind = 3;
    desert.points = {{-6, -6}, {6, -6}, {6, 6}, {-6, 6}};
    map.shapes.push_back(desert);
    const PaintGrid baked = BakedOf(map, MapLayer::Climate);
    CHECK(baked.At(0, 0) == 3 && baked.At(-3, -3) == 3 && baked.At(5, 0) == 1);
    const auto tables = PaintTablesOf(map);
    CHECK(tables != nullptr);
    const ClimateHere inDesert = tables->Blend({15, 50}, {1, 1}), inBrush = tables->Blend({15, 50}, {12, 0});
    CHECK(Near(inDesert.temperature, 32) && Near(inDesert.humidity, 10) && Near(inBrush.temperature, 15));
    // 形だけの地図でも表ができる。無い種類の形は焼かない。
    ClimateMap only;
    only.border = 0;
    ClimateShape cold;
    cold.kind = 2;
    cold.points = {{0, 0}, {20, 0}, {20, 20}};
    only.shapes.push_back(cold);
    CHECK(PaintTablesOf(only) != nullptr && Near(PaintTablesOf(only)->Blend({15, 50}, {15, 3}).temperature, -8));
    only.shapes[0].kind = 99;
    CHECK(BakedOf(only, MapLayer::Climate).Empty());
    // 種類を消すと、その種類の形も消える。
    RemoveKind(map, 3);
    CHECK(map.shapes.empty() && BakedOf(map, MapLayer::Climate).At(0, 0) == 1);
    // 保存と読み込み (形・雲の塗り): 自己記述の JSON で戻る。
    ClimateMap saved;
    saved.shapes.push_back(desert);
    saved.shapes[0].layer = MapLayer::Clouds;
    saved.shapes[0].clouds = 65;
    saved.cloudX = 3;
    saved.cloudWidth = 2;
    saved.cloudDepth = 1;
    saved.cloudCells = "81*2";
    ClimateMap loaded;
    reflect::Load(loaded, reflect::Save(saved));
    CHECK(loaded.shapes.size() == 1 && loaded.shapes[0] == saved.shapes[0] && loaded.cloudCells == "81*2" && loaded.cloudX == 3 && loaded.cloudWidth == 2);
}

// 気候ビュー: 雲の層。塗った雲の割合と、そこの雲の量の平均 (箱フィルター)。気候エリアは雲を変えない。
RM_TEST(Climate_CloudLayer) {
    CHECK(CloudCellOf(0) == 1 && CloudCellOf(80) == 81 && CloudCellOf(150) == 101 && CloudCellOf(NAN) == 1);
    CHECK(CloudsOfCell(0) == 0.f && CloudsOfCell(81) == 80.f && CloudsOfCell(500) == 100.f);
    Scene sc = ClimateScene();
    sc.SetSettingTypes({&reflect::TypeOf<ClimateSettings>(), &reflect::TypeOf<ClimateMap>()});
    ClimateMap& map = *sc.Setting<ClimateMap>();
    map.cellSize = 2;
    map.border = 8;
    PaintGrid clouds;
    PaintCircle(clouds, 2, {0, 0}, 30, CloudCellOf(80));
    SetPaint(map, clouds, MapLayer::Clouds);
    CHECK(PaintOf(map).Empty() && !PaintOf(map, MapLayer::Clouds).Empty());  // (気候の層はそのまま)
    // 雲の形 (20 %) を右に重ねる。
    ClimateShape thin;
    thin.layer = MapLayer::Clouds;
    thin.clouds = 20;
    thin.points = {{100, -10}, {120, -10}, {120, 10}, {100, 10}};
    map.shapes.push_back(thin);
    const ClimateField field(sc);
    CHECK(field.HasClouds());
    ClimateHere mid = field.At({0, 0, 0});
    CHECK(Near(mid.cloudWeight, 1) && Near(mid.cloudAmount, 80) && Near(mid.temperature, 15));
    ClimateHere far = field.At({60, 0, 0});
    CHECK(far.cloudWeight == 0.f);
    float w = 0, a = 0;
    field.CloudsAt({110, 0}, -1, w, a);
    CHECK(Near(w, 1) && Near(a, 20));
    // 縁: 境目の幅の正方形の半分だけ塗った所。
    field.CloudsAt({100, 0}, -1, w, a);
    CHECK(Near(w, 0.5f, 0.05f) && Near(a, 20));
    // 広い箱で見る (空の雲の地図: 64 m 四方): 塗った所の割合と平均。
    field.CloudsAt({110, 0}, 32, w, a);
    CHECK(w > 0.05f && w < 0.15f && Near(a, 20));
    // 2 種類の量がまざる所は平均。
    ClimateMap both;
    both.border = 0;
    PaintGrid half;
    PaintCircle(half, 4, {2, 2}, 1, CloudCellOf(100));
    PaintCircle(half, 4, {6, 2}, 1, CloudCellOf(0));
    SetPaint(both, half, MapLayer::Clouds);
    const auto t = PaintTablesOf(both);
    CHECK(t && t->HasClouds());
    t->Clouds({4, 2}, 4, w, a);  // (0 .. 8 x 0 .. 4 の半分ずつ。箱は -0 .. 8 x -2 .. 6)
    CHECK(Near(w, 0.5f) && Near(a, 50));
}

// 天候 × 気候: 雨と雪は雲のある所だけ。カメラのいる所の雲と、空に描く雲の地図。
RM_TEST(Climate_CloudWeather) {
    using namespace rm::weather_x_climate;
    // 塗った雲は降る量を変えない (シーン全体の雨は、雲の薄い所にも降る)。
    ClimateHere thin;
    thin.cloudWeight = 1;
    thin.cloudAmount = 10;
    CHECK(Near(PlaceOf(thin).more, 1.f) && PlaceOf(thin).local == 0.f);
    // 雨雲: その場所だけ降る量 = 割合 x 降る量。
    ClimateHere under = thin;
    under.rainWeight = 0.5f;
    under.rainAmount = 80;
    CHECK(Near(PlaceOf(under).local, 0.4f));
    // 天候: その場所で降る量 = max(降水量 x 倍率, その場所だけ降る量)。降水量 0 でも雨雲の所は降る。
    float rain = 0, snow = 0;
    weather::PlacedShare(0.f, {0.f, 1.f, 0.6f}, rain, snow);
    CHECK(Near(rain, 0.6f) && snow == 0.f);
    weather::PlacedShare(0.8f, {1.f, 1.f, 0.3f}, rain, snow);
    CHECK(rain == 0.f && Near(snow, 0.8f));  // (シーン全体のほうが多い・寒い所は雪)
    weather::PlacedShare(0.2f, {0.f, 1.f, 0.f}, rain, snow);
    CHECK(Near(rain, 0.2f));
    // 近づける: 初めはすぐ。量は塗った所にいるときだけ動く。
    float clouds = -1, share = 0;
    ApproachClouds(clouds, share, 1.f, 90.f, 0.016f);
    CHECK(clouds == 90.f && share == 1.f);
    ApproachClouds(clouds, share, 0.f, 0.f, 2.f);
    CHECK(clouds == 90.f && Near(share, 0.3679f));
    // 天候の今の天候: 雲の量を、塗った割合の分だけ寄せる。
    weather::Weather w;
    w.cloudAmount = 20;
    CHECK(Near(weather::TargetOf(w).clouds, 0.2f));
    w.placeClouds = 100;
    w.placeCloudShare = 0.5f;
    CHECK(Near(weather::TargetOf(w).clouds, 0.6f));
    w.placeClouds = -1;
    CHECK(Near(weather::TargetOf(w).clouds, 0.2f));
    // カメラのいる所の雨雲: 降水量 0 でも降る。
    w.placeSnow = 0;
    w.placeMore = 1;
    w.placeLocal = 0.5f;
    CHECK(Near(weather::TargetOf(w).rain, 0.5f));
    CHECK(weather::TargetOf(w, false).rain == 0.f);  // (シーン全体の天気: その場所だけのものは入れない)
    w.placeSnow = -1;
    w.placeLocal = 0;
    // シーン: 雲を (0, 0) のまわりに塗る。カメラがそこにいると、システムが雲と雲の地図を書く。
    Scene sc = ClimateScene();
    sc.SetSettingTypes({&reflect::TypeOf<ClimateSettings>(), &reflect::TypeOf<ClimateMap>(), &reflect::TypeOf<weather::Weather>()});
    ClimateMap& map = *sc.Setting<ClimateMap>();
    map.cellSize = 4;
    map.border = 0;
    PaintGrid g;
    PaintCircle(g, 4, {0, 0}, 100, CloudCellOf(10));  // 晴れの雲 (10 %)
    SetPaint(map, g, MapLayer::Clouds);
    // 雨雲 (降る量 70 %) を x = 300 のまわりにペンで。
    ClimateShape storm;
    storm.layer = MapLayer::Rain;
    storm.rain = 70;
    storm.soft = 0;  // (ぼかさない: 縁まで 70 %。ぼかしは Climate_RainSoft)
    storm.points = {{280, -20}, {320, -20}, {320, 20}, {280, 20}};
    map.shapes.push_back(storm);
    RuntimeRegistry reg;
    RegisterRuntime(reg);
    const auto places = reg.Contributions<weather::WeatherPlaceInfo>(weather::kWeatherPlacePoint);
    weather::WeatherPlace grid[9];
    places[0].item->grid(sc, {150, 0, 0}, 150.f, 3, grid);  // (x: 0, 150, 300)
    CHECK(Near(grid[3].more, 1.f) && grid[3].local == 0.f && grid[4].local == 0.f && Near(grid[5].local, 0.7f));
    CHECK(places[0].item->mostLocal && Near(places[0].item->mostLocal(sc), 0.7f));
    // 雨は描いた境目の外へにじまない (縁 x = 320 のすぐ内と外)。
    weather::WeatherPlace edge[1];
    places[0].item->grid(sc, {319, 0, 0}, 1.f, 1, edge);
    CHECK(Near(edge[0].local, 0.7f));
    places[0].item->grid(sc, {321, 0, 0}, 1.f, 1, edge);
    CHECK(edge[0].local == 0.f);
    // 風で運ばれる: 天候が足し合わせた風 (driftX) の分だけ、雨雲と雨は風下にある。
    sc.Setting<weather::Weather>()->driftX = 100;
    CHECK(CloudDriftOf(sc).x == 100.f);
    places[0].item->grid(sc, {350, 0, 0}, 50.f, 3, grid);  // (x: 300, 350, 400)
    CHECK(grid[3].local == 0.f && Near(grid[5].local, 0.7f));
    {
        weather::PlaceClouds moved;
        places[0].item->clouds(sc, {0, 0, 0}, moved);
        const size_t mid = weather::kCloudMapCells / 2;
        const size_t at400 = mid * weather::kCloudMapCells + static_cast<size_t>(std::lround((400.f - moved.firstX) / weather::kCloudMapCell));
        const size_t at300 = mid * weather::kCloudMapCells + static_cast<size_t>(std::lround((300.f - moved.firstX) / weather::kCloudMapCell));
        CHECK(moved.rains[at400] > 0.5f && moved.rains[at300] == 0.f);
    }
    sc.Setting<weather::Weather>()->driftX = 0;
    const int cam = sc.Create("カメラ");
    Add<space3d::Transform>(sc, cam).position = {0, 0, 0};
    game_production::SystemContext ctx{sc, 0.016f};
    ctx.camera = static_cast<uint64_t>(cam);
    for (const auto& sys : reg.Contributions<game_production::SystemInfo>(game_production::kSystemPoint)) sys.item->run(ctx);
    const weather::Weather& ww = *sc.Setting<weather::Weather>();
    CHECK(Near(ww.placeClouds, 10) && Near(ww.placeCloudShare, 1));
    // 空に描く雲の地図 (口の clouds: カメラのまわり)。
    CHECK(places[0].item->clouds != nullptr);
    weather::PlaceClouds cm;
    places[0].item->clouds(sc, {0, 0, 0}, cm);
    constexpr size_t n = weather::kCloudMapCells;
    CHECK(cm.shares.size() == n * n && cm.amounts.size() == n * n && cm.rains.size() == n * n);
    // カメラのマス (真ん中) は塗った雲 (10 %)・雨雲なし、端は塗っていない。
    const size_t center = (n / 2) * n + n / 2;
    CHECK(Near(cm.shares[center], 1) && Near(cm.amounts[center], 0.1f) && cm.rains[center] == 0.f && cm.shares[0] == 0.f);
    CHECK(Near(cm.firstX, (-static_cast<float>(n / 2) + 0.5f) * weather::kCloudMapCell));
    // 雨雲の所 (x = 300 のマス): その場所だけ降る量 (雨雲 0.7 x マスの箱のうち雨雲の割合)。
    const size_t col = static_cast<size_t>(std::lround((300.f - cm.firstX) / weather::kCloudMapCell));
    CHECK(col < n && cm.rains[(n / 2) * n + col] > 0.5f && cm.rains[(n / 2) * n + col] <= 0.701f);  // (マスの箱の 5 / 6 が雨雲)
    // 空: 雨雲の所はそこで降る量の雨雲 (まわりへ広げる)、ほかはシーン全体 (降水量 0: 雨雲なし)。塗った雲 10 % の
    // 所 (カメラ: 雨雲から 288 m) は、雨雲のまわりの白い雲で少し増える。地図の隅は変わらない。
    const game_x_3d::SkyWeather sky = weather::SkyWeatherOf(ww, 0, &cm);
    CHECK(sky.cloudCells == weather::kCloudMapCells && sky.cloudRains.size() == n * n && sky.rain == 0.f);
    CHECK(sky.cloudRains[(n / 2) * n + col] >= cm.rains[(n / 2) * n + col] && sky.cloudRains[(n / 2) * n + col - 2] > 0.1f);
    CHECK(sky.cloudRains[0] == 0.f && sky.cloudRains[center] == 0.f);
    // 広げた雨雲は雲だけ (2026-12-07): 描いた形の縁 (x = 320) から 100 m 外 (x = 420) の空には薄くなった雨雲が
    // あるが、そこには降らない (降る雨・濡れ・積雪の口は広げない地図を読む)。
    {
        const size_t at420 = (n / 2) * n + col + 5;
        CHECK(sky.cloudRainThicks.size() == n * n && sky.cloudRains[at420] > 0.f && sky.cloudRainThicks[at420] > 0.2f && sky.cloudRainThicks[at420] < 1.f);
        CHECK(sky.cloudRainThicks[(n / 2) * n + col] == 1.f && sky.cloudRainThicks[center] == 0.f);
        weather::WeatherPlace outside[1];
        places[0].item->grid(sc, {420, 0, 0}, 1.f, 1, outside);
        CHECK(outside[0].local == 0.f);
    }
    CHECK(sky.cloudCovers[center] >= 0.1f - 1e-4f && sky.cloudNears[center] > 0.f && sky.cloudNears[center] < sky.cloudNears[(n / 2) * n + col]);
    CHECK(sky.cloudCovers[0] == sky.cover && sky.cloudNears[0] == 0.f);
    // 雲も雨雲も描いていない地図: 地図は空 (今までどおり)。
    SetPaint(map, PaintGrid{}, MapLayer::Clouds);
    map.shapes.clear();
    for (const auto& sys : reg.Contributions<game_production::SystemInfo>(game_production::kSystemPoint)) sys.item->run(ctx);
    places[0].item->clouds(sc, {0, 0, 0}, cm);
    CHECK(ww.placeClouds == -1.f && cm.shares.empty() && cm.rains.empty());
}

// 空に描く雲の地図 (天候の口 clouds): マスは気候の地図の上でそろえる (CloudCornerOf)。カメラがマスをまたがない間と、
// 雲が風で流れる間は同じ中身 (同じ key。場所 firstX だけが流れた分ずれる)。またぐと別の key で、中身は 1 マスずれる。
// 同じ key なら、渡した地図の中身 (雪の割合も) はそのまま (2026-12-09: 空を描くたびに作り直して 5 ms ほどかかった)。
RM_TEST(Climate_CloudMapKeptWhileCloudsDrift) {
    using namespace rm::weather_x_climate;
    constexpr int64_t half = weather::kCloudMapCells / 2;
    CHECK((CloudCornerOf({0, 0, 0}, {0, 0}) == CloudCorner{-half, -half}));
    CHECK((CloudCornerOf({23, 0, -1}, {0, 0}) == CloudCorner{-half, -half - 1}));
    CHECK((CloudCornerOf({30, 0, 0}, {10, 0}) == CloudCorner{-half, -half}));  // (30 - 10 = 20 m: 真ん中のマスのまま)
    CHECK((CloudCornerOf({30, 0, 0}, {0, 0}) == CloudCorner{1 - half, -half}));
    CHECK(CloudCornerOf({NAN, 0, 0}, {NAN, 0}).x == -half && CloudCornerOf({1e30f, 0, 0}, {0, 0}).x > 0);  // (数でない: 0 m、遠すぎる: 止める)
    Scene sc = ClimateScene();
    sc.SetSettingTypes({&reflect::TypeOf<ClimateSettings>(), &reflect::TypeOf<ClimateMap>(), &reflect::TypeOf<weather::Weather>()});
    ClimateMap& map = *sc.Setting<ClimateMap>();
    ClimateShape storm;
    storm.layer = MapLayer::Rain;
    storm.rain = 70;
    storm.soft = 0;
    storm.points = {{-100, -20}, {100, -20}, {100, 20}, {-100, 20}};
    map.shapes.push_back(storm);
    RuntimeRegistry reg;
    RegisterRuntime(reg);
    const auto places = reg.Contributions<weather::WeatherPlaceInfo>(weather::kWeatherPlacePoint);
    CHECK(places.size() == 1 && places[0].item->clouds);
    if (places.size() != 1 || !places[0].item->clouds) return;
    constexpr size_t n = weather::kCloudMapCells;
    weather::PlaceClouds a, b, c;
    places[0].item->clouds(sc, {5, 0, 5}, a);
    CHECK(a.key != 0 && a.rains.size() == n * n && a.driftX == 0.f);
    places[0].item->clouds(sc, {20, 3, 10}, b);  // (同じマスの中)
    CHECK(b.key == a.key && b.firstX == a.firstX && b.firstZ == a.firstZ && b.rains == a.rains);
    // 雲が 7 m 流れた: カメラ 12 m は気候の地図の上で 5 m (同じマス)。中身は同じで、場所が 7 m ずれる。
    sc.Setting<weather::Weather>()->driftX = 7;
    places[0].item->clouds(sc, {12, 0, 5}, b);
    CHECK(b.key == a.key && Near(b.firstX, a.firstX + 7) && b.driftX == 7.f && b.rains == a.rains);
    a.snows.assign(a.rains.size(), 0.5f);
    places[0].item->clouds(sc, {12, 0, 5}, a);  // (同じ key: 中身は書き直さない - 雪の割合も残る)
    CHECK(a.key == b.key && a.snows.size() == a.rains.size() && Near(a.firstX, b.firstX));
    // マスをまたいだ (40 - 7 = 33 m): 別の key、中身は 1 マス (x) ずれる。CloudMapFor で作ったものと同じ。
    places[0].item->clouds(sc, {40, 0, 5}, c);
    CHECK(c.key != 0 && c.key != a.key && c.snows.empty() && Near(c.firstX, b.firstX + weather::kCloudMapCell));
    const size_t row = (n / 2) * n;
    CHECK(c.rains.size() == n * n && c.rains[row + 60] == b.rains[row + 61] && c.rains[row + 60] > 0.5f);
    weather::PlaceClouds direct;
    CloudMapFor(direct, ClimateField(sc), {40, 0, 5}, {7, 0});
    CHECK(direct.key == 0 && direct.rains == c.rains && direct.shares == c.shares && Near(direct.firstX, c.firstX) && direct.driftX == 7.f);
    // 雨雲の所 (気候の地図の上で x = 0 .. 100、ワールドでは流れた 7 m 先) を、ワールドの場所で引ける。
    const size_t at50 = row + static_cast<size_t>(std::lround((57.f - c.firstX) / weather::kCloudMapCell));
    const size_t at120 = row + static_cast<size_t>(std::lround((127.f - c.firstX) / weather::kCloudMapCell));
    CHECK(c.rains[at50] > 0.5f && c.rains[at120] == 0.f);
    // 描いた物が無くなった: 空 (key も 0)。
    map.shapes.clear();
    places[0].item->clouds(sc, {40, 0, 5}, c);
    CHECK(c.key == 0 && c.rains.empty() && c.shares.empty());
}

// 天候の口 cellsStamp: マスの降り方を決める物が変わったときだけ変わる印 (エディターの雪の見本は、印が同じ間は作り直さない)。
RM_TEST(Climate_CellsStampChangesWithInputsOnly) {
    using namespace rm::weather_x_climate;
    Scene sc = ClimateScene();
    sc.SetSettingTypes({&reflect::TypeOf<ClimateSettings>(), &reflect::TypeOf<ClimateMap>(), &reflect::TypeOf<weather::Weather>()});
    RuntimeRegistry reg;
    RegisterRuntime(reg);
    const auto places = reg.Contributions<weather::WeatherPlaceInfo>(weather::kWeatherPlacePoint);
    CHECK(places.size() == 1 && places[0].item->cellsStamp != nullptr);
    if (places.size() != 1 || !places[0].item->cellsStamp) return;
    uint64_t last = places[0].item->cellsStamp(sc, &reg, nullptr);
    CHECK(last != 0);
    const auto stamp = [&] { return places[0].item->cellsStamp(sc, &reg, nullptr); };
    const auto changed = [&] {
        const uint64_t now = stamp();
        const bool yes = now != last && now != 0 && now == stamp();  // (変わり、その後は同じ)
        last = now;
        return yes;
    };
    CHECK(!changed());
    sc.Setting<ClimateSettings>()->temperature -= 3;
    CHECK(changed());
    sc.Create("気候と関係ない物");
    CHECK(!changed());
    const int cold = sc.Create("寒い所");
    Add<space3d::Transform>(sc, cold);
    Add<ClimateZone>(sc, cold);
    CHECK(changed());
    const auto part = [&]<class T>(const T*) { return static_cast<T*>(sc.Find(cold)->FindComponent(reflect::TypeOf<T>().name)->value.Get()); };
    part(static_cast<const space3d::Transform*>(nullptr))->position.x = 12;
    CHECK(changed());
    part(static_cast<const ClimateZone*>(nullptr))->temperature = -20;
    CHECK(changed());
    ClimateMap& map = *sc.Setting<ClimateMap>();
    ClimateShape storm;
    storm.layer = MapLayer::Rain;
    storm.rain = 70;
    storm.points = {{-100, -20}, {100, -20}, {100, 20}, {-100, 20}};
    map.shapes.push_back(storm);
    CHECK(changed());
    map.shapes.back().rain = 40;
    CHECK(changed());
    sc.Setting<weather::Weather>()->driftX = 5;
    CHECK(changed());
}

// 天候 × 気候: 遠くの雨の幕の雪の割合 (雲の地図の snows: 天候の口の cloudSnows)。降る雨粒と雪と同じ決め方 (その場所の
// 気温の SnowShareOf)。気温を聞く高さは地面の高さ (山の上は雪)、地面の無いとき (答える者がいない) はカメラの高さ。
RM_TEST(Climate_CloudSnows) {
    using namespace rm::weather_x_climate;
    Scene sc = ClimateScene();
    ClimateSettings& set = *sc.Setting<ClimateSettings>();
    set.temperature = 5;  // (基準の高さ 0 m で 5 ℃、100 m で 1 ℃ 冷える: 450 m で 0.5 ℃・800 m で -3 ℃)
    set.lapse = 1;
    set.baseHeight = 0;
    const ClimateField field(sc);
    weather::PlaceClouds map;
    map.firstX = 0, map.firstZ = 0;
    map.rains = {0.5f, 0.5f, 0.f, 0.5f};
    const std::vector<float> heights{0, 800, 800, 450};
    CloudSnowsFor(map, 2, 24.f, field, heights, 0.f);
    CHECK(map.snows.size() == 4);
    if (map.snows.size() == 4) {
        CHECK(map.snows[0] == 0.f && map.snows[1] == 1.f && map.snows[2] == 0.f && Near(map.snows[3], SnowShareOf(0.5f)));  // (降らないマスは 0)
    }
    // 高さが無い (数が合わない): `y` の高さ。
    CloudSnowsFor(map, 2, 24.f, field, {}, 800.f);
    CHECK(map.snows.size() == 4 && map.snows[0] == 1.f && map.snows[3] == 1.f && map.snows[2] == 0.f);
    CloudSnowsFor(map, 2, 24.f, field, std::vector<float>{800, 800}, 0.f);
    CHECK(map.snows.size() == 4 && map.snows[1] == 0.f);
    // 地図の数が合わない: 空。
    CloudSnowsFor(map, 3, 24.f, field, heights, 0.f);
    CHECK(map.snows.empty());
    // 寒いエリア (気候エリア: 降る雨粒と同じく、そこだけ雪)。
    const int cold = sc.Create("雪の山");
    Add<space3d::Transform>(sc, cold).position = {24, 0, 0};
    ClimateZone& z = Add<ClimateZone>(sc, cold);
    z.size = {20, 2000, 20};
    z.border = 0;
    z.temperature = -10;
    CloudSnowsFor(map, 2, 24.f, ClimateField(sc), {}, 0.f);
    CHECK(map.snows.size() == 4 && map.snows[0] == 0.f && map.snows[1] == 1.f && map.snows[3] == 0.f);
    // 口: 雲の地図 (カメラのまわり) の降るマスに。地面に答える者がいない: カメラの高さ。雲の地図を書き直すと snows は空に戻る。
    RuntimeRegistry reg;
    RegisterRuntime(reg);
    const auto places = reg.Contributions<weather::WeatherPlaceInfo>(weather::kWeatherPlacePoint);
    CHECK(places.size() == 1 && places[0].item->cloudSnows != nullptr);
    if (places.size() == 1 && places[0].item->cloudSnows) {
        constexpr size_t n = weather::kCloudMapCells;
        weather::PlaceClouds big;
        big.firstX = 1000, big.firstZ = 1000;
        big.rains.assign(n * n, 0.f);
        big.rains[5] = 0.8f;
        places[0].item->cloudSnows(big, sc, nullptr, nullptr, {0, 800, 0});
        CHECK(big.snows.size() == n * n && big.snows[5] == 1.f && big.snows[6] == 0.f);
        places[0].item->cloudSnows(big, sc, nullptr, nullptr, {0, 0, 0});
        CHECK(big.snows.size() == n * n && big.snows[5] == 0.f);
        CloudMapFor(big, ClimateField(sc), {0, 0, 0});
        CHECK(big.snows.empty());
    }
}

// 丸い筆の計算 (核の core/paint/CircleCells: 気候の筆と後の地形の筆が使う)。
RM_TEST(Paint_CircleCells) {
    using rm::paint::Cell;
    // 半径 1.2・マス 1 の真ん中 (0.5, 0.5): 真ん中と上下左右の 5 マス (斜めの真ん中は 1.41 で外)。
    const rm::paint::CircleBox box = rm::paint::CircleBounds(0.5f, 0.5f, 1.2f, 1.f);
    CHECK(box.middle == (Cell{0, 0}) && box.mn == (Cell{-1, -1}) && box.mx == (Cell{1, 1}));
    std::vector<Cell> cells;
    int middles = 0;
    rm::paint::ForCircleCells(0.5f, 0.5f, 1.2f, 1.f, box.mn, box.mx, [&](Cell c, double, bool middle) {
        cells.push_back(c);
        middles += middle ? 1 : 0;
    });
    CHECK((cells == std::vector<Cell>{{0, -1}, {-1, 0}, {0, 0}, {1, 0}, {0, 1}}) && middles == 1);
    // 小さな円: 真ん中のマスだけはいつも
    cells.clear();
    const rm::paint::CircleBox tiny = rm::paint::CircleBounds(-0.1f, 3.9f, 0.01f, 1.f);
    rm::paint::ForCircleCells(-0.1f, 3.9f, 0.01f, 1.f, tiny.mn, tiny.mx, [&](Cell c, double, bool middle) {
        if (middle) cells.push_back(c);
    });
    CHECK((cells == std::vector<Cell>{{-1, 3}}));
    // 数でない半径は 0、遠すぎる座標は止める
    CHECK(rm::paint::CircleBounds(0.f, 0.f, std::nanf(""), 1.f).mn == (Cell{0, 0}));
    CHECK(rm::paint::FloorCell(1e30) == rm::paint::kCellEdge && rm::paint::FloorCell(-1e30) == -rm::paint::kCellEdge);
    // 押す回数: 半径の 3 割ごと (マスの半分より細かくしない)
    CHECK(rm::paint::StampCount(0.f, 0.f, 10.f, 1.f) == 1);
    CHECK(rm::paint::StampCount(6.f, 8.f, 10.f, 1.f) == 4);   // (10 / 3 = 3.33)
    CHECK(rm::paint::StampCount(10.f, 0.f, 0.f, 1.f) == 20);  // (半径 0: マスの半分ごと)
    CHECK(rm::paint::StampCount(1e9f, 0.f, 0.f, 1.f) == 10000);
}
