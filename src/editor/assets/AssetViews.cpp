#include "editor/assets/AssetViews.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "editor/assets/AssetFileType.h"
#include "editor/help/HelpDoc.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/DocView.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/FontFile.h"
#include "platform/Image.h"
#include "platform/Shell.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <fstream>
#include <map>
#include <utility>

namespace fs = std::filesystem;

namespace rm::editor {

using Microsoft::WRL::ComPtr;
using ui::Rect;

namespace {

constexpr size_t kTextMost = 2u << 20;          // 文章は先頭の 2 MB まで
constexpr size_t kPictureBytes = 512u << 20;    // 画像のファイル (platform/Image と同じ)
constexpr uint32_t kPictureSide = 8192;         // これより大きい絵は縮めて持つ
constexpr size_t kGifBytes = 256u << 20;        // 動く絵のコマの合計
constexpr size_t kFontBytes = 128u << 20;
constexpr float kBarH = 28;

ui::TextStyle Style(float size, ui::Color color, bool bold = false) {
    ui::TextStyle s;
    s.size = size;
    s.color = color;
    s.bold = bold;
    return s;
}

std::string LowerExtension(const fs::path& file) { return std::string(asset::Extension(PathToUtf8(file.filename()))); }

bool Listed(const char* list, std::string_view extension) {
    std::string_view s = list ? list : "";
    while (!s.empty()) {
        const size_t comma = s.find(',');
        if (s.substr(0, comma) == extension) return true;
        if (comma == std::string_view::npos) break;
        s.remove_prefix(comma + 1);
    }
    return false;
}

// --- 画像 ------------------------------------------------------------------------------------------

class PictureView final : public AssetViewPart {
public:
    PictureView(const AssetViewRequest& request, LoadPicture load) : load_(std::move(load)) { Refresh(request); }

    bool Refresh(const AssetViewRequest& request) override {
        picture_.Start([request, load = load_](std::stop_token, std::string* error) { return load(request, error); }, request.redraw);
        return true;
    }
    bool Loading() const override { return picture_.Busy(); }

