#include "rm_engine/game_production/editor/OwnScript.h"

#include "editor/lang/Lang.h"

#include <algorithm>
#include <cctype>
#include <format>

namespace rm::game_production {

namespace {

bool IdentStart(char ch) { return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '_'; }
bool IdentChar(char ch) { return IdentStart(ch) || (ch >= '0' && ch <= '9'); }

bool SameIgnoringCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const auto lower = [](char ch) { return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch; };
        if (lower(a[i]) != lower(b[i])) return false;
    }
    return true;
}

std::string_view Trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// 行に分ける (改行を含めて。最後の行に改行が無くてもよい)。
std::vector<std::string_view> Lines(std::string_view text) {
    std::vector<std::string_view> out;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const size_t n = nl == std::string_view::npos ? text.size() : nl + 1;
        out.push_back(text.substr(0, n));
        text.remove_prefix(n);
    }
    return out;
}

// 識別子 `from` (とそれで始まる識別子: EasyCamera → EasyCameraKind) を `to` に。直前の "<ns>::" も外す。
std::string RenameIdentifiers(std::string_view text, std::string_view from, std::string_view to, std::string_view ns) {
    std::string out;
    out.reserve(text.size() + 64);
    const std::string qualified = ns.empty() ? std::string() : std::string(ns) + "::";
    size_t i = 0;
    while (i < text.size()) {
        if (!IdentStart(text[i]) || (i > 0 && IdentChar(text[i - 1]))) {
            out += text[i++];
            continue;
        }
        size_t end = i;
        while (end < text.size() && IdentChar(text[end])) ++end;
        const std::string_view word = text.substr(i, end - i);
        if (word.starts_with(from)) {
            // "rm::easy_controls::" が直前にあれば外す (その前が識別子の続きでないとき)。
            if (!qualified.empty() && out.size() >= qualified.size() && std::string_view(out).ends_with(qualified)) {
                const size_t at = out.size() - qualified.size();
                if (at == 0 || !(IdentChar(out[at - 1]) || out[at - 1] == ':')) out.erase(at);
            }
            out += to;
            out += word.substr(from.size());
        } else {
            out += word;
        }
        i = end;
    }
    return out;
}

}  // namespace

std::string_view ShortTypeName(std::string_view type) {
    const size_t at = type.rfind("::");
    return at == std::string_view::npos ? type : type.substr(at + 2);
}

std::string_view TypeNamespace(std::string_view type) {
    const size_t at = type.rfind("::");
    return at == std::string_view::npos ? std::string_view() : type.substr(0, at);
}

OwnNameError CheckOwnScriptName(std::string_view name, std::span<const std::string> taken) {
    if (name.empty()) return OwnNameError::Empty;
    if (name.size() > 64) return OwnNameError::TooLong;
    if (!IdentStart(name.front()) || !std::all_of(name.begin(), name.end(), IdentChar)) return OwnNameError::NotIdentifier;
    // C++ のキーワードと、スクリプトの SDK が使う名前 (rm)。
    static constexpr std::string_view kKeywords[] = {
        "alignas", "alignof", "and", "asm", "auto", "bool", "break", "case", "catch", "char", "class", "concept", "const",
        "consteval", "constexpr", "constinit", "continue", "decltype", "default", "delete", "do", "double", "else", "enum",
        "explicit", "export", "extern", "false", "float", "for", "friend", "goto", "if", "inline", "int", "long", "mutable",
        "namespace", "new", "noexcept", "not", "nullptr", "operator", "or", "private", "protected", "public", "register",
        "requires", "return", "short", "signed", "sizeof", "static", "struct", "switch", "template", "this", "throw", "true",
        "try", "typedef", "typeid", "typename", "union", "unsigned", "using", "virtual", "void", "volatile", "while", "rm"};
    if (std::find(std::begin(kKeywords), std::end(kKeywords), name) != std::end(kKeywords)) return OwnNameError::Keyword;
    // 二重の下線で始まる・下線と大文字で始まる名前は C++ の処理系のもの。
    if (name.starts_with("__") || (name.size() > 1 && name[0] == '_' && name[1] >= 'A' && name[1] <= 'Z')) return OwnNameError::Keyword;
    for (const std::string& t : taken) {
        if (SameIgnoringCase(name, t) || SameIgnoringCase(name, ShortTypeName(t))) return OwnNameError::Taken;
    }
    return OwnNameError::None;
}

