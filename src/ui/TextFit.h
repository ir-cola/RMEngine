#pragma once
// 1 行に入らない文字を "…" で切るとき、前から何文字残すか (Painter::Text が使う: 2026-12-07 ROADMAP 16)。
// 幅の測り方は呼ぶ側が渡す (DirectWrite)。純粋 (テストは tests/TestTextFit.cpp)。

#include <cstddef>
#include <string>
#include <string_view>

namespace rm::ui {

inline constexpr wchar_t kEllipsis = L'…';  // "…"

// `text` が `maxWidth` に入るなら text.size()。入らないなら、前から残す文字数 (UTF-16 の数): その後ろに "…" を
// 付けたものが `maxWidth` に入る一番長いもの。`measure(s)` は s の幅 (長いほど広い)。長さを半分ずつ絞って探す
// (測るのは 2 を底にした長さの対数の回数)。サロゲートペアの間では切らない。"…" の直前の空白は残さない。
// "…" だけでも入らないときは 0。
template <class Measure>
size_t EllipsisKeep(std::wstring_view text, float maxWidth, Measure&& measure) {
    if (text.empty() || measure(text) <= maxWidth) return text.size();
    // k 文字で切ったとき、ペアの前半が最後に残るなら 1 つ手前で切る (k が増えれば戻した値も減らない)。
    const auto boundary = [&](size_t k) { return k > 0 && text[k - 1] >= 0xD800 && text[k - 1] <= 0xDBFF ? k - 1 : k; };
    std::wstring probe;
    const auto fits = [&](size_t k) {
        probe.assign(text.substr(0, k));
        probe.push_back(kEllipsis);
        return measure(std::wstring_view(probe)) <= maxWidth;
    };
    // fits(boundary(k)) は k が増えると true から false に変わる: その境目を探す (0 は入らなくても 0)。
    size_t lo = 0, hi = text.size() - 1;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo + 1) / 2;
        if (fits(boundary(mid))) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    size_t keep = boundary(lo);
    while (keep > 0 && (text[keep - 1] == L' ' || text[keep - 1] == L'\t' || text[keep - 1] == L'　')) --keep;
    return keep;
}

// `text` の前 `keep` 文字と "…" (keep が全部なら text のまま)。
inline std::wstring WithEllipsis(std::wstring_view text, size_t keep) {
    if (keep >= text.size()) return std::wstring(text);
    std::wstring s(text.substr(0, keep));
    s.push_back(kEllipsis);
    return s;
}

}  // namespace rm::ui
