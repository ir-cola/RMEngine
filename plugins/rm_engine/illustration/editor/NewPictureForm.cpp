#include "rm_engine/illustration/editor/NewPictureForm.h"

#include "core/paint/Raster.h"
#include "editor/lang/Lang.h"

#include <array>
#include <utility>

namespace rm::illustration {

namespace {
constexpr std::array<SizePreset, 9> kPresets{{
    {editor::TrKey(L"A4 350dpi"), 2894, 4093},
    {editor::TrKey(L"A5 350dpi"), 2039, 2894},
    {editor::TrKey(L"4K"), 3840, 2160},  // (2026-12-17 ユーザー: 横長の一般的な値。縦長は「縦と横を入れ替える」)
    {editor::TrKey(L"2K"), 2048, 1080},  // (DCI の 2K。横長)
    {editor::TrKey(L"Live2D モデル"), 4000, 7000},
    {editor::TrKey(L"Twitter のヘッダー"), 1500, 500},
    {editor::TrKey(L"LINE スタンプ"), 370, 320},
    {editor::TrKey(L"4:3"), 1600, 1200},
    {editor::TrKey(L"フル HD"), 1920, 1080},  // (2026-12-17 ユーザーの要望で足した。横長)
}};

// 前後の空白 (半角・全角) を取る。
std::string_view Trim(std::string_view s) {
    auto front = [&] {
        if (!s.empty() && (s.front() == ' ' || s.front() == '\t')) return size_t{1};
        if (s.starts_with("\xE3\x80\x80")) return size_t{3};  // 全角の空白
        return size_t{0};
    };
    auto back = [&] {
        if (!s.empty() && (s.back() == ' ' || s.back() == '\t')) return size_t{1};
        if (s.ends_with("\xE3\x80\x80")) return size_t{3};
        return size_t{0};
    };
    for (size_t n; (n = front()) > 0;) s.remove_prefix(n);
    for (size_t n; (n = back()) > 0;) s.remove_suffix(n);
    return s;
}
}  // namespace

std::span<const SizePreset> SizePresets() { return kPresets; }

NewPictureForm FormForSize(int width, int height) {
    if (width < 1 || height < 1 || width > paint::Raster::kMaxSide || height > paint::Raster::kMaxSide) {
        width = kDefaultNewWidth, height = kDefaultNewHeight;
    }
    return {"", std::to_string(height), std::to_string(width)};
}

int NewPictureForm::MatchingPreset() const {
    for (size_t i = 0; i < kPresets.size(); ++i) {
        if (Matches(kPresets[i])) return static_cast<int>(i);
    }
    return -1;
}

void NewPictureForm::Apply(const SizePreset& p) {
    width = std::to_string(p.width);
    height = std::to_string(p.height);
}

void NewPictureForm::Swap() { std::swap(width, height); }

bool NewPictureForm::Matches(const SizePreset& p) const { return ParsePixels(width) == p.width && ParsePixels(height) == p.height; }

std::optional<int> ParsePixels(std::string_view text) {
    std::string_view s = Trim(text);
    if (s.ends_with("px") || s.ends_with("PX") || s.ends_with("Px")) s = Trim(s.substr(0, s.size() - 2));
    if (s.empty()) return std::nullopt;
    int64_t v = 0;
    size_t i = 0;
    while (i < s.size()) {
        int digit = -1;
        const auto c = static_cast<unsigned char>(s[i]);
        if (c >= '0' && c <= '9') {
            digit = c - '0';
            i += 1;
        } else if (c == 0xEF && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xBC) {
            // 全角の数字 ０..９ = U+FF10..FF19 = EF BC 90..99 (日本語の入力のまま打っても読む)
            const auto d = static_cast<unsigned char>(s[i + 2]);
            if (d >= 0x90 && d <= 0x99) digit = d - 0x90;
            i += 3;
        } else if (c == ',' && i > 0) {  // 1,920 の区切り
            i += 1;
            continue;
        }
        if (digit < 0) return std::nullopt;
        v = v * 10 + digit;
        if (v > 1'000'000'000) return std::nullopt;  // (とても大きい: 読まない)
    }
    return static_cast<int>(v);
}

FormCheck CheckForm(const NewPictureForm& form) {
    FormCheck r;
    r.name = std::string(Trim(form.name));
    if (r.name.empty()) {
        r.problem = FormProblem::NameEmpty;
        return r;
    }
    if (r.name.find_first_of("\\/:*?\"<>|") != std::string::npos || r.name.back() == '.') {
        r.problem = FormProblem::NameBadChar;
        return r;
    }
    const auto h = ParsePixels(form.height);
    const auto w = ParsePixels(form.width);
    if (!h) r.problem = FormProblem::HeightNotNumber;
    else if (*h < 1) r.problem = FormProblem::HeightTooSmall;
    else if (*h > paint::Raster::kMaxSide) r.problem = FormProblem::HeightTooLarge;
    else if (!w) r.problem = FormProblem::WidthNotNumber;
    else if (*w < 1) r.problem = FormProblem::WidthTooSmall;
    else if (*w > paint::Raster::kMaxSide) r.problem = FormProblem::WidthTooLarge;
    if (r.problem != FormProblem::None) return r;
    r.width = *w;
    r.height = *h;
    return r;
}

}  // namespace rm::illustration
