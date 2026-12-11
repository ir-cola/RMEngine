#include "rm_engine/game_ui/editor/TextTablePanel.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "editor/assets/AssetContentCommand.h"
#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "editor/project/Project.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_ui/runtime/TextTable.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace rm::game_ui {

namespace {

namespace fs = std::filesystem;
namespace w = editor::w;
namespace theme = editor::theme;
using editor::Tr;
using editor::TrF;
using editor::TrKey;
using editor::TrU8;
using game_production::SceneViewHost;
using ui::Rect;

constexpr float kPad = 8, kRow = 28, kBar = 28;
constexpr float kKeyW = 190, kNoteW = 170, kDeleteW = 28, kLangMinW = 110;

void Note(ui::Context& c, const Rect& r, const std::wstring& text, ui::Color color = theme::TextDim) {
    ui::TextStyle ts;
    ts.wrap = true;
    ts.color = color;
    ts.v = ui::VAlign::Top;
    c.P().Text(r, text, ts);
}

void Label(ui::Context& c, const Rect& r, const std::wstring& text, ui::Color color, bool bold = false) {
    ui::TextStyle ts;
    ts.color = color;
    ts.bold = bold;
    ts.v = ui::VAlign::Center;
    c.P().Text(r, text, ts);
}

std::string Fresh() { return WriteTextTable({}); }

// 欄が文字の表の行のどこか。
enum Column : int { kKey = -1, kNote = -2 };

bool Contains(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return true;
    // 英字は大文字と小文字を同じに見る (日本語はそのまま)。
    auto lower = [](std::string s) {
        for (char& ch : s) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        }
        return s;
    };
    return lower(hay).find(lower(needle)) != std::string::npos;
}

