#include "Scanner.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <format>
#include <map>
#include <set>
#include <span>

namespace rmgen {

std::string Diagnostic::Text() const { return std::format("{}({},{}): error {}: {}", file, line, col, code, message); }

namespace {

// ---------------------------------------------------------------------------
// トークン
// ---------------------------------------------------------------------------

enum class Tok { Ident, Number, String, Char, Punct, End };

struct Token {
    Tok kind = Tok::End;
    std::string text;  // String: 引用符の間の中身を、書いたまま
    int line = 0, col = 0;
    int cond = 0;  // 中に入っている #if / #ifdef / #ifndef の数 (#if 0 の飛ばす部分: まったく読まない)
    bool Is(std::string_view s) const { return (kind == Tok::Ident || kind == Tok::Punct) && text == s; }
};

bool IsIdentStart(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
bool IsIdentChar(char c) { return IsIdentStart(c) || (c >= '0' && c <= '9'); }

std::vector<Token> Tokenize(std::string_view s, const std::string& file, std::vector<Diagnostic>& diags) {
    std::vector<Token> out;
    enum class Cond { Counted, Off };
    std::vector<Cond> conds;  // 読んでいる場所を囲む #if / #ifdef
    size_t i = 0;
    int line = 1, col = 1;
    bool lineStart = true;
    auto advance = [&](size_t n) {
        for (size_t k = 0; k < n && i < s.size(); ++k, ++i) {
            if (s[i] == '\n') {
                ++line;
                col = 1;
                lineStart = true;
            } else if (static_cast<unsigned char>(s[i]) < 0x80 || static_cast<unsigned char>(s[i]) >= 0xC0) {
                ++col;  // 文字を数える (UTF-8 の続きのバイトは数えない)
            }
        }
    };
    if (s.substr(0, 3) == "\xEF\xBB\xBF") i = 3;
    while (i < s.size()) {
        const char c = s[i];
        if (c == '\n') {
            advance(1);
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') {
            advance(1);
            continue;
        }
        if (c == '#' && lineStart) {  // プリプロセッサの行 (\ の継続つき - LF でも CRLF でも)
            std::string directive;
            while (i < s.size() && s[i] != '\n') {
                if (s[i] == '\\' && i + 2 < s.size() && s[i + 1] == '\r' && s[i + 2] == '\n') {
                    advance(3);  // (CRLF: 2026-11-19 - 前は \r で行が終わり、次の行がコードとして読まれた)
                    directive += ' ';
                    continue;
                }
                if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == '\n') {
                    advance(2);
                    directive += ' ';
                    continue;
                }
                directive += s[i];
                advance(1);
            }
            // #if 0 ... (#else ...) #endif: コンパイルされない部分は読まない。それ以外の #if / #ifdef は
            // 数える (Token::cond) - その中のフィールドはエラー (RM0014)。
            std::string_view d(directive);
            d.remove_prefix(1);
            while (!d.empty() && (d.front() == ' ' || d.front() == '\t')) d.remove_prefix(1);
            size_t w = 0;
            while (w < d.size() && IsIdentChar(d[w])) ++w;
            const std::string_view word = d.substr(0, w);
            std::string_view rest = d.substr(w);
            while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
            while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\t' || rest.back() == '\r')) rest.remove_suffix(1);
            if (word == "if" && (rest == "0" || rest.starts_with("0 ") || rest.starts_with("0/"))) {
                conds.push_back(Cond::Off);
            } else if (word == "if" || word == "ifdef" || word == "ifndef") {
                conds.push_back(Cond::Counted);
            } else if ((word == "else" || word == "elif") && !conds.empty() && conds.back() == Cond::Off) {
                conds.back() = Cond::Counted;  // (#if 0 の別の部分: たぶんコンパイルされる)
            } else if (word == "endif" && !conds.empty()) {
                conds.pop_back();
            }
            continue;
        }
        if (std::find(conds.begin(), conds.end(), Cond::Off) != conds.end()) {  // #if 0: 読まない
            advance(1);
            lineStart = false;
            continue;
        }
        lineStart = false;
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            while (i < s.size() && s[i] != '\n') advance(1);
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            advance(2);
            while (i < s.size() && !(s[i] == '*' && i + 1 < s.size() && s[i + 1] == '/')) advance(1);
            advance(2);
            continue;
        }
        Token t;
        t.line = line;
        t.col = col;
        // 生文字列 R"区切り( ... )区切り" (前に L / u / U / u8 が付いてもよい): 中の " や改行では終わらない。前は R を
        // 名前、続きを普通の文字列として読み、中に " や改行があると RM0007 が出るか、後ろのトークンがずれた (2026-12-04)。
        // 中身は読まない 1 つのリテラルとして渡す (Tok::Char と同じ扱い: エスケープの決まりが普通の文字列と違うので、
        // 属性の値には使えないままにする)。
        {
            size_t r = i;
            if (s.substr(r, 2) == "u8") {
                r += 2;
            } else if (s[r] == 'L' || s[r] == 'u' || s[r] == 'U') {
                r += 1;
            }
            if (r + 1 < s.size() && s[r] == 'R' && s[r + 1] == '"') {
                size_t open = r + 2;  // 区切りは 16 文字まで。空白・括弧・\ は入らない
                while (open < s.size() && open - (r + 2) <= 16 && s[open] != '(' && s[open] != ')' && s[open] != '"' &&
                       s[open] != '\\' && s[open] != ' ' && s[open] != '\n') {
                    ++open;
                }
                if (open < s.size() && s[open] == '(') {
                    const std::string close = ")" + std::string(s.substr(r + 2, open - (r + 2))) + "\"";
                    const size_t at = s.find(close, open + 1);
                    if (at == std::string_view::npos) {
                        diags.push_back({file, t.line, t.col, "RM0007", "文字列が閉じていません"});
                        advance(s.size() - i);
                    } else {
                        advance(at + close.size() - i);
                    }
                    t.kind = Tok::Char;
                    t.cond = static_cast<int>(conds.size());
                    out.push_back(std::move(t));
                    continue;
                }
            }
        }
        size_t prefix = std::string_view::npos;  // u8"..." / L"..." は普通の文字列として読む
        if (c == '"') {
            prefix = 0;
        } else if ((c == 'L' || c == 'u' || c == 'U') && i + 1 < s.size() && s[i + 1] == '"') {
            prefix = 1;
        } else if (c == 'u' && i + 2 < s.size() && s[i + 1] == '8' && s[i + 2] == '"') {
            prefix = 2;
        }
        if (prefix != std::string_view::npos) {
            advance(prefix + 1);
            const size_t start = i;
            while (i < s.size() && s[i] != '"' && s[i] != '\n') {
                if (s[i] == '\\') advance(1);
                advance(1);
            }
            t.kind = Tok::String;
            t.text = std::string(s.substr(start, i - start));
            if (i >= s.size() || s[i] != '"') {
                diags.push_back({file, t.line, t.col, "RM0007", "文字列が閉じていません"});
            } else {
                advance(1);
            }
            t.cond = static_cast<int>(conds.size());
            out.push_back(std::move(t));
            continue;
        }
        if (c == '\'') {
            advance(1);
            while (i < s.size() && s[i] != '\'' && s[i] != '\n') {
                if (s[i] == '\\') advance(1);
                advance(1);
            }
            advance(1);
            t.kind = Tok::Char;
            t.cond = static_cast<int>(conds.size());
            out.push_back(std::move(t));
            continue;
        }
        if (IsIdentStart(c)) {
            const size_t start = i;
            while (i < s.size() && IsIdentChar(s[i])) advance(1);
            t.kind = Tok::Ident;
            t.text = std::string(s.substr(start, i - start));
            t.cond = static_cast<int>(conds.size());
            out.push_back(std::move(t));
            continue;
        }
        if ((c >= '0' && c <= '9') || (c == '.' && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9')) {
            const size_t start = i;
            while (i < s.size() && (IsIdentChar(s[i]) || s[i] == '.' || s[i] == '\'' ||
                                    ((s[i] == '+' || s[i] == '-') && (s[i - 1] == 'e' || s[i - 1] == 'E')))) {
                advance(1);
            }
            t.kind = Tok::Number;
            t.text = std::string(s.substr(start, i - start));
            t.cond = static_cast<int>(conds.size());
            out.push_back(std::move(t));
            continue;
        }
        t.kind = Tok::Punct;
        if (c == ':' && i + 1 < s.size() && s[i + 1] == ':') {
            t.text = "::";
            advance(2);
        } else {
            t.text = std::string(1, c);
            advance(1);
        }
        t.cond = static_cast<int>(conds.size());
        out.push_back(std::move(t));
    }
    Token end;
    end.line = line;
    end.col = col;
    out.push_back(end);
    return out;
}

// ---------------------------------------------------------------------------
// パーサー
// ---------------------------------------------------------------------------

bool IsTypeMacro(const Token& t) { return t.Is("RM_STRUCT") || t.Is("RM_COMPONENT") || t.Is("RM_SCRIPT"); }
bool IsFieldMacro(const Token& t) { return t.Is("RM_PROPERTY") || t.Is("RM_TRANSIENT"); }

class Parser {
public:
    Parser(std::vector<Token> toks, const std::string& file, std::vector<Diagnostic>& diags)
        : t_(std::move(toks)), file_(file), diags_(diags) {}

