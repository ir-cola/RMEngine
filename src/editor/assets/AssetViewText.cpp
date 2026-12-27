#include "editor/assets/AssetViewText.h"

#include "base/Utf.h"
#include "core/asset/AssetIndex.h"
#include "editor/lang/Lang.h"
#include "platform/Win.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>

namespace rm::editor {

namespace {

bool ValidUtf8(std::string_view s) {
    size_t i = 0;
    while (i < s.size()) {
        const auto c = static_cast<unsigned char>(s[i]);
        const size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (n == 0) return false;
        if (i + n > s.size()) return true;  // (大きいファイルを途中で切った最後の 1 文字)
        for (size_t k = 1; k < n; ++k) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        }
        i += n;
    }
    return true;
}

// 等幅の文字で何マスか (全角 = 2)。
int CellsOf(wchar_t ch) {
    if (ch < 0x1100) return 1;
    if (ch >= 0xFF61 && ch <= 0xFFDC) return 1;                        // 半角カナ
    if (ch >= 0xDC00 && ch <= 0xDFFF) return 0;                        // サロゲートの後ろ半分
    if (ch >= 0x2000 && ch < 0x2E80) return ch >= 0x2460 ? 2 : 1;      // 記号
    return 2;
}

bool IsVector(const json::Value& v) {
    if (v.Size() > 4) return false;
    return std::all_of(v.Items().begin(), v.Items().end(), [](const json::Value& x) { return x.IsNumber(); });
}

std::wstring NumberText(const json::Value& v) {
    if (v.IsInt()) return std::to_wstring(v.AsInt());
    std::wstring s = std::format(L"{:.4f}", v.AsDouble());
    while (s.size() > 1 && s.back() == L'0') s.pop_back();
    if (!s.empty() && s.back() == L'.') s.pop_back();
    return s;
}

const reflect::FieldDesc* FieldOf(const reflect::TypeDesc* type, std::string_view key) {
    if (!type) return nullptr;
    for (const reflect::FieldDesc& f : type->fields) {
        if (key == f.name) return &f;
    }
    return nullptr;
}

struct Outliner {
    const OutlineOptions& options;
    std::vector<OutlineRow> rows;
    bool full = false;

    std::wstring Text(const json::Value& v, const reflect::ValueType* t) const {
        if (v.IsString() && t && t->enumType) {
            for (const reflect::EnumItem& item : t->enumType->items) {
                if (v.AsString() == item.name) return Utf8ToWide(TrU8(item.label ? item.label : item.name));
            }
        }
        if (v.IsString() && options.nameOf && asset::IsGuid(v.AsString())) {
            if (const std::wstring name = options.nameOf(v.AsString()); !name.empty()) return name;
        }
        return ShortValue(v);
    }

    void Add(int depth, std::wstring name, const json::Value& v, const reflect::ValueType* t, const reflect::ArrayOps* array) {
        if (rows.size() >= options.most) {
            full = true;
            return;
        }
        const bool inside = depth < 8 && ((v.IsArray() && v.Size() > 0 && !IsVector(v)) || (v.IsObject() && v.Size() > 0));
        rows.push_back({depth, std::move(name), Text(v, t), inside});
        if (!inside) return;
        if (v.IsObject()) {
            Members(depth + 1, v, t ? t->structType : nullptr);
            return;
        }
        for (size_t i = 0; i < v.Size() && !full; ++i) {
            const json::Value& e = v.At(i);
            // 要素の名前: 中に name か id があれば、それも (「2  カメラ」)。
            std::wstring label = std::to_wstring(i + 1);
            if (e.IsObject()) {
                if (const json::Value* n = e.Find("name"); n && n->IsString() && !n->AsString().empty()) label += L"  " + Utf8ToWide(n->AsString());
            }
            Add(depth + 1, std::move(label), e, array ? &array->element : nullptr, nullptr);
        }
    }

    void Members(int depth, const json::Value& object, const reflect::TypeDesc* type) {
        for (const auto& [key, member] : object.Members()) {
            if (full) return;
            const reflect::FieldDesc* f = FieldOf(type, key);
            Add(depth, Utf8ToWide(f ? TrU8(f->Label()) : key), member, f ? &f->value : nullptr, f ? f->array : nullptr);
        }
    }
};

}  // namespace

