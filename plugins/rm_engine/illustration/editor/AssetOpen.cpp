#include "rm_engine/illustration/editor/AssetOpen.h"

#include "base/Utf.h"
#include "rm_engine/illustration/editor/Picture.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>

namespace rm::illustration {

std::string LowerExtension(const std::filesystem::path& file) {
    std::string e = PathToUtf8(file.extension());
    for (char& ch : e) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return e;
}

bool IsReadableImage(const std::filesystem::path& file) {
    static constexpr std::array<std::string_view, 10> kImages{".png", ".jpg", ".jpeg", ".bmp", ".gif", ".tif", ".tiff", ".ico", ".tga", ".psd"};
    const std::string e = LowerExtension(file);
    return std::find(kImages.begin(), kImages.end(), e) != kImages.end();
}

OpenAction DecideDrop(const std::filesystem::path& file, DropPlace place, bool sameAsOpen, bool hasPicture) {
    const bool picture = LowerExtension(file) == kIllustExtension, image = IsReadableImage(file);
    if (place == DropPlace::Layers) return image && hasPicture ? OpenAction::AddLayer : OpenAction::Ignore;
    if (picture) return sameAsOpen ? OpenAction::Ignore : OpenAction::OpenPicture;
    if (image) return OpenAction::AskImage;
    return OpenAction::Ignore;
}

bool NeedsLeaveConfirm(bool hasPicture, bool unsaved) { return hasPicture && unsaved; }

size_t LayerInsertIndex(size_t displayIndex, size_t layerCount) { return layerCount - std::min(displayIndex, layerCount); }

}  // namespace rm::illustration
