// データのアセットのテスト (game_production/runtime/DataAssets、Scripts の MakeDataTypes / ScriptModule::DataTypes。
// docs/NEXT_DESIGN.md 19-4): DLL の RM_STRUCT から型を作る・ファイルの読み書き (知らないキーを残す)・遊ぶ間の読み取り
// (Get / All / Find / NameOf・型が違う・型が無い)・スクリプトの表・DLL を外す前に消える。

#include "Test.h"

#include "rm_engine/game_production/runtime/DataAssets.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <new>

using namespace rm;
using namespace rm::game_production;

namespace {

// スクリプトの RM_STRUCT のつもり (rmgen が書く形を手で)。
struct Item {
    int price = 10;
    float weight = 1.5f;
};
struct Shot {
    int damage = 2;  // (1 にしない: 作る関数が `*p = 1` だけになり、TestDebugging の WriteNull とリンカーが同じ関数にまとめてしまう)
};
template <class T>
void Construct(void* p) { new (p) T(); }
template <class T>
void Destruct(void* p) { static_cast<T*>(p)->~T(); }
template <class T>
void Copy(void* d, const void* s) { *static_cast<T*>(d) = *static_cast<const T*>(s); }

const RmFieldDesc kItemFields[] = {
    {"price", RmField_Int, RmFieldFlag_Edit, [](void* o) -> void* { return &static_cast<Item*>(o)->price; }, "値段", nullptr, 0, 0, 0, 1},
    {"weight", RmField_Float, RmFieldFlag_Edit, [](void* o) -> void* { return &static_cast<Item*>(o)->weight; }, nullptr, nullptr, 0, 0, 0, 2},
};
const RmFieldDesc kShotFields[] = {
    {"damage", RmField_Int, RmFieldFlag_Edit, [](void* o) -> void* { return &static_cast<Shot*>(o)->damage; }, nullptr, nullptr, 0, 0, 0, 1},
};
const RmStructDesc kItem{"game::Item", "道具", sizeof(Item), alignof(Item), kItemFields, 2, &Construct<Item>, &Destruct<Item>, &Copy<Item>};
const RmStructDesc kShot{"Shot", nullptr, sizeof(Shot), alignof(Shot), kShotFields, 1, &Construct<Shot>, &Destruct<Shot>, &Copy<Shot>};
const RmStructDesc kBroken{"Broken", nullptr, 4, 64, nullptr, 0, &Construct<Shot>, &Destruct<Shot>, &Copy<Shot>};  // (アラインメントが厳しすぎる)

uint64_t StringGet(const void*, char* buf, uint64_t cap) {
    if (buf && cap) buf[0] = '\0';
    return 0;
}
void StringSet(void*, const char*, uint64_t) {}
const RmModule kModule{RM_ABI_VERSION, 0, 0, nullptr, &StringGet, &StringSet};

void WithData(ScriptModule& m) {
    m.Adopt(kModule);
    const RmStructDesc* structs[] = {&kItem, &kShot, &kBroken};
    m.AdoptData(structs);
}

}  // namespace

RM_TEST(DataAssets_TypesFromModule) {
    ScriptModule m;
    m.Adopt(kModule);
    const RmStructDesc* structs[] = {&kItem, &kShot, &kBroken};
    m.AdoptData(structs);
    CHECK(m.DataTypes().size() == 2);
    CHECK(m.DataTypes()[0].name == "game::Item" && m.DataTypes()[0].label == "道具");
    CHECK(m.DataTypes()[1].label == "Shot");  // (Label が無い: 名前)
    CHECK(m.DataProblems().size() == 1 && m.DataProblems()[0].find("Broken") != std::string::npos);
    const reflect::TypeDesc* item = m.FindDataType("game::Item");
    CHECK(item && item->fields.size() == 2 && !m.FindDataType("Item"));
    // 既定値のファイル: その型の値。
    const std::string fresh = FreshDataAsset(m.DataTypes()[0]);
    const std::optional<DataDoc> d = ParseDataAsset(fresh);
    CHECK(d && d->type == "game::Item" && d->data.Get("price").AsInt() == 10);
    m.Unload();  // (DLL を外す: 型も消える)
    CHECK(m.DataTypes().empty() && !m.FindDataType("game::Item"));
}

