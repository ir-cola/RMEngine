#include "rm_engine/game_ui/runtime/UiKeyboard.h"

#include "base/Utf.h"
#include "rm_engine/game_ui/runtime/UiControls.h"

#include <algorithm>
#include <cmath>

namespace rm::game_ui {

namespace {

// 5 行 × 12 列。かなは 1 列が 1 つの行 (あ行・か行 …)。゛ ゜ 小 はキー (前の字に付ける)。
constexpr const wchar_t* kKana[] = {
    L"あかさたなはまやらわ\x309B、",
    L"いきしちにひみ（りを\x309C。",
    L"うくすつぬふむゆるん小！",
    L"えけせてねへめ）れ「ー？",
    L"おこそとのほもよろ」〜・",
};
constexpr const wchar_t* kLatin[] = {
    L"1234567890-_",
    L"qwertyuiop.,",
    L"asdfghjkl'!?",
    L"zxcvbnm@#&()",
};
constexpr const wchar_t* kLatinLast = L"/:;\"+=*%~$";  // (左の 2 マスは Shift)
constexpr const wchar_t* kSymbols[] = {
    L"!?@#$%&*()-_",
    L"+=/\\|~^`'\":;",
    L"<>[]{},.・…★☆",
    L"♪♥○×△□←→↑↓※〒",
    L"「」『』【】〜ー＝＋％＆",
};

// ゛ ゜ 小 の組 (ひらがな。カタカナは 0x60 足す)。
constexpr const wchar_t* kDakuten = L"かがきぎくぐけげこごさざしじすずせぜそぞただちぢつづてでとどはばひびふぶへべほぼうゔ";
constexpr const wchar_t* kHandakuten = L"はぱひぴふぷへぺほぽ";
constexpr const wchar_t* kSmall = L"あぁいぃうぅえぇおぉつっやゃゆゅよょわゎ";

bool IsHira(wchar_t c) { return c >= 0x3041 && c <= 0x3096; }
bool IsKata(wchar_t c) { return c >= 0x30A1 && c <= 0x30F6; }

// 組の表 `pairs` (ひらがな) で `c` を付けた方へ / 外した方へ。付けられなければ c。
wchar_t Toggle(const wchar_t* pairs, wchar_t c) {
    const bool kata = IsKata(c);
    const wchar_t h = kata ? static_cast<wchar_t>(c - 0x60) : c;
    for (const wchar_t* p = pairs; p[0] && p[1]; p += 2) {
        wchar_t out = 0;
        if (h == p[0]) out = p[1];
        if (h == p[1]) out = p[0];
        if (out) return kata ? static_cast<wchar_t>(out + 0x60) : out;
    }
    return c;
}

const wchar_t* PageLabel(UiKeyPage p) {
    switch (p) {
        case UiKeyPage::Hiragana: return L"あ";
        case UiKeyPage::Katakana: return L"ア";
        case UiKeyPage::Latin: return L"A";
        case UiKeyPage::Symbols: return L"#";
    }
    return L"";
}

bool KanaPage(UiKeyPage p) { return p == UiKeyPage::Hiragana || p == UiKeyPage::Katakana; }

// 最後の見える 1 字を消す (サロゲートペアは 2 つで 1 字)。
void PopChar(std::wstring& s) {
    if (s.empty()) return;
    s.pop_back();
    if (!s.empty() && s.back() >= 0xD800 && s.back() <= 0xDBFF) s.pop_back();
}

ui::KeyEvent Key(ui::Key k, bool shift = false) { return {k, false, shift, false}; }

}  // namespace

std::vector<UiKeyPage> KeyboardPages(const UiScreenKeyboard& k) {
    std::vector<UiKeyPage> out;
    if (k.kana) out.insert(out.end(), {UiKeyPage::Hiragana, UiKeyPage::Katakana});
    if (k.latin) out.push_back(UiKeyPage::Latin);
    if (k.symbols) out.push_back(UiKeyPage::Symbols);
    if (out.empty()) out.push_back(UiKeyPage::Latin);
    return out;
}

UiKeyPage CurrentPage(const UiScreenKeyboard& k) {
    const std::vector<UiKeyPage> pages = KeyboardPages(k);
    const auto it = std::find(pages.begin(), pages.end(), static_cast<UiKeyPage>(k.page));
    return it != pages.end() ? *it : pages.front();
}

UiKeyboardLayout KeyboardLayoutNow(const UiScreenKeyboard& k) { return KeyboardLayout(k, CurrentPage(k), k.caps, k.multiline); }

UiKeyboardLayout KeyboardLayout(const UiScreenKeyboard& k, UiKeyPage page, bool caps, bool multiline) {
    UiKeyboardLayout l;
    auto addRow = [&](std::wstring_view chars, int row, int from) {
        for (size_t i = 0; i < chars.size() && from + static_cast<int>(i) < kKeyboardColumns; ++i) {
            UiKey key;
            key.row = row;
            key.col = from + static_cast<int>(i);
            wchar_t c = chars[i];
            if (c == L'\x309B') {
                key.kind = UiKeyKind::Dakuten;
            } else if (c == L'\x309C') {
                key.kind = UiKeyKind::Handakuten;
            } else if (c == L'小' && KanaPage(page)) {
                key.kind = UiKeyKind::Small;
            } else {
                if (page == UiKeyPage::Katakana && IsHira(c)) c = static_cast<wchar_t>(c + 0x60);
                if (page == UiKeyPage::Latin && caps && c >= L'a' && c <= L'z') c = static_cast<wchar_t>(c - L'a' + L'A');
            }
            key.text = std::wstring(1, c);
            l.keys.push_back(std::move(key));
        }
    };
    int rows = 0;
    switch (page) {
        case UiKeyPage::Hiragana:
        case UiKeyPage::Katakana:
            for (const wchar_t* r : kKana) addRow(r, rows++, 0);
            break;
        case UiKeyPage::Latin: {
            for (const wchar_t* r : kLatin) addRow(r, rows++, 0);
            UiKey shift;
            shift.kind = UiKeyKind::Shift;
            shift.text = caps ? L"\x21EA" : L"\x21E7";  // ⇪ / ⇧
            shift.row = rows;
            shift.span = 2;
            l.keys.push_back(shift);
            addRow(kLatinLast, rows++, 2);
            break;
        }
        case UiKeyPage::Symbols:
            for (const wchar_t* r : kSymbols) addRow(r, rows++, 0);
            break;
    }
    // 下の行: ページ (2 つ以上のとき)・空白・(改行)・◀ ▶・消す・決定。空白が残りの幅。
    const int row = rows++;
    int col = 0;
    auto add = [&](UiKeyKind kind, std::wstring text, int span) {
        UiKey key;
        key.kind = kind;
        key.text = std::move(text);
        key.row = row;
        key.col = col;
        key.span = span;
        col += span;
        l.keys.push_back(std::move(key));
        return &l.keys.back();
    };
    const std::vector<UiKeyPage> pages = KeyboardPages(k);
    if (pages.size() > 1) {
        for (const UiKeyPage p : pages) add(UiKeyKind::Page, PageLabel(p), 1)->page = p;
    }
    const int fixed = 2 + 1 + 2 + (multiline ? 1 : 0);
    add(UiKeyKind::Space, Utf8ToWide(k.spaceLabel), std::max(1, kKeyboardColumns - col - fixed));
    if (multiline) add(UiKeyKind::Newline, L"\x23CE", 1);  // ⏎
    add(UiKeyKind::Left, L"\x25C0", 1);   // ◀
    add(UiKeyKind::Right, L"\x25B6", 1);  // ▶
    add(UiKeyKind::Backspace, L"\x232B", 1);  // ⌫
    add(UiKeyKind::Submit, Utf8ToWide(k.okLabel), 2);
    l.rows = rows;
    return l;
}

UiKeyboardBoxes KeyboardBoxes(const UiScreenKeyboard& k, const UiKeyboardLayout& l, const UiBox& box) {
    UiKeyboardBoxes b;
    const int rows = std::max(1, l.rows);
    const float gap = std::clamp(k.gap, 0.f, std::max(0.f, std::min(box.w, box.h) * 0.1f));
    const float cellW = std::max(0.f, (box.w - gap * (kKeyboardColumns + 1)) / kKeyboardColumns);
    const float cellH = std::max(0.f, (box.h - gap * (rows + 2)) / (rows + 0.8f));
    b.cell = cellH;
    b.strip = {box.x + gap, box.y + gap, std::max(0.f, box.w - 2 * gap), cellH * 0.8f};
    for (const UiKey& key : l.keys) {
        b.keys.push_back({box.x + gap + key.col * (cellW + gap), b.strip.Bottom() + gap + key.row * (cellH + gap),
                          key.span * cellW + (key.span - 1) * gap, cellH});
    }
    return b;
}

std::vector<UiCandidateBox> CandidateBoxes(const std::vector<std::wstring>& candidates, const UiBox& strip, int selected) {
    std::vector<UiCandidateBox> out;
    if (candidates.empty() || strip.w <= 0 || strip.h <= 0) return out;
    const float size = strip.h * 0.6f, space = size * 0.3f;
    auto width = [&](size_t i) { return std::max(strip.h * 1.2f, static_cast<float>(CountChars(candidates[i])) * size + size); };
    selected = std::clamp(selected, 0, static_cast<int>(candidates.size()) - 1);
    // 頭: 選んでいる候補までが入るように。
    size_t first = 0;
    for (;;) {
        float w = 0;
        for (size_t i = first; i <= static_cast<size_t>(selected); ++i) w += width(i) + (i > first ? space : 0.f);
        if (w <= strip.w || first >= static_cast<size_t>(selected)) break;
        ++first;
    }
    float x = strip.x;
    for (size_t i = first; i < candidates.size(); ++i) {
        const float w = std::min(width(i), strip.w);
        if (i > first && x + w > strip.Right() + 0.5f) break;
        out.push_back({static_cast<int>(i), {x, strip.y, w, strip.h}});
        x += w + space;
    }
    return out;
}

int KeyAt(const UiKeyboardLayout& l, int row, int col) {
    int best = -1, bestDist = 1 << 20;
    for (size_t i = 0; i < l.keys.size(); ++i) {
        const UiKey& k = l.keys[i];
        if (k.row != row) continue;
        const int d = col < k.col ? k.col - col : col >= k.col + k.span ? col - (k.col + k.span - 1) : 0;
        if (d < bestDist) best = static_cast<int>(i), bestDist = d;
    }
    return best;
}

int KeyHit(const UiKeyboardBoxes& b, Vec2 p) {
    for (size_t i = 0; i < b.keys.size(); ++i) {
        if (b.keys[i].Contains(p)) return static_cast<int>(i);
    }
    return -1;
}

int CandidateHit(const std::vector<UiCandidateBox>& c, Vec2 p) {
    for (const UiCandidateBox& b : c) {
        if (b.box.Contains(p)) return b.index;
    }
    return -1;
}

wchar_t KanaModify(wchar_t c, UiKeyKind how) {
    switch (how) {
        case UiKeyKind::Dakuten: {
            // (ぱ → ば: 半濁点を濁点に替える)
            const wchar_t base = Toggle(kHandakuten, c);
            if (base != c && Toggle(kHandakuten, base) == c) {
                const wchar_t voiced = Toggle(kDakuten, base);
                if (voiced != base) return voiced;
            }
            return Toggle(kDakuten, c);
        }
        case UiKeyKind::Handakuten: {
            const wchar_t base = Toggle(kDakuten, c);
            if (base != c) {
                const wchar_t semi = Toggle(kHandakuten, base);
                if (semi != base) return semi;
            }
            return Toggle(kHandakuten, c);
        }
        case UiKeyKind::Small: return Toggle(kSmall, c);
        default: return c;
    }
}

std::wstring ToKatakana(std::wstring_view s) {
    std::wstring out(s);
    for (wchar_t& c : out) {
        if (IsHira(c)) c = static_cast<wchar_t>(c + 0x60);
    }
    return out;
}

std::wstring ToHiragana(std::wstring_view s) {
    std::wstring out(s);
    for (wchar_t& c : out) {
        if (IsKata(c)) c = static_cast<wchar_t>(c - 0x60);
    }
    return out;
}

std::vector<std::wstring> ReadingCandidates(std::wstring_view reading) {
    std::vector<std::wstring> out;
    auto add = [&](std::wstring s) {
        if (!s.empty() && std::find(out.begin(), out.end(), s) == out.end()) out.push_back(std::move(s));
    };
    add(std::wstring(reading));
    add(ToKatakana(reading));
    add(ToHiragana(reading));
    return out;
}

namespace {

void Move(UiScreenKeyboard& k, const UiKeyboardLayout& l, int dx, int dy) {
    if (dy) {
        if (k.row < 0) {
            if (dy > 0) k.row = 0;
        } else if (dy < 0 && k.row == 0) {
            if (!k.candidates.empty()) k.row = -1;
        } else {
            k.row = std::clamp(k.row + dy, 0, std::max(0, l.rows - 1));
        }
    }
    if (dx) {
        if (k.row < 0) {
            const int n = static_cast<int>(k.candidates.size());
            if (n > 0) k.candidate = ((k.candidate + dx) % n + n) % n;
        } else {
            std::vector<const UiKey*> row;
            for (const UiKey& key : l.keys) {
                if (key.row == k.row) row.push_back(&key);
            }
            std::sort(row.begin(), row.end(), [](const UiKey* a, const UiKey* b) { return a->col < b->col; });
            const int at = KeyAt(l, k.row, k.col);
            if (!row.empty() && at >= 0) {
                const auto it = std::find(row.begin(), row.end(), &l.keys[static_cast<size_t>(at)]);
                const int m = static_cast<int>(row.size());
                const int i = static_cast<int>(it - row.begin());
                k.col = row[static_cast<size_t>(((i + dx) % m + m) % m)]->col;
            }
        }
    }
}

}  // namespace

UiKeyboardResult StepKeyboard(UiScreenKeyboard& k, const UiKeyboardInput& in, std::wstring_view text, int caret) {
    UiKeyboardResult r;
    k.page = static_cast<int>(CurrentPage(k));
    const UiKeyboardLayout l = KeyboardLayoutNow(k);
    if (k.row < 0 && k.candidates.empty()) k.row = 0;
    k.row = std::clamp(k.row, -1, std::max(0, l.rows - 1));
    if (in.dx || in.dy) Move(k, l, in.dx, in.dy);

    const std::wstring readingWas = k.reading;
    int press = -1, pick = -1;
    if (in.key >= 0 && in.key < static_cast<int>(l.keys.size())) {
        press = in.key;
        k.row = l.keys[static_cast<size_t>(press)].row;
        k.col = l.keys[static_cast<size_t>(press)].col;
    } else if (in.candidate >= 0) {
        pick = in.candidate;
        k.candidate = pick;
    } else if (in.submit) {
        if (k.row < 0) {
            pick = k.candidate;
        } else {
            press = KeyAt(l, k.row, k.col);
        }
    }
    std::wstring commit;  // 欄に入れる物 (読みを先に)
    auto takeReading = [&] {
        commit += k.reading;
        k.reading.clear();
    };
    const bool kana = KanaPage(static_cast<UiKeyPage>(k.page));
    if (pick >= 0 && pick < static_cast<int>(k.candidates.size())) {
        commit += k.candidates[static_cast<size_t>(pick)];
        k.reading.clear();
    } else if (press >= 0) {
        const UiKey& key = l.keys[static_cast<size_t>(press)];
        switch (key.kind) {
            case UiKeyKind::Char:
                if (kana && k.convert) {
                    k.reading += key.text;  // (読みにためる: 候補から選ぶか決定で入る)
                } else {
                    takeReading();
                    commit += key.text;
                }
                break;
            case UiKeyKind::Page:
                takeReading();
                k.page = static_cast<int>(key.page);
                break;
            case UiKeyKind::Shift: k.caps = !k.caps; break;
            case UiKeyKind::Dakuten:
            case UiKeyKind::Handakuten:
            case UiKeyKind::Small:
                if (!k.reading.empty()) {
                    k.reading.back() = KanaModify(k.reading.back(), key.kind);
                } else if (caret > 0 && caret <= static_cast<int>(text.size())) {
                    const wchar_t c = text[static_cast<size_t>(caret - 1)];
                    const wchar_t m = KanaModify(c, key.kind);
                    if (m != c) {
                        r.typed.keys.push_back(Key(ui::Key::Backspace));
                        commit += m;
                    }
                }
                break;
            case UiKeyKind::Space:
                takeReading();
                commit += kana ? L"\x3000" : L" ";
                break;
            case UiKeyKind::Newline:
                takeReading();
                commit += L"\n";
                break;
            case UiKeyKind::Left:
            case UiKeyKind::Right:
                if (!k.reading.empty()) {
                    takeReading();  // (読みの中は動かない: 先に入れる)
                } else {
                    r.typed.keys.push_back(Key(key.kind == UiKeyKind::Left ? ui::Key::Left : ui::Key::Right));
                }
                break;
            case UiKeyKind::Backspace:
                if (!k.reading.empty()) {
                    PopChar(k.reading);
                } else {
                    r.typed.keys.push_back(Key(ui::Key::Backspace));
                }
                break;
            case UiKeyKind::Submit:
                if (!k.reading.empty()) {
                    takeReading();
                } else {
                    r.typed.keys.push_back(Key(ui::Key::Enter));
                }
                break;
        }
    }
    if (in.cancel) {
        if (!k.reading.empty()) {
            PopChar(k.reading);
        } else if (caret > 0) {
            r.typed.keys.push_back(Key(ui::Key::Backspace));
        } else {
            r.stop = true;
        }
    }
    if (k.reading != readingWas) {
        k.candidates = k.reading.empty() ? std::vector<std::wstring>() : ReadingCandidates(k.reading);
        k.candidate = 0;
        k.converted = false;
    }
    if (k.reading.empty() && k.row < 0) k.row = 0;
    r.typed.imeResult = commit;
    r.typed.imeComposition = k.reading;
    r.typed.imeCursor = static_cast<int>(k.reading.size());
    return r;
}

bool AddConverted(UiScreenKeyboard& k, const UiConverter& convert) {
    if (k.reading.empty() || !k.convert || k.converted || !convert) return false;
    const std::optional<std::vector<std::wstring>> more = convert(ToHiragana(k.reading));
    if (!more) return false;
    k.converted = true;
    for (const std::wstring& c : *more) {
        if (!c.empty() && std::find(k.candidates.begin(), k.candidates.end(), c) == k.candidates.end()) k.candidates.push_back(c);
    }
    return true;
}

}  // namespace rm::game_ui
