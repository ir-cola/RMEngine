// アセットのプレビューの文字の計算 (src/editor/assets/AssetViewText) のテスト: 文字の符号の見分け・折り返し・
// エンジンのファイルの中身の一覧。

#include "Test.h"

#include "TestReflectTypes.h"
#include "editor/assets/AssetViewText.h"
#include "rm_engine/game_production/editor/EntityOutline.h"

using namespace rm;
using namespace rm::editor;

RM_TEST(AssetView_DecodesText) {
    const std::wstring want = L"あa\r\nい";
    CHECK(DecodeTextFile("\xE3\x81\x82" "a\r\n\xE3\x81\x84") == want);
    CHECK(DecodeTextFile("\xEF\xBB\xBF\xE3\x81\x82" "a\r\n\xE3\x81\x84") == want);
    CHECK(DecodeTextFile(std::string_view("\xFF\xFE\x42\x30\x61\x00\x0D\x00\x0A\x00\x44\x30", 12)) == want);
    CHECK(DecodeTextFile(std::string_view("\xFE\xFF\x30\x42\x00\x61\x00\x0D\x00\x0A\x30\x44", 12)) == want);
    CHECK(DecodeTextFile("\x82\xA0" "a\r\n\x82\xA2") == want);  // Shift-JIS
    CHECK(DecodeTextFile("").empty());
    CHECK(!LooksBinary("#include <a>\n\tint x;\r\n"));
    CHECK(!LooksBinary(std::string_view("\xFF\xFE\x61\x00", 4)));
    CHECK(!LooksBinary(""));
    CHECK(LooksBinary(std::string_view("PK\x03\x04\x00\x00", 6)));
}

RM_TEST(AssetView_WrapsLines) {
    const auto texts = [](std::wstring_view text, int cells) {
        std::vector<std::wstring> out;
        for (const TextLine& l : WrapText(text, cells)) out.emplace_back(text.substr(l.start, l.length));
        return out;
    };
    using V = std::vector<std::wstring>;
    CHECK((texts(L"a\r\nb\nc\rd", 10) == V{L"a", L"b", L"c", L"d"}));
    CHECK((texts(L"", 10) == V{L""}));
    CHECK((texts(L"a\n", 10) == V{L"a", L""}));
    CHECK((texts(L"0123456789", 8) == V{L"01234567", L"89"}));
    CHECK((texts(L"あいうえお", 8) == V{L"あいうえ", L"お"}));        // 全角は 2 マス
    CHECK((texts(L"hello world", 8) == V{L"hello ", L"world"}));      // 単語の途中では切らない
    CHECK((texts(L"\t\t\tx", 8) == V{L"\t\t", L"\tx"}));
    const auto lines = WrapText(L"0123456789\nb", 8);
    CHECK(lines.size() == 3 && lines[0].number == 1 && lines[1].number == 0 && lines[2].number == 2);
    // 全部の文字がちょうど 1 回ずつ出る。
    const std::wstring text = L"int  main() { return あいう + 0x1234567890abcdef; }  // end of it";
    for (int cells = 1; cells < 40; ++cells) {
        std::wstring joined;
        for (const auto& t : texts(text, cells)) joined += t;
        CHECK(joined == text);
    }
}

