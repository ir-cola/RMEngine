// ゲームの言語 (plugins/rm_engine/game_ui の文字の表) のテスト: 表の読み書き、言語の選び方、
// 無い言語の文の代わり、{0} と {名前} の埋め方、遊ぶ人が選んだ言語の保存、スクリプトの API。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "core/reflect/Data.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_ui/runtime/Id.h"
#include "rm_engine/game_ui/runtime/Language.h"
#include "rm_engine/game_ui/runtime/ScriptLang.h"
#include "rm_engine/game_ui/runtime/ScriptUi.h"
#include "rm_engine/game_ui/runtime/TextTable.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_ui/runtime/UiService.h"
#include "rm_engine/game_ui/runtime/sdk/RMLangAbi.h"
#include "rm_engine/game_ui/runtime/sdk/RMUIAbi.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_ui;
using game_production::Scene;

namespace {

TextRow Row(std::string key, std::vector<TextInLanguage> texts) {
    TextRow r;
    r.key = std::move(key);
    r.texts = std::move(texts);
    return r;
}

TextTable Sample() {
    TextTable t;
    t.rows.push_back(Row("title.start", {{"ja", "はじめる"}, {"en", "Start"}}));
    t.rows.push_back(Row("score", {{"ja", "スコア {0} / {1}"}, {"en", "Score {0} of {1}"}}));
    t.rows.push_back(Row("only.ja", {{"ja", "日本語だけ"}}));
    t.rows.push_back(Row("hello", {{"ja", "こんにちは {player}"}}));
    return t;
}

}  // namespace

RM_TEST(GameLanguage_Table_SaveAndLoad) {
    TextTable t = Sample();
    t.rows[0].note = "タイトル画面のボタン";
    const std::string bytes = WriteTextTable(t);
    std::string error;
    const auto back = ReadTextTable(bytes, &error);
    CHECK(back && error.empty() && WriteTextTable(*back) == bytes && back->rows[0].note == "タイトル画面のボタン");
    // 知らないキーは捨てずに書き戻す (憲法 6)。
    const std::string withExtra = R"({"kind":"rm_engine.text_table","format":1,"rows":[{"key":"a","texts":[{"lang":"ja","text":"あ","tone":"soft"}]}],"author":"me"})";
    reflect::Unknowns unknowns;
    const auto read = ReadTextTable(withExtra, &error, &unknowns);
    CHECK(read && read->rows.size() == 1 && read->rows[0].texts[0].text == "あ");
    const std::string written = read ? WriteTextTable(*read, &unknowns) : std::string();
    CHECK(written.find("\"author\"") != std::string::npos && written.find("\"tone\"") != std::string::npos);
    // 違う種類・壊れたもの: 読まない。
    CHECK(!ReadTextTable(R"({"kind":"rm_engine.mixer","rows":[]})", &error) && !error.empty());
    CHECK(!ReadTextTable("{ not json", &error));
}

RM_TEST(GameLanguage_Pick_SavedStartOsFirst) {
    const std::vector<std::string> list{"ja", "en", "zh-Hans"};
    CHECK(SameLanguage("EN", "en") && SameLanguage("zh_hans", "zh-Hans") && !SameLanguage("en", "en-US"));
    CHECK(BaseLanguage("en-US") == "en" && BaseLanguage("ja") == "ja");
    CHECK(PickLanguage(list, "en", "ja", "ja-JP") == "en");          // 前に選んだもの
    CHECK(PickLanguage(list, "fr", "zh-hans", "ja-JP") == "zh-Hans");  // 選んだものが一覧に無い → 設定の「最初の言語」 (一覧の書き方で)
    CHECK(PickLanguage(list, "", "", "en-GB") == "en");               // OS の言語 (地域を外して)
    CHECK(PickLanguage(list, "", "", "de-DE") == "ja");               // どれも無い: 一覧の最初
    CHECK(PickLanguage({}, "", "", "en-US") == "en");  // 一覧が空: OS の言語のまま
}