std::string OwnNameErrorText(OwnNameError e) {
    switch (e) {
        case OwnNameError::None: return {};
        case OwnNameError::Empty: return editor::TrU8("名前を入れてください。");
        case OwnNameError::TooLong: return editor::TrU8("名前が長すぎます (64 文字まで)。");
        case OwnNameError::NotIdentifier: return editor::TrU8("名前は英字・数字・_ だけで、先頭は英字か _ にしてください (C++ の型の名前になります)。");
        case OwnNameError::Keyword: return editor::TrU8("C++ が使う名前なので使えません。");
        case OwnNameError::Taken: return editor::TrU8("その名前の部品かファイルがもうあります。");
    }
    return {};
}

std::string OwnScriptText(std::string_view text, std::string_view newName, const TemplateOrigin& origin) {
    static constexpr char kNoteMark[] = "\x01RM-OWN-NOTE\x01";
    const std::string_view shortName = ShortTypeName(origin.type);
    const std::string_view ns = TypeNamespace(origin.type);
    const std::string eol = text.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
    // 1. 行ごと: テンプレートの注意書きを「どこから写したか」に、名前空間の行を外す。
    std::string lines;
    bool inNote = false;
    for (const std::string_view line : Lines(text)) {
        const std::string_view t = Trim(line.ends_with('\n') ? line.substr(0, line.size() - 1) : line);
        if (t == "// RM-TEMPLATE-BEGIN") {
            inNote = true;
            continue;
        }
        if (inNote) {
            if (t == "// RM-TEMPLATE-END") {
                inNote = false;
                lines += std::string(kNoteMark) + eol;  // (名前を変えた後で、ここに「どこから写したか」を入れる)
            }
            continue;
        }
        if (!ns.empty() && (t == std::format("namespace {} {{", ns) || t == std::format("}}  // namespace {}", ns))) continue;
        lines += line;
    }
    // 2. 型の名前を新しい名前に (それで始まる名前も: EasyCameraKind → <新しい名前>Kind)。
    std::string out = RenameIdentifiers(lines, shortName, newName, ns);
    if (const size_t mark = out.find(kNoteMark); mark != std::string::npos) {
        out.replace(mark, std::string_view(kNoteMark).size(),
                    std::format("// テンプレートのスクリプト {} (プラグイン {} の版 {}) から「自分のスクリプトにする」で写しました。", origin.type, origin.plugin,
                                origin.version) +
                        eol + "// これは自分のスクリプトです: 自由に書き換えてください (プラグインを更新しても変わりません)。");
    }
    // 3. RM_SCRIPT の Label (部品を足すに出る名前) を新しい名前に。
    for (size_t at = out.find("RM_SCRIPT("); at != std::string::npos; at = out.find("RM_SCRIPT(", at + 1)) {
        const size_t label = out.find("Label=\"", at);
        const size_t close = out.find(')', at);
        if (label == std::string::npos || close == std::string::npos || label > close) continue;
        const size_t from = label + 7;
        const size_t to = out.find('"', from);
        if (to == std::string::npos || to > close) continue;
        out.replace(from, to - from, newName);
    }
    return out;
}

size_t RetypeComponents(Scene& scene, std::span<const int> ids, std::string_view from, std::string_view to,
                        reflect::Warnings* warnings, size_t* skippedPrefab) {
    size_t done = 0, skipped = 0;
    for (const int id : ids) {
        SceneEntity* e = scene.Find(id);
        if (!e) continue;
        const bool has = std::any_of(e->components.begin(), e->components.end(), [&](const Component& c) { return c.type == from; });
        if (!has) continue;
        if (e->prefab.Linked()) {
            ++skipped;
            continue;
        }
        for (Component& c : e->components) {
            if (c.type != from) continue;
            json::Value cj = Scene::SaveComponent(c);
            cj.Set("type", json::Value(std::string(to)));
            c = scene.LoadComponent(cj, true, e->data.name, warnings);
            ++done;
        }
    }
    if (skippedPrefab) *skippedPrefab = skipped;
    return done;
}

}  // namespace rm::game_production