    void Draw(ui::Context& c, const Rect& r) override {
        if (picture_.DrawInstead(c, r)) return;
        const ViewPicture& pic = *picture_.Get();
        Rect area = r;
        const Rect bar = ui::TakeBottom(area, kBarH);
        if (seen_ != picture_.Count()) {  // (読み直した: 絵は入れ替え、見ている所はそのまま)
            seen_ = picture_.Count();
            bitmap_.Reset();
            shown_ = ~size_t{0};
            frame_ = 0;
            nextAt_ = 0;
        }
        const bool moving = pic.frames.size() > 1;
        if (moving && playing_) {
            const double now = c.Time();
            if (nextAt_ <= 0 || now - nextAt_ > 1.0) nextAt_ = now + pic.frames[frame_].seconds;  // (始め・しばらく見えていなかった)
            while (now >= nextAt_) {
                frame_ = (frame_ + 1) % pic.frames.size();
                nextAt_ += pic.frames[frame_].seconds;
            }
            c.RequestFrameAfter(std::max(0.005, nextAt_ - now));
        }
        const platform::Image& image = pic.frames[frame_].image;
        ID2D1DeviceContext* dc = c.P().DC();
        if (dc != dc_) bitmap_.Reset();  // (別の窓へ移った)
        dc_ = dc;
        if (!bitmap_) {
            bitmap_ = platform::BitmapFromImage(dc, image);
        } else if (shown_ != frame_) {
            bitmap_->CopyFromMemory(nullptr, image.pixels.data(), image.width * 4);
        }
        shown_ = frame_;

        // 1 ピクセルが何 DIP か。1:1 = 絵の 1 ピクセルが画面の 1 ピクセル。
        float dpiX = 96, dpiY = 96;
        dc->GetDpi(&dpiX, &dpiY);
        const float one = 96.f / dpiX;
        const float w = static_cast<float>(pic.fullWidth), h = static_cast<float>(pic.fullHeight);
        const Rect room = area.Inset(8);
        const float fit = std::min({room.w / w, room.h / h, one * std::max(1.f, std::floor(std::min(room.w / w, room.h / h) / one))});
        const float least = std::min(fit, one) * 0.25f, most = one * 64.f;
        const auto b = c.ButtonBehavior(c.MakeId("view.picture"), area);
        if (b.held && scale_ > 0) {
            c.SetCursor(ui::Cursor::Hand);
            centerX_ -= c.In().mouseDX / scale_;
            centerY_ -= c.In().mouseDY / scale_;
        }
        if (b.doubleClicked) scale_ = 0;
        if (c.IsHovered(area) && c.In().wheel != 0) {
            // マウスの下の点を動かさずに拡大する。
            const float from = scale_ > 0 ? scale_ : fit;
            if (scale_ <= 0) centerX_ = w * 0.5f, centerY_ = h * 0.5f;
            const float to = std::clamp(from * std::pow(1.25f, c.In().wheel), least, most);
            const float mx = c.In().mouseX - (area.x + area.w * 0.5f), my = c.In().mouseY - (area.y + area.h * 0.5f);
            centerX_ += mx / from - mx / to;
            centerY_ += my / from - my / to;
            scale_ = to;
            c.RequestRedraw();
        }
        centerX_ = std::clamp(centerX_, 0.f, w);
        centerY_ = std::clamp(centerY_, 0.f, h);
        const float k = scale_ > 0 ? scale_ : fit;
        const float cx = scale_ > 0 ? centerX_ : w * 0.5f, cy = scale_ > 0 ? centerY_ : h * 0.5f;
        c.PushClip(area);
        w::DrawCanvasBack(c, area);
        const Rect at{area.x + area.w * 0.5f - cx * k, area.y + area.h * 0.5f - cy * k, w * k, h * k};
        w::DrawCanvasPicture(c, at, bitmap_.Get(), k >= one * 1.99f, false, false);
        c.PopClip();

        // 下: 大きさと、見え方のボタン。
        Rect buttons = bar.Inset(6, 3, 6, 3);
        const std::wstring fitLabel = Tr(L"合わせる");
        const float fitW = w::ButtonWidth(c, fitLabel);
        if (buttons.w > fitW + 60) {
            if (w::Button(c, "view.fit", ui::TakeRight(buttons, fitW), fitLabel, w::ButtonKind::Ghost)) scale_ = 0;
            if (w::Button(c, "view.one", ui::TakeRight(buttons, 40), L"1:1", w::ButtonKind::Ghost)) {
                scale_ = one;
                centerX_ = w * 0.5f;
                centerY_ = h * 0.5f;
            }
        }
        if (moving) {
            if (w::IconToggle(c, "view.play", ui::TakeLeft(buttons, 24), playing_ ? w::Icon::Pause : w::Icon::Play, false, true,
                              playing_ ? Tr(L"一時停止") : Tr(L"再生"))) {
                playing_ = !playing_;
                nextAt_ = 0;
            }
            ui::TakeLeft(buttons, 6);
        }
        std::wstring text = std::format(L"{} x {}  ·  {:.0f}%", pic.fullWidth, pic.fullHeight, k / one * 100.f);
        if (moving) text += L"  ·  " + TrF(L"{} コマ", pic.frames.size());
        if (!pic.note.empty()) text += L"  ·  " + pic.note;
        c.P().Text(buttons, text, Style(11, theme::TextFaint));
    }

private:
    LoadPicture load_;
    ViewLoad<ViewPicture> picture_;
    ComPtr<ID2D1Bitmap> bitmap_;
    ID2D1DeviceContext* dc_ = nullptr;
    uint64_t seen_ = 0;
    size_t shown_ = ~size_t{0}, frame_ = 0;
    double nextAt_ = 0;
    bool playing_ = true;
    float scale_ = 0;  // 1 ピクセルが何 DIP か (0: 全体が入る大きさ)
    float centerX_ = 0, centerY_ = 0;  // 真ん中に見ている点 (ピクセル)
};

std::shared_ptr<ViewPicture> LoadImageAsset(const AssetViewRequest& request, std::string* error) {
    const auto bytes = ReadViewBytes(request, kPictureBytes, nullptr, error);
    if (!bytes) return nullptr;
    const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes->data()), bytes->size());
    IWICImagingFactory* wic = platform::ThreadImagingFactory();
    auto out = std::make_shared<ViewPicture>();
    if (bytes->starts_with("GIF8")) {
        bool cut = false;
        if (auto frames = DecodeGif(wic, data, kGifBytes, &cut, error)) {
            out->frames = std::move(*frames);
            out->fullWidth = out->frames[0].image.width;
            out->fullHeight = out->frames[0].image.height;
            if (cut) out->note = Tr(L"長いので途中まで");
            return out;
        }
        return nullptr;
    }
    auto image = platform::DecodeImage(wic, data, platform::PixelOrder::PremultipliedBgra, {kPictureSide, kPictureSide}, error);
    if (!image) return nullptr;
    out->fullWidth = image->width;
    out->fullHeight = image->height;
    if (const auto size = platform::ImageFileSize(wic, request.file)) std::tie(out->fullWidth, out->fullHeight) = *size;
    out->frames.push_back({std::move(*image), 0});
    return out;
}

