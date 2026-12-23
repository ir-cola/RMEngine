// ヘルプ (editor/help) の純粋な部分のテスト: ページの書き方 (Markdown の一部) を読む・リンク先・
// ページの木 (フォルダーの入れ子・並び・つなぎのプラグインは元の本の下)。

#include "Test.h"

#include "base/Utf.h"
#include "editor/help/HelpDoc.h"
#include "editor/help/HelpLibrary.h"
#include "editor/help/HelpTree.h"

#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>

using namespace rm::editor::help;

RM_TEST(Help_ParseBlocks) {
    const Doc d = ParseDoc(
        "\xEF\xBB\xBF# シーンビュー\r\n"
        "ふつうの文は\n"
        "続く行とつながる。\n"
        "\n"
        "## 動かし方\n"
        "- 右ドラッグ: 見回す\n"
        "  - W A S D: 動く\n"
        "1. 選ぶ\n"
        "2. 動かす\n"
        "> 注意: Play 中は\n"
        "> 保存されない\n"
        "---\n"
        "| キー | すること |\n"
        "|---|---|\n"
        "| F | 選んだ物へ |\n"
        "```\n"
        "t.Translate({0, 0, 1});\n"
        "  // 前へ\n"
        "```\n"
        "![見本](images/view.png)\n"
        "English words\n"
        "join with a space\n");
    CHECK(d.title == L"シーンビュー");
    CHECK(d.blocks.size() == 13);
    CHECK(d.blocks[0].kind == Block::Kind::Heading && d.blocks[0].level == 1);
    CHECK(d.blocks[1].kind == Block::Kind::Paragraph && PlainText(d.blocks[1].spans) == L"ふつうの文は続く行とつながる。");  // (日本語どうしは空白なし)
    CHECK(d.blocks[2].kind == Block::Kind::Heading && d.blocks[2].level == 2);
    CHECK(d.blocks[3].kind == Block::Kind::Bullet && d.blocks[3].level == 0 && PlainText(d.blocks[3].spans) == L"右ドラッグ: 見回す");
    CHECK(d.blocks[4].kind == Block::Kind::Bullet && d.blocks[4].level == 1);
    CHECK(d.blocks[5].kind == Block::Kind::Number && d.blocks[5].number == 1 && d.blocks[6].number == 2);
    CHECK(d.blocks[7].kind == Block::Kind::Note && PlainText(d.blocks[7].spans) == L"注意: Play 中は保存されない");
    CHECK(d.blocks[8].kind == Block::Kind::Rule);
    CHECK(d.blocks[9].kind == Block::Kind::Table && d.blocks[9].rows.size() == 2 && d.blocks[9].rows[1].size() == 2);  // (区切りの行は入らない)
    CHECK(PlainText(d.blocks[9].rows[1][1]) == L"選んだ物へ");
    CHECK(d.blocks[10].kind == Block::Kind::Code && d.blocks[10].code == L"t.Translate({0, 0, 1});\n  // 前へ");  // (コードはそのまま)
    CHECK(d.blocks[11].kind == Block::Kind::Image && d.blocks[11].image == "images/view.png" && d.blocks[11].alt == L"見本");
    // 画像の後の段落: 英語の単語の間には空白。
    CHECK(d.blocks[12].kind == Block::Kind::Paragraph && PlainText(d.blocks[12].spans) == L"English words join with a space");
}

RM_TEST(Help_ParseInline) {
    const auto s = ParseInline(L"**太字**と`code`と[リンク](../move)と \\*星\\*");
    CHECK(s.size() == 6);
    CHECK(s[0].kind == Span::Kind::Bold && s[0].text == L"太字");
    CHECK(s[1].kind == Span::Kind::Text && s[1].text == L"と");
    CHECK(s[2].kind == Span::Kind::Code && s[2].text == L"code");
    CHECK(s[4].kind == Span::Kind::Link && s[4].text == L"リンク" && s[4].target == "../move");
    CHECK(s[5].text == L"と *星*");  // (\* は印ではなく文字)
    // 閉じていない印はそのまま文字。
    CHECK(PlainText(ParseInline(L"**開いたまま と `も")) == L"**開いたまま と `も");
    CHECK(TitleOf("前の文\n\n# 題名 **太い**\n# 次") == L"題名 太い");
    CHECK(TitleOf("見出しなし") == L"");
}

