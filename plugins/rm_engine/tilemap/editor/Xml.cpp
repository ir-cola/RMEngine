#include "rm_engine/tilemap/editor/Xml.h"

#include <charconv>
#include <cstdint>
#include <format>

namespace rm::tilemap::xml {

namespace {

constexpr int kMaxDepth = 256;  // (壊れた・悪意のある文書で再帰が深くなりすぎないように)

class Reader {
public:
    explicit Reader(std::string_view s) : s_(s) {}

    std::optional<Node> Document(std::string* error) {
        if (s_.starts_with("\xEF\xBB\xBF")) at_ = 3;
        SkipMisc();
        if (at_ >= s_.size() || s_[at_] != '<') return Fail(error, "要素がありません");
        Node root;
        if (!Element(root, 0)) return Fail(error, problem_);
        SkipMisc();
        if (at_ < s_.size()) return Fail(error, "一番上の要素の後ろに余分なものがあります");
        return root;
    }

private:
    std::string_view s_;
    size_t at_ = 0;
    std::string problem_;

    std::optional<Node> Fail(std::string* error, std::string_view why) {
        if (error) {
            size_t line = 1;
            for (size_t i = 0; i < at_ && i < s_.size(); ++i) line += s_[i] == '\n' ? 1 : 0;
            *error = std::format("XML が読めません ({} 行目): {}", line, why);
        }
        return std::nullopt;
    }
    bool Bad(std::string why) {
        if (problem_.empty()) problem_ = std::move(why);
        return false;
    }

    static bool Space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
    static bool NameChar(char c) { return !Space(c) && c != '=' && c != '>' && c != '/' && c != '<' && c != '"' && c != '\'' && c != '?'; }
    void SkipSpace() {
        while (at_ < s_.size() && Space(s_[at_])) ++at_;
    }
    bool Skip(std::string_view end) {
        const size_t e = s_.find(end, at_);
        if (e == std::string_view::npos) return false;
        at_ = e + end.size();
        return true;
    }
    // 要素の外の、読み飛ばすもの (空白・宣言・注釈・DOCTYPE)。
    bool SkipMisc() {
        for (;;) {
            SkipSpace();
            if (s_.substr(at_).starts_with("<?")) {
                if (!Skip("?>")) return Bad("<? が閉じていません");
            } else if (s_.substr(at_).starts_with("<!--")) {
                if (!Skip("-->")) return Bad("注釈が閉じていません");
            } else if (s_.substr(at_).starts_with("<!DOCTYPE")) {
                if (!Skip(">")) return Bad("DOCTYPE が閉じていません");
            } else {
                return true;
            }
        }
    }
    std::string_view Name() {
        const size_t from = at_;
        while (at_ < s_.size() && NameChar(s_[at_])) ++at_;
        return s_.substr(from, at_ - from);
    }

