#include "rm_engine/game_dialog/runtime/Dialog.h"

#include "base/Json.h"
#include "rm_engine/game_ui/runtime/UiService.h"

#include <charconv>
#include <cmath>
#include <format>

namespace rm::game_dialog {

using game_production::GlobalStore;
using game_production::GlobalType;
using game_production::GlobalValue;

std::optional<Dialog> ReadDialog(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kDialogKind) {
        if (error) *error = "会話のファイルではありません";
        return std::nullopt;
    }
    DialogFile file;
    reflect::Unknowns u;
    reflect::Load(file, *v, &u);
    if (unknowns) *unknowns = std::move(u);
    return Dialog{std::move(file.speakers), std::move(file.lines)};
}

std::string WriteDialog(const Dialog& dialog, const reflect::Unknowns* unknowns) {
    DialogFile file;
    file.kind = kDialogKind;
    file.speakers = dialog.speakers;
    file.lines = dialog.lines;
    return json::Write(reflect::Save(file, unknowns));
}

const DialogSpeaker* FindSpeaker(const Dialog& d, std::string_view id) {
    if (id.empty()) return nullptr;
    for (const DialogSpeaker& s : d.speakers) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

int FindMark(const Dialog& d, std::string_view name) {
    if (name.empty()) return -1;
    for (size_t i = 0; i < d.lines.size(); ++i) {
        if (d.lines[i].kind == DialogLineKind::Mark && d.lines[i].mark == name) return static_cast<int>(i);
    }
    return -1;
}

namespace {

std::optional<double> Number(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    if (!text.empty() && text.front() == '+') text.remove_prefix(1);
    double v = 0;
    const auto r = std::from_chars(text.data(), text.data() + text.size(), v);
    if (text.empty() || r.ec != std::errc() || r.ptr != text.data() + text.size()) return std::nullopt;
    return v;
}

template <class T>
bool Compare(DialogCompare how, const T& a, const T& b) {
    switch (how) {
        case DialogCompare::Equal: return a == b;
        case DialogCompare::NotEqual: return a != b;
        case DialogCompare::Less: return a < b;
        case DialogCompare::LessOrEqual: return a <= b;
        case DialogCompare::Greater: return a > b;
        case DialogCompare::GreaterOrEqual: return a >= b;
        case DialogCompare::On:
        case DialogCompare::Off: break;
    }
    return false;
}

}  // namespace

bool TestCondition(const DialogCondition& c, const GlobalStore* globals) {
    const GlobalValue* v = globals ? globals->Find(c.variable) : nullptr;
    if (!v) return false;
    if (c.compare == DialogCompare::On || c.compare == DialogCompare::Off) {
        if (v->type != GlobalType::Bool && v->type != GlobalType::Int && v->type != GlobalType::Float) return false;
        return (v->v[0] != 0) == (c.compare == DialogCompare::On);
    }
    switch (v->type) {
        case GlobalType::String: return Compare<std::string_view>(c.compare, v->s, c.value);
        case GlobalType::Bool: {
            // ON / OFF の変数を = で: "true" / "1" / "on" (大小を見ない) が ON。
            std::string lower;
            for (const char ch : c.value) lower += static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch);
            const bool want = lower == "true" || lower == "1" || lower == "on";
            return Compare<bool>(c.compare, v->v[0] != 0, want);
        }
        case GlobalType::Int:
        case GlobalType::Float: {
            const auto n = Number(c.value);
            return n && Compare<double>(c.compare, v->v[0], *n);
        }
        case GlobalType::Vec2:
        case GlobalType::Vec3: break;
    }
    return false;
}

std::string DialogText(std::span<const game_ui::TextInLanguage> texts, std::string_view lang, const game_ui::TextBook* book, const GlobalStore* globals) {
    static const std::vector<std::string> kNone;
    const std::vector<std::string>& order = book ? book->Fallback() : kNone;
    const std::string* picked = game_ui::PickText(texts, lang, order);
    if (!picked) {
        // 今の言語にも一覧の言語にも無い: 書いてある最初の文 (何も出ないより良い)。
        for (const game_ui::TextInLanguage& t : texts) {
            if (!t.text.empty()) {
                picked = &t.text;
                break;
            }
        }
    }
    if (!picked) return {};
    std::string text = *picked;
    if (text.size() > 1 && text[0] == '@') {
        const std::string_view key = std::string_view(text).substr(1);
        const std::string* fromTable = book ? book->Find(key, lang) : nullptr;
        text = fromTable ? *fromTable : std::string(key);
    }
    if (!globals) return text;
    return game_ui::FillNames(text, [&](std::string_view name) -> std::optional<std::string> {
        const GlobalValue* v = globals->Find(name);
        if (!v) return std::nullopt;
        return v->type == GlobalType::String ? v->s : game_production::FormatGlobalValue(*v);
    });
}

