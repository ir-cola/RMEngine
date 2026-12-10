#include "rm_engine/game_ui/runtime/TextTable.h"

#include "base/Json.h"

#include <algorithm>
#include <cctype>
#include <format>

namespace rm::game_ui {

std::optional<TextTable> ReadTextTable(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kTextTableKind) {
        if (error) *error = "文字の表のファイルではありません";
        return std::nullopt;
    }
    TextTableFile file;
    reflect::Unknowns u;
    reflect::Load(file, *v, &u);
    if (unknowns) *unknowns = std::move(u);
    return TextTable{std::move(file.rows)};
}

std::string WriteTextTable(const TextTable& table, const reflect::Unknowns* unknowns) {
    TextTableFile file;
    file.kind = kTextTableKind;
    file.rows = table.rows;
    return json::Write(reflect::Save(file, unknowns));
}

bool SameLanguage(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const unsigned char x = static_cast<unsigned char>(a[i]), y = static_cast<unsigned char>(b[i]);
        const auto lower = [](unsigned char ch) { return ch < 128 ? static_cast<unsigned char>(std::tolower(ch)) : ch; };
        const auto dash = [](unsigned char ch) { return ch == '_' ? static_cast<unsigned char>('-') : ch; };  // (ja_JP も ja-JP と同じ)
        if (dash(lower(x)) != dash(lower(y))) return false;
    }
    return true;
}

std::string_view BaseLanguage(std::string_view code) {
    const size_t cut = code.find_first_of("-_");
    return cut == std::string_view::npos ? code : code.substr(0, cut);
}

namespace {

// 一覧の中の `code` (同じ → 地域を外して同じ)。無い: null。
const std::string* InList(std::span<const std::string> list, std::string_view code) {
    if (code.empty()) return nullptr;
    for (const std::string& l : list) {
        if (SameLanguage(l, code)) return &l;
    }
    const std::string_view base = BaseLanguage(code);
    for (const std::string& l : list) {
        if (SameLanguage(l, base) || SameLanguage(BaseLanguage(l), base)) return &l;
    }
    return nullptr;
}

}  // namespace

std::string PickLanguage(std::span<const std::string> list, std::string_view saved, std::string_view start, std::string_view os) {
    if (list.empty()) {
        for (std::string_view s : {saved, start, BaseLanguage(os)}) {
            if (!s.empty()) return std::string(s);
        }
        return {};
    }
    // 遊ぶ人が選んだ物は一覧にそのままあるときだけ (一覧から消された言語は選ばない)。
    for (const std::string& l : list) {
        if (!saved.empty() && SameLanguage(l, saved)) return l;
    }
    if (!start.empty()) {
        if (const std::string* l = InList(list, start)) return *l;
    }
    if (const std::string* l = InList(list, os)) return *l;
    return list.front();
}

const std::string* TextFor(std::span<const TextInLanguage> texts, std::string_view lang) {
    for (const TextInLanguage& t : texts) {
        if (SameLanguage(t.lang, lang)) return &t.text;
    }
    return nullptr;
}

void SetTextFor(std::vector<TextInLanguage>& texts, std::string_view lang, std::string text) {
    for (TextInLanguage& t : texts) {
        if (SameLanguage(t.lang, lang)) {
            t.text = std::move(text);
            return;
        }
    }
    texts.push_back({std::string(lang), std::move(text)});
}

const std::string* PickText(std::span<const TextInLanguage> texts, std::string_view lang, std::span<const std::string> fallback) {
    auto filled = [&](std::string_view l) -> const std::string* {
        const std::string* s = l.empty() ? nullptr : TextFor(texts, l);
        return s && !s->empty() ? s : nullptr;
    };
    if (const std::string* s = filled(lang)) return s;
    if (const std::string_view base = BaseLanguage(lang); base.size() != lang.size()) {
        if (const std::string* s = filled(base)) return s;
    }
    for (const std::string& l : fallback) {
        if (const std::string* s = filled(l)) return s;
    }
    return nullptr;
}

void TextBook::Clear() { rows_.clear(); }

void TextBook::Add(const TextTable& table) {
    for (const TextRow& r : table.rows) {
        if (r.key.empty()) continue;
        rows_.try_emplace(r.key, r.texts);  // (先に足した表が勝つ)
    }
}

const std::string* TextBook::Find(std::string_view key, std::string_view lang) const {
    const auto it = rows_.find(key);
    return it == rows_.end() ? nullptr : PickText(it->second, lang, fallback_);
}

bool TextBook::Has(std::string_view key) const { return rows_.find(key) != rows_.end(); }

namespace {

// {…} を読んでいく共通の所: `inner` が中身を返せば差し込み、nullopt ならそのまま残す。
std::string Fill(std::string_view pattern, const std::function<std::optional<std::string>(std::string_view inner)>& inner) {
    std::string out;
    out.reserve(pattern.size());
    for (size_t i = 0; i < pattern.size();) {
        const char ch = pattern[i];
        if ((ch == '{' || ch == '}') && i + 1 < pattern.size() && pattern[i + 1] == ch) {
            out += ch;
            i += 2;
            continue;
        }
        if (ch == '{') {
            const size_t close = pattern.find('}', i + 1);
            if (close != std::string_view::npos) {
                const std::string_view name = pattern.substr(i + 1, close - i - 1);
                if (auto v = inner(name)) {
                    out += *v;
                    i = close + 1;
                    continue;
                }
            }
        }
        out += ch;
        ++i;
    }
    return out;
}

}  // namespace

std::string FormatText(std::string_view pattern, std::span<const std::string> args) {
    return Fill(pattern, [&](std::string_view name) -> std::optional<std::string> {
        if (name.empty() || name.size() > 3 || !std::all_of(name.begin(), name.end(), [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
        size_t n = 0;
        for (const char c : name) n = n * 10 + static_cast<size_t>(c - '0');
        if (n >= args.size()) return std::nullopt;
        return args[n];
    });
}

std::string FillNames(std::string_view pattern, const std::function<std::optional<std::string>(std::string_view name)>& value) {
    return Fill(pattern, [&](std::string_view name) -> std::optional<std::string> {
        if (name.empty() || !value) return std::nullopt;
        return value(name);
    });
}

}  // namespace rm::game_ui