class TextTablePanel final : public game_production::SceneView {
public:
    void Draw(ui::Context& c, const Rect& r, SceneViewHost& host) override {
        if (r.w < 80 || r.h < 60) return;
        host_ = &host.host;
        if (!host.settings) return;
        const game_production::LanguageSettings& lang = host.settings->language;
        std::vector<AssetRef> tables;
        for (const AssetRef& t : lang.tables) {
            if (!t.Empty()) tables.push_back(t);
        }
        if (tables.empty()) {
            ref_ = {};
            DrawEmpty(c, r.Inset(24), host);
            return;
        }
        if (std::find(tables.begin(), tables.end(), ref_) == tables.end()) ref_ = tables.front();
        Load();

        // 帯: どの表か・さがす・行を足す。
        const Rect top{r.x + kPad, r.y + kPad, r.w - 2 * kPad, kBar};
        const std::wstring addLabel = Tr(L"＋ 行");
        const float addW = w::ButtonWidth(c, addLabel);
        if (w::Button(c, "tt.add", {top.Right() - addW, top.y, addW, top.h}, addLabel, w::ButtonKind::Secondary, table_.has_value())) AddRow(c);
        const float comboW = std::min(260.f, top.w * 0.4f);
        const std::wstring fileName = host.host.AssetFile(ref_).filename().wstring();
        if (w::ComboBox(c, "tt.file", {top.x, top.y, comboW, top.h}, fileName.empty() ? Tr(L"(見つかりません)") : fileName).clicked) {
            filesMenu_.OpenAt(top.x, top.Bottom() + 2);
        }
        const float searchX = top.x + comboW + 8;
        const float searchW = std::max(60.f, std::min(260.f, top.Right() - addW - 8 - searchX));
        w::TextField(c, "tt.search", {searchX, top.y, searchW, top.h}, search_, Tr(L"キーと文をさがす"));

        if (!table_) {
            Note(c, {r.x + 24, top.Bottom() + 16, r.w - 48, 60}, TrF(L"文字の表を読めません: {}", Utf8ToWide(loadError_)));
            Menus(c, tables);
            return;
        }

        // 列の言語: ゲームの設定の一覧、そのあと表にだけある言語。
        std::vector<std::string> langs = lang.list;
        for (const TextRow& row : table_->rows) {
            for (const TextInLanguage& t : row.texts) {
                if (!t.lang.empty() && std::none_of(langs.begin(), langs.end(), [&](const std::string& l) { return SameLanguage(l, t.lang); })) langs.push_back(t.lang);
            }
        }
        const float tableX = r.x + kPad, tableW = r.w - 2 * kPad;
        const float langsW = std::max(0.f, tableW - kKeyW - kNoteW - kDeleteW);
        const float langW = langs.empty() ? 0.f : std::max(kLangMinW, langsW / static_cast<float>(langs.size()));
        auto colX = [&](int i) { return tableX + kKeyW + langW * static_cast<float>(i); };
        const float noteX = colX(static_cast<int>(langs.size()));

        // 見出し。
        const float headY = top.Bottom() + 6;
        Label(c, {tableX + 4, headY, kKeyW - 8, kRow}, Tr(L"キー"), theme::TextDim, true);
        for (size_t i = 0; i < langs.size(); ++i) {
            const bool known = std::any_of(lang.list.begin(), lang.list.end(), [&](const std::string& l) { return l == langs[i]; });
            Label(c, {colX(static_cast<int>(i)) + 4, headY, langW - 8, kRow}, LanguageLabel(langs[i]) + (known ? L"" : Tr(L" (一覧に無い)")),
                  known ? theme::TextDim : theme::Warn, true);
        }
        Label(c, {noteX + 4, headY, kNoteW - 8, kRow}, Tr(L"メモ"), theme::TextDim, true);
        w::Separator(c, tableX, headY + kRow, tableW);

        // 行 (さがす文字に合う物だけ)。
        std::map<std::string, int> keyCount;
        for (const TextRow& row : table_->rows) ++keyCount[row.key];
        std::vector<size_t> shown;
        int missing = 0;
        for (size_t i = 0; i < table_->rows.size(); ++i) {
            const TextRow& row = table_->rows[i];
            for (const std::string& l : lang.list) {
                const std::string* t = TextFor(row.texts, l);
                if (!t || t->empty()) ++missing;
            }
            bool hit = Contains(row.key, search_) || Contains(row.note, search_);
            for (const TextInLanguage& t : row.texts) hit = hit || Contains(t.text, search_);
            if (hit) shown.push_back(i);
        }
        const float footH = 22;
        const Rect view{tableX, headY + kRow + 2, tableW, std::max(0.f, r.Bottom() - kPad - footH - (headY + kRow + 2))};
        const float contentH = static_cast<float>(shown.size()) * kRow;
        if (scrollToEnd_) {
            w::ScrollToEnd(c, "tt.rows");
            scrollToEnd_ = false;
        }
        const float scroll = w::BeginScroll(c, "tt.rows", view, contentH);
        c.PushClip(view);
        for (size_t s = 0; s < shown.size(); ++s) {
            const float y = view.y + static_cast<float>(s) * kRow - scroll;
            if (y + kRow < view.y || y > view.Bottom()) continue;
            const size_t i = shown[s];
            const TextRow row = table_->rows[i];  // (編集で表が変わっても、この行を描き終えるまで同じ物)
            const Rect line{tableX, y, tableW, kRow};
            w::DrawRow(c, line, {.hovered = c.IsHovered(line), .flat = true});
            const std::string base = "tt." + std::to_string(i) + ".";
            // キー (空・2 つある: ⚠)。
            const bool bad = row.key.empty() || keyCount[row.key] > 1;
            float keyX = tableX + 2;
            if (bad) {
                w::DrawIcon(c, {keyX, y + 4, 20, kRow - 8}, w::Icon::Warning, theme::Warn);
                if (c.IsHovered({keyX, y, 20, kRow})) w::Tooltip(c, row.key.empty() ? Tr(L"キーが空です (この行は使われません)") : Tr(L"同じキーの行がほかにもあります (上の行が使われます)"));
                keyX += 20;
            }
            Cell(c, base + "key", {keyX, y + 2, tableX + kKeyW - 4 - keyX, kRow - 4}, row.key, Tr(L"キー"), i, kKey, {});
            for (size_t l = 0; l < langs.size(); ++l) {
                const std::string* t = TextFor(row.texts, langs[l]);
                Cell(c, base + langs[l], {colX(static_cast<int>(l)) + 2, y + 2, langW - 4, kRow - 4}, t ? *t : std::string(), Tr(L"(未訳)"), i,
                     static_cast<int>(l), langs[l]);
            }
            Cell(c, base + "note", {noteX + 2, y + 2, kNoteW - 4, kRow - 4}, row.note, {}, i, kNote, {});
            if (w::IconButton(c, base + "delete", {noteX + kNoteW, y + 2, kDeleteW - 2, kRow - 4}, w::Icon::Trash)) {
                Edit(TrU8("文字の表の行を消す"), 0, [i](TextTable& t) {
                    if (i >= t.rows.size()) return false;
                    t.rows.erase(t.rows.begin() + static_cast<std::ptrdiff_t>(i));
                    return true;
                });
            }
        }
        c.PopClip();
        w::EndScroll(c, "tt.rows", view, contentH);
        if (table_->rows.empty()) Note(c, {view.x + 4, view.y + 8, view.w - 8, 60}, Tr(L"まだ行がありません。「＋ 行」で足し、キー (title.start など) と言語ごとの文を書きます。文字 (UI) の「文字の表のキー」にキーを書くと、その言語の文が出ます"));
        // 足もと: 数。
        Label(c, {tableX + 4, r.Bottom() - kPad - footH, tableW - 8, footH},
              TrF(L"{} 行・未訳 {} (ゲームの設定の「言語の一覧」の言語で空の欄)", table_->rows.size(), missing), theme::TextFaint);
        Menus(c, tables);
    }

private:
    // --- 読む・書く ------------------------------------------------------------------------------

