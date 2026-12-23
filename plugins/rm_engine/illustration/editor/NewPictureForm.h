#pragma once
// 「新しい絵」のポップアップの中身 (名前・縦・横の欄と大きさのテンプレート)。純粋: 欄の文字を読み、作れるかを決める。
// 画面は IllustSoftware、テストは tests/TestIllustPicture.cpp。docs/PAINT.md 9 章。

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace rm::illustration {

// 大きさのテンプレート (横 x 縦。2026-12-16 ユーザーが決めた 8 つ + 2026-12-17 のフル HD)。name は画面に出す名前
// (TrKey で訳す)。画面では「▼」の一覧から選ぶ (FIX_LIST 4)。
struct SizePreset {
    const wchar_t* name;
    int width, height;
};
std::span<const SizePreset> SizePresets();

// 欄の中身 (打ったままの文字。UTF-8)。
struct NewPictureForm {
    std::string name;    // 絵の名前 = ファイル名 (.rmillust の前)
    std::string height;  // 縦 (px)
    std::string width;   // 横 (px)

    void Apply(const SizePreset& p);  // テンプレートを押した: 縦と横の欄に入れる
    void Swap();                      // 縦と横を入れ替える (打ちかけの文字もそのまま)
    bool Matches(const SizePreset& p) const;  // 今の欄がこのテンプレートの大きさ
    int MatchingPreset() const;               // 今の欄と同じ大きさのテンプレートの番号 (無ければ -1: ▼ の顔に出す)
};

// 新しい絵の欄の最初の大きさ: 前に「作成」した大きさ (この PC の設定 IllustSettings::lastNewSize)。初めて・読めない
// 値・0 以下・上限 (paint::Raster::kMaxSide) を超える: フル HD (2026-12-17 ユーザー: 既定は 1920 x 1080)。名前は空。
inline constexpr int kDefaultNewWidth = 1920, kDefaultNewHeight = 1080;
NewPictureForm FormForSize(int width, int height);

// 欄の文字 -> ピクセル数。前後の空白・全角の数字・末尾の "px" を許す。数でない・小数・負: nullopt。
std::optional<int> ParsePixels(std::string_view text);

enum class FormProblem : uint8_t {
    None,
    NameEmpty,      // 名前が空
    NameBadChar,    // ファイル名に使えない文字 (\ / : * ? " < > |) がある・. で終わる
    HeightNotNumber,
    WidthNotNumber,
    HeightTooSmall,  // 0 以下
    WidthTooSmall,
    HeightTooLarge,  // paint::Raster::kMaxSide より大きい
    WidthTooLarge,
};

struct FormCheck {
    FormProblem problem = FormProblem::None;
    int width = 0, height = 0;  // problem == None のとき
    std::string name;           // 前後の空白を取った名前
    bool Ok() const { return problem == FormProblem::None; }
};
FormCheck CheckForm(const NewPictureForm& form);

// 1 レイヤーのメモリ (バイト。8 ビット RGBA)。大きな絵の注意に使う。
inline uint64_t LayerBytes(int width, int height) { return static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 4; }

}  // namespace rm::illustration
