#include "rm_engine/illustration/editor/PictureExport.h"

#include "base/Utf.h"
#include "editor/lang/Lang.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cwctype>

namespace fs = std::filesystem;

namespace rm::illustration {

namespace {
constexpr std::array<ExportFormatInfo, 1> kFormats{{
    {ExportFormat::Png, editor::TrKey(L"PNG (透明も残す)"), ".png"},
}};

std::string Lower(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

std::string_view TrimSpaces(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

// `file` が `dir` の中 (同じか下) にあるか (パスの文字で比べる。大文字小文字は見ない: Windows)。
bool Inside(const fs::path& file, const fs::path& dir) {
    const std::wstring f = file.lexically_normal().generic_wstring(), d = dir.lexically_normal().generic_wstring();
    if (d.empty() || f.size() <= d.size()) return false;
    auto low = [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); };
    for (size_t i = 0; i < d.size(); ++i) {
        if (low(f[i]) != low(d[i])) return false;
    }
    return d.back() == L'/' || f[d.size()] == L'/';
}
}  // namespace

std::span<const ExportFormatInfo> ExportFormats() { return kFormats; }

const ExportFormatInfo& FormatInfo(ExportFormat f) {
    for (const ExportFormatInfo& i : kFormats) {
        if (i.format == f) return i;
    }
    return kFormats[0];
}

fs::path ExportFolder(const PictureExportSettings& settings, const fs::path& pictureFile, const fs::path& assetsDir) {
    if (!settings.toAssets) return settings.folder.empty() ? fs::path() : PathFromUtf8(settings.folder);
    if (!pictureFile.empty() && Inside(pictureFile, assetsDir)) return pictureFile.parent_path();
    return assetsDir / L"Illustrations";
}

ExportProblem CheckExport(const PictureExportSettings& settings, std::string_view fileName) {
    const std::string_view name = TrimSpaces(fileName);
    if (name.empty()) return ExportProblem::NameEmpty;
    if (name.find_first_of("\\/:*?\"<>|") != std::string_view::npos || name.back() == '.') return ExportProblem::NameBadChar;
    if (!settings.toAssets) {
        const std::string_view folder = TrimSpaces(settings.folder);
        if (folder.empty()) return ExportProblem::FolderEmpty;
        if (!PathFromUtf8(std::string(folder)).is_absolute()) return ExportProblem::FolderNotAbsolute;
    }
    return ExportProblem::None;
}

fs::path ExportTarget(const fs::path& folder, std::string_view fileName, ExportFormat format) {
    std::string name(TrimSpaces(fileName));
    const std::string ext = FormatInfo(format).extension;
    if (!(name.size() > ext.size() && Lower(name.substr(name.size() - ext.size())) == ext)) name += ext;
    return folder / PathFromUtf8(name);
}

std::optional<std::string> EncodeExport(const Picture& pic, ExportFormat format, const EncodePng& png) {
    switch (format) {
        case ExportFormat::Png: return png ? png(Flatten(pic)) : std::nullopt;
    }
    return std::nullopt;
}

}  // namespace rm::illustration
