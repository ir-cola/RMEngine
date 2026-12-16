#include "rm_engine/illustration/editor/AssetOpen.h"

#include "base/Utf.h"
#include "rm_engine/illustration/editor/Picture.h"

#include <cctype>

namespace rm::illustration {

std::string LowerExtension(const std::filesystem::path& file) {
    std::string e = PathToUtf8(file.extension());
    for (char& ch : e) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return e;
}

OpenAction DecideOpen(const std::filesystem::path& file, bool sameAsOpen) {
    const std::string e = LowerExtension(file);
    if (e == kIllustExtension) return sameAsOpen ? OpenAction::Ignore : OpenAction::OpenPicture;
    if (e == ".png") return OpenAction::AskPng;
    return OpenAction::Ignore;
}

bool NeedsLeaveConfirm(bool hasPicture, bool unsaved) { return hasPicture && unsaved; }

}  // namespace rm::illustration
