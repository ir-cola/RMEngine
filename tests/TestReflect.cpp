// リフレクション (core/reflect) のテスト: 設計の完了条件 T1-T3 に加えて、等しさ、差分、コピー、
// 知らない enum の名前、Undo のコマンド。型は TestReflectTypes.h にあり、その表は RMTests のビルド中に
// rmgen が書く。

#include "Test.h"

#include "TestReflectTypes.h"
#include "core/UndoHistory.h"
#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "core/reflect/Object.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <random>

using namespace rm;
using namespace rm::reflect;
using rmtest::Quality;
using rmtest::Settings;
using rmtest::Window;

namespace {

const FieldDesc& FieldNamed(const TypeDesc& t, std::string_view name) {
    for (const auto& f : t.fields) {
        if (name == f.name) return f;
    }
    static FieldDesc none{};
    return none;
}

size_t IndexOf(const TypeDesc& t, std::string_view name) {
    for (size_t i = 0; i < t.fields.size(); ++i) {
        if (name == t.fields[i].name) return i;
    }
    return ~size_t{0};
}

}  // namespace

RM_TEST(Reflect_TableFromHeader) {
    const TypeDesc& t = TypeOf<Settings>();
    CHECK(std::string_view(t.label) == "テスト用の設定");
    CHECK(t.kind == TypeKind::Struct);
    CHECK(t.fields.size() == 13);  // transient の欄は表に入らない
    CHECK(FieldCount<Settings>() == 15);
    const FieldDesc& speed = FieldNamed(t, "speed");
    CHECK(speed.value.type == FieldType::Float);
    CHECK(speed.hasMin && speed.min == 0 && speed.hasMax && speed.max == 10 && speed.hasStep && speed.step == 0.5);
    CHECK(std::string_view(speed.Label()) == "速さ");
    CHECK(std::string_view(FieldNamed(t, "title").tooltip) == "ゲームの名前");
    CHECK(FieldNamed(t, "build").readOnly && !FieldNamed(t, "build").edit);
    CHECK(FieldNamed(t, "window").value.structType == &TypeOf<Window>());
    CHECK(FieldNamed(t, "monitors").array->element.structType == &TypeOf<Window>());
    const EnumDesc* q = FieldNamed(t, "quality").value.enumType;
    CHECK(q && q->items.size() == 3);
    CHECK(std::string_view(q->items[0].label) == "低" && std::string_view(q->items[1].label) == "Medium");
    CHECK(q->items[2].value == 7);
    CHECK(FindEnum(typeid(Quality)) == q);
    // プログラムの反映された型はすべて一覧にある (テストはプラグインの型もビルドする)。
    auto listed = [](const TypeDesc* d) { return std::find(AllTypes().begin(), AllTypes().end(), d) != AllTypes().end(); };
    CHECK(listed(&TypeOf<Settings>()) && listed(&TypeOf<Window>()));
    CHECK(std::find(AllEnums().begin(), AllEnums().end(), q) != AllEnums().end());
}

RM_TEST(Reflect_T1_RoundTrip) {
    // ランダムな 1 万個のオブジェクト: 保存 -> 読み込み -> 保存で同じバイト列になり、オブジェクトは等しい。
    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> unit(0.f, 1.f);
    const TypeDesc& t = TypeOf<Settings>();
    for (int n = 0; n < 10000; ++n) {
        Settings a;
        a.title = "名前 " + std::to_string(rng());
        a.speed = unit(rng) * 10.f;
        a.level = static_cast<int>(rng() % 7) - 3;
        a.vsync = rng() % 2 == 0;
        a.clear = {unit(rng), unit(rng), unit(rng), unit(rng)};
        a.gravity2d = {unit(rng) * 100 - 50, unit(rng) * -20};
        a.gravity = {unit(rng), -unit(rng) * 30, unit(rng) * 1e-6f};
        a.quality = std::array{Quality::Low, Quality::Medium, Quality::High}[rng() % 3];
        a.window.width = 320 + static_cast<int>(rng() % 7000);
        a.window.fullscreen = rng() % 2 == 0;
        for (size_t i = rng() % 5; i > 0; --i) a.scores.push_back(static_cast<int>(rng()));
        for (size_t i = rng() % 3; i > 0; --i) a.monitors.push_back({640 + static_cast<int>(rng() % 100), 480, true});
        for (size_t i = rng() % 3; i > 0; --i) a.history.push_back(Quality::High);
        const std::string text = json::Write(Save(a));
        Settings b;
        Load(b, *json::Parse(text));
        if (!Equals(t, &a, &b) || json::Write(Save(b)) != text) {
            CHECK(false);
            break;
        }
    }
}

