// 会話 (plugins/rm_engine/game_dialog) のテスト: ファイルの読み書き、進め方 (もし・変数・印・飛ぶ・選ぶ)、文の引き方、
// 会話の窓に文を入れるサービス (文字送り・決定・選択肢・終わりのイベント)、スクリプトの部分。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "core/reflect/Data.h"
#include "rm_engine/game_dialog/runtime/Dialog.h"
#include "rm_engine/game_dialog/runtime/DialogBox.h"
#include "rm_engine/game_dialog/runtime/DialogService.h"
#include "rm_engine/game_dialog/runtime/Id.h"
#include "rm_engine/game_dialog/runtime/ScriptDialog.h"
#include "rm_engine/game_dialog/runtime/sdk/RMDialogAbi.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_ui/runtime/Id.h"
#include "rm_engine/game_ui/runtime/TextTable.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"

#include <map>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_dialog;
using game_production::GlobalStore;
using game_production::GlobalType;
using game_production::GlobalVariable;
using game_production::Scene;
using game_ui::TextInLanguage;

namespace {

DialogLine Say(std::string speaker, std::string ja, std::string en = {}) {
    DialogLine l;
    l.speaker = std::move(speaker);
    game_ui::SetTextFor(l.text, "ja", std::move(ja));
    if (!en.empty()) game_ui::SetTextFor(l.text, "en", std::move(en));
    return l;
}
DialogLine Kind(DialogLineKind k) {
    DialogLine l;
    l.kind = k;
    return l;
}
DialogLine Mark(std::string name) {
    DialogLine l = Kind(DialogLineKind::Mark);
    l.mark = std::move(name);
    return l;
}
DialogLine Jump(std::string to) {
    DialogLine l = Kind(DialogLineKind::Jump);
    l.to = std::move(to);
    return l;
}
DialogOption Option(std::string ja, std::string to) {
    DialogOption o;
    game_ui::SetTextFor(o.text, "ja", std::move(ja));
    o.to = std::move(to);
    return o;
}

GlobalStore Globals() {
    std::vector<GlobalVariable> list(3);
    list[0].name = "coins";
    list[0].type = GlobalType::Int;
    list[0].initial = "5";
    list[1].name = "metShop";
    list[1].type = GlobalType::Bool;
    list[2].name = "playerName";
    list[2].type = GlobalType::String;
    list[2].initial = "アリス";
    GlobalStore g;
    g.Reset(list);
    return g;
}

// 話す → 選ぶ (店へ / さよなら) → 店: 変数を足してイベント → 終わる。
Dialog Shop() {
    Dialog d;
    DialogSpeaker rim;
    rim.id = "rim";
    game_ui::SetTextFor(rim.name, "ja", "りむ");
    game_ui::SetTextFor(rim.name, "en", "Rim");
    d.speakers.push_back(rim);
    d.lines.push_back(Say("rim", "こんにちは、{playerName}!", "Hello, {playerName}!"));  // 0
    DialogLine choice = Kind(DialogLineKind::Choice);                                    // 1
    choice.options.push_back(Option("店へ", "shop"));
    choice.options.push_back(Option("さよなら", "bye"));
    DialogOption secret = Option("ひみつ", "bye");
    secret.useCondition = true;
    secret.condition.variable = "metShop";
    secret.condition.compare = DialogCompare::On;
    choice.options.push_back(secret);
    d.lines.push_back(choice);
    d.lines.push_back(Mark("shop"));  // 2
    DialogLine set = Kind(DialogLineKind::Set);  // 3
    set.variable = "coins";
    set.change = game_ui::UiVariableChange::Add;
    set.amount = 10;
    d.lines.push_back(set);
    DialogLine event = Kind(DialogLineKind::Event);  // 4
    event.event = "OpenShop";
    event.amount = 3;
    event.value = "パン";
    d.lines.push_back(event);
    d.lines.push_back(Say("", "いらっしゃい"));  // 5
    d.lines.push_back(Jump("end"));             // 6
    d.lines.push_back(Mark("bye"));             // 7
    d.lines.push_back(Say("rim", "またね"));     // 8
    d.lines.push_back(Mark("end"));             // 9
    return d;
}

}  // namespace