    void Run(Header& h) {
        struct Frame {
            bool ns;
            size_t nsParts;
        };
        std::vector<Frame> frames;
        while (Cur().kind != Tok::End) {
            const Token& tk = Cur();
            if (tk.Is("namespace")) {
                ++p_;
                std::vector<std::string> parts;
                while (Cur().kind == Tok::Ident || Cur().Is("::")) {
                    if (Cur().kind == Tok::Ident && Cur().text != "inline") parts.push_back(Cur().text);
                    ++p_;
                }
                if (Cur().Is("=")) {  // namespace alias
                    SkipTo(";");
                    continue;
                }
                if (Cur().Is("{")) {
                    ++p_;
                    for (auto& part : parts) ns_.push_back(part);
                    frames.push_back({true, parts.size()});
                }
                continue;
            }
            if (tk.Is("{")) {
                frames.push_back({false, 0});
                ++p_;
                continue;
            }
            if (tk.Is("}")) {
                if (!frames.empty()) {
                    if (frames.back().ns) ns_.resize(ns_.size() - frames.back().nsParts);
                    frames.pop_back();
                }
                ++p_;
                continue;
            }
            if (IsTypeMacro(tk)) {
                ParseStruct(h);
                continue;
            }
            if (tk.Is("RM_ENUM")) {
                ParseEnum(h);
                continue;
            }
            if (IsFieldMacro(tk) || tk.Is("RM_ITEM")) {
                Error(tk, "RM0005", std::format("{} は RM_STRUCT / RM_ENUM の中でだけ使えます", tk.text));
                ++p_;
                continue;
            }
            ++p_;
        }
    }

private:
    const Token& Cur() const { return t_[std::min(p_, t_.size() - 1)]; }
    const Token& Peek(size_t n) const { return t_[std::min(p_ + n, t_.size() - 1)]; }

    void Error(const Token& at, const char* code, std::string msg) { diags_.push_back({file_, at.line, at.col, code, std::move(msg)}); }

    void SkipTo(std::string_view punct) {
        int depth = 0;
        while (Cur().kind != Tok::End) {
            if (Cur().Is("{") || Cur().Is("(")) ++depth;
            if (Cur().Is("}") || Cur().Is(")")) {
                if (depth == 0) return;
                --depth;
            }
            if (depth == 0 && Cur().Is(punct)) {
                ++p_;
                return;
            }
            ++p_;
        }
    }

    // 開き括弧から、その相手の閉じ括弧の直後まで。
    void SkipBalanced() {
        const std::string open = Cur().text;
        const std::string close = open == "{" ? "}" : open == "(" ? ")" : "]";
        int depth = 0;
        while (Cur().kind != Tok::End) {
            if (Cur().Is(open)) ++depth;
            if (Cur().Is(close) && --depth == 0) {
                ++p_;
                return;
            }
            ++p_;
        }
    }

    bool Expect(std::string_view s, const char* what) {
        if (Cur().Is(s)) {
            ++p_;
            return true;
        }
        Error(Cur(), "RM0007", std::format("ここには {} が必要です", what));
        return false;
    }

    std::string Ns() const {
        std::string s;
        for (const auto& part : ns_) s += (s.empty() ? "" : "::") + part;
        return s;
    }

    // ( key, key = "text", key = -1.5 ... )
    std::vector<Attr> ParseAttrs() {
        std::vector<Attr> attrs;
        if (!Expect("(", "(")) return attrs;
        while (!Cur().Is(")") && Cur().kind != Tok::End) {
            if (Cur().kind != Tok::Ident) {
                Error(Cur(), "RM0003", "属性はキーの名前から書いてください (例: Label=\"名前\")");
                SkipBalancedArgs();
                return attrs;
            }
            Attr a;
            a.key = Cur().text;
            a.line = Cur().line;
            a.col = Cur().col;
            ++p_;
            if (Cur().Is("=")) {
                ++p_;
                std::string sign;
                if (Cur().Is("-") || Cur().Is("+")) {
                    sign = Cur().text == "-" ? "-" : "";
                    ++p_;
                }
                if (Cur().kind == Tok::String && sign.empty()) {
                    a.kind = Attr::Kind::String;
                    a.value = Cur().text;
                } else if (Cur().kind == Tok::Number) {
                    a.kind = Attr::Kind::Number;
                    a.value = sign + Cur().text;
                } else if (Cur().kind == Tok::Ident && sign.empty()) {
                    a.kind = Attr::Kind::Ident;
                    a.value = Cur().text;
                } else {
                    Error(Cur(), "RM0003", std::format("{} の値は文字列か数値のリテラルで書いてください", a.key));
                }
                ++p_;
            }
            attrs.push_back(std::move(a));
            if (Cur().Is(",")) {
                ++p_;
            } else if (!Cur().Is(")")) {
                Error(Cur(), "RM0003", "属性の区切りは , です (値に式や定数の名前は書けません。数値のリテラルだけです)");
                SkipBalancedArgs();
                return attrs;
            }
        }
        Expect(")", ")");
        return attrs;
    }

    void SkipBalancedArgs() {
        int depth = 1;
        while (Cur().kind != Tok::End && depth > 0) {
            if (Cur().Is("(")) ++depth;
            if (Cur().Is(")")) --depth;
            ++p_;
        }
    }

    // キーが、マクロの受け付けるものかどうかを調べる。
    void CheckAttrs(const std::vector<Attr>& attrs, std::string_view macro) {
        struct Rule {
            std::string_view key;
            Attr::Kind kind;
        };
        static const Rule kProperty[] = {{"Edit", Attr::Kind::Flag},       {"ReadOnly", Attr::Kind::Flag},
                                         {"Label", Attr::Kind::String},    {"Tooltip", Attr::Kind::String},
                                         {"Min", Attr::Kind::Number},      {"Max", Attr::Kind::Number},
                                         {"Step", Attr::Kind::Number},     {"AssetKind", Attr::Kind::String},
                                         {"ShowIf", Attr::Kind::String},  {"Decimals", Attr::Kind::Number},
                                         {"Icon", Attr::Kind::String},    {"Rgb", Attr::Kind::Flag}};
        static const Rule kLabelOnly[] = {{"Label", Attr::Kind::String}};
        std::span<const Rule> rules;
        if (macro == "RM_PROPERTY") {
            rules = kProperty;
        } else if (macro != "RM_TRANSIENT") {
            rules = kLabelOnly;
        }
        std::set<std::string> seen;
        for (const Attr& a : attrs) {
            const Rule* rule = nullptr;
            for (const Rule& r : rules) {
                if (r.key == a.key) rule = &r;
            }
            if (!rule) {
                std::string list;
                for (const Rule& r : rules) list += (list.empty() ? "" : " / ") + std::string(r.key);
                Error(TokAt(a), "RM0002",
                      std::format("{} に {} という属性はありません{}", macro, a.key, list.empty() ? "" : " (使えるもの: " + list + ")"));
                continue;
            }
            if (!seen.insert(a.key).second) Error(TokAt(a), "RM0003", std::format("{} を 2 回書いています", a.key));
            if (a.kind != rule->kind) {
                const char* want = rule->kind == Attr::Kind::Flag     ? "値を付けずに書きます"
                                   : rule->kind == Attr::Kind::String ? "文字列で書いてください (例: Label=\"名前\")"
                                                                      : "数値のリテラルで書いてください (定数の名前や式は使えません)";
                Error(TokAt(a), "RM0003", std::format("{} は{}", a.key, want));
            }
        }
    }

    static Token TokAt(const Attr& a) {
        Token t;
        t.line = a.line;
        t.col = a.col;
        return t;
    }

    static std::string LabelOf(const std::vector<Attr>& attrs) {
        for (const Attr& a : attrs) {
            if (a.key == "Label" && a.kind == Attr::Kind::String) return a.value;
        }
        return {};
    }

    void ParseEnum(Header& h) {
        const Token start = Cur();
        ++p_;
        const auto attrs = ParseAttrs();
        CheckAttrs(attrs, "RM_ENUM");
        if (!Expect("enum", "enum class")) return;
        if (!Cur().Is("class") && !Cur().Is("struct")) {
            Error(Cur(), "RM0007", "RM_ENUM は enum class に付けてください");
            return;
        }
        ++p_;
        Enum e;
        e.ns = Ns();
        e.label = LabelOf(attrs);
        e.line = start.line;
        if (Cur().kind != Tok::Ident) {
            Error(Cur(), "RM0007", "列挙の名前が必要です");
            return;
        }
        e.name = Cur().text;
        ++p_;
        if (Cur().Is(":")) {
            while (!Cur().Is("{") && Cur().kind != Tok::End) ++p_;
        }
        if (!Expect("{", "{")) return;
        while (!Cur().Is("}") && Cur().kind != Tok::End) {
            EnumItem item;
            if (Cur().Is("RM_ITEM")) {
                ++p_;
                const auto ia = ParseAttrs();
                CheckAttrs(ia, "RM_ITEM");
                item.label = LabelOf(ia);
            }
            if (Cur().kind != Tok::Ident) {
                Error(Cur(), "RM0007", "列挙子の名前が必要です");
                SkipTo("}");
                return;
            }
            item.name = Cur().text;
            item.line = Cur().line;
            ++p_;
            while (!Cur().Is(",") && !Cur().Is("}") && Cur().kind != Tok::End) ++p_;  // "= 値"
            if (Cur().Is(",")) ++p_;
            e.items.push_back(std::move(item));
        }
        Expect("}", "}");
        h.enums.push_back(std::move(e));
    }

    void ParseStruct(Header& h) {
        const Token start = Cur();
        Struct s;
        s.macro = start.text;
        ++p_;
        const auto attrs = ParseAttrs();
        CheckAttrs(attrs, s.macro);
        s.label = LabelOf(attrs);
        s.ns = Ns();
        s.line = start.line;
        if (!Cur().Is("struct")) {
            Error(Cur(), "RM0007", std::format("{} は struct に付けてください (class は使えません)", s.macro));
            return;
        }
        ++p_;
        if (Cur().kind != Tok::Ident) {
            Error(Cur(), "RM0007", "struct の名前が必要です");
            return;
        }
        s.name = Cur().text;
        ++p_;
        if (Cur().Is("final")) ++p_;
        if (Cur().Is(":")) {
            Error(Cur(), "RM0011", "基底クラスは使えません (データの型は継承しない struct にします)");
            while (!Cur().Is("{") && Cur().kind != Tok::End) ++p_;
        }
        if (!Expect("{", "{")) return;
        ParseBody(s);
        h.structs.push_back(std::move(s));
    }