// --- 文章 ------------------------------------------------------------------------------------------

struct TextContent {
    std::wstring text;
    bool cut = false;
};

std::shared_ptr<TextContent> LoadText(const AssetViewRequest& request, std::string* error) {
    auto out = std::make_shared<TextContent>();
    const auto bytes = ReadViewBytes(request, kTextMost, &out->cut, error);
    if (!bytes) return nullptr;
    out->text = DecodeTextFile(*bytes);
    return out;
}

// 等幅の文字で、折り返して並べる。見える行だけを描く (長いファイルでも重くならない)。
class TextBody {
public:
    void Draw(ui::Context& c, const Rect& r, const TextContent& content) {
        constexpr float kSize = 12, kCell = kSize * 0.55f, kLine = 17, kPad = 8;
        if (from_ != &content) {
            from_ = &content;
            cells_ = 0;
            most_ = 1 + static_cast<size_t>(std::count(content.text.begin(), content.text.end(), L'\n'));
        }
        const float numbers = r.w > 260 ? kCell * static_cast<float>(std::max<size_t>(2, std::to_wstring(most_).size())) + 14 : 0;
        const int cells = static_cast<int>((r.w - kPad * 2 - 12 - numbers) / kCell);
        if (cells != cells_) {
            cells_ = cells;
            lines_ = WrapText(content.text, cells);
        }
        const float height = static_cast<float>(lines_.size()) * kLine + kPad * 2 + (content.cut ? 24.f : 0.f);
        const float off = w::BeginScroll(c, "view.text", r, height);
        auto& p = c.P();
        const size_t first = static_cast<size_t>(std::max(0.f, (off - kPad) / kLine));
        const size_t last = std::min(lines_.size(), first + static_cast<size_t>(r.h / kLine) + 2);
        std::wstring shown;
        for (size_t i = first; i < last; ++i) {
            const TextLine& line = lines_[i];
            const float y = r.y + kPad - off + static_cast<float>(i) * kLine;
            if (numbers > 0 && line.number > 0) {
                ui::TextStyle faint = Style(10, theme::TextFaint);
                faint.h = ui::HAlign::Right;
                faint.ellipsis = false;
                p.Text({r.x + 2, y, numbers - 8, kLine}, std::to_wstring(line.number), faint);
            }
            // (タブは空白に: 折り返しの計算と同じ 4 マスごと)
            shown.clear();
            for (const wchar_t ch : std::wstring_view(content.text).substr(line.start, line.length)) {
                if (ch == L'\t') {
                    shown.append(4 - shown.size() % 4, L' ');
                } else {
                    shown += ch < 0x20 ? L' ' : ch;
                }
            }
            const ui::TextRun run{0, static_cast<uint32_t>(shown.size()), false, true, false, {}};
            p.RichText({r.x + kPad + numbers, y, 1e5f, kLine}, shown, kSize, theme::Text, std::span(&run, 1));
        }
        if (content.cut) {
            p.Text({r.x + kPad, r.y + height - off - 28, r.w - kPad * 2, 20}, Tr(L"大きいファイルなので、先頭の 2 MB だけを見せています"),
                   Style(11, theme::Warn));
        }
        w::EndScroll(c, "view.text", r, height);
    }

private:
    const TextContent* from_ = nullptr;
    int cells_ = 0;
    size_t most_ = 1;
    std::vector<TextLine> lines_;
};