RM_TEST(GameDialog_File_SaveAndLoad) {
    const Dialog d = Shop();
    const std::string bytes = WriteDialog(d);
    std::string error;
    const auto back = ReadDialog(bytes, &error);
    CHECK(back && error.empty() && WriteDialog(*back) == bytes);
    CHECK(back && back->lines.size() == 10 && back->lines[1].options.size() == 3 && back->lines[1].options[2].condition.compare == DialogCompare::On);
    // 知らないキーは書き戻す。
    reflect::Unknowns unknowns;
    const auto withExtra = ReadDialog(R"({"kind":"rm_engine.dialog","format":1,"lines":[{"kind":"End","voice":"a.wav"}],"author":"me"})", &error, &unknowns);
    CHECK(withExtra && withExtra->lines.size() == 1 && withExtra->lines[0].kind == DialogLineKind::End);
    const std::string again = withExtra ? WriteDialog(*withExtra, &unknowns) : std::string();
    CHECK(again.find("\"author\"") != std::string::npos && again.find("\"voice\"") != std::string::npos);
    CHECK(!ReadDialog(R"({"kind":"rm_engine.text_table"})", &error) && !error.empty());
    CHECK(CountChars("あいう abc") == 7);
}

RM_TEST(GameDialog_Run_ChoicesMarksAndVariables) {
    const Dialog d = Shop();
    GlobalStore g = Globals();
    std::vector<int> events;
    std::vector<std::string> warnings;
    DialogStop s = RunDialog(d, 0, &g, &events, &warnings);
    CHECK(s.kind == DialogStopKind::Say && s.line == 0);
    s = RunDialog(d, 1, &g, &events, &warnings);
    CHECK(s.kind == DialogStopKind::Choice && s.line == 1 && (s.options == std::vector<int>{0, 1}));  // 条件の合わない「ひみつ」は出ない
    g.Find("metShop")->v[0] = 1;
    s = RunDialog(d, 1, &g);
    CHECK((s.options == std::vector<int>{0, 1, 2}));
    // 店へ: 印の次から。変数を足し、イベントを足して、次の話すで止まる。
    CHECK(AfterChoice(d, 1, 0) == 3 && AfterChoice(d, 1, 1) == 8);
    s = RunDialog(d, AfterChoice(d, 1, 0), &g, &events, &warnings);
    CHECK(s.kind == DialogStopKind::Say && s.line == 5);
    CHECK(g.Find("coins")->v[0] == 15 && (events == std::vector<int>{4}) && warnings.empty());
    // 飛ぶ → 最後の印 → 行が尽きる: 終わり。
    s = RunDialog(d, 6, &g);
    CHECK(s.kind == DialogStopKind::End && s.line == -1);

    // もし: 合えば印へ、合わなければ次の行。
    Dialog cond;
    DialogLine ifRich = Kind(DialogLineKind::If);
    ifRich.condition.variable = "coins";
    ifRich.condition.compare = DialogCompare::GreaterOrEqual;
    ifRich.condition.value = "10";
    ifRich.to = "rich";
    cond.lines = {ifRich, Say("", "貧しい"), Kind(DialogLineKind::End), Mark("rich"), Say("", "お金持ち")};
    g.Find("coins")->v[0] = 3;
    CHECK(RunDialog(cond, 0, &g).line == 1);
    g.Find("coins")->v[0] = 10;
    CHECK(RunDialog(cond, 0, &g).line == 4);
    CHECK(RunDialog(cond, 0, nullptr).line == 1);  // 変数が無い: 合わない
    // 文字の変数を比べる・入れる。
    DialogCondition named;
    named.variable = "playerName";
    named.value = "アリス";
    CHECK(TestCondition(named, &g));
    named.compare = DialogCompare::NotEqual;
    CHECK(!TestCondition(named, &g));
    Dialog rename;
    DialogLine setName = Kind(DialogLineKind::Set);
    setName.variable = "playerName";
    setName.value = "ボブ";
    rename.lines = {setName};
    CHECK(RunDialog(rename, 0, &g).kind == DialogStopKind::End && g.Find("playerName")->s == "ボブ");
    // 無い印・無い変数は知らせて進む。飛ぶの輪は上限で止まる。
    Dialog broken;
    DialogLine setMissing = Kind(DialogLineKind::Set);
    setMissing.variable = "nothing";
    broken.lines = {Jump("nowhere"), setMissing, Say("", "着いた")};
    warnings.clear();
    CHECK(RunDialog(broken, 0, &g, nullptr, &warnings).line == 2 && warnings.size() == 2);
    Dialog loop;
    loop.lines = {Mark("a"), Jump("a")};
    warnings.clear();
    CHECK(RunDialog(loop, 0, &g, nullptr, &warnings).kind == DialogStopKind::End && warnings.size() == 1);
}