RM_TEST(Reflect_T2_UnknownKeysAreKept) {
    Settings a;
    a.speed = 2.5f;
    json::Value v = Save(a);
    v.Set("addedByANewerVersion", "keep me");
    json::Value nested = json::Value::MakeObject();
    nested.Set("x", 1);
    v.Set("pluginData", nested);
    json::Value w = v.Get("window");
    w.Set("refreshRate", 144);
    v.Set("window", w);
    v.Set("quality", "Ultra");  // このバージョンが知らない enum の値

    Settings b;
    Unknowns u;
    Warnings warn;
    Load(b, v, &u, &warn);
    CHECK(b.speed == 2.5f);
    CHECK(b.quality == Quality::Medium);  // 既定値で動く ...
    CHECK(!warn.empty());                 // ... そう知らせる ...
    const json::Value back = Save(b, &u);  // ... そして全部書き戻す
    CHECK(back.Get("addedByANewerVersion").AsString() == "keep me");
    CHECK(back.Get("pluginData").Get("x").AsInt() == 1);
    CHECK(back.Get("window").Get("refreshRate").AsInt() == 144);
    CHECK(back.Get("quality").AsString() == "Ultra");
    CHECK(back.Get("speed").AsDouble() == 2.5);
    // Unknowns が無くても、ファイルは同じように読め、知っているデータだけを書く
    Settings c;
    Load(c, v);
    CHECK(Equals(TypeOf<Settings>(), &b, &c));
    CHECK(Save(c).Find("addedByANewerVersion") == nullptr);
}

RM_TEST(Reflect_T3_ClampIsTheSameOnBothRoads) {
    // speed: Min=0 Max=10, level: Min=-3 Max=3 (int)
    const TypeDesc& t = TypeOf<Settings>();
    const double inf = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    struct Case {
        const char* field;
        double in;
        const char* typed;
    };
    const Case cases[] = {{"speed", -5, "-5"},   {"speed", 15, "15"},   {"speed", nan, "nan"},  {"speed", inf, "inf"},
                          {"speed", -inf, "-inf"}, {"speed", 3.25, "3.25"}, {"level", 2.6, "2.6"}, {"level", -100, "-100"},
                          {"level", inf, "inf"},   {"level", 1e300, "1e300"}};
    for (const Case& c : cases) {
        const FieldDesc& f = FieldNamed(t, c.field);
        // ローダーの道
        Settings loaded;
        json::Value v = Save(loaded);
        v.Set(c.field, c.in);
        Load(loaded, v);
        const double fromFile = std::string_view(c.field) == "speed" ? loaded.speed : loaded.level;
        // インスペクターの道 (打ち込んだ文字で、今の値が既定値)
        const Settings fresh;
        const double current = std::string_view(c.field) == "speed" ? fresh.speed : fresh.level;
        const auto fromInput = NumberFromInput(f, c.typed, current);
        CHECK(fromInput.has_value());
        CHECK(fromInput && static_cast<float>(*fromInput) == static_cast<float>(fromFile));
    }
    // 結果そのもの
    const FieldDesc& speed = FieldNamed(t, "speed");
    CHECK(SanitizeNumber(speed, -5, 5) == 0 && SanitizeNumber(speed, 15, 5) == 10 && SanitizeNumber(speed, nan, 5) == 5);
    CHECK(SanitizeNumber(FieldNamed(t, "level"), 2.6, 1) == 3);
    CHECK(!NumberFromInput(speed, "abc", 5).has_value());
    CHECK(!NumberFromInput(speed, "", 5).has_value());
    CHECK(NumberFromInput(speed, " +4 ", 5) == 4.0);
    // 入れ子の struct の欄は、それぞれの属性で収められる
    Settings s;
    json::Value v = Save(s);
    json::Value w = v.Get("window");
    w.Set("width", 10);
    v.Set("window", w);
    Load(s, v);
    CHECK(s.window.width == 320);
}