RM_TEST(GameLanguage_Book_FallbackAndFirstTableWins) {
    TextBook book;
    book.SetFallback({"ja", "en"});
    book.Add(Sample());
    TextTable later;
    later.rows.push_back(Row("title.start", {{"ja", "上書きされない"}}));
    later.rows.push_back(Row("extra", {{"en", "Extra"}}));
    book.Add(later);
    CHECK(book.Size() == 5 && book.Has("extra") && !book.Has("nothing"));
    const std::string* s = book.Find("title.start", "en");
    CHECK(s && *s == "Start");
    s = book.Find("title.start", "ja");
    CHECK(s && *s == "はじめる");  // 先の表が勝つ
    s = book.Find("title.start", "en-US");
    CHECK(s && *s == "Start");  // 地域つき → もとの言語
    s = book.Find("only.ja", "en");
    CHECK(s && *s == "日本語だけ");  // その言語の文が無い: 一覧の順で代わり
    s = book.Find("extra", "ja");
    CHECK(s && *s == "Extra");
    CHECK(book.Find("nothing", "ja") == nullptr);
    // 空の文は「未訳」: 代わりを探す。
    std::vector<TextInLanguage> texts{{"ja", "あ"}, {"en", ""}};
    const std::vector<std::string> order{"ja"};
    s = PickText(texts, "en", order);
    CHECK(s && *s == "あ");
    SetTextFor(texts, "en", "A");
    SetTextFor(texts, "fr", "Ah");
    CHECK(TextFor(texts, "en") && *TextFor(texts, "en") == "A" && texts.size() == 3);
}

RM_TEST(GameLanguage_Format_NumbersAndNames) {
    const std::vector<std::string> args{"10", "20"};
    CHECK(FormatText("スコア {0} / {1}", args) == "スコア 10 / 20");
    CHECK(FormatText("{1}{0}{1}", args) == "201020");
    CHECK(FormatText("{{0}} は {0}", args) == "{0} は 10");  // {{ }} は括弧そのもの
    CHECK(FormatText("{5} と {x}", args) == "{5} と {x}");    // 無い番号・番号でない: そのまま
    const auto names = [](std::string_view n) -> std::optional<std::string> {
        if (n == "player") return std::string("アリス");
        return std::nullopt;
    };
    CHECK(FillNames("こんにちは {player}", names) == "こんにちは アリス");
    CHECK(FillNames("{nobody} {{player}}", names) == "{nobody} {player}");
}

RM_TEST(GameLanguage_UiText_KeyChoosesTheText) {
    TextBook book;
    book.SetFallback({"ja", "en"});
    book.Add(Sample());
    UiText t;
    t.text = "Start (仮)";
    CHECK(ShownText(t, &book, "en") == "Start (仮)");  // キーが無い: 「文字」
    t.key = "title.start";
    CHECK(ShownText(t, &book, "en") == "Start" && ShownText(t, &book, "ja") == "はじめる");
    CHECK(ShownText(t, nullptr, "en") == "Start (仮)");  // 表が無い
    t.key = "missing";
    CHECK(ShownText(t, &book, "en") == "Start (仮)");
    UiInputField f;
    f.placeholder = "名前";
    f.placeholderKey = "title.start";
    CHECK(ShownPlaceholder(f, &book, "en") == "Start");
}

RM_TEST(GameLanguage_Start_SetAndSave) {
    std::map<std::string, std::string> files;
    files["t1"] = WriteTextTable(Sample());
    files["broken"] = "{";
    const AssetBytes asset = [&](const AssetRef& r) -> std::optional<std::string> {
        const auto it = files.find(r.guid);
        return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
    };
    game_production::LanguageSettings settings;
    settings.list = {"ja", "en"};
    AssetRef broken, t1;
    broken.guid = "broken";
    t1.guid = "t1";
    settings.tables = {broken, t1};
    std::vector<std::string> told;
    GameLanguage lang;
    lang.Start(settings, asset, "", "en-US", [&](int, std::string_view t) { told.emplace_back(t); });
    CHECK(lang.Started() && lang.Current() == "en" && told.size() == 1);  // 読めない表は知らせる
    CHECK(lang.Find("title.start") && *lang.Find("title.start") == "Start");
    CHECK(lang.Set("JA") && lang.Current() == "ja");  // 一覧の書き方にする
    CHECK(!lang.Set("fr") && lang.Current() == "ja");
    // 最初の言語が決めてある: OS より先。
    settings.start = "ja";
    GameLanguage second;
    second.Start(settings, asset, "", "en-US");
    CHECK(second.Current() == "ja");
    // 表の印: 中身が変わると変わる。
    const size_t before = TextBookStamp(settings, asset);
    CHECK(before == TextBookStamp(settings, asset));
    files["t1"] = WriteTextTable(TextTable{});
    CHECK(before != TextBookStamp(settings, asset));

    // 遊ぶ人が選んだ言語: セーブの所の language.json。
    CHECK(LanguageFromJson(LanguageSaveToJson("en")) == "en");
    const std::filesystem::path folder = rmtest::TempPath(L"rm_language_save");
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
    CHECK(ReadSavedLanguage(folder).empty());
    std::string why;
    CHECK(WriteSavedLanguage(folder, "en", &why) && why.empty());
    CHECK(ReadSavedLanguage(folder) == "en");
    CHECK(WriteSavedLanguage({}, "en"));  // 保存する所が無い (エディターの外のテスト): 何もしない
    std::filesystem::remove_all(folder, ec);
}