    void ParseBody(Struct& s) {
        const int bodyCond = p_ > 0 ? t_[p_ - 1].cond : 0;  // (本体の {: フィールドはほかの #if の中にあってはいけない)
        std::vector<Attr> pending;
        std::string pendingMacro;
        Token pendingAt;
        auto dropPending = [&](const char* why) {
            if (!pendingMacro.empty()) Error(pendingAt, "RM0005", std::format("{} の後に{}", pendingMacro, why));
            pendingMacro.clear();
            pending.clear();
        };
        while (Cur().kind != Tok::End) {
            const Token& tk = Cur();
            if (tk.Is("}")) {
                dropPending("フィールドがありません");
                ++p_;
                if (Cur().Is(";")) ++p_;
                return;
            }
            if (tk.Is("public") || tk.Is("private") || tk.Is("protected")) {
                if (!tk.Is("public")) Error(tk, "RM0011", "private / protected は使えません (データの型は全部 public にします)");
                ++p_;
                Expect(":", ":");
                continue;
            }
            if (IsFieldMacro(tk)) {
                if (tk.cond != bodyCond) {
                    Error(tk, "RM0014", "型の中の #if / #ifdef の中にはフィールドを書けません (ビルドによってフィールドが変わるため。#if 0 は使えます)");
                }
                if (!pendingMacro.empty()) dropPending("もう一度注釈が来ています");
                pendingMacro = tk.text;
                pendingAt = tk;
                ++p_;
                pending = ParseAttrs();
                CheckAttrs(pending, pendingMacro);
                continue;
            }
            if (tk.Is(";")) {
                ++p_;
                continue;
            }
            // データメンバーでないもの。
            if (tk.Is("static") || tk.Is("using") || tk.Is("typedef") || tk.Is("friend") || tk.Is("template") ||
                tk.Is("constexpr") || tk.Is("enum") || tk.Is("struct") || tk.Is("class") || tk.Is("union") ||
                tk.Is("virtual") || tk.Is("explicit") || tk.Is("operator") || tk.Is("~")) {
                if ((tk.Is("struct") || tk.Is("class") || tk.Is("union") || tk.Is("enum")) && !pendingMacro.empty()) {
                    dropPending("型が来ています (型の中に型は書けません)");
                } else if (!pendingMacro.empty()) {
                    dropPending("データではないものが来ています");
                }
                SkipDeclaration();
                continue;
            }
            ParseMember(s, pending, pendingMacro, pendingAt);
            pendingMacro.clear();
            pending.clear();
        }
    }

    // 宣言の終わりまで。関数の本体も含む。
    void SkipDeclaration() {
        while (Cur().kind != Tok::End) {
            if (Cur().Is("{") || Cur().Is("(") || Cur().Is("[")) {
                const bool brace = Cur().Is("{");
                SkipBalanced();
                if (brace && !Cur().Is(";") && !Cur().Is(",")) return;  // 関数の本体
                continue;
            }
            if (Cur().Is(";")) {
                ++p_;
                return;
            }
            if (Cur().Is("}")) return;
            ++p_;
        }
    }

    void ParseMember(Struct& s, std::vector<Attr>& attrs, std::string& macro, const Token& macroAt) {
        // 型と名前を集める: 深さ 0 の "="、"{"、";"、"("、"[" か ":" の手前まですべて。
        const size_t begin = p_;
        int angle = 0;
        while (Cur().kind != Tok::End) {
            if (Cur().Is("<")) ++angle;
            if (Cur().Is(">")) --angle;
            if (angle <= 0 && (Cur().Is("=") || Cur().Is("{") || Cur().Is(";") || Cur().Is("(") || Cur().Is("[") ||
                               Cur().Is(":") || Cur().Is(","))) {
                break;
            }
            if (Cur().Is("}")) break;
            ++p_;
        }
        const size_t end = p_;
        if (Cur().Is("(")) {  // メンバー関数 (またはコンストラクター)
            if (!macro.empty()) Error(macroAt, "RM0005", std::format("{} は関数には付けられません", macro));
            p_ = begin;
            SkipDeclaration();
            return;
        }
        if (end <= begin || t_[end - 1].kind != Tok::Ident) {
            Error(t_[begin], "RM0007", "このメンバーを読めません");
            p_ = begin;
            SkipDeclaration();
            return;
        }
        Field f;
        const Token& nameTok = t_[end - 1];
        f.name = nameTok.text;
        f.line = nameTok.line;
        f.col = nameTok.col;
        f.transient = macro == "RM_TRANSIENT";
        f.attrs = attrs;
        for (size_t k = begin; k + 1 < end; ++k) {
            const Token& x = t_[k];
            if (!f.cppType.empty() && !(x.Is("::") || x.Is("<") || x.Is(">") || x.Is(",")) &&
                !(t_[k - 1].Is("::") || t_[k - 1].Is("<") || t_[k - 1].Is(","))) {
                f.cppType += ' ';
            }
            f.cppType += x.text;
        }
        if (Cur().Is("[")) Error(Cur(), "RM0004", std::format("{}: C の配列は使えません (std::vector を使います)", f.name));
        if (Cur().Is(":")) Error(Cur(), "RM0004", std::format("{}: ビットフィールドは使えません", f.name));
        if (Cur().Is(",")) Error(Cur(), "RM0007", std::format("{}: 1 つの宣言に 1 つのフィールドだけ書いてください", f.name));
        if (macro.empty()) {
            Error(nameTok, "RM0001",
                  std::format("フィールド {} に注釈がありません (保存するなら RM_PROPERTY、しないなら RM_TRANSIENT を付けます)", f.name));
        }
        if (!f.transient) {
            size_t k = begin;
            if (!ParseType(k, end - 1, f.type, f.name)) f.type.kind = TypeRef::Kind::Int;
        }
        // 初期化子の後ろにもう 1 つ (`float x = 0, y = 0;`): 2 つ目からは黙って捨てていた (保存されないフィールドに
        // なる - 2026-12-04)。深さ 0 の "," の次が「名前 と = { ; ,」なら、もう 1 つの宣言。
        if (Cur().Is("=") || Cur().Is("{")) {
            int depth = 0;
            for (size_t k = p_; k < t_.size() && t_[k].kind != Tok::End; ++k) {
                const Token& x = t_[k];
                if (x.Is("(") || x.Is("{") || x.Is("[")) ++depth;
                if (x.Is(")") || x.Is("}") || x.Is("]")) --depth;
                if (depth < 0 || (depth == 0 && x.Is(";"))) break;
                if (depth == 0 && x.Is(",") && k + 2 < t_.size() && t_[k + 1].kind == Tok::Ident &&
                    (t_[k + 2].Is("=") || t_[k + 2].Is("{") || t_[k + 2].Is(";") || t_[k + 2].Is(","))) {
                    Error(x, "RM0007", std::format("{}: 1 つの宣言に 1 つのフィールドだけ書いてください", f.name));
                    break;
                }
            }
        }
        // 初期化子を飛ばす。
        SkipDeclaration();
        s.fields.push_back(std::move(f));
    }

    // トークン [k, end) から型を読む。
    bool ParseType(size_t& k, size_t end, TypeRef& out, const std::string& field) {
        auto fail = [&](const Token& at, std::string why) {
            Error(at, "RM0004", std::format("{}: {}", field, why));
            return false;
        };
        if (k >= end) return fail(t_[k], "型がありません");
        if (t_[k].Is("const") || t_[k].Is("volatile") || t_[k].Is("mutable")) return fail(t_[k], "const / volatile / mutable は付けられません");
        // 修飾された名前
        std::string name;
        const Token& first = t_[k];
        if (t_[k].Is("::")) ++k;
        while (k < end && t_[k].kind == Tok::Ident) {
            name += t_[k].text;
            ++k;
            if (k < end && t_[k].Is("::")) {
                name += "::";
                ++k;
            } else {
                break;
            }
        }
        if (name.empty()) return fail(first, "型を読めません");
        if (name == "std::vector") {
            if (k >= end || !t_[k].Is("<")) return fail(first, "std::vector には要素の型が要ります");
            ++k;
            TypeRef elem;
            if (!ParseType(k, end, elem, field)) return false;
            if (k >= end || !t_[k].Is(">")) return fail(first, "std::vector の要素の型の後には > が要ります (アロケーターは指定できません)");
            ++k;
            out.kind = TypeRef::Kind::Vector;
            out.element.push_back(std::move(elem));
        } else if (name == "DataRef" || name == "rm::DataRef") {
            // データのアセット (RM.h の rm::DataRef<T>: 中身は guid だけ。T はスクリプトの RM_STRUCT)。
            if (k >= end || !t_[k].Is("<")) return fail(first, "rm::DataRef にはデータの型が要ります (rm::DataRef<Item>)");
            ++k;
            TypeRef elem;
            if (!ParseType(k, end, elem, field)) return false;
            if (elem.kind != TypeRef::Kind::Named) return fail(first, "rm::DataRef の型は、スクリプトの RM_STRUCT の構造体です");
            if (k >= end || !t_[k].Is(">")) return fail(first, "rm::DataRef の型の後には > が要ります");
            ++k;
            out.kind = TypeRef::Kind::AssetRef;
            out.assetType = "DataRef";
            out.element.push_back(std::move(elem));
        } else {
            static const std::map<std::string, TypeRef::Kind> kBuiltin = {
                {"bool", TypeRef::Kind::Bool},      {"int", TypeRef::Kind::Int},         {"int32_t", TypeRef::Kind::Int},
                {"std::int32_t", TypeRef::Kind::Int}, {"float", TypeRef::Kind::Float},  {"std::string", TypeRef::Kind::String},
                {"Vec2", TypeRef::Kind::Vec2},      {"rm::Vec2", TypeRef::Kind::Vec2},   {"Vec3", TypeRef::Kind::Vec3},
                {"rm::Vec3", TypeRef::Kind::Vec3},  {"Color", TypeRef::Kind::Color},     {"rm::Color", TypeRef::Kind::Color},
                {"AssetRef", TypeRef::Kind::AssetRef}, {"rm::AssetRef", TypeRef::Kind::AssetRef},
                {"EntityRef", TypeRef::Kind::EntityRef}, {"rm::EntityRef", TypeRef::Kind::EntityRef},
            };
            // スクリプトのアセット参照 (RM.h: ただのバイト列で、核の AssetRef ではない)。
            static const std::set<std::string> kScriptAssets = {"PrefabRef", "ImageRef", "ModelRef", "SoundRef", "DialogRef", "TimelineRef", "EffectRef"};
            static const std::set<std::string> kRefused = {"double", "long", "short", "char", "unsigned", "signed", "int8_t",
                                                           "uint8_t", "int16_t", "uint16_t", "uint32_t", "int64_t", "uint64_t",
                                                           "size_t", "std::size_t", "wchar_t", "std::wstring", "auto"};
            const std::string bare = name.starts_with("rm::") ? name.substr(4) : name;
            if (kScriptAssets.count(bare)) {
                out.kind = TypeRef::Kind::AssetRef;
                out.assetType = bare;
            } else if (auto it = kBuiltin.find(name); it != kBuiltin.end()) {
                out.kind = it->second;
            } else if (kRefused.count(name)) {
                return fail(first, std::format("{} は使えません (使える数の型は int と float です)", name));
            } else {
                out.kind = TypeRef::Kind::Named;
                out.name = name;
            }
        }
        if (k < end && (t_[k].Is("*") || t_[k].Is("&"))) return fail(t_[k], "ポインターと参照は使えません");
        if (k < end && t_[k].Is("<")) return fail(t_[k], "テンプレートの型は std::vector だけ使えます");
        return true;
    }