class TextView final : public AssetViewPart {
public:
    explicit TextView(const AssetViewRequest& request) { Refresh(request); }
    bool Refresh(const AssetViewRequest& request) override {
        text_.Start([request](std::stop_token, std::string* error) { return LoadText(request, error); }, request.redraw);
        return true;
    }
    bool Loading() const override { return text_.Busy(); }
    void Draw(ui::Context& c, const Rect& r) override {
        if (!text_.DrawInstead(c, r)) body_.Draw(c, r, *text_.Get());
    }

private:
    ViewLoad<TextContent> text_;
    TextBody body_;
};

// Markdown: ヘルプのページと同じ部品で整えて出す (元の文字にも切り替えられる)。
class MarkdownView final : public AssetViewPart {
public:
    explicit MarkdownView(const AssetViewRequest& request) { Refresh(request); }
    bool Refresh(const AssetViewRequest& request) override {
        gfx_ = request.gfx;
        folder_ = request.file.parent_path();
        root_ = request.root;
        images_.clear();
        page_.Start(
            [request](std::stop_token, std::string* error) -> std::shared_ptr<Page> {
                auto text = LoadText(request, error);
                if (!text) return nullptr;
                auto out = std::make_shared<Page>();
                out->doc = help::ParseDoc(WideToUtf8(text->text));
                out->text = std::move(*text);
                return out;
            },
            request.redraw);
        return true;
    }
    bool Loading() const override { return page_.Busy(); }
    void Draw(ui::Context& c, const Rect& r) override {
        if (page_.DrawInstead(c, r)) return;
        const Page& page = *page_.Get();
        Rect area = r;
        const Rect bar = ui::TakeBottom(area, kBarH).Inset(6, 3, 6, 3);
        const std::wstring made = Tr(L"整えて表示"), raw = Tr(L"元の文字");
        const std::array<std::wstring_view, 2> labels{made, raw};
        const float width = std::min(bar.w, w::SegmentedWidth(c, labels));
        if (const int at = w::Segmented(c, "view.md", {bar.x, bar.y, width, bar.h}, labels, raw_ ? 1 : 0); at >= 0) raw_ = at == 1;
        if (raw_) {
            body_.Draw(c, area, page.text);
            return;
        }
        float& contentH = c.FloatState(c.MakeId("view.md.h"), 400.f);
        const float off = w::BeginScroll(c, "view.md.page", area, contentH);
        std::string clicked;
        contentH = w::DocView(c, "view.md.doc", area.x + 12, area.y + 8 - off, area.w - 32, area, page.doc,
                              [&](const std::string& path) { return ImageOf(c, path); }, &clicked) + 24;
        w::EndScroll(c, "view.md.page", area, contentH);
        if (help::IsWebLink(clicked)) PostToUi([url = Utf8ToWide(clicked)] { platform::OpenWebPage(url); });
    }

private:
    struct Page {
        TextContent text;
        help::Doc doc;
    };
    // ページの中の絵 (そのファイルのあるフォルダーから。Assets/ の外は読まない)。
    w::DocImage ImageOf(ui::Context& c, const std::string& path) {
        if (path.empty() || !gfx_) return {};
        if (dc_ != c.P().DC()) images_.clear();  // (別の窓へ移った)
        dc_ = c.P().DC();
        auto [it, made] = images_.try_emplace(path);
        if (made) {
            const fs::path file = (folder_ / PathFromUtf8(path)).lexically_normal();
            const fs::path inside = file.lexically_relative(root_);
            if (!inside.empty() && *inside.begin() != "..") {
                std::string why;  // (読めない: 説明の文字だけを出す)
                if (const auto image = platform::LoadImageFile(gfx_->Wic(), file, platform::PixelOrder::PremultipliedBgra, {1600, 0}, &why)) {
                    it->second = platform::BitmapFromImage(c.P().DC(), *image);
                }
            }
        }
        if (!it->second) return {};
        const auto size = it->second->GetSize();
        return {it->second.Get(), size.width, size.height};
    }

