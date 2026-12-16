#pragma once
// 絵の書き出し (ファイル ▸ エクスポート… の窓。docs/PAINT.md 5 章)。純粋: 形式・保存先・ファイル名を決め、絵をファイルの
// 中身にする (PNG の変換 (WIC) は呼ぶ側が渡す)。テストは tests/TestIllustPicture.cpp。
//
//   設定 (PictureExportSettings) はプロジェクトごと・この PC のもの (UserSettings/Layout.json の「見え方」の "export")。
//   保存先は PC のフォルダーなので、ゲームの書き出しの出力先と同じくプロジェクトのデータに入れない (Undo にも積まない)。

#include "core/reflect/Reflect.h"
#include "rm_engine/illustration/editor/Picture.h"

#include <filesystem>
#include <optional>
#include <span>
#include <string>

namespace rm::illustration {

// 書き出すファイルの形式。足すときは ExportFormats() と EncodeExport に足す (JPEG など)。
RM_ENUM(Label="ファイル形式")
enum class ExportFormat {
    RM_ITEM(Label="PNG") Png,
};

struct ExportFormatInfo {
    ExportFormat format;
    const wchar_t* name;    // 画面に出す名前 (TrKey)
    const char* extension;  // ".png"
};
std::span<const ExportFormatInfo> ExportFormats();
const ExportFormatInfo& FormatInfo(ExportFormat f);

RM_STRUCT(Label="書き出し")
struct PictureExportSettings {
    RM_PROPERTY() ExportFormat format = ExportFormat::Png;
    // オン: 絵と同じフォルダー (Assets/ の中) に出す。保存先の欄は使わない。
    RM_PROPERTY() bool toAssets = true;
    RM_PROPERTY() std::string folder;  // toAssets がオフのときの保存先 (UTF-8 の絶対パス)
};

// 書き出すフォルダー。toAssets: 絵のファイルと同じフォルダー。ただし絵が Assets/ の外 (またはまだファイルが無い) なら
// Assets/Illustrations/。オフ: settings.folder (空なら空のパス)。
std::filesystem::path ExportFolder(const PictureExportSettings& settings, const std::filesystem::path& pictureFile, const std::filesystem::path& assetsDir);

enum class ExportProblem : uint8_t {
    None,
    NameEmpty,    // ファイル名が空
    NameBadChar,  // ファイル名に使えない文字・. で終わる
    FolderEmpty,  // 保存先が空 (アセットに保存しないとき)
    FolderNotAbsolute,  // 保存先が C:\… のような完全なパスでない
};
ExportProblem CheckExport(const PictureExportSettings& settings, std::string_view fileName);

// 書き出すファイル: folder / fileName + 拡張子 (fileName がもうその拡張子で終わっていれば足さない。大文字小文字は見ない)。
std::filesystem::path ExportTarget(const std::filesystem::path& folder, std::string_view fileName, ExportFormat format);

// 見えているレイヤーを重ねた 1 枚を、その形式のファイルの中身にする。
std::optional<std::string> EncodeExport(const Picture& pic, ExportFormat format, const EncodePng& png);

}  // namespace rm::illustration