    std::vector<Token> t_;
    size_t p_ = 0;
    std::string file_;
    std::vector<Diagnostic>& diags_;
    std::vector<std::string> ns_;
};

// ---------------------------------------------------------------------------
// 書き出し
// ---------------------------------------------------------------------------

std::string Id(const std::string& qualified) {
    std::string s;
    for (const char c : qualified) s += c == ':' ? '_' : c;
    return s;
}

std::string Cpp(const std::string& qualified) { return "::" + qualified; }

std::string NumberLiteral(std::string v) {
    while (!v.empty() && (v.back() == 'f' || v.back() == 'F')) v.pop_back();
    if (v.find_first_of(".eE") == std::string::npos && v.find('x') == std::string::npos) v += ".0";
    return v;
}

const char* FieldTypeName(const TypeRef& t) {
    switch (t.kind) {
        case TypeRef::Kind::Bool: return "Bool";
        case TypeRef::Kind::Int: return "Int";
        case TypeRef::Kind::Float: return "Float";
        case TypeRef::Kind::String: return "String";
        case TypeRef::Kind::Vec2: return "Vec2";
        case TypeRef::Kind::Vec3: return "Vec3";
        case TypeRef::Kind::Color: return "Color";
        case TypeRef::Kind::AssetRef: return "AssetRef";
        case TypeRef::Kind::EntityRef: return "EntityRef";
        case TypeRef::Kind::Named: return t.isEnum ? "Enum" : "Struct";
        case TypeRef::Kind::Vector: return "Array";
    }
    return "Int";
}

std::string CppTypeOf(const TypeRef& t) {
    switch (t.kind) {
        case TypeRef::Kind::Bool: return "bool";
        case TypeRef::Kind::Int: return "int";
        case TypeRef::Kind::Float: return "float";
        case TypeRef::Kind::String: return "std::string";
        case TypeRef::Kind::Vec2: return "::rm::Vec2";
        case TypeRef::Kind::Vec3: return "::rm::Vec3";
        case TypeRef::Kind::Color: return "::rm::Color";
        case TypeRef::Kind::AssetRef:
            if (t.assetType == "DataRef" && !t.element.empty()) return "::rm::DataRef<" + Cpp(t.element[0].resolved) + ">";
            return t.assetType.empty() ? "::rm::AssetRef" : "::rm::" + t.assetType;
        case TypeRef::Kind::EntityRef: return "::rm::EntityRef";
        case TypeRef::Kind::Named: return Cpp(t.resolved);
        case TypeRef::Kind::Vector: return "std::vector<" + CppTypeOf(t.element[0]) + ">";
    }
    return "int";
}

std::string ValueTypeInit(const TypeRef& t) {
    std::string st = "nullptr", en = "nullptr";
    if (t.kind == TypeRef::Kind::Named) {
        (t.isEnum ? en : st) = "&" + std::string(t.isEnum ? "E_" : "T_") + Id(t.resolved);
    }
    return std::format("{{::rm::reflect::FieldType::{}, {}, {}}}", FieldTypeName(t), st, en);
}

void CollectRefs(const TypeRef& t, std::set<std::string>& structs, std::set<std::string>& enums) {
    if (t.kind == TypeRef::Kind::Named) (t.isEnum ? enums : structs).insert(t.resolved);
    for (const auto& e : t.element) CollectRefs(e, structs, enums);
}

const Header* HeaderOf(const std::vector<Header>& all, const std::string& qualified) {
    for (const auto& h : all) {
        for (const auto& s : h.structs) {
            if (s.Qualified() == qualified) return &h;
        }
        for (const auto& e : h.enums) {
            if (e.Qualified() == qualified) return &h;
        }
    }
    return nullptr;
}

}  // namespace

Header Scan(std::string_view text, const std::string& file, const std::string& includePath, std::vector<Diagnostic>& diags) {
    Header h;
    h.file = file;
    h.includePath = includePath;
    Parser p(Tokenize(text, file, diags), file, diags);
    p.Run(h);
    return h;
}

void Validate(std::vector<Header>& headers, std::vector<Diagnostic>& diags) {
    // 2 つのヘッダーが同じファイルを作ったり、同じ include のパスを持ったりしてはいけない (片方が
    // もう片方を隠す)。大文字小文字を区別せずに比べる: Windows のファイルは "A" と "a" を区別しない。
    {
        auto lower = [](std::string s) {
            for (char& c : s) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : (c == '\\' ? '/' : c);
            return s;
        };
        std::map<std::string, const Header*> paths, outputs;
        for (const Header& h : headers) {
            if (const auto [it, fresh] = paths.emplace(lower(h.includePath), &h); !fresh) {
                diags.push_back({h.file, 1, 1, "RM0012",
                                 std::format("#include のパス \"{}\" が {} と同じです (--root のどれから見ても違うパスにしてください)",
                                             h.includePath, it->second->file)});
                continue;
            }
            if (const auto [it, fresh] = outputs.emplace(lower(OutputName(h.includePath)), &h); !fresh) {
                diags.push_back({h.file, 1, 1, "RM0012",
                                 std::format("作るファイル {} が {} のものと同じになります (ヘッダーの名前か場所を変えてください)",
                                             OutputName(h.includePath), it->second->file)});
            }
        }
    }
    struct Known {
        std::string qualified;
        bool isEnum;
    };
    std::vector<Known> known;
    std::map<std::string, std::pair<std::string, int>> where;  // 修飾名 -> (ファイル, 行)
    for (const auto& h : headers) {
        auto add = [&](const std::string& q, bool isEnum, int line) {
            if (auto it = where.find(q); it != where.end()) {
                diags.push_back({h.file, line, 1, "RM0009",
                                 std::format("{} は {}({}) にもあります (同じ名前の型は 1 つだけ)", q, it->second.first, it->second.second)});
                return;
            }
            where[q] = {h.file, line};
            known.push_back({q, isEnum});
        };
        for (const auto& s : h.structs) add(s.Qualified(), false, s.line);
        for (const auto& e : h.enums) add(e.Qualified(), true, e.line);
    }

    // 名前は、使っている名前空間から外へ向かって探す。C++ と同じ。
    auto resolve = [&](const std::string& name, const std::string& fromNs) -> const Known* {
        std::string ns = fromNs;
        for (;;) {
            const std::string q = ns.empty() ? name : ns + "::" + name;
            for (const auto& k : known) {
                if (k.qualified == q) return &k;
            }
            if (ns.empty()) break;
            const size_t cut = ns.rfind("::");
            ns = cut == std::string::npos ? std::string() : ns.substr(0, cut);
        }
        const std::string stripped = name.starts_with("::") ? name.substr(2) : name;
        for (const auto& k : known) {
            if (k.qualified == stripped) return &k;
        }
        return nullptr;
    };

    for (auto& h : headers) {
        for (auto& s : h.structs) {
            size_t props = 0;
            for (auto& f : s.fields) {
                if (f.transient) continue;
                ++props;
                auto fix = [&](auto&& self, TypeRef& t, int depth) -> void {
                    if (t.kind == TypeRef::Kind::Vector) {
                        if (depth > 0) diags.push_back({h.file, f.line, f.col, "RM0008", std::format("{}: 配列の配列は使えません", f.name)});
                        self(self, t.element[0], depth + 1);
                        return;
                    }
                    if (t.kind == TypeRef::Kind::AssetRef && !t.element.empty()) {  // (rm::DataRef<T>: T を解く)
                        TypeRef& data = t.element[0];
                        if (const Known* k = resolve(data.name, s.ns); k && !k->isEnum) {
                            data.resolved = k->qualified;
                        } else {
                            diags.push_back({h.file, f.line, f.col, "RM0006",
                                             std::format("{}: rm::DataRef の型 {} は RM_STRUCT の構造体にします", f.name, data.name)});
                        }
                        return;
                    }
                    if (t.kind != TypeRef::Kind::Named) return;
                    if (const Known* k = resolve(t.name, s.ns)) {
                        t.resolved = k->qualified;
                        t.isEnum = k->isEnum;
                    } else {
                        diags.push_back({h.file, f.line, f.col, "RM0006",
                                         std::format("{}: 型 {} に RM_STRUCT / RM_ENUM が付いていません (または rmgen が読むフォルダの外にあります)",
                                                     f.name, t.name)});
                    }
                };
                fix(fix, f.type, 0);

                const TypeRef& base = f.type.kind == TypeRef::Kind::Vector ? f.type.element[0] : f.type;
                const bool numeric = base.kind == TypeRef::Kind::Int || base.kind == TypeRef::Kind::Float ||
                                     base.kind == TypeRef::Kind::Vec2 || base.kind == TypeRef::Kind::Vec3 ||
                                     base.kind == TypeRef::Kind::Color;
                double mn = 0, mx = 0;
                bool hasMin = false, hasMax = false;
                for (const Attr& a : f.attrs) {
                    if ((a.key == "Min" || a.key == "Max" || a.key == "Step") && !numeric) {
                        diags.push_back({h.file, a.line, a.col, "RM0003", std::format("{} は数値・ベクトル・色だけに付けられます", a.key)});
                    }
                    if (a.key == "Icon") {
                        // 絵の名前 (resources/icons/source/ のファイルの名前)。あるかはエディターが描くときに見る。
                        const bool word = !a.value.empty() && std::isalpha(static_cast<unsigned char>(a.value[0])) &&
                                          std::all_of(a.value.begin(), a.value.end(), [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) != 0; });
                        if (!word) diags.push_back({h.file, a.line, a.col, "RM0003", std::format("Icon=\"{}\": 絵の名前 (英字と数字) を書いてください", a.value)});
                    }
                    if (a.key == "Rgb" && base.kind != TypeRef::Kind::Color) {
                        diags.push_back({h.file, a.line, a.col, "RM0003", "Rgb は色 (Color) だけに付けられます"});
                    }
                    if (a.key == "Decimals") {
                        const bool floats = numeric && base.kind != TypeRef::Kind::Int;
                        const bool whole = a.kind == Attr::Kind::Number && a.value.size() == 1 && a.value[0] >= '0' && a.value[0] <= '6';
                        if (!floats) {
                            diags.push_back({h.file, a.line, a.col, "RM0003", "Decimals は float・ベクトル・色だけに付けられます"});
                        } else if (!whole) {
                            diags.push_back({h.file, a.line, a.col, "RM0003", std::format("Decimals={}: 0 から 6 の整数で書いてください", a.value)});
                        }
                    }
                    if (a.key == "AssetKind") {
                        // 名前そのもの (image, model ...) は core/asset のもの。すべてが知っている名前であることを
                        // テストが確かめる。キーはファイルの拡張子でもよい (".rmfx": core/asset KindMatches)。
                        bool words = !a.value.empty() && a.value.front() != ',' && a.value.back() != ',' && a.value.find(",,") == std::string::npos;
                        for (size_t k = 0; words && k < a.value.size(); ++k) {
                            const char ch = a.value[k];
                            const bool keyStart = k == 0 || a.value[k - 1] == ',';
                            const bool extension = ch == '.' && keyStart && k + 1 < a.value.size() && a.value[k + 1] != ',';
                            words = (ch >= 'a' && ch <= 'z') || ch == ',' || extension || (ch >= '0' && ch <= '9' && !keyStart);
                        }
                        if (base.kind != TypeRef::Kind::AssetRef) {
                            diags.push_back({h.file, a.line, a.col, "RM0003", "AssetKind は AssetRef (とその配列) だけに付けられます"});
                        } else if (!words) {
                            diags.push_back({h.file, a.line, a.col, "RM0003",
                                             std::format("AssetKind=\"{}\": 種類の名前 (小文字) をコンマで区切って書いてください (例: \"image,model\")", a.value)});
                        }
                    }
                    if (a.key == "ShowIf") {
                        // "kind=A|B"、"flag"、"!flag" を & でつなぐ - それぞれ、この構造体の別のフィールドを指す
                        // (A、B がその項目かどうか: 表のテスト tests/TestReflect.cpp)。
                        std::string_view rest = a.value;
                        bool ok = !rest.empty();
                        while (ok && !rest.empty()) {
                            const size_t amp = rest.find('&');
                            std::string_view term = rest.substr(0, amp);
                            rest = amp == std::string_view::npos ? std::string_view() : rest.substr(amp + 1);
                            if (amp != std::string_view::npos && rest.empty()) ok = false;
                            if (term.starts_with('!')) term.remove_prefix(1);
                            const size_t eq = term.find('=');
                            const std::string_view name = term.substr(0, eq);
                            if (eq != std::string_view::npos && (eq + 1 >= term.size() || term.back() == '|' || term.find("||") != std::string_view::npos)) ok = false;
                            const bool named = std::any_of(s.fields.begin(), s.fields.end(), [&](const auto& g) { return g.name == name && &g != &f && !g.transient; });
                            if (name.empty() || !named) ok = false;
                        }
                        if (!ok) {
                            diags.push_back({h.file, a.line, a.col, "RM0003",
                                             std::format("ShowIf=\"{}\": 同じ構造体のフィールドの名前で書いてください (例: \"kind=Show|Hide\"・\"useMin\"・\"!loop\"。& で両方)", a.value)});
                        }
                    }
                    if (a.kind != Attr::Kind::Number) continue;
                    try {
                        const double v = std::stod(a.value);
                        if (a.key == "Min") {
                            hasMin = true;
                            mn = v;
                        }
                        if (a.key == "Max") {
                            hasMax = true;
                            mx = v;
                        }
                    } catch (...) {
                        diags.push_back({h.file, a.line, a.col, "RM0003", std::format("{} の値 {} を数として読めません", a.key, a.value)});
                    }
                }
                if (hasMin && hasMax && mn > mx) diags.push_back({h.file, f.line, f.col, "RM0003", std::format("{}: Min が Max より大きくなっています", f.name)});
            }
            if (props > 64) diags.push_back({h.file, s.line, 1, "RM0010", std::format("{}: 保存するフィールドは 64 個までです", s.name)});
        }
    }
}