    ViewLoad<Page> page_;
    TextBody body_;
    bool raw_ = false;
    platform::Gfx* gfx_ = nullptr;
    ID2D1DeviceContext* dc_ = nullptr;
    fs::path folder_, root_;
    std::map<std::string, ComPtr<ID2D1Bitmap>> images_;
};

// --- フォント --------------------------------------------------------------------------------------

// フォントの (最初の書体の) 中に、その字がある。
bool HasLetter(IDWriteFontCollection* collection, wchar_t letter) {
    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteFont> font;
    BOOL has = FALSE;
    return collection && SUCCEEDED(collection->GetFontFamily(0, &family)) &&
           SUCCEEDED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font)) &&
           SUCCEEDED(font->HasCharacter(letter, &has)) && has;
}

class FontView final : public AssetViewPart {
public:
    explicit FontView(const AssetViewRequest& request) : gfx_(request.gfx) { Refresh(request); }
    bool Refresh(const AssetViewRequest& request) override {
        font_.reset();
        bytes_.Start(
            [request](std::stop_token, std::string* error) -> std::shared_ptr<std::string> {
                auto bytes = ReadViewBytes(request, kFontBytes, nullptr, error);
                return bytes ? std::make_shared<std::string>(std::move(*bytes)) : nullptr;
            },
            request.redraw);
        return true;
    }
    bool Loading() const override { return bytes_.Busy(); }
    void Draw(ui::Context& c, const Rect& r) override {
        if (bytes_.DrawInstead(c, r)) return;
        if (!font_) font_ = fonts_.Load(gfx_->DWrite(), *bytes_.Get());
        if (!font_->collection) {
            DrawViewMessage(c, r, Tr(L"フォントを読めません (.ttf / .otf でないか、壊れています)"));
            return;
        }
        // 日本語の行は、日本語を持つフォントだけに (無いと、Windows が別の書体で描いてしまう: このフォントの字に見える)。
        std::vector<const wchar_t*> lines{L"ABCDEFG abcdefg", L"0123456789 !?&#@"};
        if (HasLetter(font_->collection.Get(), L'あ')) lines.insert(lines.begin(), L"あいうえお アイウエオ");
        if (HasLetter(font_->collection.Get(), L'永')) lines.insert(lines.end() - 2, L"永遠 漢字 書体の見本");
        static constexpr std::array<float, 5> kSizes{40, 28, 20, 14, 11};
        float& contentH = c.FloatState(c.MakeId("view.font.h"), 400.f);
        const float off = w::BeginScroll(c, "view.font", r, contentH);
        const float x = r.x + 12, width = r.w - 32;
        float y = r.y + 10 - off;
        c.P().Text({x, y, width, 20}, font_->family, Style(13, theme::Text, true));
        y += 28;
        for (size_t i = 0; i < kSizes.size(); ++i) {
            std::wstring text = lines[0];
            if (i < 2) {
                for (size_t k = 1; k < lines.size(); ++k) text += std::wstring(L"\n") + lines[k];
            } else {
                for (size_t k = 1; k < lines.size(); ++k) text += std::wstring(L"  ") + lines[k];
            }
            c.P().Text({x, y, width, 14}, std::format(L"{:.0f}", kSizes[i]), Style(10, theme::TextFaint));
            y += 14;
            y += w::FontSample(c, {x, y, width, 1e5f}, gfx_->DWrite(), font_->collection.Get(), font_->family, text, kSizes[i]) + 12;
        }
        contentH = y - (r.y - off) + 8;
        w::EndScroll(c, "view.font", r, contentH);
    }

private:
    platform::Gfx* gfx_;
    ViewLoad<std::string> bytes_;
    platform::FontFiles fonts_;
    std::optional<platform::FontFile> font_;
};