bool LooksBinary(std::string_view bytes) {
    if (bytes.starts_with("\xFF\xFE") || bytes.starts_with("\xFE\xFF")) return false;
    const std::string_view head = bytes.substr(0, 8192);
    if (head.find('\0') != std::string_view::npos) return true;
    size_t odd = 0;
    for (const char ch : head) {
        const auto c = static_cast<unsigned char>(ch);
        odd += c < 0x20 && c != '\t' && c != '\n' && c != '\r' && c != '\f' && c != 0x1B;
    }
    return odd * 50 > head.size();  // (制御文字が 2% を超える)
}

std::wstring DecodeTextFile(std::string_view b) {
    if (b.starts_with("\xEF\xBB\xBF")) return Utf8ToWide(b.substr(3));
    if (b.starts_with("\xFF\xFE") || b.starts_with("\xFE\xFF")) {
        const bool big = b[0] == '\xFE';
        std::wstring out;
        out.reserve(b.size() / 2);
        for (size_t i = 2; i + 1 < b.size(); i += 2) {
            const auto lo = static_cast<unsigned char>(b[big ? i + 1 : i]), hi = static_cast<unsigned char>(b[big ? i : i + 1]);
            out += static_cast<wchar_t>(lo | (hi << 8));
        }
        return out;
    }
    if (ValidUtf8(b)) return Utf8ToWide(b);
    constexpr UINT kShiftJis = 932;
    const int size = static_cast<int>(std::min<size_t>(b.size(), 0x7FFFFFFF));
    const int n = MultiByteToWideChar(kShiftJis, 0, b.data(), size, nullptr, 0);
    if (n <= 0) return Utf8ToWide(b);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(kShiftJis, 0, b.data(), size, out.data(), n);
    return out;
}

std::vector<TextLine> WrapText(std::wstring_view text, int cells) {
    cells = std::max(cells, 8);
    std::vector<TextLine> lines;
    size_t at = 0;
    uint32_t number = 1;
    while (at <= text.size()) {
        size_t end = text.find_first_of(L"\r\n", at);
        if (end == std::wstring_view::npos) end = text.size();
        uint32_t shown = number;
        size_t start = at;
        int used = 0;
        for (size_t i = at; i < end; ++i) {
            const int n = text[i] == L'\t' ? 4 - used % 4 : CellsOf(text[i]);
            if (used + n > cells && i > start) {
                // 英単語の途中では切らない (近くに空白があれば、その後ろから)。
                size_t cut = i;
                if (text[i] < 0x80 && text[i] != L' ') {
                    const size_t space = text.rfind(L' ', i - 1);
                    if (space != std::wstring_view::npos && space > start && i - space < static_cast<size_t>(cells) / 2) cut = space + 1;
                }
                lines.push_back({static_cast<uint32_t>(start), static_cast<uint32_t>(cut - start), shown});
                shown = 0;
                start = cut;
                used = 0;
                for (size_t k = cut; k < i; ++k) used += text[k] == L'\t' ? 4 - used % 4 : CellsOf(text[k]);
            }
            used += n;
        }
        lines.push_back({static_cast<uint32_t>(start), static_cast<uint32_t>(end - start), shown});
        ++number;
        if (end >= text.size()) break;
        at = end + (text[end] == L'\r' && end + 1 < text.size() && text[end + 1] == L'\n' ? 2 : 1);
    }
    return lines;
}

std::wstring ShortValue(const json::Value& v) {
    if (v.IsNull()) return Tr(L"なし");
    if (v.IsBool()) return v.AsBool() ? Tr(L"はい") : Tr(L"いいえ");
    if (v.IsNumber()) return NumberText(v);
    if (v.IsString()) {
        std::wstring s = Utf8ToWide(v.AsString());
        std::replace_if(s.begin(), s.end(), [](wchar_t c) { return c == L'\n' || c == L'\r' || c == L'\t'; }, L' ');
        return s;
    }
    if (v.IsArray() && v.Size() > 0 && IsVector(v)) {
        std::wstring s;
        for (const json::Value& x : v.Items()) s += (s.empty() ? L"" : L", ") + NumberText(x);
        return s;
    }
    return TrF(L"{} 個", v.Size());
}

std::vector<OutlineRow> OutlineOf(const json::Value& value, const OutlineOptions& options, bool* truncated) {
    Outliner o{options, {}, false};
    if (value.IsObject()) {
        o.Members(0, value, options.type);
    } else {
        o.Add(0, Tr(L"中身"), value, nullptr, nullptr);
    }
    if (truncated) *truncated = o.full;
    return std::move(o.rows);
}

}  // namespace rm::editor