// Decimals=1: 小数第 1 位までを残し、残りは切り捨てる (丸めない)。両方の道で。表示もそれに合わせる。
RM_TEST(Reflect_Decimals) {
    const TypeDesc& t = TypeOf<rmtest::Tenths>();
    const FieldDesc& amount = FieldNamed(t, "amount");
    CHECK(amount.decimals == 1 && FieldNamed(t, "place").decimals == 2);
    CHECK(SanitizeNumber(amount, 12.39, 0) == 12.3 && SanitizeNumber(amount, 0.3, 0) == 0.3 && SanitizeNumber(amount, 99.99, 0) == 99.9);
    CHECK(SanitizeNumber(amount, 150, 0) == 100 && SanitizeNumber(amount, -1, 0) == 0);
    CHECK(SanitizeNumber(amount, static_cast<float>(0.3f), 0) == 0.3);  // (0.3 は float では 0.29999...)
    // 大きめの数でも float の誤差で 1 つ下がらない (33.3f は 33.2999992...: 前は 33.2 になった)
    CHECK(SanitizeNumber(amount, static_cast<float>(33.3f), 0) == 33.3 && FormatNumber(amount, 33.3f) == "33.3");
    CHECK(SanitizeNumber(amount, static_cast<float>(99.9f), 0) == 99.9 && FormatNumber(amount, 87.7f) == "87.7");
    CHECK(FormatNumber(amount, 12.39) == "12.3" && FormatNumber(amount, 20) == "20.0" && FormatNumber(amount, 0.3f) == "0.3");
    CHECK(FormatNumber(FieldNamed(t, "place"), -1.239) == "-1.23");
    CHECK(SanitizeNumber(FieldNamed(t, "place"), -1.239, 0) == -1.23);  // (0 に向かって)
    // ローダーの道: 同じ。
    rmtest::Tenths loaded;
    json::Value v = Save(loaded);
    v.Set("amount", 45.67);
    Load(loaded, v);
    CHECK(loaded.amount == 45.6f);
    // それが無い欄: そのまま。
    CHECK(FieldNamed(TypeOf<Settings>(), "speed").decimals == -1 && SanitizeNumber(FieldNamed(TypeOf<Settings>(), "speed"), 3.25, 0) == 3.25);
}