// --- 一覧 ------------------------------------------------------------------------------------------

class OutlineView final : public AssetViewPart {
public:
    OutlineView(const AssetViewRequest& request, LoadOutline load) : load_(std::move(load)) { Refresh(request); }
    bool Refresh(const AssetViewRequest& request) override {
        request_ = request;
        rows_.Start([request, load = load_](std::stop_token, std::string* error) { return load(request, error); }, request.redraw);
        return true;
    }
    bool Loading() const override { return rows_.Busy(); }
    void Draw(ui::Context& c, const Rect& r) override {
        if (rows_.DrawInstead(c, r)) return;
        Rect area = r;
        // そのファイルの絵を描けるプラグインがあれば、上に大きく (タイルセットなど)。
        const std::string name = PathToUtf8(request_.file.filename());
        if (request_.thumbnails && request_.thumbnails->Has(request_.kind, name) && area.h > 220) {
            const Rect top = ui::TakeTop(area, std::min(area.h * 0.45f, 220.f)).Inset(8, 8, 8, 4);
            const float side = std::min(top.w, top.h);
            w::DrawThumbnail(c, {top.x + (top.w - side) * 0.5f, top.y, side, side},
                             request_.thumbnails->Get(c, request_.guid, request_.kind, request_.file, 256));
        }
        constexpr float kRow = 20;
        const std::vector<OutlineRow>& rows = *rows_.Get();
        // 名前の列: 狭いときも、値に 4 割を残す。
        const float nameW = std::clamp(area.w * 0.5f, 80.f, 240.f);
        const float height = static_cast<float>(rows.size()) * kRow + 12;
        const float off = w::BeginScroll(c, "view.outline", area, height);
        const size_t first = static_cast<size_t>(std::max(0.f, (off - 6) / kRow));
        const size_t last = std::min(rows.size(), first + static_cast<size_t>(area.h / kRow) + 2);
        for (size_t i = first; i < last; ++i) {
            const OutlineRow& row = rows[i];
            const float y = area.y + 6 - off + static_cast<float>(i) * kRow;
            const float in = 10 + static_cast<float>(row.depth) * 12;
            c.P().Text({area.x + in, y, std::max(30.f, nameW - in - 6), kRow}, row.name, Style(12, row.heading ? theme::Text : theme::TextDim, row.heading && row.depth == 0));
            c.P().Text({area.x + nameW, y, area.w - nameW - 16, kRow}, row.value, Style(12, row.heading ? theme::TextFaint : theme::Text));
        }
        w::EndScroll(c, "view.outline", area, height);
    }

private:
    LoadOutline load_;
    AssetViewRequest request_;
    ViewLoad<std::vector<OutlineRow>> rows_;
};

class MessageView final : public AssetViewPart {
public:
    explicit MessageView(std::wstring text) : text_(std::move(text)) {}
    void Draw(ui::Context& c, const Rect& r) override { DrawViewMessage(c, r, text_); }

private:
    std::wstring text_;
};

// エンジンが読めない形式の、理由とどうすればよいか (読める形式: 空)。
std::wstring WhyUnreadable(std::string_view extension) {
    if (extension == ".blend") return Tr(L".blend (Blender の作業ファイル) は、まだ読めません。Blender で .glb か .fbx に書き出すと読めます。");
    if (Listed(".dae,.3ds,.ply,.stl", extension)) return TrF(L"{} の 3D モデルは、まだ読めません。.glb・.gltf・.fbx・.obj にすると読めます。", Utf8ToWide(extension));
    if (Listed(".hdr,.exr", extension)) return TrF(L"{} の画像は、まだ読めません。.png などにすると読めます。", Utf8ToWide(extension));
    if (Listed(".mid,.midi", extension)) return Tr(L".mid は音そのものではなく演奏の記録 (楽譜のようなもの) なので、まだ鳴らせません。.wav や .ogg に書き出すと鳴らせます。");
    return {};
}

