#include "platform/Image.h"

#include "base/Utf.h"
#include "platform/ImageFormats.h"

#include <algorithm>
#include <array>
#include <format>
#include <fstream>

namespace rm::platform {

using Microsoft::WRL::ComPtr;

namespace {

// これより大きいものは、まるごと開く画像ではない (巨大だと言い張る壊れたファイル)。
constexpr uintmax_t kMaxFileBytes = 512ull << 20;
constexpr uint64_t kMaxPixels = 16384ull * 16384ull;

bool Fail(std::string* error, std::string why) {
    if (error) *error = std::move(why);
    return false;
}

// 画像のバイト列の最初の絵。WIC が読めるものは WIC で、読めない TGA と PSD は自前で (ImageFormats.h)。
// null: *error に理由 (`readable`: 「読めるのはどれか」)。
ComPtr<IWICBitmapSource> OpenFirstFrame(IWICImagingFactory* wic, std::span<const uint8_t> bytes, std::string_view readable, std::string* error) {
    const auto own = [&](std::optional<Image> image) -> ComPtr<IWICBitmapSource> {
        ComPtr<IWICBitmap> bitmap;
        if (!image) return nullptr;  // (*error はもう入っている)
        if (FAILED(wic->CreateBitmapFromMemory(image->width, image->height, GUID_WICPixelFormat32bppRGBA, image->width * 4,
                                               static_cast<UINT>(image->pixels.size()), image->pixels.data(), &bitmap))) {
            Fail(error, "画像を読むメモリが足りません");
            return nullptr;
        }
        return bitmap;
    };
    // (入れてある拡張によっては WIC も PSD を開けるが、PC によって違う絵にならないように、いつも自前で読む)
    if (IsPsd(bytes)) return own(DecodePsd(bytes, error));
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (SUCCEEDED(wic->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()))) &&
        SUCCEEDED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame))) {
        return frame;
    }
    if (LooksLikeTga(bytes)) return own(DecodeTga(bytes, error));
    Fail(error, std::format("画像の形式が分からないか、壊れています ({})", readable));
    return nullptr;
}

}  // namespace

std::optional<Image> DecodeImage(IWICImagingFactory* wic, std::span<const uint8_t> bytes, PixelOrder order, Fit fit,
                                 std::string* error) {
    if (!wic) {
        Fail(error, "画像を開く準備ができていません (WIC)");
        return std::nullopt;
    }
    if (bytes.empty() || bytes.size() > kMaxFileBytes) {
        Fail(error, bytes.empty() ? "画像が空です" : "画像が大きすぎます");
        return std::nullopt;
    }
    const ComPtr<IWICBitmapSource> frame = OpenFirstFrame(wic, bytes, "PNG / JPEG などが読めます", error);
    if (!frame) return std::nullopt;
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0 || static_cast<uint64_t>(w) * h > kMaxPixels) {
        Fail(error, std::format("画像の大きさが正しくありません ({} x {})", w, h));
        return std::nullopt;
    }
    ComPtr<IWICBitmapSource> source = frame;
    const double kw = fit.maxWidth > 0 && w > fit.maxWidth ? static_cast<double>(fit.maxWidth) / w : 1.0;
    const double kh = fit.maxHeight > 0 && h > fit.maxHeight ? static_cast<double>(fit.maxHeight) / h : 1.0;
    if (kw < 1.0 || kh < 1.0) {
        const double k = std::min(kw, kh);
        const UINT nw = std::max<UINT>(1, static_cast<UINT>(w * k + 0.5)), nh = std::max<UINT>(1, static_cast<UINT>(h * k + 0.5));
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(wic->CreateBitmapScaler(&scaler)) && SUCCEEDED(scaler->Initialize(source.Get(), nw, nh, WICBitmapInterpolationModeFant))) {
            source = scaler;
            w = nw;
            h = nh;
        }
    }
    ComPtr<IWICFormatConverter> conv;
    const GUID format = order == PixelOrder::Rgba ? GUID_WICPixelFormat32bppRGBA : GUID_WICPixelFormat32bppPBGRA;
    if (FAILED(wic->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(source.Get(), format, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeMedianCut))) {
        Fail(error, "画像の色の形式を変えられませんでした");
        return std::nullopt;
    }
    Image img;
    img.width = w;
    img.height = h;
    img.pixels.resize(static_cast<size_t>(w) * h * 4);
    if (FAILED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(img.pixels.size()), img.pixels.data()))) {
        Fail(error, "画像を読み切れませんでした (途中で壊れています)");
        return std::nullopt;
    }
    return img;
}

