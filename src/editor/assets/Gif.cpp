#include "editor/assets/Gif.h"

#include <wrl/client.h>

#include <algorithm>
#include <cstring>

namespace rm::editor {

using platform::Image;
using Microsoft::WRL::ComPtr;

namespace {

UINT MetaNumber(IWICMetadataQueryReader* meta, const wchar_t* name, UINT otherwise) {
    if (!meta) return otherwise;
    PROPVARIANT v;
    PropVariantInit(&v);
    UINT out = otherwise;
    if (SUCCEEDED(meta->GetMetadataByName(name, &v))) {
        switch (v.vt) {
            case VT_UI1: out = v.bVal; break;
            case VT_UI2: out = v.uiVal; break;
            case VT_UI4: out = v.ulVal; break;
            default: break;
        }
    }
    PropVariantClear(&v);
    return out;
}

}  // namespace

GifCanvas::GifCanvas(uint32_t width, uint32_t height) {
    canvas_.width = width;
    canvas_.height = height;
    canvas_.pixels.assign(static_cast<size_t>(width) * height * 4, 0);
}

Image GifCanvas::Add(const Image& part, uint32_t left, uint32_t top, GifDisposal disposal) {
    const uint32_t w = left < canvas_.width ? std::min(part.width, canvas_.width - left) : 0;
    const uint32_t h = top < canvas_.height ? std::min(part.height, canvas_.height - top) : 0;
    Image before;
    if (disposal == GifDisposal::Restore) before = canvas_;
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* from = &part.pixels[static_cast<size_t>(y) * part.width * 4];
        uint8_t* to = &canvas_.pixels[(static_cast<size_t>(top + y) * canvas_.width + left) * 4];
        for (uint32_t x = 0; x < w; ++x, from += 4, to += 4) {
            if (from[3] != 0) std::memcpy(to, from, 4);  // (GIF の透明は、有るか無いかの 2 つだけ)
        }
    }
    Image shown = canvas_;
    if (disposal == GifDisposal::Restore) canvas_ = std::move(before);
    if (disposal == GifDisposal::Clear && w > 0) {
        for (uint32_t y = 0; y < h; ++y) std::memset(&canvas_.pixels[(static_cast<size_t>(top + y) * canvas_.width + left) * 4], 0, static_cast<size_t>(w) * 4);
    }
    return shown;
}

double GifDelaySeconds(int hundredths) { return hundredths <= 1 ? 0.1 : hundredths / 100.0; }

std::optional<std::vector<GifFrame>> DecodeGif(IWICImagingFactory* wic, std::span<const uint8_t> bytes, size_t mostBytes, bool* cut,
                                               std::string* error) {
    const auto fail = [&](const char* why) {
        if (error) *error = why;
        return std::nullopt;
    };
    if (cut) *cut = false;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    UINT count = 0;
    if (!wic || FAILED(wic->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()))) ||
        FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrameCount(&count)) || count == 0) {
        return fail("GIF の画像ではないか、壊れています");
    }
    ComPtr<IWICMetadataQueryReader> whole;
    decoder->GetMetadataQueryReader(&whole);
    UINT width = MetaNumber(whole.Get(), L"/logscrdesc/Width", 0), height = MetaNumber(whole.Get(), L"/logscrdesc/Height", 0);
    std::optional<GifCanvas> canvas;
    std::vector<GifFrame> frames;
    size_t used = 0;
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> conv;
        UINT w = 0, h = 0;
        if (FAILED(decoder->GetFrame(i, &frame)) || FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0 || w > 16384 || h > 16384 ||
            FAILED(wic->CreateFormatConverter(&conv)) ||
            FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
            break;  // (後ろの方が壊れている: 読めた所まで見せる)
        }
        if (!canvas) {
            if (width == 0 || height == 0 || width > 16384 || height > 16384) {
                width = w;
                height = h;
            }
            canvas.emplace(width, height);
        }
        const size_t size = static_cast<size_t>(width) * height * 4;
        if (!frames.empty() && used + size > mostBytes) {
            if (cut) *cut = true;
            break;
        }
        Image part;
        part.width = w;
        part.height = h;
        part.pixels.resize(static_cast<size_t>(w) * h * 4);
        if (FAILED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(part.pixels.size()), part.pixels.data()))) break;
        ComPtr<IWICMetadataQueryReader> meta;
        frame->GetMetadataQueryReader(&meta);
        const UINT disposal = MetaNumber(meta.Get(), L"/grctlext/Disposal", 0);
        GifFrame f;
        f.image = canvas->Add(part, MetaNumber(meta.Get(), L"/imgdesc/Left", 0), MetaNumber(meta.Get(), L"/imgdesc/Top", 0),
                              disposal == 2 ? GifDisposal::Clear : disposal == 3 ? GifDisposal::Restore : GifDisposal::Keep);
        f.seconds = GifDelaySeconds(static_cast<int>(MetaNumber(meta.Get(), L"/grctlext/Delay", 0)));
        frames.push_back(std::move(f));
        used += size;
    }
    if (frames.empty()) return fail("GIF を読み切れませんでした (途中で壊れています)");
    return frames;
}

}  // namespace rm::editor