std::wstring SizeText(uintmax_t bytes) {
    const double kb = static_cast<double>(bytes) / 1024.0;
    return kb < 1024.0 ? std::format(L"{:.1f} KB", kb) : std::format(L"{:.1f} MB", kb / 1024.0);
}

// 種類が分からないファイル: 中を見て、エンジンの JSON なら一覧、文字なら文章、ほかは大きさだけ。
class SniffView final : public AssetViewPart {
public:
    explicit SniffView(const AssetViewRequest& request) { Refresh(request); }
    bool Refresh(const AssetViewRequest& request) override {
        request_ = request;
        if (inner_ && inner_->Refresh(request)) return true;
        inner_.reset();
        look_.Start(
            [request](std::stop_token, std::string* error) -> std::shared_ptr<Look> {
                bool cut = false;
                const auto head = ReadViewBytes(request, 64u << 10, &cut, error);
                if (!head) return nullptr;
                auto out = std::make_shared<Look>();
                std::error_code ec;
                out->size = fs::file_size(request.file, ec);
                out->binary = LooksBinary(*head);
                // (エンジンのファイルは "kind" から始まる 1 つのオブジェクト)
                out->json = !out->binary && head->find("\"kind\"") < 200 && head->find_first_not_of(" \r\n\t\xEF\xBB\xBF") < head->size() &&
                            (*head)[head->find_first_not_of(" \r\n\t\xEF\xBB\xBF")] == '{';
                return out;
            },
            request.redraw);
        return true;
    }
    bool Loading() const override { return look_.Busy() || (inner_ && inner_->Loading()); }
    void Draw(ui::Context& c, const Rect& r) override {
        if (!inner_) {
            if (look_.DrawInstead(c, r)) return;
            const Look& look = *look_.Get();
            if (look.binary) {
                inner_ = MakeMessageView(TrF(L"この種類のファイルは、中を見せられません。\n大きさ {}", SizeText(look.size)));
            } else if (look.json) {
                // そのファイルの種類の型 (AssetFileType) の名前で並べる。
                const AssetFileType* type = request_.registry ? FileTypeFor(*request_.registry, PathToUtf8(request_.file.filename())) : nullptr;
                inner_ = MakeJsonView(request_, type && type->type ? &type->type() : nullptr);
            } else {
                inner_ = std::make_unique<TextView>(request_);
            }
        }
        inner_->Draw(c, r);
    }

private:
    struct Look {
        bool binary = false, json = false;
        uintmax_t size = 0;
    };
    AssetViewRequest request_;
    ViewLoad<Look> look_;
    std::unique_ptr<AssetViewPart> inner_;
};

}  // namespace