RM_TEST(Help_ResolveLink) {
    CHECK(ResolveLink("rm_engine/weather", "rm_engine/weather/snow", "trails") == "rm_engine/weather/snow/trails");
    CHECK(ResolveLink("rm_engine/weather", "rm_engine/weather/snow", "../rain/index") == "rm_engine/weather/rain");  // (index はフォルダー)
    CHECK(ResolveLink("rm_engine/weather", "rm_engine/weather", "rain.md") == "rm_engine/weather/rain");
    CHECK(ResolveLink("rm_engine/weather", "rm_engine/weather", "../physics") == "");  // (本の外へは出ない)
    CHECK(ResolveLink("core", "core/editor", "/rm_engine/weather/snow") == "rm_engine/weather/snow");
    CHECK(ResolveLink("core", "core", "https://ir-cola.github.io/") == "https://ir-cola.github.io/");
    CHECK(ResolveLink("core", "core", "") == "");
    CHECK(IsWebLink("http://a") && !IsWebLink("file:///c:/x"));
}

RM_TEST(Help_BuildBook) {
    const std::vector<PageRef> pages = {
        {"index", L"天候"},
        {"snow/index", L"雪"},
        {"snow/trails", L"足跡"},
        {"snow/depth", L"積もる高さ"},
        {"rain", L"雨"},
        {"fog", L""},  // (題名なし: ファイルの名前)
    };
    const std::map<std::string, std::vector<std::string>> orders = {{"", {"rain", "snow"}}, {"snow", {"depth"}}};
    const Node n = BuildBook("rm_engine/weather", L"天候 (表示名)", pages, orders);
    CHECK(n.id == "rm_engine/weather" && n.title == L"天候 (表示名)" && n.page);  // (本の名前はプラグインの表示名)
    CHECK(n.children.size() == 3);
    CHECK(n.children[0].id == "rm_engine/weather/rain" && n.children[0].title == L"雨");  // 並びの順
    CHECK(n.children[1].id == "rm_engine/weather/snow" && n.children[1].title == L"雪" && n.children[1].page);
    CHECK(n.children[2].id == "rm_engine/weather/fog" && n.children[2].title == L"fog");  // 並びに無いものは後ろ
    CHECK(n.children[1].children.size() == 2 && n.children[1].children[0].title == L"積もる高さ" && n.children[1].children[1].title == L"足跡");
    // ページの無いフォルダー: 名前が題名、開くと子の一覧。
    const Node m = BuildBook("core", L"本体", {{"editor/docking", L"ドッキング"}}, {});
    CHECK(m.children.size() == 1 && m.children[0].id == "core/editor" && !m.children[0].page && m.children[0].title == L"editor");
    CHECK(FindNode({n, m}, "core/editor/docking") && FindNode({n, m}, "core/editor/docking")->title == L"ドッキング");
    CHECK(!FindNode({n, m}, "core/nothing"));
}

RM_TEST(Help_ConnectorsGoUnderTheirBook) {
    std::vector<Book> books;
    books.push_back({BuildBook("rm_engine/weather_x_physics", L"天候 × 物理", {{"index", L"x"}}, {}), std::string("rm_engine/weather")});
    books.push_back({BuildBook("rm_engine/weather", L"天候", {{"rain", L"雨"}}, {}), std::nullopt});
    books.push_back({BuildBook("rm_engine/physics", L"物理", {}, {}), std::nullopt});
    books.push_back({BuildBook("rm_engine/lonely_x", L"元が無いつなぎ", {}, {}), std::string("rm_engine/gone")});
    const std::vector<Node> out = ArrangeBooks(std::move(books));
    CHECK(out.size() == 3);
    CHECK(out[0].id == "rm_engine/weather" && out[0].children.size() == 2 && out[0].children[1].id == "rm_engine/weather_x_physics");  // 元の本の子の最後
    CHECK(out[1].id == "rm_engine/physics");
    CHECK(out[2].id == "rm_engine/lonely_x");  // (元の本が無い: 一番上に)
    CHECK(ItemIdOf("a") != ItemIdOf("b") && ItemIdOf("") != 0 && ItemIdOf("a") == ItemIdOf("a"));
}