RM_TEST(Reflect_WrongTypesKeepTheValue) {
    Settings s;
    json::Value v = json::Value::MakeObject();
    v.Set("speed", "fast");
    v.Set("gravity", json::Value::MakeArray());
    v.Set("window", 3);
    Warnings w;
    Load(s, v, nullptr, &w);
    CHECK(s.speed == 5.0f);
    CHECK(s.gravity.y == -9.8f);
    CHECK(s.window.width == 1280);
    CHECK(w.size() == 3);
    // 別の種類の新しいバージョンの値 (設計 R1 4-f) は、そのまま残して書き戻す -
    // その欄が設定されるまで (2026-11-19: 前は次の保存で消えていた)。
    Settings k;
    Unknowns u;
    Load(k, v, &u, nullptr);
    json::Value back = Save(k, &u);
    CHECK(back.Get("speed").AsString() == "fast" && back.Get("gravity").IsArray() && back.Get("gravity").Size() == 0 && back.Get("window").AsInt() == 3);
    const TypeDesc& t = TypeOf<Settings>();
    for (size_t i = 0; i < t.fields.size(); ++i) {
        if (std::string_view(t.fields[i].name) != "speed") continue;
        SetFieldCommand set(t, FieldPath{i}, SaveField(t.fields[i], &k, &u), json::Value(7), [&] { return EditTarget{&k, &u}; }, "速さ", false);
        set.Do();
    }
    back = Save(k, &u);
    CHECK(back.Get("speed").AsDouble() == 7 && back.Get("window").AsInt() == 3);  // (選んだもの: 選んだ値。残りはそのまま)
    // 入れ子の中の欄 (window.width) を設定すると、途中の window に残してあった別の種類の値も置き換わる。
    {
        const FieldPath wp{IndexOf(t, "window"), IndexOf(TypeOf<Window>(), "width")};
        const PathTarget wt = Resolve(t, &k, &u, wp);
        SetFieldCommand setWidth(t, wp, SaveField(*wt.field, wt.owner, wt.unknowns), json::Value(800), [&] { return EditTarget{&k, &u}; },
                                 "幅", false);
        setWidth.Do();
        back = Save(k, &u);
        CHECK(back.Get("window").IsObject() && back.Get("window").Get("width").AsInt() == 800);
    }
    // 成分の途中に別の種類の値: 手前の成分も書き換えない (2026-12-04: x と y だけ書き換わっていた)。
    {
        Settings half;
        json::Value ha = json::Value::MakeArray();
        ha.Push(1.0);
        ha.Push(2.0);
        ha.Push("x");
        json::Value hv = json::Value::MakeObject();
        hv.Set("gravity", ha);
        Load(half, hv, nullptr, nullptr);
        CHECK(half.gravity.x == 0 && half.gravity.y == -9.8f && half.gravity.z == 0);
    }
    // float が持てる範囲を超える数: 有限でないものとして扱う (null になり、その後は既定値になる)。
    Settings big;
    json::Value bv = Save(big);
    bv.Set("gravity", json::Value::MakeArray());
    json::Value g = json::Value::MakeArray();
    g.Push(1e39);
    g.Push(2.0);
    g.Push(0.0);
    bv.Set("gravity", g);
    Load(big, bv);
    CHECK(big.gravity.x == -0.f || big.gravity.x == 0.f);
    CHECK(big.gravity.y == 2.f);
    CHECK(SanitizeNumber(FieldNamed(t, "speed"), 1e39, 4) == 4);
    // 配列の要素の未知のキーは、その位置に付いたまま - 数が変わっても他の要素に移らない。
    Settings arr;
    json::Value av = Save(arr);
    json::Value mons = json::Value::MakeArray();
    for (int m = 0; m < 2; ++m) {
        json::Value one = json::Value::MakeObject();
        one.Set("width", 800 + m);
        one.Set("hz", 60 + m);  // (新しいバージョンのキー)
        mons.Push(one);
    }
    av.Set("monitors", mons);
    Unknowns au;
    Load(arr, av, &au, nullptr);
    CHECK(Save(arr, &au).Get("monitors").At(1).Get("hz").AsInt() == 61);
    arr.monitors.erase(arr.monitors.begin());  // (ツールが最初の 1 つを直接取り出す)
    const json::Value after = Save(arr, &au);
    CHECK(after.Get("monitors").Size() == 1 && after.Get("monitors").At(0).Find("hz") == nullptr && after.Get("monitors").At(0).Get("width").AsInt() == 801);
}

RM_TEST(Reflect_EqualsDiffCopy) {
    const TypeDesc& t = TypeOf<Settings>();
    Settings a, b;
    CHECK(Equals(t, &a, &b) && Diff(t, &a, &b) == 0);
    b.timer = 99;  // transient: データではない
    CHECK(Equals(t, &a, &b));
    b.speed = 1;
    b.window.height = 999;
    const uint64_t d = Diff(t, &a, &b);
    CHECK(d == ((uint64_t{1} << IndexOf(t, "speed")) | (uint64_t{1} << IndexOf(t, "window"))));
    b.scores = {1, 2};
    CHECK(Diff(t, &a, &b) & (uint64_t{1} << IndexOf(t, "scores")));
    Settings c;
    t.copy(&c, &b);
    CHECK(Equals(t, &b, &c));
    // 表で construct / destruct する
    alignas(Settings) unsigned char raw[sizeof(Settings)];
    t.construct(raw);
    CHECK(reinterpret_cast<Settings*>(raw)->title == "My Game");
    t.destruct(raw);
}

