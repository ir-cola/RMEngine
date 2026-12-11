#include "rm_engine/game_dialog/editor/DialogPanel.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "editor/assets/AssetContentCommand.h"
#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "editor/project/Project.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "rm_engine/game_dialog/runtime/Dialog.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_ui/editor/TextTablePanel.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace rm::game_dialog {

namespace {

namespace fs = std::filesystem;
namespace w = editor::w;
namespace theme = editor::theme;
using editor::Tr;
using editor::TrF;
using editor::TrKey;
using editor::TrU8;
using game_production::SceneViewHost;
using game_ui::TextInLanguage;
using ui::Rect;

constexpr float kPad = 8, kRow = 30, kBar = 28, kGap = 6;
constexpr float kIndexW = 34, kKindW = 120, kToolsW = 3 * 26;

const wchar_t* const kKindLabels[] = {TrKey(L"話す"), TrKey(L"選ぶ"), TrKey(L"もし"), TrKey(L"変数を変える"),
                                      TrKey(L"イベント"), TrKey(L"印"), TrKey(L"飛ぶ"), TrKey(L"終わる")};
const wchar_t* const kCompareLabels[] = {L"=", L"≠", L"<", L"≤", L">", L"≥", L"ON", L"OFF"};
const wchar_t* const kChangeLabels[] = {TrKey(L"ON にする"), TrKey(L"OFF にする"), TrKey(L"ON / OFF を入れ替える"), TrKey(L"足す"),
                                        TrKey(L"入れる")};

void Label(ui::Context& c, const Rect& r, const std::wstring& text, ui::Color color, bool bold = false) {
    ui::TextStyle ts;
    ts.color = color;
    ts.bold = bold;
    ts.v = ui::VAlign::Center;
    c.P().Text(r, text, ts);
}

void Note(ui::Context& c, const Rect& r, const std::wstring& text) {
    ui::TextStyle ts;
    ts.wrap = true;
    ts.color = theme::TextDim;
    ts.v = ui::VAlign::Top;
    c.P().Text(r, text, ts);
}

// 開いているメニューが何を選ぶか。
enum class MenuFor { None, File, Language, Kind, Compare, Change };

class DialogPanel final : public game_production::SceneView {
public:
    void Draw(ui::Context& c, const Rect& r, SceneViewHost& host) override {
        if (r.w < 120 || r.h < 80) return;
        host_ = &host.host;
        // 会話のファイルの一覧 (Assets の .rmdialog)。数秒に 1 回だけさがす (ファイルが増えた・消えた)。
        const auto now = std::chrono::steady_clock::now();
        if (files_.empty() || now - scanned_ > std::chrono::seconds(3)) Scan(now);
        if (!ref_.Empty() && std::find(files_.begin(), files_.end(), ref_) == files_.end()) ref_ = {};
        if (ref_.Empty() && !files_.empty()) ref_ = files_.front();
        // 言語: ゲームの設定の一覧 (無い: ja)。
        langs_ = host.settings && !host.settings->language.list.empty() ? host.settings->language.list : std::vector<std::string>{"ja"};
        if (lang_ >= langs_.size()) lang_ = 0;

        const Rect top{r.x + kPad, r.y + kPad, r.w - 2 * kPad, kBar};
        const std::wstring make = Tr(L"＋ 新しい会話");
        const float makeW = w::ButtonWidth(c, make);
        if (w::Button(c, "dlg.new", {top.Right() - makeW, top.y, makeW, top.h}, make, w::ButtonKind::Secondary, !host.playing)) MakeNewDialog();
        const float fileW = std::min(260.f, top.w * 0.4f);
        const std::wstring fileName = ref_.Empty() ? Tr(L"(会話がありません)") : host_->AssetFile(ref_).filename().wstring();
        if (w::ComboBox(c, "dlg.file", {top.x, top.y, fileW, top.h}, fileName, !files_.empty()).clicked) Open(MenuFor::File, top.x, top.Bottom() + 2);
        const float langX = top.x + fileW + 8;
        Label(c, {langX, top.y, 80, top.h}, Tr(L"書く言語"), theme::TextDim);
        if (w::ComboBox(c, "dlg.lang", {langX + 80, top.y, 170, top.h}, game_ui::LanguageLabel(langs_[lang_])).clicked) {
            Open(MenuFor::Language, langX + 80, top.Bottom() + 2);
        }

        if (ref_.Empty()) {
            Note(c, {r.x + 24, top.Bottom() + 20, r.w - 48, 80},
                 Tr(L"会話のファイルがまだありません。「＋ 新しい会話」で Assets/Dialogs に作ります。スクリプトの rm::DialogRef の欄にドラッグし、rm::Dialog::Start(talk, self) で始めます"));
            Menus(c);
            return;
        }
        Load();
        if (!dialog_) {
            Note(c, {r.x + 24, top.Bottom() + 20, r.w - 48, 60}, TrF(L"会話のファイルを読めません: {}", Utf8ToWide(loadError_)));
            Menus(c);
            return;
        }

        // 中身: 話す人、そのあと行 (上から順に実行)。
        const Rect view{r.x + kPad, top.Bottom() + 8, r.w - 2 * kPad, std::max(0.f, r.Bottom() - kPad - (top.Bottom() + 8))};
        const float contentH = ContentHeight();
        const float scroll = w::BeginScroll(c, "dlg.rows", view, contentH);
        c.PushClip(view);
        float y = view.y - scroll;
        y = DrawSpeakers(c, view, y);
        y += 8;
        DrawLines(c, view, y);
        c.PopClip();
        w::EndScroll(c, "dlg.rows", view, contentH);
        Menus(c);
    }

private:
    // --- ファイル ---------------------------------------------------------------------------------