    void Load() {
        const auto bytes = host_->AssetContent(ref_);
        if (!bytes) {
            table_.reset();
            loadError_ = TrU8("ファイルが見つかりません");
            return;
        }
        if (table_ && *bytes == bytes_) return;
        bytes_ = *bytes;
        std::string err;
        auto t = ReadTextTable(*bytes, &err);
        if (!t) {
            table_.reset();
            loadError_ = err;
            return;
        }
        table_ = std::move(*t);
    }

    // 文字の表のファイルを変える (Undo の 1 件。`merge` != 0: 同じ鍵の間は 1 件)。`change` が false: 何もしない。
    void Edit(std::string label, uint64_t merge, const std::function<bool(TextTable&)>& change) {
        if (!host_ || ref_.Empty()) return;
        const auto bytes = host_->AssetContent(ref_);
        if (!bytes) return;
        reflect::Unknowns unknowns;
        std::string err;
        auto t = ReadTextTable(*bytes, &err, &unknowns);
        if (!t) {
            log::Warn("文字の表のファイルを読めないので、変えられません: {}", err);
            return;
        }
        if (!change(*t)) return;
        std::string after = WriteTextTable(*t, &unknowns);
        if (after == *bytes) return;
        host_->History().Push(std::make_unique<editor::AssetContentCommand>(*host_, ref_, *bytes, std::move(after), std::move(label), merge), false);
        Load();
    }

    // 1 つの欄 (打つと、その欄に打っている間は Undo の 1 件)。`column`: 言語の番号・kKey・kNote。
    void Cell(ui::Context& c, const std::string& id, const Rect& r, std::string value, const std::wstring& placeholder, size_t row, int column,
              const std::string& language) {
        if (r.w < 8) return;
        if (!w::TextField(c, id, r, value, placeholder)) return;
        const uint64_t merge = Gesture(c, id);
        Edit(TrU8("文字の表を変更"), merge, [&](TextTable& t) {
            if (row >= t.rows.size()) return false;
            TextRow& target = t.rows[row];
            if (column == kKey) {
                target.key = value;
            } else if (column == kNote) {
                target.note = value;
            } else {
                SetTextFor(target.texts, language, value);
            }
            return true;
        });
    }