    static void AppendUtf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x110000) {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    // 文字参照を戻した文字を `out` に足す (`raw` は & を含むかもしれない生の文字)。
    bool Unescape(std::string_view raw, std::string& out) {
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] != '&') {
                out += raw[i];
                continue;
            }
            const size_t semi = raw.find(';', i);
            if (semi == std::string_view::npos) return Bad("& の後に ; がありません");
            const std::string_view ref = raw.substr(i + 1, semi - i - 1);
            if (ref == "lt") out += '<';
            else if (ref == "gt") out += '>';
            else if (ref == "amp") out += '&';
            else if (ref == "quot") out += '"';
            else if (ref == "apos") out += '\'';
            else if (ref.starts_with('#')) {
                const bool hex = ref.size() > 1 && (ref[1] == 'x' || ref[1] == 'X');
                const std::string_view digits = ref.substr(hex ? 2 : 1);
                uint32_t cp = 0;
                const auto [p, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), cp, hex ? 16 : 10);
                if (ec != std::errc{} || p != digits.data() + digits.size() || digits.empty()) return Bad("文字参照が読めません");
                AppendUtf8(out, cp);
            } else {
                return Bad(std::format("知らない文字参照 &{};", ref));
            }
            i = semi;
        }
        return true;
    }

    bool Element(Node& node, int depth) {
        if (depth > kMaxDepth) return Bad("入れ子が深すぎます");
        ++at_;  // '<'
        node.name = std::string(Name());
        if (node.name.empty()) return Bad("要素の名前がありません");
        // 属性
        for (;;) {
            SkipSpace();
            if (at_ >= s_.size()) return Bad(std::format("<{}> が閉じていません", node.name));
            if (s_[at_] == '/') {
                if (at_ + 1 >= s_.size() || s_[at_ + 1] != '>') return Bad("/ の後に > がありません");
                at_ += 2;
                return true;  // <a/>
            }
            if (s_[at_] == '>') {
                ++at_;
                break;
            }
            std::string key(Name());
            if (key.empty()) return Bad(std::format("<{}> の属性が読めません", node.name));
            SkipSpace();
            if (at_ >= s_.size() || s_[at_] != '=') return Bad(std::format("属性 {} に = がありません", key));
            ++at_;
            SkipSpace();
            if (at_ >= s_.size() || (s_[at_] != '"' && s_[at_] != '\'')) return Bad(std::format("属性 {} の値に引用符がありません", key));
            const char quote = s_[at_++];
            const size_t end = s_.find(quote, at_);
            if (end == std::string_view::npos) return Bad(std::format("属性 {} の値が閉じていません", key));
            std::string value;
            if (!Unescape(s_.substr(at_, end - at_), value)) return false;
            at_ = end + 1;
            node.attributes.emplace_back(std::move(key), std::move(value));
        }
        // 中身
        for (;;) {
            if (at_ >= s_.size()) return Bad(std::format("<{}> が閉じていません", node.name));
            const std::string_view rest = s_.substr(at_);
            if (rest.starts_with("</")) {
                at_ += 2;
                const std::string_view close = Name();
                SkipSpace();
                if (close != node.name || at_ >= s_.size() || s_[at_] != '>') return Bad(std::format("<{}> を閉じる </{}> がありません", node.name, node.name));
                ++at_;
                return true;
            }
            if (rest.starts_with("<!--")) {
                if (!Skip("-->")) return Bad("注釈が閉じていません");
            } else if (rest.starts_with("<![CDATA[")) {
                at_ += 9;
                const size_t end = s_.find("]]>", at_);
                if (end == std::string_view::npos) return Bad("CDATA が閉じていません");
                node.text += s_.substr(at_, end - at_);
                at_ = end + 3;
            } else if (rest.starts_with("<?")) {
                if (!Skip("?>")) return Bad("<? が閉じていません");
            } else if (rest.starts_with('<')) {
                Node child;
                if (!Element(child, depth + 1)) return false;
                node.children.push_back(std::move(child));
            } else {
                const size_t end = s_.find('<', at_);
                const size_t stop = end == std::string_view::npos ? s_.size() : end;
                if (!Unescape(s_.substr(at_, stop - at_), node.text)) return false;
                at_ = stop;
            }
        }
    }
};

}  // namespace

const std::string* Node::Attr(std::string_view key) const {
    for (const auto& [k, v] : attributes)
        if (k == key) return &v;
    return nullptr;
}

std::string Node::Text(std::string_view key, std::string_view def) const {
    const std::string* v = Attr(key);
    return v ? *v : std::string(def);
}

int Node::Int(std::string_view key, int def) const {
    const std::string* v = Attr(key);
    if (!v) return def;
    int out = 0;
    const char* b = v->data();
    if (!v->empty() && *b == '+') ++b;
    const auto [p, ec] = std::from_chars(b, v->data() + v->size(), out);
    if (ec == std::errc{} && p == v->data() + v->size()) return out;
    // (「1.0」のように書いた整数)
    const double d = Number(key, def);
    return static_cast<int>(d);
}

double Node::Number(std::string_view key, double def) const {
    const std::string* v = Attr(key);
    if (!v || v->empty()) return def;
    double out = 0;
    const auto [p, ec] = std::from_chars(v->data(), v->data() + v->size(), out);
    return ec == std::errc{} && p == v->data() + v->size() ? out : def;
}

const Node* Node::Child(std::string_view childName) const {
    for (const Node& c : children)
        if (c.name == childName) return &c;
    return nullptr;
}

std::optional<Node> Parse(std::string_view text, std::string* error) { return Reader(text).Document(error); }

}  // namespace rm::tilemap::xml