std::string OutputName(const std::string& includePath) {
    std::string s;
    uint32_t hash = 2166136261u;  // パス全体の FNV-1a ('\' は '/' として読む)
    for (const char c : includePath) {
        const char k = c == '\\' ? '/' : c;
        hash = (hash ^ static_cast<uint8_t>(k)) * 16777619u;
        s += k == '/' ? '_' : k;
    }
    if (s.ends_with(".h")) s.resize(s.size() - 2);
    return std::format("{}.{:08x}.reflect.cpp", s, hash);
}

std::string EmitHeader(const std::vector<Header>& all, const Header& h) {
    std::set<std::string> refStructs, refEnums;
    for (const auto& s : h.structs) {
        for (const auto& f : s.fields) {
            if (!f.transient) CollectRefs(f.type, refStructs, refEnums);
        }
    }
    std::set<std::string> includes{h.includePath};
    for (const auto& q : refStructs) {
        if (const Header* o = HeaderOf(all, q)) includes.insert(o->includePath);
    }
    for (const auto& q : refEnums) {
        if (const Header* o = HeaderOf(all, q)) includes.insert(o->includePath);
    }

    std::string o;
    o += std::format("// rmgen が {} から作りました。手で直さないでください (ビルドのたびに作り直されます)。\n\n", h.includePath);
    o += "#include \"core/reflect/Reflect.h\"\n";
    for (const auto& inc : includes) o += std::format("#include \"{}\"\n", inc);
    o += "\n#include <memory>\n#include <new>\n#include <string>\n#include <type_traits>\n#include <typeinfo>\n#include <vector>\n\n";
    o += "namespace rmgen_generated {\n";
    for (const auto& q : refStructs) o += std::format("extern const ::rm::reflect::TypeDesc T_{};\n", Id(q));
    for (const auto& q : refEnums) o += std::format("extern const ::rm::reflect::EnumDesc E_{};\n", Id(q));
    o += "}  // namespace rmgen_generated\n\n";

    for (const auto& e : h.enums) {
        const std::string q = e.Qualified(), id = Id(q), cpp = Cpp(q);
        o += std::format("static_assert(std::is_enum_v<{}>, \"{} は enum class にしてください\");\n", cpp, q);
        o += "namespace rmgen_generated {\n";
        o += std::format("static const ::rm::reflect::EnumItem E_{}_items[] = {{\n", id);
        for (const auto& it : e.items) {
            o += std::format("    {{\"{}\", \"{}\", static_cast<int64_t>({}::{})}},\n", it.name, it.label.empty() ? it.name : it.label, cpp,
                             it.name);
        }
        o += "};\n";
        o += std::format(
            "extern const ::rm::reflect::EnumDesc E_{0} = {{\n"
            "    \"{1}\", E_{0}_items,\n"
            "    [](const void* p) -> int64_t {{ return static_cast<int64_t>(*static_cast<const {2}*>(p)); }},\n"
            "    [](void* p, int64_t v) {{ *static_cast<{2}*>(p) = static_cast<{2}>(v); }},\n"
            "    []() -> const std::type_info& {{ return typeid({2}); }},\n"
            "}};\n",
            id, q, cpp);
        o += "}  // namespace rmgen_generated\n\n";
    }

    for (const auto& s : h.structs) {
        const std::string q = s.Qualified(), id = Id(q), cpp = Cpp(q);
        o += std::format(
            "static_assert(std::is_aggregate_v<{0}>, \"{1}: 反映する型は集成体 (コンストラクタも private も基底クラスも無い struct) にしてください\");\n",
            cpp, q);
        o += std::format(
            "static_assert(::rm::reflect::FieldCount<{0}>() == {1}, \"{2} のフィールドの数が変わっています。rmgen を走らせ直してください (ビルドすると走ります)\");\n",
            cpp, s.fields.size(), q);
        for (const auto& f : s.fields) {
            if (f.transient) continue;
            o += std::format(
                "static_assert(std::is_same_v<decltype({0}::{1}), {2}>, \"{3}::{1} の型が変わっています。rmgen を走らせ直してください (ビルドすると走ります)\");\n",
                cpp, f.name, CppTypeOf(f.type), q);
        }
        o += "namespace rmgen_generated {\n";
        size_t props = 0;
        for (const auto& f : s.fields) {
            if (f.transient) continue;
            ++props;
            if (f.type.kind != TypeRef::Kind::Vector) continue;
            const std::string elem = CppTypeOf(f.type.element[0]);
            o += std::format(
                "static const ::rm::reflect::ArrayOps A_{0}_{1} = {{\n"
                "    {2},\n"
                "    [](const void* v) -> size_t {{ return static_cast<const std::vector<{3}>*>(v)->size(); }},\n"
                "    [](void* v, size_t n) {{ static_cast<std::vector<{3}>*>(v)->resize(n); }},\n"
                "    [](void* v, size_t i) -> void* {{ return &(*static_cast<std::vector<{3}>*>(v))[i]; }},\n"
                "}};\n",
                id, f.name, ValueTypeInit(f.type.element[0]), elem);
        }
        if (props > 0) {
            o += std::format("static const ::rm::reflect::FieldDesc T_{}_fields[] = {{\n", id);
            for (const auto& f : s.fields) {
                if (f.transient) continue;
                auto attr = [&](const char* key) -> const Attr* {
                    for (const auto& a : f.attrs) {
                        if (a.key == key) return &a;
                    }
                    return nullptr;
                };
                const Attr* label = attr("Label");
                const Attr* tip = attr("Tooltip");
                const Attr* mn = attr("Min");
                const Attr* mx = attr("Max");
                const Attr* st = attr("Step");
                const Attr* kinds = attr("AssetKind");
                const Attr* showIf = attr("ShowIf");
                const Attr* decimals = attr("Decimals");
                const Attr* icon = attr("Icon");
                auto num = [](const Attr* a) { return a && a->kind == Attr::Kind::Number ? NumberLiteral(a->value) : std::string("0.0"); };
                o += std::format(
                    "    {{.name = \"{}\", .value = {}, .access = [](void* o) -> void* {{ return &static_cast<{}*>(o)->{}; }}, .array = {},\n"
                    "     .edit = {}, .readOnly = {}, .label = {}, .tooltip = {},\n"
                    "     .hasMin = {}, .hasMax = {}, .hasStep = {}, .min = {}, .max = {}, .step = {}, .line = {}, .assetKinds = {}, .showIf = {}, .icon = {}, .decimals = {}, .rgb = {}}},\n",
                    f.name, ValueTypeInit(f.type), cpp, f.name, f.type.kind == TypeRef::Kind::Vector ? "&A_" + id + "_" + f.name : "nullptr",
                    attr("Edit") ? "true" : "false", attr("ReadOnly") ? "true" : "false",
                    label ? "\"" + label->value + "\"" : "nullptr", tip ? "\"" + tip->value + "\"" : "nullptr",
                    mn && mn->kind == Attr::Kind::Number ? "true" : "false", mx && mx->kind == Attr::Kind::Number ? "true" : "false",
                    st && st->kind == Attr::Kind::Number ? "true" : "false", num(mn), num(mx), num(st), f.line,
                    kinds && kinds->kind == Attr::Kind::String ? "\"" + kinds->value + "\"" : std::string("nullptr"),
                    showIf && showIf->kind == Attr::Kind::String ? "\"" + showIf->value + "\"" : std::string("nullptr"),
                    icon && icon->kind == Attr::Kind::String ? "\"" + icon->value + "\"" : std::string("nullptr"),
                    decimals && decimals->kind == Attr::Kind::Number && decimals->value.size() == 1 && decimals->value[0] >= '0' && decimals->value[0] <= '6'
                        ? decimals->value
                        : std::string("-1"),
                    attr("Rgb") && f.type.kind == TypeRef::Kind::Color ? "true" : "false");
            }
            o += "};\n";
        }
        const char* kind = s.macro == "RM_COMPONENT" ? "Component" : s.macro == "RM_SCRIPT" ? "Script" : "Struct";
        o += std::format(
            "extern const ::rm::reflect::TypeDesc T_{0} = {{\n"
            "    \"{1}\", \"{2}\", ::rm::reflect::TypeKind::{3}, sizeof({4}),\n"
            "    {5},\n"
            "    [](void* p) {{ new (p) {4}(); }},\n"
            "    [](void* p) {{ std::destroy_at(static_cast<{4}*>(p)); }},\n"
            "    [](void* d, const void* s) {{ *static_cast<{4}*>(d) = *static_cast<const {4}*>(s); }},\n"
            "    []() -> const std::type_info& {{ return typeid({4}); }},\n"
            "    \"{6}\",\n"
            "}};\n",
            id, q, s.label.empty() ? s.name : s.label, kind, cpp,
            props > 0 ? "T_" + id + "_fields" : std::string("std::span<const ::rm::reflect::FieldDesc>{}"), h.includePath);
        o += "}  // namespace rmgen_generated\n\n";
    }
    return o;
}