std::optional<Gray16> DecodeGray16(IWICImagingFactory* wic, std::span<const uint8_t> bytes, std::string* error) {
    if (!wic) {
        Fail(error, "画像を開く準備ができていません (WIC)");
        return std::nullopt;
    }
    if (bytes.empty() || bytes.size() > kMaxFileBytes) {
        Fail(error, bytes.empty() ? "画像が空です" : "画像が大きすぎます");
        return std::nullopt;
    }
    const ComPtr<IWICBitmapSource> frame = OpenFirstFrame(wic, bytes, "PNG などが読めます", error);
    if (!frame) return std::nullopt;
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0 || static_cast<uint64_t>(w) * h > kMaxPixels) {
        Fail(error, std::format("画像の大きさが正しくありません ({} x {})", w, h));
        return std::nullopt;
    }
    // (16 ビットの灰色はそのまま。ほかの形式は WIC が明るさにして 16 ビットに広げる)
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat16bppGray, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        Fail(error, "画像を 16 ビットの灰色にできませんでした");
        return std::nullopt;
    }
    Gray16 img;
    img.width = w;
    img.height = h;
    img.pixels.resize(static_cast<size_t>(w) * h);
    if (FAILED(conv->CopyPixels(nullptr, w * 2, static_cast<UINT>(img.pixels.size() * 2), reinterpret_cast<BYTE*>(img.pixels.data())))) {
        Fail(error, "画像を読み切れませんでした (途中で壊れています)");
        return std::nullopt;
    }
    return img;
}

namespace {

// 画素の並び `pixels` (行は上から、1 行 `stride` バイト) を、WIC の形式 `format` の PNG に。nullopt: *error に理由。
std::optional<std::string> EncodePng(IWICImagingFactory* wic, uint32_t width, uint32_t height, WICPixelFormatGUID format, uint32_t stride,
                                     const uint8_t* pixels, size_t size, std::string_view what, std::string* error) {
    if (!wic) {
        Fail(error, "画像を書く準備ができていません (WIC)");
        return std::nullopt;
    }
    if (width == 0 || height == 0 || size != static_cast<size_t>(stride) * height) {
        Fail(error, "書く画像の大きさが正しくありません");
        return std::nullopt;
    }
    ComPtr<IStream> memory;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &memory))) {
        Fail(error, "画像を書く場所を作れませんでした");
        return std::nullopt;
    }
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    const WICPixelFormatGUID want = format;
    if (FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) || FAILED(encoder->Initialize(memory.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr)) || FAILED(frame->SetSize(width, height)) ||
        FAILED(frame->SetPixelFormat(&format)) || format != want ||
        FAILED(frame->WritePixels(height, stride, static_cast<UINT>(size), const_cast<BYTE*>(pixels))) || FAILED(frame->Commit()) ||
        FAILED(encoder->Commit())) {
        Fail(error, std::format("{}の PNG を書けませんでした", what));
        return std::nullopt;
    }
    STATSTG stat{};
    HGLOBAL global = nullptr;
    if (FAILED(memory->Stat(&stat, STATFLAG_NONAME)) || FAILED(GetHGlobalFromStream(memory.Get(), &global))) {
        Fail(error, "書いた PNG を取り出せませんでした");
        return std::nullopt;
    }
    const void* data = GlobalLock(global);
    if (!data) {
        Fail(error, "書いた PNG を取り出せませんでした");
        return std::nullopt;
    }
    std::string out(static_cast<const char*>(data), static_cast<size_t>(stat.cbSize.QuadPart));
    GlobalUnlock(global);
    return out;
}

}  // namespace

