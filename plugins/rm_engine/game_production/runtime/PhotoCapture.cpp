#include "rm_engine/game_production/runtime/PhotoCapture.h"

#include "base/Utf.h"
#include "platform/Image.h"
#include "platform/Shell.h"

#include <d2d1_1helper.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <system_error>

namespace rm::game_production {

std::string PhotoFileName(const std::tm& t, int n) {
    std::string name = std::format("{:04}-{:02}-{:02}_{:02}-{:02}-{:02}", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    if (n > 1) name += std::format("_{}", n);
    return name + ".png";
}

std::optional<platform::Image> CaptureDrawn(ID2D1DeviceContext* dc, float x, float y, float w, float h, std::string* error) {
    const auto fail = [&](const char* why) -> std::optional<platform::Image> {
        if (error) *error = why;
        return std::nullopt;
    };
    if (!dc || !(w > 0) || !(h > 0)) return fail("写す所がありません");
    Microsoft::WRL::ComPtr<ID2D1Image> image;
    dc->GetTarget(&image);
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> target;
    if (!image || FAILED(image.As(&target)) || !target) return fail("描いている先を読めません");
    const D2D1_PIXEL_FORMAT format = target->GetPixelFormat();
    if (format.format != DXGI_FORMAT_B8G8R8A8_UNORM) return fail("描いている先の色の形を読めません");
    // DIP → 目標のピクセル (ScreenFinish.cpp と同じ: 今の変換と DPI)。
    D2D1_MATRIX_3X2_F old;
    dc->GetTransform(&old);
    float dpiX = 96, dpiY = 96;
    dc->GetDpi(&dpiX, &dpiY);
    const D2D1::Matrix3x2F& t = *D2D1::Matrix3x2F::ReinterpretBaseType(&old);
    const D2D1_POINT_2F a = t.TransformPoint({x, y});
    const D2D1_POINT_2F b = t.TransformPoint({x + w, y + h});
    const D2D1_SIZE_U full = target->GetPixelSize();
    const auto px = [](float v, float dpi, uint32_t most) {
        const float p = std::round(v * dpi / 96.f);
        return static_cast<uint32_t>(std::clamp(std::isfinite(p) ? p : 0.f, 0.f, static_cast<float>(most)));
    };
    const uint32_t l = px(std::min(a.x, b.x), dpiX, full.width), r = px(std::max(a.x, b.x), dpiX, full.width);
    const uint32_t top = px(std::min(a.y, b.y), dpiY, full.height), bottom = px(std::max(a.y, b.y), dpiY, full.height);
    if (r <= l || bottom <= top) return fail("写す所がありません");
    const D2D1_SIZE_U size{r - l, bottom - top};
    const D2D1_BITMAP_PROPERTIES1 props =
        D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, format, dpiX, dpiY);
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> copy;
    if (FAILED(dc->CreateBitmap(size, nullptr, 0, props, &copy))) return fail("写す絵を作れません");
    dc->Flush();  // (ここまでに描いたものを、写す前に目標へ)
    const D2D1_POINT_2U to{0, 0};
    const D2D1_RECT_U from{l, top, r, bottom};
    if (FAILED(copy->CopyFromBitmap(&to, target.Get(), &from))) return fail("描いた絵を写せません");
    D2D1_MAPPED_RECT mapped{};
    if (FAILED(copy->Map(D2D1_MAP_OPTIONS_READ, &mapped))) return fail("写した絵を読めません");
    platform::Image out;
    out.width = size.width;
    out.height = size.height;
    out.pixels.resize(static_cast<size_t>(size.width) * size.height * 4);
    for (uint32_t row = 0; row < size.height; ++row) {
        const uint8_t* src = mapped.bits + static_cast<size_t>(row) * mapped.pitch;
        uint8_t* dst = out.pixels.data() + static_cast<size_t>(row) * size.width * 4;
        for (uint32_t col = 0; col < size.width; ++col) {
            dst[col * 4 + 0] = src[col * 4 + 2];
            dst[col * 4 + 1] = src[col * 4 + 1];
            dst[col * 4 + 2] = src[col * 4 + 0];
            dst[col * 4 + 3] = 255;  // (画面の絵: 透けない)
        }
    }
    copy->Unmap();
    return out;
}

void TakeAskedPhoto(ScriptWorld& world, ID2D1DeviceContext* dc, IWICImagingFactory* wic, float x, float y, float w, float h,
                    const std::function<void(int, std::string_view)>& log) {
    if (!world.photoAsked) return;
    world.photoAsked = false;
    const auto warn = [&](const std::string& why) {
        if (log) log(1, "写真を撮れませんでした: " + why);
    };
    if (world.photoFolder.empty()) return warn("置き場所がありません");
    std::string why;
    const std::optional<platform::Image> picture = CaptureDrawn(dc, x, y, w, h, &why);
    if (!picture) return warn(why);
    const std::optional<std::string> png = platform::EncodeRgbaPng(wic, *picture, &why);
    if (!png) return warn(why);
    std::error_code ec;
    std::filesystem::create_directories(world.photoFolder, ec);
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    std::filesystem::path file;
    for (int n = 1; n <= 100; ++n) {
        file = world.photoFolder / PathFromUtf8(PhotoFileName(local, n));
        if (!std::filesystem::exists(file, ec)) break;
    }
    if (!platform::WriteFileAtomic(file, *png, &why)) return warn(why);
    const std::string written = PathToUtf8(file);
    if (log) log(0, std::format("写真を撮りました: {} ({}×{})", written, picture->width, picture->height));
    QueuedEvent q;
    q.name = "PhotoTaken";
    q.text = written;
    q.scope = 0;
    world.events.push_back(std::move(q));
}

}  // namespace rm::game_production