std::string EmitAll(const std::vector<Header>& all) {
    std::string o = "// rmgen が作りました: このプログラムの反映する型の一覧。手で直さないでください。\n\n";
    o += "#include \"core/reflect/Reflect.h\"\n\n";
    std::vector<std::string> types, enums;
    for (const auto& h : all) {
        for (const auto& s : h.structs) types.push_back(Id(s.Qualified()));
        for (const auto& e : h.enums) enums.push_back(Id(e.Qualified()));
    }
    o += "namespace rmgen_generated {\n";
    for (const auto& t : types) o += std::format("extern const ::rm::reflect::TypeDesc T_{};\n", t);
    for (const auto& e : enums) o += std::format("extern const ::rm::reflect::EnumDesc E_{};\n", e);
    o += "}  // namespace rmgen_generated\n\n";
    o += "namespace rm::reflect {\n\n";
    o += "std::span<const TypeDesc* const> AllTypes() {\n";
    if (types.empty()) {
        o += "    return {};\n";
    } else {
        o += "    static const TypeDesc* const kTypes[] = {\n";
        for (const auto& t : types) o += std::format("        &rmgen_generated::T_{},\n", t);
        o += "    };\n    return kTypes;\n";
    }
    o += "}\n\n";
    o += "std::span<const EnumDesc* const> AllEnums() {\n";
    if (enums.empty()) {
        o += "    return {};\n";
    } else {
        o += "    static const EnumDesc* const kEnums[] = {\n";
        for (const auto& e : enums) o += std::format("        &rmgen_generated::E_{},\n", e);
        o += "    };\n    return kEnums;\n";
    }
    o += "}\n\n}  // namespace rm::reflect\n";
    return o;
}

// --- スクリプト (ゲームの DLL: RM.h。core/reflect ではない) ---------------------------------

namespace {

// ヘッダーの中で `qualified` という名前の構造体 (null: なし)。
const Struct* FindStruct(const std::vector<Header>& all, const std::string& qualified) {
    for (const Header& h : all) {
        for (const Struct& s : h.structs) {
            if (s.Qualified() == qualified) return &s;
        }
    }
    return nullptr;
}

// スクリプトのフィールドになれるもの: RmAbi.h の型 (その配列、1 段まで)。
std::string ScriptFieldProblem(const std::vector<Header>& all, const TypeRef& t) {
    const TypeRef& base = t.kind == TypeRef::Kind::Vector ? t.element[0] : t;
    if (base.kind == TypeRef::Kind::AssetRef && base.assetType.empty()) {
        return "アセットの参照は rm::PrefabRef / rm::ImageRef / rm::ModelRef / rm::SoundRef / rm::DialogRef / rm::TimelineRef / rm::EffectRef / rm::DataRef<T> で書きます";
    }
    if (base.kind == TypeRef::Kind::Named && !base.isEnum) {
        const Struct* s = FindStruct(all, base.resolved);
        if (s && s->macro != "RM_STRUCT") return std::format("{} は {} です (欄に入れられるのは RM_STRUCT の構造体です)", base.resolved, s->macro);
    }
    return {};
}

const char* ScriptKind(const TypeRef& t) {
    switch (t.kind) {
        case TypeRef::Kind::Bool: return "RmField_Bool";
        case TypeRef::Kind::Int: return "RmField_Int";
        case TypeRef::Kind::Float: return "RmField_Float";
        case TypeRef::Kind::String: return "RmField_String";
        case TypeRef::Kind::Vec2: return "RmField_Vec2";
        case TypeRef::Kind::Vec3: return "RmField_Vec3";
        case TypeRef::Kind::Color: return "RmField_Color";
        case TypeRef::Kind::EntityRef: return "RmField_EntityRef";
        case TypeRef::Kind::AssetRef: return "RmField_Asset";
        case TypeRef::Kind::Named: return t.isEnum ? "RmField_Enum" : "RmField_Struct";
        case TypeRef::Kind::Vector: return "RmField_List";
    }
    return "RmField_Int";
}

// アセットのフィールドが受け取るファイルの種類 (core/asset のキー、または拡張子)。
const char* AssetKinds(const std::string& assetType) {
    if (assetType == "PrefabRef") return ".rmprefab";
    if (assetType == "ImageRef") return "image";
    if (assetType == "ModelRef") return "model";
    if (assetType == "SoundRef") return "audio";
    if (assetType == "DialogRef") return ".rmdialog";
    if (assetType == "TimelineRef") return ".rmtimeline";
    if (assetType == "EffectRef") return ".rmeffect";
    if (assetType == "DataRef") return ".rmdata";
    return "";
}

// 構造体 (スクリプトのか RM_STRUCT のか) の RmFieldDesc の行と、それが要る一覧の説明。
std::string ScriptFields(const Struct& s, std::string& before, size_t& count) {
    const std::string q = s.Qualified(), id = Id(q), cpp = Cpp(q);
    std::string fields;
    count = 0;
    for (const Field& f : s.fields) {
        if (f.transient) continue;
        ++count;
        before += std::format("static_assert(std::is_same_v<decltype({0}::{1}), {2}>, \"{3}::{1} の型が変わっています。ビルドし直してください\");\n", cpp,
                              f.name, CppTypeOf(f.type), q);
        auto attr = [&](const char* key) -> const Attr* {
            for (const auto& a : f.attrs) {
                if (a.key == key) return &a;
            }
            return nullptr;
        };
        const Attr* label = attr("Label");
        const Attr* tip = attr("Tooltip");
        const Attr* mn = attr("Min");
        const Attr* mx = attr("Max");
        const Attr* st = attr("Step");
        auto num = [](const Attr* a) { return a && a->kind == Attr::Kind::Number ? NumberLiteral(a->value) : std::string("0.0"); };
        std::string flags;
        auto flag = [&](bool on, const char* name) {
            if (!on) return;
            flags += (flags.empty() ? "" : " | ") + std::string(name);
        };
        flag(attr("Edit") != nullptr, "RmFieldFlag_Edit");
        flag(attr("ReadOnly") != nullptr, "RmFieldFlag_ReadOnly");
        flag(mn && mn->kind == Attr::Kind::Number, "RmFieldFlag_HasMin");
        flag(mx && mx->kind == Attr::Kind::Number, "RmFieldFlag_HasMax");
        flag(st && st->kind == Attr::Kind::Number, "RmFieldFlag_HasStep");
        const TypeRef& base = f.type.kind == TypeRef::Kind::Vector ? f.type.element[0] : f.type;
        std::string enumDesc = "nullptr", structDesc = "nullptr", list = "nullptr", kinds = "nullptr";
        if (base.kind == TypeRef::Kind::Named) {
            (base.isEnum ? enumDesc : structDesc) = std::format("&rmgen_scripts::{}_{}", base.isEnum ? "E" : "S", Id(base.resolved));
        }
        if (base.kind == TypeRef::Kind::AssetRef) kinds = std::format("\"{}\"", AssetKinds(base.assetType));
        if (f.type.kind == TypeRef::Kind::Vector) {
            const std::string vec = CppTypeOf(f.type);
            before += std::format("static const RmListDesc L_{}_{} = {{{}, 0, &RmVecSize<{}>, &RmVecResize<{}>, &RmVecAt<{}>}};\n", id, f.name,
                                  ScriptKind(base), vec, vec, vec);
            list = std::format("&L_{}_{}", id, f.name);
        }
        fields += std::format(
            "    {{\"{}\", {}, {}, [](void* o) -> void* {{ return &static_cast<{}*>(o)->{}; }}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}}},\n", f.name,
            ScriptKind(f.type), flags.empty() ? "0" : "static_cast<uint32_t>(" + flags + ")", cpp, f.name,
            label ? "\"" + label->value + "\"" : std::string("nullptr"), tip ? "\"" + tip->value + "\"" : std::string("nullptr"), num(mn), num(mx),
            num(st), f.line, enumDesc, structDesc, list, kinds);
    }
    return fields;
}

}  // namespace

