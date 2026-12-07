// 1 行に入らない文字を "…" で切るときに残す数 (src/ui/TextFit.h) のテスト。幅は 1 文字 10 として測る
// (サロゲートペアは 2 つで 1 文字分、"…" も 10)。

#include "Test.h"

#include "ui/TextFit.h"

#include <string>
#include <string_view>

using rm::ui::EllipsisKeep;
using rm::ui::WithEllipsis;

namespace {
int g_measured = 0;  // 測った回数
float Width(std::wstring_view s) {
    ++g_measured;
    float w = 0;
    for (const wchar_t ch : s) {
        if (ch >= 0xDC00 && ch <= 0xDFFF) continue;  // (ペアの後半は前半と合わせて 1 文字)
        w += 10.f;
    }
    return w;
}
}  // namespace

RM_TEST(TextFit_WholeTextWhenItFits) {
    CHECK(EllipsisKeep(L"Rotation", 80.f, Width) == 8);
    CHECK(EllipsisKeep(L"Rotation", 500.f, Width) == 8);
    CHECK(EllipsisKeep(L"", 0.f, Width) == 0);
}

RM_TEST(TextFit_LongestPrefixPlusEllipsis) {
    // "Transform 2D" (12 文字) を 70 に: 6 文字 + "…" = 70。
    CHECK(EllipsisKeep(L"Transform 2D", 70.f, Width) == 6);
    CHECK(WithEllipsis(L"Transform 2D", 6) == L"Transf…");
    CHECK(EllipsisKeep(L"Transform 2D", 79.f, Width) == 6);
    CHECK(EllipsisKeep(L"Transform 2D", 100.f, Width) == 9);
    CHECK(WithEllipsis(L"abc", 3) == L"abc");
}

RM_TEST(TextFit_NothingFits) {
    CHECK(EllipsisKeep(L"Temperature", 5.f, Width) == 0);   // "…" も入らない
    CHECK(EllipsisKeep(L"Temperature", 10.f, Width) == 0);  // "…" だけ
}

RM_TEST(TextFit_DropsSpaceBeforeEllipsis) {
    // "Nav agent (2D)" を 110 に: 10 文字 "Nav agent " + "…" が入るが、10 文字目の空白は残さない。
    CHECK(EllipsisKeep(L"Nav agent (2D)", 110.f, Width) == 9);
    CHECK(EllipsisKeep(L"Transform 2D", 110.f, Width) == 9);
    CHECK(EllipsisKeep(L"気　温度", 30.f, Width) == 1);  // (全角の空白も)
}

RM_TEST(TextFit_KeepsSurrogatePairsWhole) {
    // "a😀b😀c": 😀 は 2 つの UTF-16 で 1 文字。幅は 5 文字 = 50。
    const std::wstring s = L"a\U0001F600b\U0001F600c";
    CHECK(s.size() == 7);
    CHECK(EllipsisKeep(s, 30.f, Width) == 3);  // "a😀…"
    CHECK(EllipsisKeep(s, 20.f, Width) == 1);  // "a…" (ペアの前半だけは残さない)
    for (float w = 0; w < 60.f; w += 1.f) {
        const size_t keep = EllipsisKeep(s, w, Width);
        CHECK(keep == 0 || !(s[keep - 1] >= 0xD800 && s[keep - 1] <= 0xDBFF));
    }
}

RM_TEST(TextFit_MeasuresFewTimes) {
    const std::wstring longText(1000, L'x');
    g_measured = 0;
    CHECK(EllipsisKeep(longText, 205.f, Width) == 19);
    CHECK(g_measured <= 12);  // (全体 1 回 + 半分ずつ 10 回ほど)
}