RM_TEST(Reflect_SetFieldCommandUndo) {
    Settings s;
    Unknowns u;
    json::Value v = Save(s);
    v.Set("quality", "Ultra");
    Load(s, v, &u);
    const TypeDesc& t = TypeOf<Settings>();
    UndoHistory h;
    int modified = 0;
    h.SetOnModified([&] { ++modified; });
    auto resolve = [&] { return EditTarget{&s, &u}; };

    // 入れ子の欄: window.width (適用するとき Min で収める)
    const FieldPath widthPath{IndexOf(t, "window"), IndexOf(TypeOf<Window>(), "width")};
    const PathTarget pt = Resolve(t, &s, &u, widthPath);
    CHECK(pt.field && std::string_view(pt.field->name) == "width");
    CHECK(PathText(t, widthPath) == "window.width");
    h.Push(std::make_unique<SetFieldCommand>(t, widthPath, SaveField(*pt.field, pt.owner, pt.unknowns), json::Value(100), resolve,
                                             "幅"),
           false);
    CHECK(s.window.width == 320);
    CHECK(modified == 1);
    h.Undo();
    CHECK(s.window.width == 1280);
    h.Redo();
    CHECK(s.window.width == 320);

    // 未知の名前を持っていた enum の値を選ぶと、それを置き換える。Undo で名前が戻る
    const FieldPath qp{IndexOf(t, "quality")};
    const PathTarget qt = Resolve(t, &s, &u, qp);
    const json::Value before = SaveField(*qt.field, qt.owner, qt.unknowns);
    CHECK(before.AsString() == "Ultra");
    h.Push(std::make_unique<SetFieldCommand>(t, qp, before, json::Value("High"), resolve, "品質"), false);
    CHECK(s.quality == Quality::High);
    CHECK(Save(s, &u).Get("quality").AsString() == "High");
    h.Undo();
    CHECK(Save(s, &u).Get("quality").AsString() == "Ultra");
    CHECK(s.quality == Quality::Medium);  // (動くのは、読んだときと同じ既定値: 選んだ High のままではない)
}

// ファイルの読めない値 (数の欄に "bright") → インスペクターで 2 にする → Undo: 読んだ直後と同じになる
// = 欄は既定値で、保存は "bright" を書き戻す。開き直したものと同じ (2026-12-07: Undo の後、ファイルは
// "bright" なのに、メモリーの値は 2 のままだった)。配列の要素・enum も。
RM_TEST(Reflect_SetFieldCommand_UndoBackToUnreadValue) {
    const TypeDesc& t = TypeOf<Settings>();
    json::Value file = Save(Settings{});
    file.Set("speed", "bright");
    json::Value scores = json::Value::MakeArray();
    scores.Push(1);
    scores.Push("x");
    scores.Push(3);
    file.Set("scores", scores);
    file.Set("quality", "Ultra");

    Settings s;
    Unknowns u;
    Load(s, file, &u);
    CHECK(s.speed == 5.0f && s.scores == std::vector<int>({1, 0, 3}) && s.quality == Quality::Medium);
    const std::string loaded = json::Write(Save(s, &u));

    UndoHistory h;
    auto resolve = [&] { return EditTarget{&s, &u}; };
    auto edit = [&](const char* name, json::Value after) {
        const FieldPath p{IndexOf(t, name)};
        const PathTarget pt = Resolve(t, &s, &u, p);
        h.Push(std::make_unique<SetFieldCommand>(t, p, SaveField(*pt.field, pt.owner, pt.unknowns), std::move(after), resolve, name), false);
    };
    edit("speed", json::Value(2));
    json::Value seven = json::Value::MakeArray();
    for (int n : {7, 8, 9}) seven.Push(n);
    edit("scores", seven);
    edit("quality", json::Value("High"));
    CHECK(s.speed == 2.0f && s.scores == std::vector<int>({7, 8, 9}) && s.quality == Quality::High);
    const json::Value edited = Save(s, &u);
    CHECK(edited.Get("speed").AsDouble() == 2 && edited.Get("scores").At(1).AsInt() == 8 && edited.Get("quality").AsString() == "High");

    h.Undo();
    h.Undo();
    h.Undo();
    // メモリーの値: 読んだ直後と同じ (既定値で動く)
    CHECK(s.speed == 5.0f);
    CHECK(s.scores == std::vector<int>({1, 0, 3}));
    CHECK(s.quality == Quality::Medium);
    // 保存: 読めなかった値はそのまま
    const json::Value saved = Save(s, &u);
    CHECK(json::Write(saved) == loaded);
    CHECK(saved.Get("speed").AsString() == "bright" && saved.Get("scores").At(1).AsString() == "x");
    // 保存したファイルを開き直したもの = Undo の後のメモリー
    Settings reopened;
    Unknowns ru;
    Load(reopened, *json::Parse(json::Write(saved)), &ru);
    CHECK(Equals(t, &s, &reopened));
    CHECK(json::Write(Save(reopened, &ru)) == json::Write(saved));

    // Redo: また選んだ値
    h.Redo();
    CHECK(s.speed == 2.0f && Save(s, &u).Get("speed").AsDouble() == 2);
}