    // 欄 `key` に打つ 1 回の鍵 (その欄にいる間は同じ。ほかの欄へ移れば別の 1 件)。
    uint64_t Gesture(ui::Context& c, const std::string& key) {
        const ui::Id id = c.MakeId(key);
        if (held_ != id || c.Focused() != id) {
            held_ = id;
            ++gesture_;
        }
        const uint64_t k = editor::AssetContentCommand::MergeKey(key) ^ (gesture_ * 0x9E3779B97F4A7C15ull);
        return k == 0 ? 1 : k;
    }

    void AddRow(ui::Context& c) {
        (void)c;
        Edit(TrU8("文字の表に行を足す"), 0, [](TextTable& t) {
            // 使われていないキー (new.key, new.key2 …)。
            std::string key = "new.key";
            for (int n = 2; std::any_of(t.rows.begin(), t.rows.end(), [&](const TextRow& r) { return r.key == key; }); ++n) key = "new.key" + std::to_string(n);
            t.rows.push_back(TextRow{key, {}, {}});
            return true;
        });
        search_.clear();
        scrollToEnd_ = true;
    }

    void Menus(ui::Context& c, const std::vector<AssetRef>& tables) {
        if (!filesMenu_.open) return;
        std::vector<w::MenuItem> items;
        for (const AssetRef& t : tables) {
            w::MenuItem m;
            const std::wstring name = host_->AssetFile(t).filename().wstring();
            m.label = name.empty() ? Tr(L"(見つかりません)") : name;
            m.checked = t == ref_;
            items.push_back(std::move(m));
        }
        const int picked = w::MenuPopup(c, filesMenu_, items, 280.f);
        if (picked >= 0 && picked < static_cast<int>(tables.size())) ref_ = tables[static_cast<size_t>(picked)];
    }

    // --- 表が無いとき --------------------------------------------------------------------------

    void DrawEmpty(ui::Context& c, const Rect& r, SceneViewHost& host) {
        Note(c, {r.x, r.y, r.w, 80},
             Tr(L"このゲームにはまだ文字の表がありません。文字の表があると、UI の文字・スクリプト・会話の文を言語ごとに出せます (ゲームの設定の「言語」)。作ると Assets/Text に入り、ゲームの設定の「言語」の「文字の表」に選ばれます"));
        const std::wstring make = Tr(L"文字の表を作る");
        const float mw = w::ButtonWidth(c, make);
        const bool can = !host.playing && host.settings;
        if (w::Button(c, "tt.create", {r.x, r.y + 88, mw, 30}, make, w::ButtonKind::Primary, can)) CreateTable(host);
        const std::wstring open = Tr(L"ゲームの設定を開く");
        if (host.openSettings && w::Button(c, "tt.settings", {r.x + mw + 8, r.y + 88, w::ButtonWidth(c, open), 30}, open)) host.openSettings();
        if (host.playing) Note(c, {r.x, r.y + 126, r.w, 40}, Tr(L"Play 中は作れません"));
    }