    void Scan(std::chrono::steady_clock::time_point now) {
        scanned_ = now;
        files_.clear();
        const fs::path assets = host_->GetProject().AssetsDir();
        std::error_code ec;
        std::vector<fs::path> found;
        for (fs::recursive_directory_iterator it(assets, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            std::wstring ext = it->path().extension().wstring();
            for (wchar_t& ch : ext) ch = static_cast<wchar_t>(towlower(ch));
            if (ext == L".rmdialog") found.push_back(it->path());
        }
        std::sort(found.begin(), found.end());
        for (const fs::path& f : found) {
            const AssetRef ref = host_->AssetOf(f);
            if (!ref.Empty()) files_.push_back(ref);
        }
    }

    void Load() {
        const auto bytes = host_->AssetContent(ref_);
        if (!bytes) {
            dialog_.reset();
            loadError_ = TrU8("ファイルが見つかりません");
            return;
        }
        if (dialog_ && *bytes == bytes_ && loadedRef_ == ref_) return;
        bytes_ = *bytes;
        loadedRef_ = ref_;
        std::string err;
        auto d = ReadDialog(*bytes, &err);
        if (!d) {
            dialog_.reset();
            loadError_ = err;
            return;
        }
        dialog_ = std::move(*d);
    }

    // 会話のファイルを変える (Undo の 1 件。`merge` != 0: 同じ鍵の間は 1 件)。`change` が false: 何もしない。
    void Edit(std::string label, uint64_t merge, const std::function<bool(Dialog&)>& change) {
        if (!host_ || ref_.Empty()) return;
        const auto bytes = host_->AssetContent(ref_);
        if (!bytes) return;
        reflect::Unknowns unknowns;
        std::string err;
        auto d = ReadDialog(*bytes, &err, &unknowns);
        if (!d) {
            log::Warn("会話のファイルを読めないので、変えられません: {}", err);
            return;
        }
        if (!change(*d)) return;
        std::string after = WriteDialog(*d, &unknowns);
        if (after == *bytes) return;
        host_->History().Push(std::make_unique<editor::AssetContentCommand>(*host_, ref_, *bytes, std::move(after), std::move(label), merge), false);
        Load();
    }

    uint64_t Gesture(ui::Context& c, const std::string& key) {
        const ui::Id id = c.MakeId(key);
        if (held_ != id || c.Focused() != id) {
            held_ = id;
            ++gesture_;
        }
        const uint64_t k = editor::AssetContentCommand::MergeKey(key) ^ (gesture_ * 0x9E3779B97F4A7C15ull);
        return k == 0 ? 1 : k;
    }

    // 文字の欄 1 つ (打つと、その欄に打っている間は Undo の 1 件)。
    void Field(ui::Context& c, const std::string& id, const Rect& r, std::string value, const std::wstring& placeholder,
               const std::function<bool(Dialog&, const std::string&)>& apply) {
        if (r.w < 12) return;
        if (!w::TextField(c, id, r, value, placeholder)) return;
        const uint64_t merge = Gesture(c, id);
        Edit(TrU8("会話を変更"), merge, [&](Dialog& d) { return apply(d, value); });
    }

    // 数の欄 (打っている間はその文字のまま)。
    void NumberBox(ui::Context& c, const std::string& id, const Rect& r, float value, const std::function<bool(Dialog&, float)>& apply) {
        if (r.w < 12) return;
        std::string& text = numberText_[id];
        if (!w::NumberField(c, id, r, value, -1e9f, 1e9f, text)) return;
        const uint64_t merge = Gesture(c, id);
        Edit(TrU8("会話を変更"), merge, [&](Dialog& d) { return apply(d, value); });
    }

    // 言語ごとの文の、書く言語の欄。
    void TextsField(ui::Context& c, const std::string& id, const Rect& r, const std::vector<TextInLanguage>& texts,
                    const std::function<std::vector<TextInLanguage>*(Dialog&)>& where) {
        const std::string& lang = langs_[lang_];
        const std::string* now = game_ui::TextFor(texts, lang);
        // 未訳: ほかの言語の文を薄く見せる。
        std::wstring placeholder = Tr(L"(未訳)");
        if (const std::string* other = game_ui::PickText(texts, lang, langs_); other && (!now || now->empty())) placeholder = Utf8ToWide(*other);
        Field(c, id, r, now ? *now : std::string(), placeholder, [&](Dialog& d, const std::string& v) {
            std::vector<TextInLanguage>* t = where(d);
            if (!t) return false;
            game_ui::SetTextFor(*t, lang, v);
            return true;
        });
    }

    void MakeNewDialog() {
        const fs::path dir = host_->GetProject().AssetsDir() / L"Dialogs";
        std::error_code ec;
        fs::create_directories(dir, ec);
        const std::wstring base = Tr(L"新しい会話");
        fs::path file;
        for (int n = 1; n < 1000; ++n) {
            file = dir / ((n == 1 ? base : std::format(L"{} {}", base, n)) + L".rmdialog");
            if (!fs::exists(file, ec)) break;
        }
        const editor::AssetFileType* type = editor::FileTypeFor(host_->Registry(), ".rmdialog");
        const std::string bytes = type && type->fresh ? type->fresh() : WriteDialog({});
        std::string err;
        if (!platform::WriteFileAtomic(file, bytes, &err)) {
            log::Error("会話のファイルを作れません ({}): {}", PathToUtf8(file.wstring()), err);
            return;
        }
        const AssetRef ref = host_->AssetOf(file);
        if (ref.Empty()) {
            log::Warn("会話のファイルを作りましたが、アセットとして読めません: {}", PathToUtf8(file.wstring()));
            return;
        }
        ref_ = ref;
        files_.clear();  // 次に描くときにさがし直す
        log::Info("会話のファイルを作りました: {}", PathToUtf8(file.wstring()));
    }

    // --- 高さ ---------------------------------------------------------------------------------------

    static float LineHeight(const DialogLine& l) {
        if (l.kind == DialogLineKind::Choice) return kRow * static_cast<float>(l.options.size() + 2);
        return kRow;
    }
    float ContentHeight() const {
        float h = kRow * static_cast<float>(dialog_->speakers.size() + 2) + 8;
        for (const DialogLine& l : dialog_->lines) h += LineHeight(l);
        return h + kRow + 8;
    }

    // --- 話す人 -------------------------------------------------------------------------------------

    float DrawSpeakers(ui::Context& c, const Rect& view, float y) {
        Label(c, {view.x + 4, y, view.w - 8, kRow}, TrF(L"話す人 ({})", dialog_->speakers.size()), theme::TextDim, true);
        y += kRow;
        for (size_t i = 0; i < dialog_->speakers.size(); ++i) {
            const DialogSpeaker s = dialog_->speakers[i];
            const std::string base = "dlg.sp." + std::to_string(i) + ".";
            const Rect line{view.x, y, view.w, kRow};
            w::DrawRow(c, line, {.hovered = c.IsHovered(line), .flat = true});
            float x = view.x + kIndexW;
            Field(c, base + "id", {x, y + 3, 120, kRow - 6}, s.id, Tr(L"記号"), [i](Dialog& d, const std::string& v) {
                if (i >= d.speakers.size()) return false;
                d.speakers[i].id = v;
                return true;
            });
            x += 120 + kGap;
            const float nameW = std::max(60.f, view.Right() - kToolsW - x - kGap);
            TextsField(c, base + "name", {x, y + 3, nameW, kRow - 6}, s.name, [i](Dialog& d) { return i < d.speakers.size() ? &d.speakers[i].name : nullptr; });
            if (w::IconButton(c, base + "del", {view.Right() - 26, y + 3, 24, kRow - 6}, w::Icon::Trash)) {
                Edit(TrU8("話す人を消す"), 0, [i](Dialog& d) {
                    if (i >= d.speakers.size()) return false;
                    d.speakers.erase(d.speakers.begin() + static_cast<std::ptrdiff_t>(i));
                    return true;
                });
            }
            y += kRow;
        }
        const std::wstring add = Tr(L"＋ 話す人");
        if (w::Button(c, "dlg.sp.add", {view.x + kIndexW, y + 2, w::ButtonWidth(c, add), kRow - 4}, add)) {
            Edit(TrU8("話す人を足す"), 0, [](Dialog& d) {
                DialogSpeaker s;
                s.id = "speaker" + std::to_string(d.speakers.size() + 1);
                d.speakers.push_back(std::move(s));
                return true;
            });
        }
        return y + kRow;
    }

    // --- 行 -----------------------------------------------------------------------------------------

    void DrawLines(ui::Context& c, const Rect& view, float y) {
        Label(c, {view.x + 4, y, view.w - 8, kRow}, TrF(L"行 ({}。上から順に実行します)", dialog_->lines.size()), theme::TextDim, true);
        y += kRow;
        w::Separator(c, view.x, y, view.w);
        for (size_t i = 0; i < dialog_->lines.size(); ++i) {
            const DialogLine line = dialog_->lines[i];  // (編集で中身が変わっても、この行を描き終えるまで同じ物)
            const float h = LineHeight(line);
            if (y + h >= view.y && y <= view.Bottom()) DrawLine(c, view, y, i, line);
            y += h;
        }
        const std::wstring add = Tr(L"＋ 行");
        if (w::Button(c, "dlg.line.add", {view.x + kIndexW, y + 4, w::ButtonWidth(c, add), kRow - 6}, add)) {
            Edit(TrU8("会話の行を足す"), 0, [](Dialog& d) {
                d.lines.push_back(DialogLine{});
                return true;
            });
        }
        if (dialog_->lines.empty()) Note(c, {view.x + kIndexW, y + kRow + 4, view.w - kIndexW, 60}, Tr(L"まだ行がありません。「＋ 行」で足し、種類 (話す・選ぶ・もし …) を選びます"));
    }

    void DrawLine(ui::Context& c, const Rect& view, float y, size_t i, const DialogLine& line) {
        const std::string base = "dlg.l." + std::to_string(i) + ".";
        const Rect row{view.x, y, view.w, kRow};
        w::DrawRow(c, row, {.hovered = c.IsHovered(row), .flat = true});
        Label(c, {view.x + 4, y, kIndexW - 6, kRow}, std::to_wstring(i + 1), theme::TextFaint);
        // 種類。
        const int kind = static_cast<int>(line.kind);
        if (w::ComboBox(c, base + "kind", {view.x + kIndexW, y + 3, kKindW, kRow - 6}, Tr(kKindLabels[kind])).clicked) {
            menuLine_ = i;
            Open(MenuFor::Kind, view.x + kIndexW, y + kRow);
        }
        float x = view.x + kIndexW + kKindW + kGap;
        const float right = view.Right() - kToolsW - kGap;
        auto rest = [&] { return std::max(40.f, right - x); };
        auto put = [&](float width) {
            const Rect r{x, y + 3, std::min(width, std::max(0.f, right - x)), kRow - 6};
            x += width + kGap;
            return r;
        };
        auto text = [&](const char* name, float width, const std::string& value, const std::wstring& placeholder, std::string DialogLine::*member) {
            Field(c, base + name, put(width), value, placeholder, [i, member](Dialog& d, const std::string& v) {
                if (i >= d.lines.size()) return false;
                d.lines[i].*member = v;
                return true;
            });
        };
        auto arrow = [&] { Label(c, put(18), L"→", theme::TextDim); };
        switch (line.kind) {
            case DialogLineKind::Say: {
                text("speaker", 110, line.speaker, Tr(L"話す人"), &DialogLine::speaker);
                TextsField(c, base + "text", put(rest()), line.text, [i](Dialog& d) { return i < d.lines.size() ? &d.lines[i].text : nullptr; });
                break;
            }
            case DialogLineKind::Choice: Label(c, put(rest()), Tr(L"選択肢 (条件の合う物だけ出ます)"), theme::TextDim); break;
            case DialogLineKind::If: break;  // (下で)
            case DialogLineKind::Set: {
                text("var", 130, line.variable, Tr(L"変数"), &DialogLine::variable);
                if (w::ComboBox(c, base + "change", put(150), Tr(kChangeLabels[static_cast<int>(line.change)])).clicked) {
                    menuLine_ = i;
                    Open(MenuFor::Change, x - 156, y + kRow);
                }
                if (line.change == game_ui::UiVariableChange::Add || line.change == game_ui::UiVariableChange::Set) {
                    NumberBox(c, base + "amount", put(80), line.amount, [i](Dialog& d, float v) {
                        if (i >= d.lines.size()) return false;
                        d.lines[i].amount = v;
                        return true;
                    });
                }
                if (line.change == game_ui::UiVariableChange::Set) text("value", std::min(200.f, rest()), line.value, Tr(L"文字の変数に入れる文字"), &DialogLine::value);
                break;
            }
            case DialogLineKind::Event: {
                text("event", 150, line.event, Tr(L"イベントの名前"), &DialogLine::event);
                NumberBox(c, base + "amount", put(80), line.amount, [i](Dialog& d, float v) {
                    if (i >= d.lines.size()) return false;
                    d.lines[i].amount = v;
                    return true;
                });
                text("value", std::min(200.f, rest()), line.value, Tr(L"e.text"), &DialogLine::value);
                break;
            }
            case DialogLineKind::Mark: text("mark", 180, line.mark, Tr(L"印の名前"), &DialogLine::mark); break;
            case DialogLineKind::Jump:
                arrow();
                text("to", 180, line.to, Tr(L"行き先の印"), &DialogLine::to);
                break;
            case DialogLineKind::End: Label(c, put(rest()), Tr(L"(会話を終える)"), theme::TextFaint); break;
        }
        if (line.kind == DialogLineKind::If) {
            // もし: 変数 [比べ方] 値 → 印。
            x = view.x + kIndexW + kKindW + kGap;
            Field(c, base + "var", put(130), line.condition.variable, Tr(L"変数"), [i](Dialog& d, const std::string& v) {
                if (i >= d.lines.size()) return false;
                d.lines[i].condition.variable = v;
                return true;
            });
            if (w::ComboBox(c, base + "cmp", put(64), kCompareLabels[static_cast<int>(line.condition.compare)]).clicked) {
                menuLine_ = i;
                Open(MenuFor::Compare, x - 70, y + kRow);
            }
            if (line.condition.compare != DialogCompare::On && line.condition.compare != DialogCompare::Off) {
                Field(c, base + "value", put(100), line.condition.value, Tr(L"値"), [i](Dialog& d, const std::string& v) {
                    if (i >= d.lines.size()) return false;
                    d.lines[i].condition.value = v;
                    return true;
                });
            }
            arrow();
            text("to", std::min(160.f, rest()), line.to, Tr(L"行き先の印"), &DialogLine::to);
        }
        // 行の道具: 上へ・下へ・消す。
        const float tx = view.Right() - kToolsW;
        if (w::IconButton(c, base + "up", {tx, y + 3, 24, kRow - 6}, w::Icon::ChevronUp, i > 0)) Move(i, -1);
        if (w::IconButton(c, base + "down", {tx + 26, y + 3, 24, kRow - 6}, w::Icon::ChevronDown, i + 1 < dialog_->lines.size())) Move(i, 1);
        if (w::IconButton(c, base + "del", {tx + 52, y + 3, 24, kRow - 6}, w::Icon::Trash)) {
            Edit(TrU8("会話の行を消す"), 0, [i](Dialog& d) {
                if (i >= d.lines.size()) return false;
                d.lines.erase(d.lines.begin() + static_cast<std::ptrdiff_t>(i));
                return true;
            });
        }
        if (line.kind == DialogLineKind::Choice) DrawOptions(c, view, y + kRow, i, line);
    }

    void DrawOptions(ui::Context& c, const Rect& view, float y, size_t i, const DialogLine& line) {
        const float left = view.x + kIndexW + kKindW + kGap;
        const float right = view.Right() - kToolsW - kGap;
        for (size_t o = 0; o < line.options.size(); ++o) {
            const DialogOption& opt = line.options[o];
            const std::string base = "dlg.l." + std::to_string(i) + ".o" + std::to_string(o) + ".";
            float x = left;
            Label(c, {x - 22, y, 20, kRow}, std::format(L"{}.", o + 1), theme::TextFaint);
            const float textW = std::max(80.f, (right - left) - 18 - 140 - 2 * kGap);
            TextsField(c, base + "text", {x, y + 3, textW, kRow - 6}, opt.text, [i, o](Dialog& d) -> std::vector<TextInLanguage>* {
                return i < d.lines.size() && o < d.lines[i].options.size() ? &d.lines[i].options[o].text : nullptr;
            });
            x += textW + kGap;
            Label(c, {x, y, 18, kRow}, L"→", theme::TextDim);
            x += 18 + kGap;
            Field(c, base + "to", {x, y + 3, 140, kRow - 6}, opt.to, Tr(L"行き先の印"), [i, o](Dialog& d, const std::string& v) {
                if (i >= d.lines.size() || o >= d.lines[i].options.size()) return false;
                d.lines[i].options[o].to = v;
                return true;
            });
            const float tx = view.Right() - kToolsW;
            // 条件はインスペクターで (この欄は「条件あり」の印だけ)。
            if (opt.useCondition) {
                w::DrawIcon(c, {tx, y + 5, 22, kRow - 10}, w::Icon::Warning, theme::TextDim);
                if (c.IsHovered({tx, y, 24, kRow})) w::Tooltip(c, TrF(L"条件: {} が合うときだけ出ます (アセットのパネルでファイルを選び、インスペクターで変えます)", Utf8ToWide(opt.condition.variable)));
            }
            if (w::IconButton(c, base + "del", {tx + 52, y + 3, 24, kRow - 6}, w::Icon::Trash)) {
                Edit(TrU8("選択肢を消す"), 0, [i, o](Dialog& d) {
                    if (i >= d.lines.size() || o >= d.lines[i].options.size()) return false;
                    d.lines[i].options.erase(d.lines[i].options.begin() + static_cast<std::ptrdiff_t>(o));
                    return true;
                });
            }
            y += kRow;
        }
        const std::wstring add = Tr(L"＋ 選択肢");
        if (w::Button(c, "dlg.l." + std::to_string(i) + ".oadd", {left, y + 3, w::ButtonWidth(c, add), kRow - 6}, add)) {
            Edit(TrU8("選択肢を足す"), 0, [i](Dialog& d) {
                if (i >= d.lines.size()) return false;
                d.lines[i].options.push_back(DialogOption{});
                return true;
            });
        }
    }

    void Move(size_t i, int by) {
        Edit(TrU8("会話の行を動かす"), 0, [i, by](Dialog& d) {
            const size_t j = by < 0 ? i - 1 : i + 1;
            if (i >= d.lines.size() || j >= d.lines.size()) return false;
            std::swap(d.lines[i], d.lines[j]);
            return true;
        });
    }

    // --- メニュー -----------------------------------------------------------------------------------

    void Open(MenuFor what, float x, float y) {
        menuFor_ = what;
        menu_.OpenAt(x, y);
    }

    void Menus(ui::Context& c) {
        if (!menu_.open) return;
        std::vector<w::MenuItem> items;
        auto add = [&](std::wstring label, bool checked) {
            w::MenuItem m;
            m.label = std::move(label);
            m.checked = checked;
            items.push_back(std::move(m));
        };
        const DialogLine* line = dialog_ && menuLine_ < dialog_->lines.size() ? &dialog_->lines[menuLine_] : nullptr;
        switch (menuFor_) {
            case MenuFor::File:
                for (const AssetRef& f : files_) add(host_->AssetFile(f).filename().wstring(), f == ref_);
                break;
            case MenuFor::Language:
                for (size_t l = 0; l < langs_.size(); ++l) add(game_ui::LanguageLabel(langs_[l]), l == lang_);
                break;
            case MenuFor::Kind:
                for (int k = 0; k < 8; ++k) add(Tr(kKindLabels[k]), line && static_cast<int>(line->kind) == k);
                break;
            case MenuFor::Compare:
                for (int k = 0; k < 8; ++k) add(kCompareLabels[k], line && static_cast<int>(line->condition.compare) == k);
                break;
            case MenuFor::Change:
                for (int k = 0; k < 5; ++k) add(Tr(kChangeLabels[k]), line && static_cast<int>(line->change) == k);
                break;
            case MenuFor::None: break;
        }
        const int picked = w::MenuPopup(c, menu_, items, 240.f);
        if (picked < 0) return;
        const size_t i = menuLine_;
        switch (menuFor_) {
            case MenuFor::File:
                if (static_cast<size_t>(picked) < files_.size()) ref_ = files_[static_cast<size_t>(picked)];
                break;
            case MenuFor::Language: lang_ = static_cast<size_t>(picked); break;
            case MenuFor::Kind:
                Edit(TrU8("会話の行の種類を変える"), 0, [i, picked](Dialog& d) {
                    if (i >= d.lines.size()) return false;
                    d.lines[i].kind = static_cast<DialogLineKind>(picked);
                    // 選ぶにしたら、最初から選択肢を 2 つ (空の選ぶは何も出ない)。
                    if (d.lines[i].kind == DialogLineKind::Choice && d.lines[i].options.empty()) d.lines[i].options.resize(2);
                    return true;
                });
                break;
            case MenuFor::Compare:
                Edit(TrU8("会話を変更"), 0, [i, picked](Dialog& d) {
                    if (i >= d.lines.size()) return false;
                    d.lines[i].condition.compare = static_cast<DialogCompare>(picked);
                    return true;
                });
                break;
            case MenuFor::Change:
                Edit(TrU8("会話を変更"), 0, [i, picked](Dialog& d) {
                    if (i >= d.lines.size()) return false;
                    d.lines[i].change = static_cast<game_ui::UiVariableChange>(picked);
                    return true;
                });
                break;
            case MenuFor::None: break;
        }
    }

    editor::SoftwareHost* host_ = nullptr;
    std::vector<AssetRef> files_;
    std::chrono::steady_clock::time_point scanned_{};
    AssetRef ref_, loadedRef_;
    std::string bytes_;
    std::optional<Dialog> dialog_;
    std::string loadError_;
    std::vector<std::string> langs_;
    size_t lang_ = 0;
    w::Popup menu_;
    MenuFor menuFor_ = MenuFor::None;
    size_t menuLine_ = 0;
    std::map<std::string, std::string> numberText_;
    ui::Id held_ = 0;
    uint64_t gesture_ = 0;
};

}  // namespace

std::unique_ptr<game_production::SceneView> CreateDialogPanel() { return std::make_unique<DialogPanel>(); }

}  // namespace rm::game_dialog