RM_TEST(AssetView_OutlineOfJson) {
    const auto v = json::Parse(R"({"name":"Cave","at":[1,2.5,3],"on":true,"list":[{"name":"Bat","hp":3},{"hp":4}],"empty":[],"none":null,
        "ref":"0123456789abcdef0123456789abcdef"})");
    CHECK(v.has_value());
    if (!v) return;
    OutlineOptions o;
    o.nameOf = [](std::string_view) { return std::wstring(L"こうもり"); };
    bool cut = true;
    const auto rows = OutlineOf(*v, o, &cut);
    CHECK(!cut && rows.size() == 12);
    if (rows.size() != 12) return;
    CHECK(rows[0].name == L"name" && rows[0].value == L"Cave" && !rows[0].heading && rows[0].depth == 0);
    CHECK(rows[1].value == L"1, 2.5, 3" && !rows[1].heading);
    CHECK(rows[2].value == L"はい");
    CHECK(rows[3].heading && rows[3].value == L"2 個");
    CHECK(rows[4].name == L"1  Bat" && rows[4].depth == 1 && rows[4].heading);
    CHECK(rows[6].name == L"hp" && rows[6].value == L"3" && rows[6].depth == 2);
    CHECK(rows[7].name == L"2");
    CHECK(rows[9].value == L"0 個" && !rows[9].heading);
    CHECK(rows[10].value == L"なし");
    CHECK(rows[11].value == L"こうもり");
    o.most = 5;
    CHECK(OutlineOf(*v, o, &cut).size() == 5 && cut);
    CHECK(OutlineOf(json::Value(int64_t{5}), {}, &cut).size() == 1);
    // 型の表があれば、インスペクターと同じ名前と選択肢。知らないキーはそのまま。
    const auto typed = json::Parse(R"({"title":"Cave","quality":"High","window":{"width":3},"later":1})");
    CHECK(typed.has_value());
    if (!typed) return;
    OutlineOptions t;
    t.type = &reflect::TypeOf<rmtest::Settings>();
    const auto named = OutlineOf(*typed, t);
    CHECK(named.size() == 5);
    if (named.size() != 5) return;
    CHECK(named[0].name == L"名前" && named[1].value == L"高" && named[2].heading && named[3].depth == 1 && named[4].name == L"later");
}

// シーンと Prefab: 階層のとおりに並ぶ。壊れたつながり (無い親・自分が親・同じ番号) でも、1 回ずつ出て終わる。
RM_TEST(AssetView_EntityOutline) {
    const auto doc = json::Parse(R"({"entities":[
        {"id":3,"parent":1,"name":"Sword","components":[{"type":"rm::x::Mesh"}]},
        {"id":1,"parent":0,"name":"Hero","components":[{"type":"rm::x::Transform"},{"type":"Player"}]},
        {"id":2,"parent":1,"name":"Shield"},
        {"id":4,"parent":99,"name":"Lost"},
        {"id":5,"parent":5,"name":"Own"},
        {"id":6,"prefab":{"source":1,"asset":"abc"}},
        {"id":7,"parent":3,"name":"Gem"}]})");
    CHECK(doc.has_value());
    if (!doc) return;
    const auto label = [](std::string_view type) { return type == "rm::x::Transform" ? std::wstring(L"位置") : std::wstring(type.begin(), type.end()); };
    const auto asset = [](std::string_view) { return std::wstring(L"Bat"); };
    const auto rows = game_production::EntityOutline(*doc, label, asset);
    CHECK(rows.size() == 7);
    if (rows.size() != 7) return;
    CHECK(rows[0].name == L"Hero" && rows[0].depth == 0 && rows[0].heading && rows[0].value == L"位置 · Player");
    CHECK(rows[1].name == L"Sword" && rows[1].depth == 1 && rows[1].heading);
    CHECK(rows[2].name == L"Gem" && rows[2].depth == 2 && !rows[2].heading);
    CHECK(rows[3].name == L"Shield" && rows[3].depth == 1 && rows[3].value.empty());
    CHECK(rows[4].name == L"Lost" && rows[4].depth == 0 && rows[5].name == L"Own" && rows[6].name == L"Bat");
    CHECK(game_production::EntityOutline(*doc, label, asset, 3).size() == 4);  // (4 行目は「ここまで」)
    const auto twice = json::Parse(R"({"entities":[{"id":1,"name":"a"},{"id":1,"name":"b","parent":0},{"id":2,"parent":1,"name":"c"}]})");
    CHECK(twice && game_production::EntityOutline(*twice, label, asset).size() == 3);
    CHECK(game_production::EntityOutline(json::Value::MakeObject(), label, asset).empty());
}