namespace {

// 変数を変える行。
void RunSet(const DialogLine& line, GlobalStore* globals, std::vector<std::string>* warnings) {
    auto warn = [&](std::string text) {
        if (warnings) warnings->push_back(std::move(text));
    };
    GlobalValue* v = globals ? globals->Find(line.variable) : nullptr;
    if (!v) {
        warn(std::format("変数「{}」はゲームの設定の「グローバル変数」にありません", line.variable));
        return;
    }
    if (v->type == GlobalType::String) {
        if (line.change != game_ui::UiVariableChange::Set) {
            warn(std::format("文字の変数「{}」は「入れる」だけで変えられます", line.variable));
            return;
        }
        v->s = line.value;
        return;
    }
    // ON / OFF・数の変数: ボタンの「変数を変える」と同じ式。
    game_ui::UiAction a;
    a.kind = game_ui::UiActionKind::SetVariable;
    a.variable = line.variable;
    a.change = line.change;
    a.amount = line.amount;
    std::string why;
    if (!game_ui::ChangeVariable(*v, a, &why)) warn(std::format("変数「{}」: {}", line.variable, why));
}

}  // namespace

DialogStop RunDialog(const Dialog& d, int from, GlobalStore* globals, std::vector<int>* events, std::vector<std::string>* warnings) {
    auto warn = [&](std::string text) {
        if (warnings) warnings->push_back(std::move(text));
    };
    int i = std::max(from, 0);
    for (int steps = 0; steps < kDialogStepLimit; ++steps) {
        if (i >= static_cast<int>(d.lines.size())) return {};
        const DialogLine& line = d.lines[static_cast<size_t>(i)];
        auto jump = [&](const std::string& to) {
            const int mark = FindMark(d, to);
            if (mark < 0) {
                warn(std::format("{} 行目: 印「{}」がありません", i + 1, to));
                return i + 1;
            }
            return mark + 1;
        };
        switch (line.kind) {
            case DialogLineKind::Say: return {DialogStopKind::Say, i, {}};
            case DialogLineKind::Choice: {
                DialogStop stop{DialogStopKind::Choice, i, {}};
                for (size_t o = 0; o < line.options.size(); ++o) {
                    if (!line.options[o].useCondition || TestCondition(line.options[o].condition, globals)) stop.options.push_back(static_cast<int>(o));
                }
                if (!stop.options.empty()) return stop;
                ++i;  // 出せる選択肢が無い: 飛ばす
                break;
            }
            case DialogLineKind::If: i = TestCondition(line.condition, globals) ? jump(line.to) : i + 1; break;
            case DialogLineKind::Set:
                RunSet(line, globals, warnings);
                ++i;
                break;
            case DialogLineKind::Event:
                if (events) events->push_back(i);
                ++i;
                break;
            case DialogLineKind::Mark: ++i; break;
            case DialogLineKind::Jump: i = jump(line.to); break;
            case DialogLineKind::End: return {};
        }
    }
    warn(std::format("{} 行を超えて止まらないので終えました (「飛ぶ」が輪になっていませんか)", kDialogStepLimit));
    return {};
}

int AfterChoice(const Dialog& d, int line, int option, std::vector<std::string>* warnings) {
    if (line < 0 || line >= static_cast<int>(d.lines.size())) return line + 1;
    const DialogLine& l = d.lines[static_cast<size_t>(line)];
    if (option < 0 || option >= static_cast<int>(l.options.size())) return line + 1;
    const std::string& to = l.options[static_cast<size_t>(option)].to;
    if (to.empty()) return line + 1;
    const int mark = FindMark(d, to);
    if (mark < 0) {
        if (warnings) warnings->push_back(std::format("{} 行目: 印「{}」がありません", line + 1, to));
        return line + 1;
    }
    return mark + 1;
}

int CountChars(std::string_view utf8) {
    int n = 0;
    for (const char ch : utf8) {
        if ((static_cast<unsigned char>(ch) & 0xC0) != 0x80) ++n;
    }
    return n;
}

}  // namespace rm::game_dialog