// つなぎのつなぎ (3 段) も元の本の下へ。渡す順によらない (逆の順でも同じ木)。
RM_TEST(Help_ConnectorOfConnector) {
    auto make = [](bool reverse) {
        std::vector<Book> books;
        books.push_back({BuildBook("rm_engine/game_production", L"ゲーム制作", {{"index", L"x"}}, {}), std::nullopt});
        books.push_back({BuildBook("rm_engine/game_x_particles", L"ゲーム制作 × パーティクル", {{"index", L"x"}}, {}), std::string("rm_engine/game_production")});
        books.push_back({BuildBook("rm_engine/particles_x_physics", L"パーティクル × 物理", {{"index", L"x"}}, {}), std::string("rm_engine/game_x_particles")});
        if (reverse) std::reverse(books.begin(), books.end());
        return ArrangeBooks(std::move(books));
    };
    for (const bool reverse : {false, true}) {
        const std::vector<Node> out = make(reverse);
        CHECK(out.size() == 1);
        CHECK(out[0].id == "rm_engine/game_production" && out[0].children.size() == 1);
        CHECK(out[0].children[0].id == "rm_engine/game_x_particles" && out[0].children[0].children.size() == 1);
        CHECK(out[0].children[0].children[0].id == "rm_engine/particles_x_physics");
    }
}

// 元のプラグインにヘルプが無い: 下に入るつなぎがあれば名前だけの本を作る。無ければ出さない。
RM_TEST(Help_PlaceholderBook) {
    std::vector<Book> books;
    books.push_back({BuildBook("rm_engine/game_production", L"ゲーム制作", {{"index", L"x"}}, {}), std::nullopt});
    Book particles{Node{"rm_engine/game_x_particles", L"ゲーム制作 × パーティクル", false, {}}, std::string("rm_engine/game_production"), true};
    books.push_back(particles);
    books.push_back({BuildBook("rm_engine/particles_x_physics", L"パーティクル × 物理", {{"index", L"x"}}, {}), std::string("rm_engine/game_x_particles")});
    Book empty{Node{"rm_engine/no_help", L"ヘルプの無い本", false, {}}, std::nullopt, true};
    books.push_back(empty);
    Book emptyChain{Node{"rm_engine/no_help_x", L"ヘルプの無いつなぎ", false, {}}, std::string("rm_engine/no_help"), true};
    books.push_back(emptyChain);
    const std::vector<Node> out = ArrangeBooks(std::move(books));
    CHECK(out.size() == 1);  // (名前だけの本の下に名前だけの本しかない: どちらも出さない)
    CHECK(out[0].children.size() == 1 && out[0].children[0].id == "rm_engine/game_x_particles" && !out[0].children[0].page);
    CHECK(out[0].children[0].children.size() == 1 && out[0].children[0].children[0].id == "rm_engine/particles_x_physics");
}

RM_TEST(Help_DuplicateIds) {
    CHECK(DuplicateIds({"a/x", "a/y", "a/x", "a/x", "b"}) == std::vector<std::string>{"a/x"});
    CHECK(DuplicateIds({"a", "b"}).empty());
}

// スクリプトの API: <?sdk RM.h?> の行と、ヘッダーの先頭のコメント。
RM_TEST(Help_SdkPage) {
    Doc d = ParseDoc("# API\n<?sdk RM.h?>\n<?sdk Gone.h?>\nおわり\n");
    CHECK(d.blocks.size() == 4 && d.blocks[1].kind == Block::Kind::Sdk && d.blocks[1].sdk == "RM.h");
    CHECK(SdkComment("\xEF\xBB\xBF\n// RM.h - 説明\n//\n//   字下げ  \n#pragma once\n// 後のコメントは出さない\n") == L"RM.h - 説明\n\n  字下げ");
    CHECK(SdkComment("#pragma once\n// x\n") == L"");
    SdkTexts texts{L"日本語です", L"開く", L"{} が無い"};
    ExpandSdk(d, [](const std::string& name) -> std::optional<std::string> {
        if (name == "RM.h") return std::string("// 一行目\n// 二行目\nint x;\n");
        return std::nullopt;
    }, texts);
    CHECK(d.blocks.size() == 6);
    CHECK(d.blocks[1].kind == Block::Kind::Note && PlainText(d.blocks[1].spans) == L"日本語です");
    CHECK(d.blocks[2].kind == Block::Kind::Code && d.blocks[2].code == L"一行目\n二行目");
    CHECK(d.blocks[3].kind == Block::Kind::Paragraph && d.blocks[3].spans.size() == 1 && d.blocks[3].spans[0].kind == Span::Kind::Link &&
          d.blocks[3].spans[0].target == "sdk:RM.h");
    CHECK(d.blocks[4].kind == Block::Kind::Note && PlainText(d.blocks[4].spans) == L"Gone.h が無い");
}

