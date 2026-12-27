#include "rm_engine/illustration/editor/PictureView.h"

#include "editor/assets/AssetViews.h"
#include "editor/lang/Lang.h"
#include "platform/Image.h"
#include "rm_engine/illustration/editor/Picture.h"

namespace rm::illustration {

namespace {

constexpr size_t kMostBytes = 1u << 30;

std::shared_ptr<editor::ViewPicture> LoadIllust(const editor::AssetViewRequest& request, std::string* error) {
    const auto bytes = editor::ReadViewBytes(request, kMostBytes, nullptr, error);
    if (!bytes) return nullptr;
    std::vector<std::string> warnings;
    const auto pic = LoadPicture(*bytes, PngDecoder(platform::ThreadImagingFactory()), error, &warnings);
    if (!pic) return nullptr;
    const paint::Raster flat = Flatten(*pic);
    auto out = std::make_shared<editor::ViewPicture>();
    out->fullWidth = static_cast<uint32_t>(pic->width);
    out->fullHeight = static_cast<uint32_t>(pic->height);
    out->note = editor::TrF(L"レイヤー {} 枚", pic->layers.size());
    platform::Image image;
    image.width = out->fullWidth;
    image.height = out->fullHeight;
    image.pixels = flat.Bytes();
    // ストレートアルファの R G B A → 乗算済みの B G R A。
    for (size_t i = 0; i + 3 < image.pixels.size(); i += 4) {
        uint8_t* p = &image.pixels[i];
        const auto times = [a = p[3]](uint8_t v) { return static_cast<uint8_t>((v * a + 127) / 255); };
        const uint8_t r = times(p[0]), g = times(p[1]), b = times(p[2]);
        p[0] = b, p[1] = g, p[2] = r;
    }
    out->frames.push_back({std::move(image), 0});
    return out;
}

std::unique_ptr<editor::AssetViewPart> OpenIllust(const editor::AssetViewRequest& request) { return editor::MakePictureView(request, &LoadIllust); }

}  // namespace

DecodePng PngDecoder(IWICImagingFactory* wic) {
    return [wic](std::string_view bytes) -> std::optional<paint::Raster> {
        std::string err;
        auto img = platform::DecodeImage(wic, std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()), platform::PixelOrder::Rgba,
                                         {paint::Raster::kMaxSide, paint::Raster::kMaxSide}, &err);
        if (!img || img->width == 0 || img->height == 0) return std::nullopt;
        paint::Raster r(static_cast<int>(img->width), static_cast<int>(img->height));
        if (r.Bytes().size() != img->pixels.size()) return std::nullopt;
        r.Bytes() = std::move(img->pixels);
        return r;
    };
}

void RegisterPictureView(editor::PluginRegistry& registry) {
    static const editor::AssetViewer kIllust{.kind = asset::Kind::Other, .extensions = kIllustExtension, .open = &OpenIllust};
    registry.Contribute(editor::kAssetViewPoint, kIllust);
}

}  // namespace rm::illustration