RM_TEST(GameDialog_Text_LanguageTableAndNames) {
    GlobalStore g = Globals();
    game_ui::TextBook book;
    book.SetFallback({"ja", "en"});
    game_ui::TextTable table;
    game_ui::TextRow row;
    row.key = "greet";
    game_ui::SetTextFor(row.texts, "ja", "やあ {playerName}");
    game_ui::SetTextFor(row.texts, "en", "Hi {playerName}");
    table.rows.push_back(row);
    book.Add(table);
    std::vector<TextInLanguage> texts;
    game_ui::SetTextFor(texts, "ja", "こんにちは、{playerName}!");
    game_ui::SetTextFor(texts, "en", "Hello, {playerName}!");
    CHECK(DialogText(texts, "en", &book, &g) == "Hello, アリス!");
    CHECK(DialogText(texts, "ja", &book, &g) == "こんにちは、アリス!");
    CHECK(DialogText(texts, "fr", &book, nullptr) == "こんにちは、{playerName}!");  // 無い言語: 一覧の順。変数が無い: そのまま
    std::vector<TextInLanguage> fromTable;
    game_ui::SetTextFor(fromTable, "ja", "@greet");
    CHECK(DialogText(fromTable, "en", &book, &g) == "Hi アリス");  // @キー: 文字の表の今の言語の文
    std::vector<TextInLanguage> missingKey;
    game_ui::SetTextFor(missingKey, "ja", "@nothing");
    CHECK(DialogText(missingKey, "ja", &book, &g) == "nothing");
    std::vector<TextInLanguage> onlyFr;
    game_ui::SetTextFor(onlyFr, "fr", "Salut");
    CHECK(DialogText(onlyFr, "ja", &book, &g) == "Salut");  // 一覧のどの言語にも無い: 書いてある物
}

namespace {

// 会話の窓のあるシーンと、ゲーム UI と会話のサービス。
struct Play {
    RuntimeRegistry registry;
    game_production::GameSettings settings;
    std::map<std::string, std::string> files;
    game_production::PlayServices services;
    Scene scene;
    game_production::ScriptWorld world;
    std::vector<game_production::InputAction> actions = game_production::DefaultInputActions();
    int canvas = 0, name = 0, body = 0, next = 0, face = 0;
    std::vector<int> buttons, labels;

    Play() {
        const PluginId ids[] = {game_ui::kPluginId.Id(), game_dialog::kPluginId.Id()};
        RegisterRuntimeParts(registry, ids);
        settings.language.list = {"ja", "en"};
        settings.language.start = "en";
        files["shop"] = WriteDialog(Shop());
        game_production::PlayHost host;
        host.registry = &registry;
        host.settings = &settings;
        host.asset = [this](const AssetRef& r) -> std::optional<std::string> {
            const auto it = files.find(r.guid);
            return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
        };
        host.name = [](const AssetRef& r) { return r.guid + ".rmdialog"; };
        host.silent = true;
        services.Start(std::move(host));
        scene.SetComponentTypes({&reflect::TypeOf<game_ui::UiCanvas>(), &reflect::TypeOf<game_ui::UiRect>(), &reflect::TypeOf<game_ui::UiText>(),
                                 &reflect::TypeOf<game_ui::UiImage>(), &reflect::TypeOf<game_ui::UiButton>(), &reflect::TypeOf<DialogBox>()},
                                {});
        canvas = scene.Create("会話の窓");
        Add<game_ui::UiCanvas>(canvas);
        DialogBox* box = Add<DialogBox>(canvas);
        name = Text("名前", canvas);
        body = Text("文", canvas);
        next = Text("▼", canvas);
        face = scene.Create("顔", canvas);
        Add<game_ui::UiRect>(face);
        Add<game_ui::UiImage>(face);
        for (int k = 0; k < 2; ++k) {
            const int b = scene.Create("選択肢", canvas);
            Add<game_ui::UiRect>(b)->position = {0, 200.f * static_cast<float>(k) - 100.f};
            Add<game_ui::UiImage>(b);
            Add<game_ui::UiButton>(b);
            labels.push_back(Text("文字", b));
            buttons.push_back(b);
        }
        box->nameText = {static_cast<uint64_t>(name)};
        box->bodyText = {static_cast<uint64_t>(body)};
        box->nextMark = {static_cast<uint64_t>(next)};
        box->faceImage = {static_cast<uint64_t>(face)};
        for (int b : buttons) box->choices.push_back({static_cast<uint64_t>(b)});
        box->charsPerSecond = 10;
        scene.Find(canvas)->data.active = false;
        world.scene = &scene;
        world.services = &services;
        world.globals = Globals();
    }
    template <class T>
    T* Add(int id) {
        scene.AddComponent(id, reflect::TypeOf<T>());
        return Get<T>(id);
    }
    template <class T>
    T* Get(int id) {
        game_production::Component* c = scene.Find(id)->FindComponent(reflect::TypeOf<T>().name);
        return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
    }
    int Text(const char* label, int parent) {
        const int id = scene.Create(label, parent);
        Add<game_ui::UiRect>(id);
        Add<game_ui::UiText>(id);
        return id;
    }
    bool Active(int id) { return scene.Find(id)->data.active; }
    DialogService& Dialogs() { return *static_cast<DialogService*>(services.Find(kDialogServiceName)); }
    void Frame(float dt, bool submit = false) {
        game_production::InputFrame now, before;
        if (submit) now.keys[0x0D] = 1;  // Enter (UISubmit の標準)
        game_production::PlayFrame f{scene, 0, dt};
        f.screen = {1280, 720};
        f.world = &world;
        f.input = &now;
        f.inputBefore = &before;
        f.actions = &actions;
        game_production::TextInputAsk ask;
        f.textInput = &ask;
        services.Frame(f);
    }
};

}  // namespace