void ValidateScripts(const std::vector<Header>& headers, std::vector<Diagnostic>& diags) {
    for (const Header& h : headers) {
        for (const Struct& s : h.structs) {
            if (s.macro != "RM_SCRIPT" && s.macro != "RM_STRUCT") {
                diags.push_back({h.file, s.line, 1, "RM0013",
                                 std::format("スクリプトの中では {} ({}) は使えません。RM_SCRIPT か RM_STRUCT にしてください", s.macro, s.name)});
                continue;
            }
            for (const Field& f : s.fields) {
                if (f.transient) continue;
                if (const std::string why = ScriptFieldProblem(headers, f.type); !why.empty()) {
                    diags.push_back({h.file, f.line, f.col, "RM0013", std::format("スクリプトの欄 {}: {}", f.name, why)});
                }
            }
        }
    }
}

std::string BuiltinScriptsFunction(const BuiltinScripts& b) { return "rm_builtin_scripts__" + b.author + "__" + b.name; }

std::string EmitScripts(const std::vector<Header>& all, const BuiltinScripts* builtin) {
    std::string o;
    if (builtin) {
        o += std::format("// rmgen がプラグイン {}/{} のテンプレートのスクリプト (scripts/) から作りました (エンジンに一緒にコンパイルする登録)。\n",
                         builtin->author, builtin->name);
        o += "// 手で直さないでください (ビルドのたびに作り直されます)。\n";
        o += "// SDK の名前空間 rm を、このプラグインだけの名前にする: エンジンの rm::Vec3 などと、同じ名前の違う型にならないように。\n";
        o += std::format("#define rm rm_tpl__{}__{}\n", builtin->author, builtin->name);
        o += std::format("#define rmgen_scripts rmgen_scripts__{}__{}\n\n", builtin->author, builtin->name);
    } else {
        o += "// rmgen がスクリプトのヘッダーから作りました (スクリプトの DLL の登録)。手で直さないでください (ビルドのたびに作り直されます)。\n\n";
    }
    o += "#include \"RM.h\"\n";
    for (const Header& h : all) o += std::format("#include \"{}\"\n", h.includePath);
    if (builtin) {
        o += "\n// テンプレートのスクリプトそのもの (この翻訳単位の中で、同じ名前空間に入れる)\n";
        for (const std::string& s : builtin->sources) o += std::format("#include \"{}\"\n", s);
    }
    o += "\n#include <cstring>\n#include <memory>\n#include <new>\n#include <string>\n#include <type_traits>\n#include <vector>\n\n";
    o += R"(namespace {
const RmApi* g_rmApi = nullptr;
template <class T> concept RmHasBegin = requires(T& t, ::rm::Entity e) { t.BeginPlay(e); };
template <class T> concept RmHasTick = requires(T& t, ::rm::Entity e, float dt) { t.Tick(e, dt); };
template <class T> concept RmHasEnd = requires(T& t, ::rm::Entity e) { t.EndPlay(e); };
template <class T> concept RmHasReload = requires(T& t, ::rm::Entity e) { t.OnReloaded(e); };
template <class T> concept RmHasHit = requires(T& t, ::rm::Entity e) { t.OnHit(e, e); };
template <class T> concept RmHasEnter = requires(T& t, ::rm::Entity e) { t.OnTriggerEnter(e, e); };
template <class T> concept RmHasExit = requires(T& t, ::rm::Entity e) { t.OnTriggerExit(e, e); };
template <class T> concept RmHasClick = requires(T& t, ::rm::Entity e) { t.OnClick(e); };
template <class T> concept RmHasEvent = requires(T& t, ::rm::Entity e, const ::rm::Event& ev) { t.OnEvent(e, ev); };
template <class T> concept RmHasCollisionExit = requires(T& t, ::rm::Entity e) { t.OnCollisionExit(e, e); };
template <class T> concept RmHasFixed = requires(T& t, ::rm::Entity e, float dt) { t.OnFixedUpdate(e, dt); };
template <class T> void RmBegin(void* s, RmEntityId e) { static_cast<T*>(s)->BeginPlay(::rm::Entity(e)); }
template <class T> void RmTick(void* s, RmEntityId e, float dt) { static_cast<T*>(s)->Tick(::rm::Entity(e), dt); }
template <class T> void RmEnd(void* s, RmEntityId e) { static_cast<T*>(s)->EndPlay(::rm::Entity(e)); }
template <class T> void RmReload(void* s, RmEntityId e) { static_cast<T*>(s)->OnReloaded(::rm::Entity(e)); }
template <class T> void RmHit(void* s, RmEntityId e, RmEntityId o) { static_cast<T*>(s)->OnHit(::rm::Entity(e), ::rm::Entity(o)); }
template <class T> void RmEnter(void* s, RmEntityId e, RmEntityId o) { static_cast<T*>(s)->OnTriggerEnter(::rm::Entity(e), ::rm::Entity(o)); }
template <class T> void RmExit(void* s, RmEntityId e, RmEntityId o) { static_cast<T*>(s)->OnTriggerExit(::rm::Entity(e), ::rm::Entity(o)); }
template <class T> void RmClick(void* s, RmEntityId e) { static_cast<T*>(s)->OnClick(::rm::Entity(e)); }
template <class T> void RmCollisionExit(void* s, RmEntityId e, RmEntityId o) { static_cast<T*>(s)->OnCollisionExit(::rm::Entity(e), ::rm::Entity(o)); }
template <class T> void RmFixed(void* s, RmEntityId e, float dt) { static_cast<T*>(s)->OnFixedUpdate(::rm::Entity(e), dt); }
template <class T> void RmEventHook(void* s, RmEntityId e, const RmEvent* ev) {
    const ::rm::Event x{ev->name ? ev->name : "", ::rm::Entity(ev->sender), ev->number, ev->text ? ev->text : "", ::rm::Entity(ev->entity)};
    static_cast<T*>(s)->OnEvent(::rm::Entity(e), x);
}
template <class T> constexpr void (*RmBeginOf())(void*, RmEntityId) { if constexpr (RmHasBegin<T>) return &RmBegin<T>; else return nullptr; }
template <class T> constexpr void (*RmTickOf())(void*, RmEntityId, float) { if constexpr (RmHasTick<T>) return &RmTick<T>; else return nullptr; }
template <class T> constexpr void (*RmEndOf())(void*, RmEntityId) { if constexpr (RmHasEnd<T>) return &RmEnd<T>; else return nullptr; }
template <class T> constexpr void (*RmReloadOf())(void*, RmEntityId) { if constexpr (RmHasReload<T>) return &RmReload<T>; else return nullptr; }
template <class T> constexpr void (*RmHitOf())(void*, RmEntityId, RmEntityId) { if constexpr (RmHasHit<T>) return &RmHit<T>; else return nullptr; }
template <class T> constexpr void (*RmEnterOf())(void*, RmEntityId, RmEntityId) { if constexpr (RmHasEnter<T>) return &RmEnter<T>; else return nullptr; }
template <class T> constexpr void (*RmExitOf())(void*, RmEntityId, RmEntityId) { if constexpr (RmHasExit<T>) return &RmExit<T>; else return nullptr; }
template <class T> constexpr void (*RmClickOf())(void*, RmEntityId) { if constexpr (RmHasClick<T>) return &RmClick<T>; else return nullptr; }
template <class T> constexpr void (*RmEventOf())(void*, RmEntityId, const RmEvent*) { if constexpr (RmHasEvent<T>) return &RmEventHook<T>; else return nullptr; }
template <class T> constexpr void (*RmCollisionExitOf())(void*, RmEntityId, RmEntityId) { if constexpr (RmHasCollisionExit<T>) return &RmCollisionExit<T>; else return nullptr; }
template <class T> constexpr void (*RmFixedOf())(void*, RmEntityId, float) { if constexpr (RmHasFixed<T>) return &RmFixed<T>; else return nullptr; }
// A std::vector field, worked here (this DLL's C runtime owns its memory).
template <class V> uint64_t RmVecSize(const void* v) { return static_cast<const V*>(v)->size(); }
template <class V> void RmVecResize(void* v, uint64_t n) { static_cast<V*>(v)->resize(static_cast<size_t>(n)); }
template <class V> void* RmVecAt(void* v, uint64_t i) { return &(*static_cast<V*>(v))[static_cast<size_t>(i)]; }
}  // namespace