std::optional<std::string> EncodeGray16Png(IWICImagingFactory* wic, const Gray16& image, std::string* error) {
    if (image.pixels.size() != static_cast<size_t>(image.width) * image.height) {
        Fail(error, "書く画像の大きさが正しくありません");
        return std::nullopt;
    }
    return EncodePng(wic, image.width, image.height, GUID_WICPixelFormat16bppGray, image.width * 2, reinterpret_cast<const uint8_t*>(image.pixels.data()),
                     image.pixels.size() * 2, "16 ビット", error);
}

std::optional<std::string> EncodeRgbaPng(IWICImagingFactory* wic, const Image& image, std::string* error) {
    // WIC の PNG の書き手は 32bppRGBA を受け取らない (SetPixelFormat が BGRA に変えて返し、ずっと書けなかった。
    // 2026-12-16): 赤と青を入れ替えて BGRA で渡す。
    if (image.pixels.size() != static_cast<size_t>(image.width) * image.height * 4) {
        Fail(error, "書く画像の大きさが正しくありません");
        return std::nullopt;
    }
    std::vector<uint8_t> bgra(image.pixels);
    for (size_t i = 0; i + 3 < bgra.size(); i += 4) std::swap(bgra[i], bgra[i + 2]);
    return EncodePng(wic, image.width, image.height, GUID_WICPixelFormat32bppBGRA, image.width * 4, bgra.data(), bgra.size(), "色", error);
}

std::optional<std::pair<uint32_t, uint32_t>> ImageFileSize(IWICImagingFactory* wic, const std::filesystem::path& file) {
    if (!wic) return std::nullopt;
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    UINT w = 0, h = 0;
    if (FAILED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h))) {
        // TGA と PSD (ImageFormats.h): 先頭だけで分かる。
        std::array<uint8_t, 64> head{};
        std::ifstream in(file, std::ios::binary);
        in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
        return OwnFormatSize(std::span(head.data(), static_cast<size_t>(in.gcount())));
    }
    return std::make_pair(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
}

std::optional<Image> LoadImageFile(IWICImagingFactory* wic, const std::filesystem::path& file, PixelOrder order, Fit fit,
                                   std::string* error) {
    std::error_code ec;
    const uintmax_t size = std::filesystem::file_size(file, ec);
    std::ifstream in(file, std::ios::binary);
    if (ec || !in) {
        Fail(error, std::format("「{}」を開けません (ファイルが無いか、使われています)", PathToUtf8(file.filename())));
        return std::nullopt;
    }
    if (size > kMaxFileBytes) {
        Fail(error, std::format("「{}」が大きすぎます", PathToUtf8(file.filename())));
        return std::nullopt;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (size > 0 && !in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
        Fail(error, std::format("「{}」を読めません", PathToUtf8(file.filename())));
        return std::nullopt;
    }
    return DecodeImage(wic, bytes, order, fit, error);
}

IWICImagingFactory* ThreadImagingFactory() {
    struct Holder {
        ComPtr<IWICImagingFactory> factory;
        bool com = false;  // このスレッドの COM をここで始めた (スレッドと一緒に終わる)
        ~Holder() {
            factory.Reset();
            if (com) CoUninitialize();
        }
    };
    thread_local Holder h;
    if (!h.factory) {
        h.com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));  // COM をもう持っているスレッドは、それをそのまま使う
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&h.factory));
    }
    return h.factory.Get();
}

ComPtr<ID2D1Bitmap> BitmapFromImage(ID2D1DeviceContext* dc, const Image& image) {
    ComPtr<ID2D1Bitmap> bmp;
    if (!dc || image.width == 0 || image.pixels.size() < static_cast<size_t>(image.width) * image.height * 4) return bmp;
    const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    dc->CreateBitmap(D2D1::SizeU(image.width, image.height), image.pixels.data(), image.width * 4, props, &bmp);
    return bmp;
}

float EffectInputScale(float bitmapDpi, float contextDpi) { return bitmapDpi > 0 && contextDpi > 0 ? bitmapDpi / contextDpi : 1.f; }

float EffectInputScale(ID2D1DeviceContext* dc, ID2D1Bitmap* bitmap) {
    if (!dc || !bitmap) return 1.f;
    float bx = 96.f, by = 96.f, cx = 96.f, cy = 96.f;
    bitmap->GetDpi(&bx, &by);
    dc->GetDpi(&cx, &cy);
    return EffectInputScale(bx, cx);
}

}  // namespace rm::platform