namespace {

namespace fs = std::filesystem;

// リポジトリのヘルプ全部 (核 + どのプラグインも)。
Library RepoLibrary() {
    BookSource core{"core", L"core", rmtest::RepoRoot() / "resources" / "help", std::nullopt};
    std::vector<BookSource> plugins;
    for (const auto& author : fs::directory_iterator(rmtest::RepoRoot() / "plugins")) {
        if (!author.is_directory()) continue;
        for (const auto& plugin : fs::directory_iterator(author.path())) {
            if (!plugin.is_directory()) continue;
            const std::string id = rm::PathToUtf8(author.path().filename()) + "/" + rm::PathToUtf8(plugin.path().filename());
            plugins.push_back({id, rm::Utf8ToWide(id), plugin.path() / "help", std::nullopt});
        }
    }
    return ReadLibrary(core, plugins, false);
}

std::string ReadText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

}  // namespace

// リポジトリのヘルプ: 同じ ID のページが無い (x.md と x/index.md)。
RM_TEST(Help_RepoHasNoDuplicateIds) {
    const Library lib = RepoLibrary();
    CHECK(lib.files.size() > 10);
    for (const std::string& id : lib.duplicates) std::printf("  duplicate help page: %s\n", id.c_str());
    CHECK(lib.duplicates.empty());
}

// コードに書いたヘルプのページの ID (HelpPage("...")) が、どれもヘルプにある。ページの <?sdk X?> のヘッダーもある。
RM_TEST(Help_RepoLinksExist) {
    const Library lib = RepoLibrary();
    const std::regex mark(R"re(HelpPage\("([^"]+)"\))re");
    size_t seen = 0;
    for (const char* top : {"src", "plugins"}) {
        for (const auto& e : fs::recursive_directory_iterator(rmtest::RepoRoot() / top)) {
            if (!e.is_regular_file()) continue;
            const fs::path ext = e.path().extension();
            if (ext != ".cpp" && ext != ".h") continue;
            if (e.path().wstring().find(L"third_party") != std::wstring::npos) continue;
            const std::string text = ReadText(e.path());
            for (auto it = std::sregex_iterator(text.begin(), text.end(), mark); it != std::sregex_iterator(); ++it) {
                const std::string id = (*it)[1].str();
                ++seen;
                if (!lib.files.contains(id)) std::printf("  no help page \"%s\" (%s)\n", id.c_str(), rm::PathToUtf8(e.path().filename()).c_str());
                CHECK(lib.files.contains(id));
            }
        }
    }
    CHECK(seen >= 10);
    std::set<std::string> headers;
    for (const auto& e : fs::recursive_directory_iterator(rmtest::RepoRoot() / "plugins")) {
        if (e.is_regular_file() && e.path().extension() == ".h" && e.path().parent_path().filename() == "sdk") headers.insert(rm::PathToUtf8(e.path().filename()));
    }
    size_t sdkPages = 0;
    for (const auto& [id, files] : lib.files) {
        for (const fs::path& file : {files.ja, files.en}) {
            if (file.empty()) continue;
            for (const Block& b : ParseDoc(ReadText(file)).blocks) {
                if (b.kind != Block::Kind::Sdk) continue;
                ++sdkPages;
                if (!headers.contains(b.sdk)) std::printf("  no SDK header %s (%s)\n", b.sdk.c_str(), id.c_str());
                CHECK(headers.contains(b.sdk));
            }
        }
    }
    CHECK(sdkPages >= 4);
}