RM_TEST(GameDialog_Service_TypewriterChoicesAndEnd) {
    Play p;
    const auto* api = static_cast<const RmDialogApi*>(ScriptDialogPart().table);
    CHECK(api != nullptr);
    if (!api) return;
    CHECK(api->start(&p.world, "nothing", 0, 0) == 0 && api->running(&p.world) == 0);  // 無いファイル
    CHECK(api->start(&p.world, "shop", 7, 0) == 1 && api->running(&p.world) == 1);
    // 始まると窓が出て、最初の話す: 名前と文 (英語・名前の差し込み)、文字送りは 0 文字から。
    auto* body = p.Get<game_ui::UiText>(p.body);
    CHECK(p.Active(p.canvas) && p.Get<game_ui::UiText>(p.name)->text == "Rim" && body->text == "Hello, アリス!" && body->visible == 0);
    CHECK(!p.Active(p.face) && !p.Active(p.next) && !p.Active(p.buttons[0]));  // 顔が無い・まだ出し終えていない
    p.Frame(0.5f, true);  // 始めたフレーム: 決定は効かない (始めたクリックで進めない)
    CHECK(p.Dialogs().Typing() && body->visible == 5);  // 10 文字 / 秒 × 0.5 秒
    p.Frame(0.016f, true);  // 決定: 文字送りの途中なら全部出す
    CHECK(!p.Dialogs().Typing() && body->visible == -1 && p.Active(p.next));
    p.Frame(0.016f, false);
    p.Frame(0.016f, true);  // 出し終えた: 次へ → 選ぶ
    CHECK(p.Dialogs().Line() == 1 && p.Active(p.buttons[0]) && p.Active(p.buttons[1]) && !p.Active(p.next));
    CHECK(p.Get<game_ui::UiText>(p.labels[0])->text == "店へ");  // (英語の文が無い: 一覧の順で日本語)
    // 選ぶ: 決定はボタンを押す (ゲーム UI がフォーカスの最初のボタンを押す) → 店 → イベントと変数。
    p.world.events.clear();
    p.Frame(0.016f, false);
    p.Frame(0.016f, true);
    CHECK(api->lastChoice(&p.world) == 0 && p.Dialogs().Line() == 5 && p.world.globals.Find("coins")->v[0] == 15);
    CHECK(!p.Active(p.buttons[0]) && !p.Active(p.name));  // 名前の無い話す: 名前は隠す
    bool shopEvent = false;
    for (const auto& e : p.world.events) shopEvent = shopEvent || (e.name == "OpenShop" && e.entity == 7 && e.text == "パン" && e.number == 3);
    CHECK(shopEvent);
    // 終わる: 窓を隠し、DialogEnd (e.text = ファイルの名前) を送る。
    p.world.events.clear();
    api->next(&p.world);
    p.Frame(0.016f);
    api->next(&p.world);
    p.Frame(0.016f);
    CHECK(api->running(&p.world) == 0 && !p.Active(p.canvas));
    CHECK(p.world.events.size() == 1 && p.world.events[0].name == kDialogEndEvent && p.world.events[0].text == "shop" && p.world.events[0].entity == 7);
    // 途中で終える: DialogEnd が届く。
    CHECK(api->start(&p.world, "shop", 0, static_cast<uint64_t>(p.canvas)) == 1);
    p.world.events.clear();
    api->stop(&p.world);
    CHECK(api->running(&p.world) == 0 && p.world.events.size() == 1 && !p.Active(p.canvas));
}