std::optional<std::string> ReadViewBytes(const AssetViewRequest& request, size_t most, bool* cut, std::string* error) {
    if (cut) *cut = false;
    const auto fail = [&](std::string why) -> std::optional<std::string> {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    if (request.content) {
        if (request.content->size() <= most) return request.content;
        if (!cut) return fail("ファイルが大きすぎて、プレビューでは開けません");
        *cut = true;
        return request.content->substr(0, most);
    }
    std::error_code ec;
    const uintmax_t size = fs::file_size(request.file, ec);
    std::ifstream in(request.file, std::ios::binary);
    if (ec || !in) return fail("ファイルを開けません (無くなったか、ほかのソフトが使っています)");
    if (size > most) {
        if (!cut) return fail("ファイルが大きすぎて、プレビューでは開けません");
        *cut = true;
    }
    std::string bytes(static_cast<size_t>(std::min<uintmax_t>(size, most)), '\0');
    if (!bytes.empty() && !in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return fail("ファイルを読み切れませんでした");
    return bytes;
}

void DrawViewMessage(ui::Context& c, const Rect& r, std::wstring_view text) {
    ui::TextStyle s = Style(12, theme::TextFaint);
    s.wrap = true;
    s.h = ui::HAlign::Center;
    c.P().Text(r.Inset(14, 6, 14, 6), text, s);
}

namespace detail {
void DrawLoadState(ui::Context& c, const Rect& r, bool busy, const std::string& error) {
    DrawViewMessage(c, r, busy ? Tr(L"読んでいます…") : TrF(L"読めません: {}", Utf8ToWide(error)));
}
}  // namespace detail

std::unique_ptr<AssetViewPart> MakePictureView(const AssetViewRequest& request, LoadPicture load) {
    return std::make_unique<PictureView>(request, std::move(load));
}
std::unique_ptr<AssetViewPart> MakeOutlineView(const AssetViewRequest& request, LoadOutline load) {
    return std::make_unique<OutlineView>(request, std::move(load));
}
std::unique_ptr<AssetViewPart> MakeJsonView(const AssetViewRequest& request, const reflect::TypeDesc* type) {
    return MakeOutlineView(request, [type](const AssetViewRequest& r, std::string* error) -> std::shared_ptr<std::vector<OutlineRow>> {
        const auto bytes = ReadViewBytes(r, 64u << 20, nullptr, error);
        if (!bytes) return nullptr;
        json::ParseError bad;
        auto doc = json::Parse(*bytes, &bad);
        if (!doc) {
            if (error) *error = std::format("JSON として読めません ({} 行目: {})", bad.line, bad.message);
            return nullptr;
        }
        for (const char* key : {"kind", "format", "formatVersion", "nextId"}) doc->Erase(key);
        OutlineOptions options;
        options.type = type;
        options.nameOf = [&r](std::string_view guid) { return r.find ? r.find(guid).filename().wstring() : std::wstring(); };
        bool cut = false;
        auto rows = std::make_shared<std::vector<OutlineRow>>(OutlineOf(*doc, options, &cut));
        if (cut) rows->push_back({0, L"…", Tr(L"長いので、ここまで"), false});
        return rows;
    });
}
std::unique_ptr<AssetViewPart> MakeMessageView(std::wstring text) { return std::make_unique<MessageView>(std::move(text)); }

std::unique_ptr<AssetViewPart> OpenAssetView(const AssetViewRequest& request) {
    const std::string extension = LowerExtension(request.file);
    if (std::wstring why = WhyUnreadable(extension); !why.empty()) return MakeMessageView(std::move(why));
    if (request.registry) {
        const auto viewers = request.registry->Contributions<AssetViewer>(kAssetViewPoint);
        for (const bool byExtension : {true, false}) {
            for (const auto& v : viewers) {
                const bool fits = v.item->extensions ? byExtension && Listed(v.item->extensions, extension)
                                                     : !byExtension && v.item->kind == request.kind;
                if (!fits || !v.item->open) continue;
                if (auto part = v.item->open(request)) return part;
            }
        }
    }
    switch (request.kind) {
        case asset::Kind::Image: return MakePictureView(request, &LoadImageAsset);
        case asset::Kind::Font: return std::make_unique<FontView>(request);
        case asset::Kind::Text:
            if (extension == ".md") return std::make_unique<MarkdownView>(request);
            return std::make_unique<TextView>(request);
        case asset::Kind::Model: return MakeMessageView(Tr(L"3D モデルを見せるには、プラグイン「3D 空間」が要ります。"));
        case asset::Kind::Audio: return MakeMessageView(Tr(L"音を鳴らすには、プラグイン「音」が要ります。"));
        default:
            if (extension == ".ttc") return std::make_unique<FontView>(request);  // (いくつかの書体を 1 つにしたフォント)
            return std::make_unique<SniffView>(request);
    }
}

}  // namespace rm::editor
