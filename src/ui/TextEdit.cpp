#include "ui/TextEdit.h"

namespace rm::ui {

namespace {
bool IsHigh(wchar_t c) { return c >= 0xD800 && c <= 0xDBFF; }
bool IsLow(wchar_t c) { return c >= 0xDC00 && c <= 0xDFFF; }
bool IsSpace(wchar_t c) { return c == L' ' || c == L'\t' || c == L'\x3000'; }
}  // namespace

void TextEdit::SetText(std::wstring text) {
    text_ = std::move(text);
    caret_ = anchor_ = text_.size();
    undo_.clear();
    redo_.clear();
    last_ = Kind::None;
}

template <class Fn>
bool TextEdit::Edit(Kind kind, Fn&& fn) {
    State before{text_, caret_, anchor_};
    if (!fn()) return false;
    if (kind != last_ || kind == Kind::Other) {
        undo_.push_back(std::move(before));
        if (undo_.size() > 200) undo_.erase(undo_.begin());
    }
    redo_.clear();
    last_ = kind;
    return true;
}

bool TextEdit::Undo() {
    if (undo_.empty()) return false;
    redo_.push_back({text_, caret_, anchor_});
    State s = std::move(undo_.back());
    undo_.pop_back();
    text_ = std::move(s.text), caret_ = s.caret, anchor_ = s.anchor;
    last_ = Kind::None;
    return true;
}

bool TextEdit::Redo() {
    if (redo_.empty()) return false;
    undo_.push_back({text_, caret_, anchor_});
    State s = std::move(redo_.back());
    redo_.pop_back();
    text_ = std::move(s.text), caret_ = s.caret, anchor_ = s.anchor;
    last_ = Kind::None;
    return true;
}

bool TextEdit::Insert(std::wstring_view s) {
    // (1 文字ずつ打つのは続けて 1 つ。貼り付け・選択を置き換えるのは、それだけで 1 つ)
    const Kind kind = s.size() <= 2 && !HasSelection() ? Kind::Type : Kind::Other;
    return Edit(kind, [&] { return InsertRaw(s); });
}

bool TextEdit::Backspace(bool word) { return Edit(Kind::Erase, [&] { return BackspaceRaw(word); }); }

bool TextEdit::Delete(bool word) { return Edit(Kind::Erase, [&] { return DeleteRaw(word); }); }

size_t TextEdit::Snap(size_t i) const {
    if (i > text_.size()) i = text_.size();
    if (i > 0 && i < text_.size() && IsLow(text_[i]) && IsHigh(text_[i - 1])) --i;
    return i;
}

size_t TextEdit::PrevChar(size_t i) const {
    if (i == 0) return 0;
    --i;
    if (i > 0 && IsLow(text_[i]) && IsHigh(text_[i - 1])) --i;
    return i;
}

size_t TextEdit::NextChar(size_t i) const {
    if (i >= text_.size()) return text_.size();
    if (IsHigh(text_[i]) && i + 1 < text_.size() && IsLow(text_[i + 1])) return i + 2;
    return i + 1;
}

size_t TextEdit::PrevWord(size_t i) const {
    while (i > 0 && IsSpace(text_[i - 1])) --i;
    while (i > 0 && !IsSpace(text_[i - 1])) --i;
    return i;
}

size_t TextEdit::NextWord(size_t i) const {
    const size_t n = text_.size();
    while (i < n && !IsSpace(text_[i])) ++i;
    while (i < n && IsSpace(text_[i])) ++i;
    return i;
}

void TextEdit::SetCaret(size_t pos, bool extend) {
    last_ = Kind::None;  // (動かしてから打つのは、別の戻る所)
    caret_ = Snap(pos);
    if (!extend) anchor_ = caret_;
}

void TextEdit::MoveLeft(bool extend, bool word) {
    last_ = Kind::None;
    if (HasSelection() && !extend) {
        caret_ = anchor_ = SelStart();
        return;
    }
    SetCaret(word ? PrevWord(caret_) : PrevChar(caret_), extend);
}

void TextEdit::MoveRight(bool extend, bool word) {
    last_ = Kind::None;
    if (HasSelection() && !extend) {
        caret_ = anchor_ = SelEnd();
        return;
    }
    SetCaret(word ? NextWord(caret_) : NextChar(caret_), extend);
}

void TextEdit::SelectAll() {
    last_ = Kind::None;
    anchor_ = 0;
    caret_ = text_.size();
}

bool TextEdit::DeleteSelection() {
    if (!HasSelection()) return false;
    const size_t a = SelStart();
    text_.erase(a, SelEnd() - a);
    caret_ = anchor_ = a;
    return true;
}

bool TextEdit::InsertRaw(std::wstring_view s) {
    std::wstring clean;
    clean.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        const wchar_t c = s[i];
        if (c == L'\r' || c == L'\n' || c == L'\t') {
            if (c == L'\r' && i + 1 < s.size() && s[i + 1] == L'\n') continue;  // CRLF -> 空白 (改行) 1 つ
            clean.push_back(keepNewlines_ && c != L'\t' ? L'\n' : L' ');
        } else if (c >= 0x20 && c != 0x7F) {
            clean.push_back(c);
        }
    }
    bool changed = DeleteSelection();
    const size_t room = text_.size() < maxLength_ ? maxLength_ - text_.size() : 0;
    // 上限でペアを割らない。ペアの前半と後半が別々の呼び出しで届くこともある (WM_CHAR 2 つ): 前半で
    // ちょうど一杯になるなら前半も入れず、前半の無い後半も入れない (2026-12-04: 前半だけが残っていた)。
    if (clean.size() >= room) {
        clean.resize(room);
        if (!clean.empty() && IsHigh(clean.back())) clean.pop_back();
    }
    if (!clean.empty() && IsLow(clean.front()) && (caret_ == 0 || !IsHigh(text_[caret_ - 1]))) clean.erase(clean.begin());
    if (clean.empty()) return changed;
    text_.insert(caret_, clean);
    caret_ += clean.size();
    anchor_ = caret_;
    return true;
}

bool TextEdit::BackspaceRaw(bool word) {
    if (DeleteSelection()) return true;
    if (caret_ == 0) return false;
    const size_t from = word ? PrevWord(caret_) : PrevChar(caret_);
    text_.erase(from, caret_ - from);
    caret_ = anchor_ = from;
    return true;
}

bool TextEdit::DeleteRaw(bool word) {
    if (DeleteSelection()) return true;
    if (caret_ >= text_.size()) return false;
    const size_t to = word ? NextWord(caret_) : NextChar(caret_);
    text_.erase(caret_, to - caret_);
    anchor_ = caret_;
    return true;
}

}  // namespace rm::ui