RM_TEST(DataAssets_ReadWriteKeepsUnknown) {
    std::string why;
    CHECK(!ParseDataAsset("{", &why) && !why.empty());
    CHECK(!ParseDataAsset(R"({"kind":"rm_engine.scene_data","type":"X"})"));  // (タイルマップの区画: 同じ拡張子でも違う)
    CHECK(!ParseDataAsset(R"({"kind":"rm_engine.data"})"));                   // (型が無い)
    const std::string text = R"({"kind":"rm_engine.data","format":1,"type":"Shot","note":"自分で書いた","data":{"damage":3,"old":true}})";
    const std::optional<DataDoc> d = ParseDataAsset(text);
    CHECK(d && d->type == "Shot" && d->data.Get("damage").AsInt() == 3);
    const auto whole = json::Parse(text);
    json::Value data = d->data;
    data.Set("damage", json::Value(7));
    const std::string out = WriteDataAsset("Shot", data, &*whole);
    const auto back = json::Parse(out);
    CHECK(back && back->Get("note").AsString() == "自分で書いた" && back->Get("data").Get("damage").AsInt() == 7);
    CHECK(back->Get("data").Get("old").AsBool());
    CHECK(DataAssetName("Assets/Data/Sword.rmdata") == "Sword" && DataAssetName("a\\B.RMDATA") == "B");
    CHECK(DataAssetName("Assets/Data/Sword.rmscene").empty() && DataAssetName(".rmdata").empty());
}

RM_TEST(DataAssets_CacheGetAllFind) {
    ScriptModule m;
    WithData(m);
    std::map<std::string, std::string> files{
        {"a1", R"({"kind":"rm_engine.data","type":"game::Item","data":{"price":120}})"},
        {"a2", R"({"kind":"rm_engine.data","type":"game::Item","data":{"price":5,"weight":0.25}})"},
        {"a3", R"({"kind":"rm_engine.data","type":"Shot","data":{"damage":9}})"},
        {"a4", R"({"kind":"rm_engine.data","type":"Gone","data":{}})"},
    };
    int reads = 0;
    std::vector<std::string> logs;
    DataCache c({{"a1", "Sword"}, {"a2", "Apple"}, {"a3", "Laser"}, {"a4", "Old"}},
                [&](const AssetRef& r) -> std::optional<std::string> {
                    ++reads;
                    const auto it = files.find(r.guid);
                    return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
                },
                [&](std::string_view n) { return m.FindDataType(n); }, [&](int, std::string_view t) { logs.emplace_back(t); });
    const auto* sword = static_cast<const Item*>(c.Get("a1", "game::Item"));
    CHECK(sword && sword->price == 120 && sword->weight == 1.5f);  // (ファイルに無い欄: 既定値)
    CHECK(c.Get("a1", "game::Item") == sword && reads == 1);      // (1 回だけ読む)
    CHECK(!c.Get("a1", "Shot") && !logs.empty());                 // (型が違う: null と知らせる)
    const std::vector<const void*>& items = c.All("game::Item");
    CHECK(items.size() == 2 && static_cast<const Item*>(items[0])->price == 5 && items[1] == sword);  // (名前の順: Apple, Sword)
    CHECK(c.All("Shot").size() == 1 && static_cast<const Shot*>(c.All("Shot")[0])->damage == 9);
    CHECK(c.Find("game::Item", "Apple") == items[0] && !c.Find("Shot", "Apple") && !c.Find("game::Item", "None"));
    CHECK(c.NameOf(sword) && *c.NameOf(sword) == "Sword" && !c.NameOf(&files));
    // (型がスクリプトに無い: All が読んだ時に 1 回だけ知らせた。もう一度読んでも増えない)
    CHECK(std::count_if(logs.begin(), logs.end(), [](const std::string& t) { return t.find("Gone") != std::string::npos; }) == 1);
    const size_t told = logs.size();
    CHECK(!c.Get("a4", "Gone") && logs.size() == told);
    CHECK(!c.Get("zz", "Shot"));                              // (プロジェクトに無い)
}

RM_TEST(DataAssets_ScriptApiAndEnd) {
    ScriptModule m;
    WithData(m);
    ScriptWorld world;
    world.asset = [](const AssetRef& r) -> std::optional<std::string> {
        if (r.guid == "b1") return std::string(R"({"kind":"rm_engine.data","type":"Shot","data":{"damage":4}})");
        return std::nullopt;
    };
    world.dataType = [&](std::string_view n) { return m.FindDataType(n); };
    const RmDataApi* api = static_cast<const RmDataApi*>(ScriptDataPart().table);
    CHECK(std::strcmp(ScriptDataPart().name, RM_PART_DATA) == 0);
    CHECK(!api->get(&world, "b1", "Shot"));  // (一覧が無い: 読めない)
    world.dataAssets = [] { return std::vector<DataAssetEntry>{{"b1", "Big"}}; };
    const auto* big = static_cast<const Shot*>(api->get(&world, "b1", "Shot"));
    CHECK(big && big->damage == 4 && world.dataCache);
    CHECK(api->count(&world, "Shot") == 1 && api->at(&world, "Shot", 0) == big && !api->at(&world, "Shot", 1));
    CHECK(api->find(&world, "Shot", "Big") == big);
    char name[2] = {};
    CHECK(api->name(&world, big, name, sizeof(name)) == 3 && std::strcmp(name, "B") == 0);  // (入る分だけ・長さは全体)
    world.AllScriptsEnded();  // (DLL を外す前: 値も消える)
    CHECK(!world.dataCache);
}