RM_TEST(Reflect_References) {
    using rmtest::Links;
    const TypeDesc& t = TypeOf<Links>();
    CHECK(FieldNamed(t, "model").value.type == FieldType::AssetRef);
    CHECK(std::string_view(FieldNamed(t, "model").assetKinds) == "model");
    CHECK(FieldNamed(t, "target").value.type == FieldType::EntityRef && FieldNamed(t, "target").assetKinds == nullptr);
    CHECK(FieldNamed(t, "textures").array->element.type == FieldType::AssetRef);
    CHECK(std::string_view(FieldNamed(t, "textures").assetKinds) == "image,model");

    // ID で保存し、同じに読み戻す。
    Links a;
    a.model.guid = "0123456789abcdef0123456789abcdef";
    a.target.id = 42;
    a.textures = {{"00000000000000000000000000000001"}, {}};
    a.followers = {{7}, {9}};
    const json::Value v = Save(a);
    CHECK(v.Get("model").AsString() == a.model.guid);
    CHECK(v.Get("target").AsInt() == 42);
    CHECK(v.Get("textures").Items().size() == 2 && v.Get("textures").At(1).AsString().empty());
    Links b;
    Load(b, *json::Parse(json::Write(v)));
    CHECK(Equals(t, &a, &b));
    CHECK(json::Write(Save(b)) == json::Write(v));
    const Links none;
    CHECK(Diff(t, &a, &none) == 0b1111);

    // このバージョンが知らない ID はそのまま残す (変えずに書き戻す)。null = 無し。
    // 型が違うものは、値を残して警告する。
    json::Value odd = v;
    odd.Set("model", "made-by-a-newer-version");
    odd.Set("target", nullptr);
    Links c = a;
    Load(c, odd);
    CHECK(c.model.guid == "made-by-a-newer-version" && c.target.Empty());
    CHECK(Save(c).Get("model").AsString() == "made-by-a-newer-version");
    json::Value wrong = v;
    wrong.Set("model", 5);
    wrong.Set("target", -1);
    Links d = a;
    Warnings warn;
    Load(d, wrong, nullptr, &warn);
    CHECK(d.model == a.model && d.target == a.target && warn.size() == 2);

    // 他の欄と同じに、1 つの Undo コマンドで変える。
    UndoHistory h;
    Links s;
    auto resolve = [&] { return EditTarget{&s, nullptr}; };
    const FieldPath mp{IndexOf(t, "model")};
    h.Push(std::make_unique<SetFieldCommand>(t, mp, json::Value(""), json::Value(a.model.guid), resolve, "モデル"), false);
    CHECK(s.model == a.model);
    h.Undo();
    CHECK(s.model.Empty());
    const FieldPath tp{IndexOf(t, "target")};
    h.Push(std::make_unique<SetFieldCommand>(t, tp, json::Value(uint64_t{0}), json::Value(uint64_t{3}), resolve, "相手"), false);
    CHECK(s.target.id == 3);
    h.Undo();
    CHECK(s.target.Empty());
}

RM_TEST(Reflect_SetFieldCommand_TypingIsOneEntry) {
    Settings s;
    Unknowns u;
    const TypeDesc& t = TypeOf<Settings>();
    UndoHistory h;
    auto resolve = [&] { return EditTarget{&s, &u}; };
    const FieldPath wp{IndexOf(t, "window"), IndexOf(TypeOf<Window>(), "width")};
    const FieldPath hp{IndexOf(t, "window"), IndexOf(TypeOf<Window>(), "height")};
    const int startW = s.window.width;
    // 幅の欄に "6", "64", "640" と打つ: 記録は 1 つ。1 回で Undo される。
    for (int v : {600, 640, 1640}) {
        const PathTarget pt = Resolve(t, &s, &u, wp);
        h.Push(std::make_unique<SetFieldCommand>(t, wp, SaveField(*pt.field, pt.owner, pt.unknowns), json::Value(v), resolve, "幅", 42),
               false);
    }
    CHECK(s.window.width == 1640 && h.UndoCount() == 1);
    // 同じキーの別の欄は加わらない。キーが無ければ加わらない。
    h.Push(std::make_unique<SetFieldCommand>(t, hp, json::Value(s.window.height), json::Value(500), resolve, "高さ", 42), false);
    h.Push(std::make_unique<SetFieldCommand>(t, hp, json::Value(500), json::Value(510), resolve, "高さ"), false);
    CHECK(h.UndoCount() == 3);
    h.Undo();
    h.Undo();
    h.Undo();
    CHECK(s.window.width == startW);
}