const RmApi* rm::Api() { return g_rmApi; }

)";
    std::vector<const Struct*> scripts, structs;
    std::vector<std::pair<const Enum*, const Header*>> enums;
    for (const Header& h : all) {
        for (const Struct& s : h.structs) (s.macro == "RM_SCRIPT" ? scripts : structs).push_back(&s);
        for (const Enum& e : h.enums) enums.push_back({&e, &h});
    }
    auto headerOf = [&](const Struct* s) -> std::string {
        for (const Header& h : all) {
            for (const Struct& x : h.structs) {
                if (&x == s) return h.includePath;
            }
        }
        return {};
    };
    // enum と構造体は互いにアドレスで参照する: 先に宣言する。
    o += "namespace rmgen_scripts {\n";
    for (const auto& [e, h] : enums) o += std::format("extern const RmEnumDesc E_{};\n", Id(e->Qualified()));
    for (const Struct* s : structs) o += std::format("extern const RmStructDesc S_{};\n", Id(s->Qualified()));
    o += "}  // namespace rmgen_scripts\n\n";

    for (const auto& [e, h] : enums) {
        const std::string q = e->Qualified(), id = Id(q), cpp = Cpp(q);
        o += std::format("static_assert(std::is_enum_v<{}>, \"{} は enum class にしてください\");\n", cpp, q);
        o += std::format("static const RmEnumItem EI_{}[] = {{\n", id);
        for (const auto& it : e->items) {
            o += std::format("    {{\"{}\", \"{}\", static_cast<int64_t>({}::{})}},\n", it.name, it.label.empty() ? it.name : it.label, cpp, it.name);
        }
        o += "};\n";
        o += std::format(
            "const RmEnumDesc rmgen_scripts::E_{0} = {{\"{1}\", EI_{0}, {3}u,\n"
            "    [](const void* p) -> int64_t {{ return static_cast<int64_t>(*static_cast<const {2}*>(p)); }},\n"
            "    [](void* p, int64_t v) {{ *static_cast<{2}*>(p) = static_cast<{2}>(v); }}}};\n\n",
            id, q, cpp, e->items.size());
    }

    for (const Struct* s : structs) {
        const std::string q = s->Qualified(), id = Id(q), cpp = Cpp(q);
        o += std::format("static_assert(std::is_aggregate_v<{0}>, \"{1}: RM_STRUCT は集成体 (コンストラクタも private も基底クラスも無い struct) にしてください\");\n",
                         cpp, q);
        o += std::format("static_assert(::rm::detail::CountFields<{0}>() == {1}, \"{2} の欄の数が変わっています。ビルドし直してください\");\n", cpp,
                         s->fields.size(), q);
        size_t props = 0;
        std::string before;
        const std::string fields = ScriptFields(*s, before, props);
        o += before;
        if (props > 0) o += std::format("static const RmFieldDesc F_{}[] = {{\n{}}};\n", id, fields);
        o += std::format(
            "const RmStructDesc rmgen_scripts::S_{0} = {{\"{1}\", \"{2}\", sizeof({3}), alignof({3}), {4}, {5}u,\n"
            "    [](void* p) {{ new (p) {3}(); }}, [](void* p) {{ std::destroy_at(static_cast<{3}*>(p)); }},\n"
            "    [](void* d, const void* s) {{ *static_cast<{3}*>(d) = *static_cast<const {3}*>(s); }}}};\n\n",
            id, q, s->label.empty() ? s->name : s->label, cpp, props > 0 ? "F_" + id : std::string("nullptr"), props);
    }

    std::string table;
    for (const Struct* s : scripts) {
        const std::string q = s->Qualified(), id = Id(q), cpp = Cpp(q);
        o += std::format("static_assert(std::is_aggregate_v<{0}>, \"{1}: スクリプトは集成体 (コンストラクタも private も基底クラスも無い struct) にしてください\");\n",
                         cpp, q);
        o += std::format("static_assert(::rm::detail::CountFields<{0}>() == {1}, \"{2} の欄の数が変わっています。ビルドし直してください\");\n", cpp,
                         s->fields.size(), q);
        size_t props = 0;
        std::string before;
        const std::string fields = ScriptFields(*s, before, props);
        o += before;
        if (props > 0) o += std::format("static const RmFieldDesc F_{}[] = {{\n{}}};\n", id, fields);
        o += "\n";
        table += std::format(
            "    {{\"{0}\", \"{1}\", \"{2}\", sizeof({3}), alignof({3}), {4}, {5},\n"
            "     [](void* p) {{ new (p) {3}(); }}, [](void* p) {{ std::destroy_at(static_cast<{3}*>(p)); }},\n"
            "     [](void* d, const void* s) {{ *static_cast<{3}*>(d) = *static_cast<const {3}*>(s); }},\n"
            "     RmBeginOf<{3}>(), RmTickOf<{3}>(), RmEndOf<{3}>(), RmReloadOf<{3}>(), RmHitOf<{3}>(), RmEnterOf<{3}>(), RmExitOf<{3}>(),\n"
            "     RmClickOf<{3}>(), RmEventOf<{3}>(), RmCollisionExitOf<{3}>(), RmFixedOf<{3}>()}},\n",
            q, s->label.empty() ? s->name : s->label, headerOf(s), cpp, props > 0 ? "F_" + id : std::string("nullptr"), props);
    }
    if (scripts.empty()) {
        o += "static const RmScriptDesc* const kRmScripts = nullptr;\n";
    } else {
        o += "static const RmScriptDesc kRmScripts[] = {\n" + table + "};\n";
    }
    o += R"(
// The scripts' std::string fields, read and written here (with this DLL's C runtime) for the engine.
static uint64_t RmStringGet(const void* field, char* buf, uint64_t cap) {
    const std::string& s = *static_cast<const std::string*>(field);
    if (buf && cap > 0) {
        const size_t n = s.size() < cap - 1 ? s.size() : static_cast<size_t>(cap - 1);
        std::memcpy(buf, s.data(), n);
        buf[n] = '\0';
    }
    return s.size();
}
static void RmStringSet(void* field, const char* utf8, uint64_t len) { static_cast<std::string*>(field)->assign(utf8, static_cast<size_t>(len)); }
#ifdef _DEBUG
static constexpr uint32_t kRmModuleFlags = RmModuleFlag_Debug;
#else
static constexpr uint32_t kRmModuleFlags = 0;
#endif
)";
    if (builtin) {
        o += std::format(R"(
// エンジン (ゲーム制作の BuiltinScriptsInfo) が呼ぶ。api: スクリプトが使う表 (null: 今のまま。一覧だけ欲しいとき)。
extern "C" const RmModule* {}(const RmApi* api) {{
    if (api) g_rmApi = api;
    static const RmModule module{{RM_ABI_VERSION, kRmModuleFlags, {}u, kRmScripts, &RmStringGet, &RmStringSet}};
    return &module;
}}

#undef rmgen_scripts
#undef rm
)",
                         BuiltinScriptsFunction(*builtin), scripts.size());
        return o;
    }
    o += std::format(R"(
extern "C" __declspec(dllexport) const RmModule* RmModuleInit(const RmApi* api, uint32_t abi) {{
    // The engine and this DLL must agree on the boundary (RmAbi.h); another version is refused.
    if (abi != RM_ABI_VERSION || !api || api->abi != RM_ABI_VERSION) return nullptr;
    g_rmApi = api;
    static const RmModule module{{RM_ABI_VERSION, kRmModuleFlags, {}u, kRmScripts, &RmStringGet, &RmStringSet}};
    return &module;
}}
)",
                     scripts.size());
    // データのアセットになれる型 (スクリプトの RM_STRUCT 全部。.rmdata: game_production/runtime/DataAssets.h)。RmModule は変えずに
    // 別の関数で出す (前の DLL には無い: エンジンは無ければ型なしとする)。
    std::string list;
    for (const Struct* s : structs) list += std::format("    &rmgen_scripts::S_{},\n", Id(s->Qualified()));
    if (list.empty()) {
        o += "\nextern \"C\" __declspec(dllexport) const RmStructDesc* const* RmDataTypes(uint32_t* count) {\n    if (count) *count = 0;\n    return nullptr;\n}\n";
    } else {
        o += "\nstatic const RmStructDesc* const kRmDataTypes[] = {\n" + list + "};\n";
        o += std::format("extern \"C\" __declspec(dllexport) const RmStructDesc* const* RmDataTypes(uint32_t* count) {{\n    if (count) *count = {}u;\n    return kRmDataTypes;\n}}\n",
                         structs.size());
    }
    return o;
}

}  // namespace rmgen
