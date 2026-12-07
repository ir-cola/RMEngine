#include "base/FileName.h"

#include "base/Utf.h"

#include <string>

namespace rm {

FileNameError ValidateFileName(std::string_view utf8, size_t maxChars) {
    if (utf8.empty()) return FileNameError::Empty;
    const std::wstring w = Utf8ToWide(utf8);
    if (w.size() > maxChars) return FileNameError::TooLong;
    for (const wchar_t c : w) {
        if (c < 0x20) return FileNameError::InvalidChar;
        switch (c) {
            case L'<': case L'>': case L':': case L'"': case L'/': case L'\\': case L'|': case L'?': case L'*':
                return FileNameError::InvalidChar;
            default: break;
        }
    }
    if (w.front() == L' ') return FileNameError::LeadingSpace;
    if (w.back() == L'.' || w.back() == L' ') return FileNameError::TrailingDotOrSpace;

    // 予約されたデバイス名は最初のドットより前の部分に当たる ("con.txt" も予約済み)。
    std::wstring stem = w.substr(0, w.find(L'.'));
    while (!stem.empty() && stem.back() == L' ') stem.pop_back();
    for (auto& c : stem) {
        if (c >= L'a' && c <= L'z') c = static_cast<wchar_t>(c - L'a' + L'A');
    }
    if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL") return FileNameError::ReservedName;
    if (stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) && stem[3] >= L'1' && stem[3] <= L'9') {
        return FileNameError::ReservedName;
    }
    return FileNameError::None;
}

namespace {
constexpr std::string_view kWideSpace = "\xE3\x80\x80";  // 全角の空白 (U+3000)
bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
}  // namespace

std::string TrimPathText(std::string_view utf8) {
    for (;;) {
        if (utf8.starts_with(kWideSpace)) utf8.remove_prefix(kWideSpace.size());
        else if (!utf8.empty() && IsSpace(utf8.front())) utf8.remove_prefix(1);
        else break;
    }
    for (;;) {
        if (utf8.ends_with(kWideSpace)) utf8.remove_suffix(kWideSpace.size());
        else if (!utf8.empty() && IsSpace(utf8.back())) utf8.remove_suffix(1);
        else break;
    }
    return std::string(utf8);
}

}  // namespace rm