    // Assets/Text/<文字の表>.rmtext を作り、ゲームの設定の「言語」の「文字の表」に足す (Undo の 1 件。ファイルは残る)。
    void CreateTable(SceneViewHost& host) {
        if (!host.settings) return;
        const fs::path dir = host.host.GetProject().AssetsDir() / L"Text";
        std::error_code ec;
        fs::create_directories(dir, ec);
        const std::wstring base = Tr(L"文字の表");
        fs::path file;
        for (int n = 1; n < 1000; ++n) {
            file = dir / ((n == 1 ? base : std::format(L"{} {}", base, n)) + L".rmtext");
            if (!fs::exists(file, ec)) break;
        }
        // 見本の 1 行 (どう書くかが分かるように)。
        TextTable sample;
        TextRow row{"title.start", {}, TrU8("タイトルのボタン (見本)")};
        SetTextFor(row.texts, "ja", "はじめる");
        SetTextFor(row.texts, "en", "Start");
        sample.rows.push_back(std::move(row));
        std::string err;
        if (!platform::WriteFileAtomic(file, WriteTextTable(sample), &err)) {
            log::Error("文字の表を作れません ({}): {}", PathToUtf8(file.wstring()), err);
            return;
        }
        const AssetRef ref = host.host.AssetOf(file);
        if (ref.Empty()) {
            log::Warn("文字の表を作りましたが、アセットとして読めません: {}", PathToUtf8(file.wstring()));
            return;
        }
        // ゲームの設定はゲーム制作のもの (このパネルには読むだけで渡る)。「言語」の欄を Undo の 1 件で変える (ゲームの設定の窓と同じ SetFieldCommand)。
        auto* settings = const_cast<game_production::GameSettings*>(host.settings);
        const reflect::TypeDesc& type = reflect::TypeOf<game_production::GameSettings>();
        for (size_t f = 0; f < type.fields.size(); ++f) {
            if (std::string_view(type.fields[f].name) != "language") continue;
            game_production::LanguageSettings after = settings->language;
            after.tables.push_back(ref);
            host.host.History().Push(std::make_unique<reflect::SetFieldCommand>(type, reflect::FieldPath{f}, reflect::Save(settings->language), reflect::Save(after),
                                                                               [settings] { return reflect::EditTarget{settings, nullptr}; }, "文字の表を作る"),
                                     false);
        }
        ref_ = ref;
        log::Info("文字の表を作りました: {}", PathToUtf8(file.wstring()));
    }

    editor::SoftwareHost* host_ = nullptr;
    AssetRef ref_;
    std::string bytes_;
    std::optional<TextTable> table_;
    std::string loadError_;
    std::string search_;
    bool scrollToEnd_ = false;
    w::Popup filesMenu_;
    ui::Id held_ = 0;
    uint64_t gesture_ = 0;
};

}  // namespace

std::wstring LanguageLabel(const std::string& code) {
    struct Known {
        const char* code;
        const wchar_t* name;  // TrKey
    };
    static const Known kKnown[] = {
        {"ja", TrKey(L"日本語")},        {"en", TrKey(L"英語")},       {"zh-Hans", TrKey(L"中国語 (簡体字)")}, {"zh-Hant", TrKey(L"中国語 (繁体字)")},
        {"ko", TrKey(L"韓国語")},        {"fr", TrKey(L"フランス語")}, {"de", TrKey(L"ドイツ語")},          {"es", TrKey(L"スペイン語")},
        {"it", TrKey(L"イタリア語")},    {"pt", TrKey(L"ポルトガル語")}, {"ru", TrKey(L"ロシア語")},
    };
    for (const Known& k : kKnown) {
        if (SameLanguage(k.code, code)) return std::format(L"{} ({})", Tr(k.name), Utf8ToWide(code));
    }
    return Utf8ToWide(code);
}

std::unique_ptr<game_production::SceneView> CreateTextTablePanel() { return std::make_unique<TextTablePanel>(); }

void RegisterTextTableFileType(editor::PluginRegistry& registry) {
    static const editor::AssetFileType kFile{
        .extension = kTextTableExtension,
        .kind = kTextTableKind,
        .type = &reflect::TypeOf<TextTableFile>,
        .label = TrKey(L"文字の表"),
        .newName = TrKey(L"新しい文字の表"),
        .folder = "Text",
        .note = TrKey(L"中身はパネル「文字の表」で書きます (ゲームの設定の「言語」の「文字の表」に選んだ物)"),
        .fresh = &Fresh,
    };
    registry.Contribute(editor::kAssetFileTypePoint, kFile);
}

}  // namespace rm::game_ui