RM_TEST(GameLanguage_Scripts_TheirPart) {
    std::map<std::string, std::string> files;
    files["t1"] = WriteTextTable(Sample());
    RuntimeRegistry registry;
    const PluginId ids[] = {game_ui::kPluginId.Id()};
    RegisterRuntimeParts(registry, ids);
    game_production::GameSettings settings;
    settings.language.list = {"ja", "en"};
    settings.language.start = "ja";
    AssetRef t1;
    t1.guid = "t1";
    settings.language.tables = {t1};
    game_production::PlayHost host;
    host.registry = &registry;
    host.settings = &settings;
    host.asset = [&](const AssetRef& r) -> std::optional<std::string> {
        const auto it = files.find(r.guid);
        return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
    };
    host.silent = true;
    game_production::PlayServices services;
    services.Start(std::move(host));

    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<UiCanvas>(), &reflect::TypeOf<UiRect>(), &reflect::TypeOf<UiText>()}, {});
    const int label = s.Create("label");
    s.AddComponent(label, reflect::TypeOf<UiText>());
    UiText* text = static_cast<UiText*>(s.Find(label)->FindComponent(reflect::TypeOf<UiText>().name)->value.Get());
    game_production::ScriptWorld world;
    world.scene = &s;
    world.services = &services;

    const auto* api = static_cast<const RmLangApi*>(ScriptLangPart().table);
    CHECK(api != nullptr);
    if (!api) return;
    char buf[64];
    CHECK(api->current(&world, buf, sizeof(buf)) == 2 && std::string(buf) == "ja");
    CHECK(api->count(&world) == 2);
    CHECK(api->at(&world, 1, buf, sizeof(buf)) == 2 && std::string(buf) == "en");
    CHECK(api->has(&world, "score") == 1 && api->has(&world, "nothing") == 0);
    const char* args[] = {"3", "5"};
    api->format(&world, "score", args, 2, buf, sizeof(buf));
    CHECK(std::string(buf) == "スコア 3 / 5");
    CHECK(api->set(&world, "en") == 1 && api->current(&world, buf, sizeof(buf)) == 2 && std::string(buf) == "en");
    api->format(&world, "score", args, 2, buf, sizeof(buf));
    CHECK(std::string(buf) == "Score 3 of 5");
    CHECK(api->set(&world, "fr") == 0);
    api->format(&world, "nothing", nullptr, 0, buf, sizeof(buf));
    CHECK(std::string(buf) == "nothing");  // 無いキー: キーそのもの (コンソールに 1 回)
    // キーを付ける → 文字は表から。SetText で文を書くとキーは外れる (書いた文が出る)。
    CHECK(api->setKey(&world, static_cast<uint64_t>(label), "title.start") == 1 && text->key == "title.start");
    const auto* ui = static_cast<const RmUiApi*>(ScriptUiPart().table);
    CHECK(ui && ui->setText(&world, label, "そのまま") == 1 && text->key.empty() && text->text == "そのまま");
    // Play の間、描く側はこの言語を見る。止めると外れる。
    CHECK(PlayingLanguage() && PlayingLanguage()->Current() == "en");
    services.Stop();
    CHECK(PlayingLanguage() == nullptr);
}