RM_TEST(Reflect_SetFieldCommand_OnlyTheSameObjectJoins) {
    const TypeDesc& t = TypeOf<Settings>();
    const FieldPath wp{IndexOf(t, "window"), IndexOf(TypeOf<Window>(), "width")};
    Settings a, b, c;
    Unknowns ua, ub, uc;
    auto at = [&](Settings& s, Unknowns& u) { return [&s, &u] { return EditTarget{&s, &u}; }; };
    auto set = [&](Settings& s, Unknowns& u, int from, int to, uint64_t key) {
        return std::make_unique<SetFieldCommand>(t, wp, json::Value(from), json::Value(to), at(s, u), "幅", key);
    };
    UndoHistory h;
    // 同じキーと欄で別のオブジェクト (2 つのインスペクター、使い回したキー): 記録は 2 つ。
    h.Push(set(a, ua, a.window.width, 700, 9), false);
    h.Push(set(b, ub, b.window.width, 800, 9), false);
    CHECK(h.UndoCount() == 2 && a.window.width == 700 && b.window.width == 800);

    // グループは全部か、なにもか: 2 つ目のグループの最後の対象は別のオブジェクトなので、
    // 最初のグループは何も変えてはいけない (Redo は、2 つ目のグループの 720 ではなく 710 になるはず)。
    h.Clear();
    auto g1 = std::make_unique<CommandGroup>("幅", 5);
    g1->Add(set(a, ua, 700, 710, 11));
    g1->Add(set(b, ub, 800, 810, 11));
    h.Push(std::move(g1), false);
    auto g2 = std::make_unique<CommandGroup>("幅", 5);
    g2->Add(set(a, ua, 710, 720, 11));
    g2->Add(set(c, uc, c.window.width, 820, 11));
    h.Push(std::move(g2), false);
    CHECK(h.UndoCount() == 2 && a.window.width == 720 && c.window.width == 820);
    CHECK(h.Undo() && h.Undo());
    CHECK(a.window.width == 700 && b.window.width == 800);
    CHECK(h.Redo());
    CHECK(a.window.width == 710 && b.window.width == 810);
    // 同じ対象が同じ順なら、やはり加わる (複数のものの欄に打ち込む)。
    auto g3 = std::make_unique<CommandGroup>("幅", 6);
    g3->Add(set(a, ua, 710, 711, 12));
    g3->Add(set(b, ub, 810, 811, 12));
    h.Push(std::move(g3), false);
    auto g4 = std::make_unique<CommandGroup>("幅", 6);
    g4->Add(set(a, ua, 711, 712, 12));
    g4->Add(set(b, ub, 811, 812, 12));
    h.Push(std::move(g4), false);
    CHECK(h.UndoCount() == 2);
}

RM_TEST(Reflect_Object_OwnsAValueOfAnyType) {
    const TypeDesc& t = TypeOf<Settings>();
    Object a(t);
    CHECK(!a.Empty() && a.Type() == &t);
    auto* s = static_cast<Settings*>(a.Get());
    CHECK(s->title == "My Game" && s->speed == 5.0f);  // メンバーの既定値
    s->title = "changed";
    s->scores = {1, 2, 3};
    Object b = a;  // ディープコピー
    static_cast<Settings*>(b.Get())->scores.push_back(4);
    CHECK(s->scores.size() == 3);
    CHECK(static_cast<Settings*>(b.Get())->title == "changed");
    Object c = std::move(b);
    CHECK(b.Empty() && c.Type() == &t);
    c = a;
    CHECK(static_cast<Settings*>(c.Get())->scores.size() == 3);
    c = Object();
    CHECK(c.Empty());
    CHECK(FindTypeNamed(AllTypes(), t.name) == &t);
    CHECK(FindTypeNamed(AllTypes(), "rmtest::Nothing") == nullptr);
}

RM_TEST(Reflect_ShowIf_EveryTable) {
    // 反映された型の ShowIf はすべて、その struct の欄と、その enum が持つ項目を指す (rmgen は
    // 欄の名前しか調べない)。
    for (const TypeDesc* t : AllTypes()) {
        for (const FieldDesc& f : t->fields) {
            const std::string problem = ShowIfProblem(*t, f);
            if (!problem.empty()) CHECK(!"ShowIf names something that is not there");
        }
    }
}
