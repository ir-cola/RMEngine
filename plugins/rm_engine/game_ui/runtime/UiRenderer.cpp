#include "rm_engine/game_ui/runtime/UiRenderer.h"

#include "base/Log.h"
#include "base/Profiler.h"
#include "base/Utf.h"
#include "core/asset/BakedImage.h"
#include "core/reflect/Data.h"
#include "rm_engine/game_ui/runtime/Language.h"
#include "rm_engine/game_ui/runtime/UiControls.h"
#include "rm_engine/game_ui/runtime/UiKeyboard.h"
#include "platform/Image.h"
#include "platform/Shell.h"

#include <d2d1effects.h>
#include <dwrite_3.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <mutex>
#include <span>
#include <string_view>
#include <vector>

namespace rm::game_ui {

namespace {

D2D1_COLOR_F ToD2D(Color c) { return {c.r, c.g, c.b, c.a}; }
D2D1_MATRIX_3X2_F ToD2D(const Affine& m) { return D2D1::Matrix3x2F(m.a, m.b, m.c, m.d, m.tx, m.ty); }
D2D1_RECT_F ToD2D(const UiBox& b) { return D2D1::RectF(b.x, b.y, b.x + b.w, b.y + b.h); }
// 透明度だけが絵を変える (そのまま描き、薄くする)。
bool OnlyFades(const UiPaint& p) { return p.tint.r == 1.f && p.tint.g == 1.f && p.tint.b == 1.f && p.amount <= 0; }

}  // namespace

// 影・発光・ぼかしの絵を決める物の全部。これが同じ間は同じ絵になる。部品は欄の全部を比べる (欄を足しても漏れない)。
struct UiRenderer::EffectLook {
    UiStyle style;
    std::optional<UiText> text;
    std::optional<UiImage> image;
    std::optional<UiBar> bar;
    std::optional<UiToggle> toggle;
    std::optional<UiSlider> slider;
    std::string shown;                   // 出ている文 (言語ごと)
    int visible = -1;                    // 文字送り
    float textScale = 1, toggleOn = 0;
    const ID2D1Bitmap* picture = nullptr;  // (持ち主は pictures_: 捨てるときは effects_ も捨てる)
    UiBox box;
    UiPaint paint;
    float alpha = 1;       // 絵に焼き込んだ薄さ (fades なら 1)
    bool fades = false;    // 中身が絵 1 枚: 薄さは描くときに掛ける (薄さだけが動く光を作り直さない)
    D2D1_MATRIX_3X2_F matrix{};
    float dpiX = 96, dpiY = 96;
    D2D1_SIZE_U target{};
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
};

namespace {

template <class T>
bool SamePart(const std::optional<T>& a, const std::optional<T>& b) {
    return a.has_value() == b.has_value() && (!a || reflect::Equals(reflect::TypeOf<T>(), &*a, &*b));
}

}  // namespace

struct UiRenderer::EffectCache {
    EffectLook look;
    double used = 0;     // 最後に描いた時刻 (time_)
    bool baked = false, failed = false;  // failed: 取っておけなかった (大きすぎるなど。見た目が変わるまで試さない)
    struct Layer {
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;  // (null: 画面に出る所が無い)
        D2D1_RECT_F at{};
    } shadow, glow, blur;
    size_t bytes = 0;

    static bool Same(const EffectLook& a, const EffectLook& b) {
        return a.shown == b.shown && a.visible == b.visible && a.textScale == b.textScale && a.toggleOn == b.toggleOn && a.picture == b.picture &&
               a.box.x == b.box.x && a.box.y == b.box.y && a.box.w == b.box.w && a.box.h == b.box.h && a.paint.tint == b.paint.tint &&
               a.paint.replace == b.paint.replace && a.paint.amount == b.paint.amount && a.alpha == b.alpha && a.fades == b.fades &&
               std::memcmp(&a.matrix, &b.matrix, sizeof a.matrix) == 0 && a.dpiX == b.dpiX && a.dpiY == b.dpiY && a.target.width == b.target.width &&
               a.target.height == b.target.height && a.format == b.format && reflect::Equals(reflect::TypeOf<UiStyle>(), &a.style, &b.style) &&
               SamePart(a.text, b.text) && SamePart(a.image, b.image) && SamePart(a.bar, b.bar) && SamePart(a.toggle, b.toggle) && SamePart(a.slider, b.slider);
    }
};

UiRenderer::UiRenderer() = default;  // (EffectCache が見える所で)

UiRenderer::~UiRenderer() {
    if (loaderFactory_ && fontLoader_) {
        Microsoft::WRL::ComPtr<IDWriteFontFileLoader> loader;
        if (SUCCEEDED(fontLoader_.As(&loader))) loaderFactory_->UnregisterFontFileLoader(loader.Get());
    }
}

void UiRenderer::Begin(ID2D1DeviceContext* dc) {
    dc_ = dc;
    if (owner_ != dc) {
        brush_.Reset();
        tint_.Reset();
        filters_ = {};
        owner_ = dc;
    }
}

ID2D1SolidColorBrush* UiRenderer::Brush(Color c) {
    if (fresh_) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> own;
        if (FAILED(dc_->CreateSolidColorBrush(ToD2D(c), &own))) return nullptr;
        keep_.push_back(own);
        return own.Get();
    }
    if (!brush_ && FAILED(dc_->CreateSolidColorBrush(ToD2D(c), &brush_))) return nullptr;
    brush_->SetColor(ToD2D(c));
    return brush_.Get();
}

void UiRenderer::Forget() {
    pictures_.clear();
    effects_.clear();
    decoding_ = 0;
    // フォントは見直すだけ: 同じバイト列で作り直すと、ローダーがレンダラーの生きている間ずっと持つ
    // コピーがもう 1 つ増えてしまう。
    for (auto& [id, f] : fonts_) f.tried = false;
    formats_.clear();
    layouts_.Clear();
}

std::vector<std::string> UiRenderer::Loaded() const {
    std::vector<std::string> ids;
    ids.reserve(pictures_.size() + fonts_.size());
    for (const auto& [id, p] : pictures_) ids.push_back(id);
    for (const auto& [id, f] : fonts_) ids.push_back(id);
    std::sort(ids.begin(), ids.end());
    return ids;
}

Vec2 UiRenderer::ImageSize(const AssetRef& ref) const {
    const auto it = pictures_.find(ref.guid);
    return it == pictures_.end() ? Vec2{0, 0} : Vec2{static_cast<float>(it->second.width), static_cast<float>(it->second.height)};
}

void UiRenderer::Fill(ID2D1DeviceContext* dc, const UiBox& box, Color color) {
    Begin(dc);
    D2D1_MATRIX_3X2_F old;
    dc->GetTransform(&old);
    dc->SetTransform(D2D1::Matrix3x2F::Identity() * old);
    if (ID2D1SolidColorBrush* b = Brush(color)) dc->FillRectangle(ToD2D(box), b);
    dc->SetTransform(old);
}

// 絵のファイル (焼いた画像) のデコード: 描くときにその場で (PictureOf) か、先に作業スレッドで (Preload)。どちらも Run を通る
// (デコードの仕方は 1 つ)。先に頼んだ物は、作業スレッドと描くスレッドのうち先に取った方 (claimed) がする。
struct UiRenderer::Decoding {
    std::optional<std::string> bytes;  // ファイル (null: 無い)
    std::atomic<bool> claimed{false};
    std::mutex mutex;
    std::condition_variable doneSignal;
    bool done = false;
    // 結果
    bool live = false;  // 映す絵 (.rmrt): デコードしない
    std::optional<platform::Image> image;
    uint32_t width = 0, height = 0;
    std::string why;

    void Run(IWICImagingFactory* wic) {
        live = bytes && game_production::ReadRenderPicture(*bytes, nullptr).has_value();
        const auto baked = bytes && !live ? asset::ReadBakedImage(*bytes, &why) : std::nullopt;
        if (baked) {
            const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(baked->picture.data()), baked->picture.size());
            const uint32_t most = baked->info.maxSize > 0 ? std::min(baked->info.maxSize, asset::kMaxImageSize) : asset::kMaxImageSize;
            image = platform::DecodeImage(wic, data, platform::PixelOrder::PremultipliedBgra, {most, most}, &why);
            if (image) {
                width = baked->info.width ? baked->info.width : image->width;
                height = baked->info.height ? baked->info.height : image->height;
            }
        }
        bytes.reset();
        {
            const std::lock_guard lock(mutex);
            done = true;
        }
        doneSignal.notify_all();
    }
    bool Done() {
        const std::lock_guard lock(mutex);
        return done;
    }
    // 結果を受け取る: 誰も始めていなければこのスレッドでして、作業スレッドがしている途中なら終わるまで待つ。
    void Finish(IWICImagingFactory* wic) {
        if (!claimed.exchange(true)) {
            RM_PROFILE("ゲーム UI: 絵をデコードする", profile::Category::Draw);
            Run(wic);
            return;
        }
        std::unique_lock lock(mutex);
        doneSignal.wait(lock, [this] { return done; });
    }
};

void UiRenderer::SameDevice(platform::Gfx& gfx) {
    if (gfx.Generation() == generation_) return;
    // 新しいデバイス (GPU がリセットされた、ドライバーが更新された。初めて描く): 古いデバイスで作ったものは捨てる。
    generation_ = gfx.Generation();
    pictures_.clear();
    decoding_ = 0;
    brush_.Reset();
    tint_.Reset();
    filters_ = {};
    bakeFilters_ = {};
    bakeDc_.Reset();
    effects_.clear();
    videos_.clear();
    owner_ = nullptr;
}

void UiRenderer::Preload(platform::Gfx& gfx, const std::vector<AssetRef>& refs, const AssetReader& asset) {
    SameDevice(gfx);  // (先に: 初めて描くときに、用意した物を捨てないように)
    for (const AssetRef& ref : refs) {
        if (ref.Empty()) continue;
        Picture& p = pictures_[ref.guid];
        if (p.tried || p.decoding) continue;
        auto d = std::make_shared<Decoding>();
        d->bytes = asset ? asset(ref) : std::nullopt;
        p.decoding = d;
        ++decoding_;
        if (!decoder_) decoder_ = std::make_unique<BackgroundQueue>(1);
        decoder_->Post(0, [d] {
            if (!d->claimed.exchange(true)) d->Run(platform::ThreadImagingFactory());
        });
    }
}

void UiRenderer::Warm(ID2D1DeviceContext* dc, bool shadow, bool glow, bool blur) {
    if (!dc || !(shadow || glow || blur)) return;
    Begin(dc);
    Microsoft::WRL::ComPtr<ID2D1Image> target;
    dc_->GetTarget(&target);
    const D2D1_BITMAP_PROPERTIES1 props =
        D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> scratch;
    Microsoft::WRL::ComPtr<ID2D1CommandList> list;
    if (!target || FAILED(dc_->CreateBitmap(D2D1::SizeU(16, 16), nullptr, 0, props, &scratch)) || FAILED(dc_->CreateCommandList(&list))) return;
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(D2D1::Matrix3x2F::Identity());
    dc_->SetTarget(list.Get());
    fresh_ = true;
    if (ID2D1SolidColorBrush* b = Brush({1, 1, 1, 1})) dc_->FillRectangle(D2D1::RectF(4, 4, 12, 12), b);
    fresh_ = false;
    dc_->SetTarget(scratch.Get());
    if (SUCCEEDED(list->Close())) {
        // (DrawWithEffects と同じエフェクトの物に通す)
        const Color white{1, 1, 1, 1};
        const auto pass = [&](Microsoft::WRL::ComPtr<ID2D1Effect>& slot, const Color* color) {
            if (const auto out = Filtered(dc_, slot, list.Get(), 2.f, color)) dc_->DrawImage(out.Get());
            if (slot) slot->SetInput(0, nullptr);
        };
        if (shadow) pass(filters_.shadow, &white);
        if (glow) pass(filters_.glow, &white);
        if (blur) pass(filters_.blur, nullptr);
    }
    dc_->SetTarget(target.Get());
    dc_->SetTransform(old);
    keep_.clear();
}

void UiRenderer::Adopt(ID2D1DeviceContext* dc, platform::Gfx& gfx) {
    if (decoding_ == 0 || !dc) return;
    Begin(dc);
    for (auto& [guid, p] : pictures_) {
        if (p.decoding && p.decoding->Done()) Take(p, guid, gfx);
    }
}

void UiRenderer::Take(Picture& p, const std::string& guid, platform::Gfx& gfx) {
    p.tried = true;
    const std::shared_ptr<Decoding> d = std::exchange(p.decoding, nullptr);
    if (!d) return;
    if (decoding_ > 0) --decoding_;
    d->Finish(gfx.Wic());
    p.live = d->live;
    if (d->image) {
        RM_PROFILE("ゲーム UI: 絵を GPU に置く", profile::Category::Draw);
        p.bitmap = platform::BitmapFromImage(dc_, *d->image);
        p.width = d->width;
        p.height = d->height;
    }
    if (!p.bitmap && !p.live) log::Warn("ゲーム UI: 画像 ({}) を読めないので色の四角で描きます{}", guid, d->why.empty() ? std::string() : ": " + d->why);
}

const UiRenderer::Picture* UiRenderer::PictureOf(platform::Gfx& gfx, const AssetRef& ref, const AssetReader& asset) {
    if (ref.Empty()) return nullptr;
    Picture& p = pictures_[ref.guid];
    if (!p.tried) {
        if (!p.decoding) {  // (先に頼んでいない: ここで読む)
            p.decoding = std::make_shared<Decoding>();
            p.decoding->bytes = asset ? asset(ref) : std::nullopt;
            ++decoding_;
        }
        Take(p, ref.guid, gfx);
    }
    if (p.live) {
        // 映す絵: カメラがこのフレームまでに描いた絵 (まだ誰も描いていない: 色の四角)。
        game_production::PictureTargets::Target* t = live_ ? live_->Find(ref.guid) : nullptr;
        p.bitmap = t ? t->bitmap : nullptr;
        p.width = t ? t->width : 0;
        p.height = t ? t->height : 0;
    }
    return p.bitmap ? &p : nullptr;
}

const UiRenderer::Font* UiRenderer::FontOf(platform::Gfx& gfx, const AssetRef& ref, const AssetReader& asset) {
    if (ref.Empty()) return nullptr;
    Font& f = fonts_[ref.guid];
    if (f.tried) return f.collection ? &f : nullptr;
    f.tried = true;
    const auto bytes = asset ? asset(ref) : std::nullopt;
    const size_t hash = bytes ? std::hash<std::string_view>{}(*bytes) : 0;
    if (bytes && f.collection && f.hash == hash) return &f;  // 同じファイル: 前に作ったフォント
    f.collection.Reset();
    f.family.clear();
    f.hash = hash;
    Microsoft::WRL::ComPtr<IDWriteFactory5> factory;
    if (!bytes || bytes->empty() || !gfx.DWrite() || FAILED(gfx.DWrite()->QueryInterface(IID_PPV_ARGS(&factory)))) {
        log::Warn("ゲーム UI: フォントのファイル ({}) を読めないので、フォントの名前で描きます", ref.guid);
        return nullptr;
    }
    // このレンダラー用のメモリ上のフォントのローダー 1 つ (ファクトリーに登録し、一緒に手放す)。
    Microsoft::WRL::ComPtr<IDWriteInMemoryFontFileLoader> loader;
    if (fontLoader_) {
        fontLoader_.As(&loader);
    } else if (SUCCEEDED(factory->CreateInMemoryFontFileLoader(&loader)) && SUCCEEDED(factory->RegisterFontFileLoader(loader.Get()))) {
        fontLoader_ = loader;
        loaderFactory_ = gfx.DWrite();
    }
    Microsoft::WRL::ComPtr<IDWriteFontFile> file;
    Microsoft::WRL::ComPtr<IDWriteFontSetBuilder1> builder;
    Microsoft::WRL::ComPtr<IDWriteFontSet> set;
    Microsoft::WRL::ComPtr<IDWriteFontCollection1> collection;
    Microsoft::WRL::ComPtr<IDWriteFontFamily> family;
    Microsoft::WRL::ComPtr<IDWriteLocalizedStrings> names;
    // (持ち主の指定なし: DirectWrite はバイト列の自分のコピーを持つ)
    const bool ok = loader && SUCCEEDED(loader->CreateInMemoryFontFileReference(factory.Get(), bytes->data(), static_cast<UINT32>(bytes->size()), nullptr, &file)) &&
                    SUCCEEDED(factory->CreateFontSetBuilder(&builder)) && SUCCEEDED(builder->AddFontFile(file.Get())) &&
                    SUCCEEDED(builder->CreateFontSet(&set)) && SUCCEEDED(factory->CreateFontCollectionFromFontSet(set.Get(), &collection)) &&
                    collection->GetFontFamilyCount() > 0 && SUCCEEDED(collection->GetFontFamily(0, &family)) &&
                    SUCCEEDED(family->GetFamilyNames(&names)) && names->GetCount() > 0;
    if (!ok) {
        log::Warn("ゲーム UI: フォントのファイル ({}) を読めません (.ttf / .otf でないか、壊れています)。フォントの名前で描きます", ref.guid);
        return nullptr;
    }
    UINT32 len = 0;
    names->GetStringLength(0, &len);
    std::wstring name(len + 1, L'\0');
    names->GetString(0, name.data(), len + 1);
    name.resize(len);
    f.collection = collection;
    f.family = name;
    return &f;
}

IDWriteTextFormat* UiRenderer::Format(platform::Gfx& gfx, const std::wstring& family, IDWriteFontCollection* collection, float size, bool bold, bool italic) {
    const auto key = std::make_tuple(family, collection, size, bold, italic);
    if (const auto it = formats_.find(key); it != formats_.end()) return it->second.Get();
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmt;
    if (!gfx.DWrite() || FAILED(gfx.DWrite()->CreateTextFormat(family.c_str(), collection, bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                                                italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size,
                                                                L"ja-jp", &fmt))) {
        return nullptr;
    }
    if (formats_.size() > 256) formats_.clear();  // (スクリプトで動かすサイズ: 際限なく増やさない)
    return formats_.emplace(key, fmt).first->second.Get();
}

void UiRenderer::DrawPiece(ID2D1Bitmap* bitmap, const D2D1_RECT_F& src, const UiBox& dst, const Affine& full, const UiPaint& paint) {
    const float sw = src.right - src.left, sh = src.bottom - src.top;
    if (sw <= 0 || sh <= 0 || dst.w <= 0 || dst.h <= 0) return;
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    const Color color = paint.tint;
    if (OnlyFades(paint)) {
        dc_->SetTransform(ToD2D(full) * old);
        dc_->DrawBitmap(bitmap, ToD2D(dst), color.a, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, &src, nullptr);
    } else {
        Microsoft::WRL::ComPtr<ID2D1Effect> own;  // (記録中: 自分専用のもの)
        Microsoft::WRL::ComPtr<ID2D1Effect>& tint = fresh_ ? own : tint_;
        if (!tint && FAILED(dc_->CreateEffect(CLSID_D2D1ColorMatrix, &tint))) tint.Reset();
        if (!tint) return;
        if (fresh_) keep_.push_back(tint);
        // 各色にティントを掛け、次に量 k だけ置き換える色へ寄せる (行: 入力の r g b a と 1、列: 出力の)。
        // エフェクトは alpha を掛けていない色で働くので、置き換えた色は絵の形を保つ。
        const float k = std::clamp(paint.amount, 0.f, 1.f), keep = 1 - k;
        const D2D1_MATRIX_5X4_F m = D2D1::Matrix5x4F(color.r * keep, 0, 0, 0, 0, color.g * keep, 0, 0, 0, 0, color.b * keep, 0, 0, 0, 0, color.a,
                                                     paint.replace.r * k, paint.replace.g * k, paint.replace.b * k, 0);
        tint->SetInput(0, bitmap);
        tint->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX, m);
        Microsoft::WRL::ComPtr<ID2D1Image> out;
        tint->GetOutput(&out);
        // (0, 0) に描いた部分を dst に拡大縮小したもの。エフェクトの出力は描く先の DPI で数えるので、src をそれに直す。
        const float f = platform::EffectInputScale(dc_, bitmap);
        const D2D1_RECT_F part{src.left * f, src.top * f, src.right * f, src.bottom * f};
        const Affine place = full * Translate({dst.x, dst.y}) * Scaling(dst.w / (sw * f), dst.h / (sh * f));
        dc_->SetTransform(ToD2D(place) * old);
        const D2D1_POINT_2F at{0, 0};
        dc_->DrawImage(out.Get(), &at, &part, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        if (!fresh_) tint->SetInput(0, nullptr);
    }
    dc_->SetTransform(old);
}

void UiRenderer::DrawImage(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint) {
    const UiImage& img = *n.image;
    const Color color = Paint(img.color, paint);  // (色の箱)
    const UiPaint picture{Multiply(img.color, paint.tint), paint.replace, paint.amount};
    const Picture* p = PictureOf(gfx, n.button ? ButtonImage(*n.button, img.image) : img.image, asset);
    if (!p) {
        D2D1_MATRIX_3X2_F old;
        dc_->GetTransform(&old);
        dc_->SetTransform(ToD2D(full) * old);
        if (ID2D1SolidColorBrush* b = Brush(color)) dc_->FillRectangle(ToD2D(n.box), b);
        dc_->SetTransform(old);
        return;
    }
    const D2D1_SIZE_F dip = p->bitmap->GetSize();  // (ビットマップ自身の DIP: ファイルは小さく読まれたかもしれない)
    const float kx = p->width ? dip.width / static_cast<float>(p->width) : 1.f, ky = p->height ? dip.height / static_cast<float>(p->height) : 1.f;
    // 切り出し: 使う絵の部分 (そのピクセル -> ビットマップの DIP)。9 スライス はその内側で数える。
    const UiBox crop = CropRect({static_cast<float>(p->width), static_cast<float>(p->height)}, img.cropOffset, img.cropSize);
    const float cx = crop.x * kx, cy = crop.y * ky, cw = crop.w * kx, ch = crop.h * ky;
    if (cw <= 0 || ch <= 0) return;
    const Vec2 tl = img.sliceTopLeft, br = img.sliceBottomRight;
    if (tl.x <= 0 && tl.y <= 0 && br.x <= 0 && br.y <= 0) {
        DrawPiece(p->bitmap.Get(), D2D1::RectF(cx, cy, cx + cw, cy + ch), n.box, full, picture);
        return;
    }
    // 9 スライス: 縁は大きさを保ち (縁の大きさ)、箱が小さいときは一緒に縮む。
    const float l = std::max(0.f, tl.x), t = std::max(0.f, tl.y), r = std::max(0.f, br.x), b = std::max(0.f, br.y);
    const float s = std::max(img.sliceScale, 0.01f);
    float dl = l * s, dt = t * s, dr = r * s, db = b * s;
    if (dl + dr > n.box.w && dl + dr > 0) {
        const float f = n.box.w / (dl + dr);
        dl *= f, dr *= f;
    }
    if (dt + db > n.box.h && dt + db > 0) {
        const float f = n.box.h / (dt + db);
        dt *= f, db *= f;
    }
    const float sx[4] = {cx, cx + l * kx, cx + cw - r * kx, cx + cw};
    const float sy[4] = {cy, cy + t * ky, cy + ch - b * ky, cy + ch};
    const float dx[4] = {n.box.x, n.box.x + dl, n.box.Right() - dr, n.box.Right()};
    const float dy[4] = {n.box.y, n.box.y + dt, n.box.Bottom() - db, n.box.Bottom()};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            DrawPiece(p->bitmap.Get(), D2D1::RectF(sx[col], sy[row], sx[col + 1], sy[row + 1]),
                      {dx[col], dy[row], dx[col + 1] - dx[col], dy[row + 1] - dy[row]}, full, picture);
        }
    }
}

namespace {

D2D1_MATRIX_3X2_F Whole(const Affine& full, const D2D1_MATRIX_3X2_F& old) { return ToD2D(full) * old; }
// そのものの 1 単位がデバイスの何 DIP か (半径用: 回転は数えない)。
float UnitsToDips(const D2D1_MATRIX_3X2_F& m) { return std::sqrt(std::abs(m._11 * m._22 - m._12 * m._21)); }

}  // namespace

// 文字を輪郭で描く設定 (1 度だけ作る)。作れなければ false: ふつうの描き方のまま。
bool UiRenderer::OutlineText(platform::Gfx& gfx) {
    if (!outlineTried_) {
        outlineTried_ = true;
        Microsoft::WRL::ComPtr<IDWriteRenderingParams> base;
        if (gfx.DWrite() && SUCCEEDED(gfx.DWrite()->CreateRenderingParams(&base))) {
            gfx.DWrite()->CreateCustomRenderingParams(base->GetGamma(), base->GetEnhancedContrast(), 0, DWRITE_PIXEL_GEOMETRY_FLAT, DWRITE_RENDERING_MODE_OUTLINE,
                                                      &outlineText_);
        }
    }
    return outlineText_ != nullptr;
}

void UiRenderer::DrawText(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset) {
    const UiText& t = *n.text;
    const std::string& shown = ShownText(t, book_, language_);  // (文字の表のキーがあれば、今の言語の文)
    if (shown.empty() || n.box.w <= 0 || n.box.h <= 0) return;
    const Font* font = FontOf(gfx, t.fontFile, asset);
    const std::wstring family = font ? font->family : Utf8ToWide(t.font.empty() ? std::string("Yu Gothic UI") : t.font);
    // 遊ぶ人の文字の大きさ (アクセシビリティ。「大きくしない」の文字は掛けない)。部分の大きさにも同じ倍率。
    const float scaled = ScaledTextSize(1.f, TextScale(), t.fixedSize);
    const float size = std::max(t.size, 1.f) * scaled;
    IDWriteTextFormat* fmt = Format(gfx, family, font ? font->collection.Get() : nullptr, size, t.bold, t.italic);
    if (!fmt) return;
    const std::wstring text = Utf8ToWide(shown);
    // 並べ方を決めるものが前のフレームと同じなら、並べた物をそのまま使う (2026-12-03: 毎フレーム作り直し、
    // はみ出したら縮める ではさらに 10 回測り直していた)。色は並べ方に入らない (部分の色は下で毎回付け直す)。
    std::string key;
    auto put = [&key](const auto& v) { key.append(reinterpret_cast<const char*>(&v), sizeof v); };
    put(text.size());
    key.append(reinterpret_cast<const char*>(text.data()), text.size() * sizeof(wchar_t));
    put(family.size());
    key.append(reinterpret_cast<const char*>(family.data()), family.size() * sizeof(wchar_t));
    put(font ? font->collection.Get() : nullptr);
    put(size), put(t.bold), put(t.italic), put(n.box.w), put(n.box.h), put(t.vertical), put(t.wrap), put(t.underline), put(t.strike);
    put(t.letterSpacing), put(t.lineHeight), put(t.shrinkToFit), put(t.alignX), put(t.alignY);
    for (const UiTextRun& run : t.runs) {
        put(run.start), put(run.length), put(run.bold), put(run.italic), put(run.underline), put(run.strike), put(run.setSize), put(run.size), put(run.setColor);
    }
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    if (Microsoft::WRL::ComPtr<IDWriteTextLayout>* found = layouts_.Find(key)) layout = *found;
    if (!layout) {
        if (FAILED(gfx.DWrite()->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), fmt, n.box.w, n.box.h, &layout))) return;
        const DWRITE_TEXT_RANGE all{0, static_cast<UINT32>(text.size())};
        if (t.vertical) {
            // 縦書き: 行は下へ進み、次の行は左へ (先に流れの向き: 2 つは一致していなければならない)。
            layout->SetFlowDirection(DWRITE_FLOW_DIRECTION_RIGHT_TO_LEFT);
            layout->SetReadingDirection(DWRITE_READING_DIRECTION_TOP_TO_BOTTOM);
        }
        layout->SetWordWrapping(t.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        if (t.underline) layout->SetUnderline(TRUE, all);
        if (t.strike) layout->SetStrikethrough(TRUE, all);
        if (t.letterSpacing != 0) {
            Microsoft::WRL::ComPtr<IDWriteTextLayout1> spaced;
            if (SUCCEEDED(layout.As(&spaced))) spaced->SetCharacterSpacing(0, t.letterSpacing, 0, all);
        }
        if (t.lineHeight > 0) layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, t.lineHeight, t.lineHeight * 0.8f);
        // 部分のスタイル (色以外すべて - 色はテキスト自身のもので、縁取りや影のものではない)。
        for (const UiTextRun& run : t.runs) {
            const UiTextRange r = TextRange(text, run.start, run.length);
            if (r.length == 0) continue;
            const DWRITE_TEXT_RANGE range{r.start, r.length};
            if (run.bold != UiRunSwitch::Keep) layout->SetFontWeight(run.bold == UiRunSwitch::On ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL, range);
            if (run.italic != UiRunSwitch::Keep) layout->SetFontStyle(run.italic == UiRunSwitch::On ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, range);
            if (run.underline != UiRunSwitch::Keep) layout->SetUnderline(run.underline == UiRunSwitch::On, range);
            if (run.strike != UiRunSwitch::Keep) layout->SetStrikethrough(run.strike == UiRunSwitch::On, range);
        }
        // サイズ (テキストのと各部分の) をすべて `k` 倍する: はみ出したら縮める が収まる最大のものを探す。
        auto sizes = [&](float k) {
            layout->SetFontSize(size * k, all);
            for (const UiTextRun& run : t.runs) {
                const UiTextRange r = TextRange(text, run.start, run.length);
                if (run.setSize && r.length > 0) layout->SetFontSize(std::max(run.size, 1.f) * scaled * k, {r.start, r.length});
            }
        };
        if (std::any_of(t.runs.begin(), t.runs.end(), [](const UiTextRun& r) { return r.setSize; })) sizes(1);
        // 縮める前の高さを覚える: 次の配置で「文字に合わせて伸ばす」の枠が使う (横書きだけ)。
        if (DWRITE_TEXT_METRICS whole{}; !t.vertical && SUCCEEDED(layout->GetMetrics(&whole))) RememberTextHeight(n.entity, n.box.w, whole.height);
        // 縮める: 「はみ出したら縮める」の文字と、遊ぶ人の倍率で大きくした文字 (元の大きさまで)。
        const float floor = ShrinkFloor(t.shrinkToFit, t.fixedSize ? 1.f : TextScale());
        if (floor < 1) {
            auto fits = [&] {
                DWRITE_TEXT_METRICS m{};
                if (FAILED(layout->GetMetrics(&m))) return true;
                return m.widthIncludingTrailingWhitespace <= n.box.w + 0.5f && m.height <= n.box.h + 0.5f;
            };
            if (!fits()) {
                float lo = floor, hi = 1;
                for (int i = 0; i < 10; ++i) {
                    const float mid = (lo + hi) * 0.5f;
                    sizes(mid);
                    (fits() ? lo : hi) = mid;
                }
                sizes(lo);
            }
        }
        layout->SetTextAlignment(t.alignX == UiAlignX::Left ? DWRITE_TEXT_ALIGNMENT_LEADING
                                 : t.alignX == UiAlignX::Right ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                                               : DWRITE_TEXT_ALIGNMENT_CENTER);
        layout->SetParagraphAlignment(t.alignY == UiAlignY::Top ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR
                                      : t.alignY == UiAlignY::Bottom ? DWRITE_PARAGRAPH_ALIGNMENT_FAR
                                                                     : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        layouts_.Put(std::move(key), layout);
    }
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    const D2D1_MATRIX_3X2_F whole = Whole(full, old);
    dc_->SetTransform(whole);
    // 大きい文字 (画面の 24 px 以上) はピクセルに揃えない: 揃えると、ゆっくり動く・大きさが変わる文字が 1 px ずつ飛んで
    // かくかくする (2026-12-12 測った: 1 コマで 1 px)。短い文は輪郭で描く: 大きさごとの字の形の丸め (ヒンティング) も無くなり、
    // 拡大・縮小もなめらか。縁取りのある文字は何度も重ねて描くので輪郭にしない (重い)。小さい文字は今までどおりくっきり。
    float dpiX = 96, dpiY = 96;
    dc_->GetDpi(&dpiX, &dpiY);
    const bool large = size * UnitsToDips(whole) * dpiY / 96 >= 24;
    const D2D1_DRAW_TEXT_OPTIONS options = large ? D2D1_DRAW_TEXT_OPTIONS_NO_SNAP : D2D1_DRAW_TEXT_OPTIONS_NONE;
    const bool outlines = large && t.outline <= 0 && text.size() <= 40 && OutlineText(gfx);
    if (outlines) dc_->SetTextRenderingParams(outlineText_.Get());
    auto draw = [&](float ox, float oy, Color c) {
        c.a *= n.alpha;  // (入っているものと一緒に薄くする)
        if (c.a <= 0) return;
        // (文字だけずらす: 描く場所だけ - 箱、折り返し、マウスはそのまま)
        const D2D1_POINT_2F at{n.box.x + t.offset.x + ox, n.box.y + t.offset.y + oy};
        if (ID2D1SolidColorBrush* b = Brush(c)) dc_->DrawTextLayout(at, layout.Get(), b, options);
    };
    // 並べた物は前のフレームから使い回すので、前に付けた部分の色 (と文字送りの透明) がまだ付いている。影と縁取りは自分の色で
    // 描くので、先に外す (2026-12-07: 部分の色が影と縁取りにも付いていた)。
    layout->SetDrawingEffect(nullptr, {0, static_cast<UINT32>(text.size())});
    // 文字送り (会話): まだ見せない文字も並べてから透明に描く (折り返しの位置が途中で動かない)。影と縁取りも隠す。
    const UiTextRange hidden = t.visible >= 0 ? TextRange(text, t.visible, 1 << 29) : UiTextRange{};
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> clear;
    auto hide = [&] {
        if (hidden.length == 0) return;
        if (!clear && FAILED(dc_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), &clear))) return;
        layout->SetDrawingEffect(clear.Get(), {hidden.start, hidden.length});
        if (fresh_) keep_.push_back(clear);
    };
    hide();
    if (t.shadow.x != 0 || t.shadow.y != 0) draw(t.shadow.x, t.shadow.y, t.shadowColor);
    if (t.outline > 0) {
        // 縁取り: テキストをそのまわりに描く (8 方向、太いときはその間にさらに 8 方向)。
        const int ways = t.outline > 2 ? 16 : 8;
        for (int i = 0; i < ways; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(ways);
            draw(std::cos(a) * t.outline, std::sin(a) * t.outline, t.outlineColor);
        }
    }
    // 各部分の色、テキスト自身用 (それぞれ自分のブラシ: レイアウトは描くまでそれを持つ)。
    for (const UiTextRun& run : t.runs) {
        const UiTextRange r = TextRange(text, run.start, run.length);
        if (!run.setColor || r.length == 0) continue;
        Color c = run.color;
        c.a *= n.alpha;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
        if (FAILED(dc_->CreateSolidColorBrush(ToD2D(c), &brush))) continue;
        layout->SetDrawingEffect(brush.Get(), {r.start, r.length});
        if (fresh_) keep_.push_back(brush);
    }
    hide();  // (部分の色より後: 見せない文字は透明のまま)
    draw(0, 0, Rainbowed(t.color, RainbowFor(n, &UiRainbow::text)));
    if (outlines) dc_->SetTextRenderingParams(nullptr);
    dc_->SetTransform(old);
}

void UiRenderer::DrawOutline(const UiNode& n, const Affine& full, const UiStroke& stroke) {
    if (stroke.width <= 0 || stroke.color.a <= 0) return;
    // 箱のまわり、外側に (線の真ん中が幅の半分だけ外へ)。
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(ToD2D(full) * old);
    const float h = stroke.width / 2;
    if (ID2D1SolidColorBrush* b = Brush(stroke.color)) {
        dc_->DrawRectangle(D2D1::RectF(n.box.x - h, n.box.y - h, n.box.Right() + h, n.box.Bottom() + h), b, stroke.width);
    }
    dc_->SetTransform(old);
}

void UiRenderer::DrawFocus(const UiNode& n, const Affine& full) {
    // キー / パッドで選んだボタン: そのまわりの枠で、外が明るく内が暗い。どんな色のボタンの上でも、
    // 後ろがどんな色でも見えるように (枠の色はボタンのものではない)。
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(ToD2D(full) * old);
    auto ring = [&](float out, float width, Color c) {
        const D2D1_ROUNDED_RECT rr{D2D1::RectF(n.box.x - out, n.box.y - out, n.box.Right() + out, n.box.Bottom() + out), 6 + out, 6 + out};
        if (ID2D1SolidColorBrush* b = Brush(c)) dc_->DrawRoundedRectangle(rr, b, width);
    };
    ring(7, 5, Color{1, 1, 1, 0.95f * n.alpha});
    ring(3.5f, 2, Color{0.05f, 0.05f, 0.1f, 0.85f * n.alpha});
    dc_->SetTransform(old);
}

// --- UI-5: 背景・枠・立体・影・光・ぼかし ---------------------------------------------------------------

namespace {

// 描くときの変換 (ノードのもの、次にデバイスコンテキスト自身のもの)。
D2D1_VECTOR_4F Vector(Color c) { return {c.r, c.g, c.b, std::clamp(c.a, 0.f, 1.f)}; }

}  // namespace

void UiRenderer::Filters::Let() {
    if (shadow) shadow->SetInput(0, nullptr);
    if (glow) glow->SetInput(0, nullptr);
    if (blur) blur->SetInput(0, nullptr);
}

Microsoft::WRL::ComPtr<ID2D1Image> UiRenderer::Filtered(ID2D1DeviceContext* dc, Microsoft::WRL::ComPtr<ID2D1Effect>& slot, ID2D1Image* source, float deviation,
                                                        const Color* color) {
    // `color`: その色のぼやけたシルエット (影・発光)。null: 絵そのものをぼかす。
    Microsoft::WRL::ComPtr<ID2D1Image> out;
    if (!slot && FAILED(dc->CreateEffect(color ? CLSID_D2D1Shadow : CLSID_D2D1GaussianBlur, &slot))) return out;
    slot->SetInput(0, source);
    if (color) {
        slot->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION, deviation);
        slot->SetValue(D2D1_SHADOW_PROP_COLOR, Vector(*color));
    } else {
        slot->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, deviation);
    }
    slot->GetOutput(&out);
    return out;
}

void UiRenderer::FillShape(const UiNode& n, const Affine& full, Color color) {
    if (color.a <= 0) return;
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(Whole(full, old));
    const float r = n.style ? Rounding(*n.style, n.box) : 0.f;
    if (ID2D1SolidColorBrush* b = Brush(color)) dc_->FillRoundedRectangle(D2D1::RoundedRect(ToD2D(n.box), r, r), b);
    dc_->SetTransform(old);
}

void UiRenderer::DrawBorder(const UiNode& n, const Affine& full, const UiStroke& stroke) {
    if (stroke.width <= 0 || stroke.color.a <= 0) return;
    // 箱の内側 (線の真ん中が幅の半分だけ内へ)、角は 背景 のもの。
    const float w = std::min({stroke.width, n.box.w * 0.5f, n.box.h * 0.5f}), h = w * 0.5f;
    if (w <= 0) return;
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(Whole(full, old));
    const float r = std::max(0.f, (n.style ? Rounding(*n.style, n.box) : 0.f) - h);
    if (ID2D1SolidColorBrush* b = Brush(stroke.color)) {
        dc_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(n.box.x + h, n.box.y + h, n.box.Right() - h, n.box.Bottom() - h), r, r), b, w);
    }
    dc_->SetTransform(old);
}

void UiRenderer::DrawBevel(const UiNode& n, const Affine& full, bool inset) {
    const UiBevel& bv = n.style->bevel;
    const float w = std::min({bv.width, n.box.w * 0.5f, n.box.h * 0.5f}), h = w * 0.5f;
    if (w <= 0) return;
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    dc_->GetFactory(&factory);
    if (!factory) return;
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(Whole(full, old));
    const float r = std::max(0.f, Rounding(*n.style, n.box) - h);
    const D2D1_ROUNDED_RECT ring = D2D1::RoundedRect(D2D1::RectF(n.box.x + h, n.box.y + h, n.box.Right() - h, n.box.Bottom() - h), r, r);
    // 縁のリング: 左上の半分が明るく、右下の半分が影 (押し込まれたときは逆)。右上の角から左下の角への
    // 線で分ける。
    const UiBox& b = n.box;
    auto half = [&](bool topLeft, Color color) {
        if (color.a <= 0) return;
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> tri;
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(factory->CreatePathGeometry(&tri)) || FAILED(tri->Open(&sink))) return;
        const D2D1_POINT_2F corner = topLeft ? D2D1::Point2F(b.x - w, b.y - w) : D2D1::Point2F(b.Right() + w, b.Bottom() + w);
        sink->BeginFigure(D2D1::Point2F(b.Right() + w, b.y - w), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(corner);
        sink->AddLine(D2D1::Point2F(b.x - w, b.Bottom() + w));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (FAILED(sink->Close())) return;
        dc_->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), tri.Get()), nullptr);
        if (ID2D1SolidColorBrush* br = Brush(color)) dc_->DrawRoundedRectangle(ring, br, w);
        dc_->PopLayer();
        if (fresh_) keep_.push_back(tri);
    };
    Color lit = bv.highlight, dark = bv.shade;
    if (inset) std::swap(lit, dark);
    lit.a *= n.alpha;
    dark.a *= n.alpha;
    half(true, lit);
    half(false, dark);
    dc_->SetTransform(old);
}

void UiRenderer::DrawBody(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint) {
    if (n.style && n.style->background.enabled) FillShape(n, full, Paint(Rainbowed(n.style->background.color, RainbowFor(n, &UiRainbow::background)), paint));
    if (n.image) DrawImage(n, full, gfx, asset, paint);
    if (n.video) DrawVideo(n, full, gfx, asset, paint);
    if (n.bar) {
        D2D1_MATRIX_3X2_F old;
        dc_->GetTransform(&old);
        dc_->SetTransform(Whole(full, old));
        if (ID2D1SolidColorBrush* b = Brush(Paint(n.bar->back, paint))) dc_->FillRectangle(ToD2D(n.box), b);
        if (ID2D1SolidColorBrush* b = Brush(Paint(n.bar->fill, paint))) dc_->FillRectangle(ToD2D(BarFill(*n.bar, n.box)), b);
        dc_->SetTransform(old);
    }
    if (n.slider) DrawSlider(n, full, paint);
    if (n.toggle) DrawToggle(n, full, paint);
    if (n.keyboard) {
        DrawKeyboard(n, full, gfx, asset);  // (同じエンティティの文字は、キーのフォントとして使う)
    } else if (n.input) {
        DrawInput(n, full, gfx, asset);  // (同じエンティティの文字は、その見た目として使う)
    } else if (n.text) {
        DrawText(n, full, gfx, asset);
    }
}

// --- 入力の部品 ---------------------------------------------------------------------------------

void UiRenderer::DrawSlider(const UiNode& n, const Affine& full, const UiPaint& paint) {
    const UiSlider& s = *n.slider;
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(ToD2D(full) * old);
    auto bar = [&](const UiBox& b, Color c) {
        if (b.w <= 0 || b.h <= 0) return;
        const float r = std::min(b.w, b.h) * 0.5f;
        if (ID2D1SolidColorBrush* br = Brush(Paint(c, paint))) dc_->FillRoundedRectangle(D2D1::RoundedRect(ToD2D(b), r, r), br);
    };
    bar(SliderTrack(s, n.box), s.back);
    bar(SliderFill(s, n.box), s.fill);
    const UiBox h = SliderHandle(s, n.box);
    if (h.w > 0) {
        if (ID2D1SolidColorBrush* br = Brush(Paint(s.handle, paint))) {
            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(h.x + h.w * 0.5f, h.y + h.h * 0.5f), h.w * 0.5f, h.h * 0.5f), br);
        }
    }
    dc_->SetTransform(old);
}

void UiRenderer::DrawToggle(const UiNode& n, const Affine& full, const UiPaint& paint) {
    const UiToggle& t = *n.toggle;
    const UiBox m = ToggleMark(t, n.box);
    if (m.w <= 0 || m.h <= 0) return;
    const float on = ToggleShown(t);
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(ToD2D(full) * old);
    const Color body = Paint(Mix(t.back, t.onColor, on), paint);
    if (t.look == UiToggleLook::Switch) {
        // 溝 (地の色からオンの色へ) と、左 (オフ) から右 (オン) へ動く丸いつまみ。
        const float r = m.h * 0.5f;
        if (ID2D1SolidColorBrush* br = Brush(body)) dc_->FillRoundedRectangle(D2D1::RoundedRect(ToD2D(m), r, r), br);
        const float knob = m.h * 0.38f;
        const float cx = m.x + r + (m.w - 2 * r) * on;
        if (ID2D1SolidColorBrush* br = Brush(Paint(t.mark, paint))) dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, m.y + r), knob, knob), br);
    } else {
        // 角の丸い箱と、オンのときのチェックの印 (薄くなって出る)。
        const float r = m.h * 0.2f;
        if (ID2D1SolidColorBrush* br = Brush(body)) dc_->FillRoundedRectangle(D2D1::RoundedRect(ToD2D(m), r, r), br);
        Color c = Paint(t.mark, paint);
        c.a *= on;
        if (c.a > 0.001f) {
            if (ID2D1SolidColorBrush* br = Brush(c)) {
                const float w = std::max(1.f, m.h * 0.12f);
                const D2D1_POINT_2F a{m.x + m.w * 0.24f, m.y + m.h * 0.52f}, b{m.x + m.w * 0.43f, m.y + m.h * 0.71f}, e{m.x + m.w * 0.77f, m.y + m.h * 0.3f};
                dc_->DrawLine(a, b, br, w);
                dc_->DrawLine(b, e, br, w);
            }
        }
    }
    dc_->SetTransform(old);
}

namespace {

// DirectWrite が並べた文字を、位置と行の UiTextLines に写す (UI サービスのクリック・↑ ↓、描くカーソル)。
// `width`: 並べた幅 (改行の後の空の行の横の所: 揃えのとおり)。
UiTextLines LinesOf(IDWriteTextLayout* layout, const std::wstring& shown, float width, UiAlignX alignX, bool multiline) {
    UiTextLines out;
    out.shown = shown;
    UINT32 count = 0;
    layout->GetLineMetrics(nullptr, 0, &count);
    std::vector<DWRITE_LINE_METRICS> lm(count);
    if (count == 0 || FAILED(layout->GetLineMetrics(lm.data(), count, &count))) lm.clear();
    const auto xAt = [&](uint32_t pos, bool trailing) {
        FLOAT x = 0, y = 0;
        DWRITE_HIT_TEST_METRICS hm{};
        layout->HitTestTextPosition(pos, trailing ? TRUE : FALSE, &x, &y, &hm);
        return static_cast<float>(x);
    };
    uint32_t pos = 0;
    float top = 0;
    for (const DWRITE_LINE_METRICS& m : lm) {
        UiTextLine line;
        line.start = pos;
        line.end = pos + m.length - std::min(m.length, m.newlineLength);
        line.top = top;
        line.height = m.height;
        for (uint32_t p = line.start; p <= line.end; ++p) {
            // (行の終わり: 最後の文字の後ろの縁。折り返しの所では次の行の始まりにならないように)
            line.xs.push_back(p == line.end && p > line.start ? xAt(p - 1, true) : xAt(p, false));
        }
        out.lines.push_back(std::move(line));
        top += m.height;
        pos += m.length;
    }
    // 改行で終わる文字: その後の空の行 (DirectWrite が行を作らないとき)。
    if (out.lines.empty() || (!shown.empty() && shown.back() == L'\n' && out.lines.back().end < shown.size())) {
        UiTextLine line;
        line.start = line.end = static_cast<uint32_t>(shown.size());
        line.top = top;
        line.height = out.lines.empty() ? 0 : out.lines.back().height;
        const float x = !multiline || alignX == UiAlignX::Left ? 0.f : alignX == UiAlignX::Center ? width * 0.5f : width;
        line.xs.push_back(x);
        top += line.height;
        out.lines.push_back(std::move(line));
    }
    DWRITE_TEXT_METRICS tm{};
    layout->GetMetrics(&tm);
    out.size = {tm.widthIncludingTrailingWhitespace, std::max(top, tm.height)};
    return out;
}

}  // namespace

void UiRenderer::DrawInput(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset) {
    const UiInputField& f = *n.input;
    const UiText style = n.text ? *n.text : UiText{};
    const UiInputView v = InputView(f, &ShownPlaceholder(f, book_, language_));
    const bool multi = InputMultiline(f);
    const UiBox inner = InputInner(f, n.box);
    if (inner.w <= 0 || inner.h <= 0) return;
    const Font* font = FontOf(gfx, style.fontFile, asset);
    const std::wstring family = font ? font->family : Utf8ToWide(style.font.empty() ? std::string("Yu Gothic UI") : style.font);
    IDWriteTextFormat* fmt = Format(gfx, family, font ? font->collection.Get() : nullptr, std::max(style.size, 1.f), style.bold, style.italic);
    if (!fmt) return;
    // 1 行: 折り返さず、揃えは InputPlace が決める。複数行: 枠の幅で折り返し、横の揃えは DirectWrite。
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    if (FAILED(gfx.DWrite()->CreateTextLayout(v.shown.c_str(), static_cast<UINT32>(v.shown.size()), fmt, multi ? inner.w : 100000.f, 100000.f, &layout))) return;
    layout->SetWordWrapping(multi ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    layout->SetTextAlignment(!multi || style.alignX == UiAlignX::Left ? DWRITE_TEXT_ALIGNMENT_LEADING
                             : style.alignX == UiAlignX::Center     ? DWRITE_TEXT_ALIGNMENT_CENTER
                                                                    : DWRITE_TEXT_ALIGNMENT_TRAILING);
    layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    if (v.compLength > 0) layout->SetUnderline(TRUE, {v.compStart, v.compLength});  // (IME の変換中)
    const UiTextLines lines = LinesOf(layout.Get(), v.shown, inner.w, style.alignX, multi);
    // 動かした分: 打っている間はカーソルが見えるように (UI サービスも同じ式で覚える。これは描くだけ)。
    const Vec2 scroll = f.typing && f.followCaret && !v.placeholder ? FollowCaret(f, inner, lines, v.caret, f.scroll) : f.scroll;
    const UiInputPlace place = InputPlace(f, style.alignX, style.alignY, n.box, lines, scroll);
    if (playing_ && n.entity) PutDrawnLines(n.entity, lines);  // (次のフレームのクリック・↑ ↓)
    const D2D1_POINT_2F at{place.origin.x, place.origin.y};
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(ToD2D(full) * old);
    dc_->PushAxisAlignedClip(ToD2D(inner), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    auto ranges = [&](uint32_t start, uint32_t length) {
        std::vector<DWRITE_HIT_TEST_METRICS> out;
        UINT32 count = 0;
        layout->HitTestTextRange(start, length, at.x, at.y, nullptr, 0, &count);
        if (count == 0) return out;
        out.resize(count);
        if (FAILED(layout->HitTestTextRange(start, length, at.x, at.y, out.data(), count, &count))) out.clear();
        out.resize(std::min<size_t>(out.size(), count));
        return out;
    };
    auto faded = [&](Color c) {
        c.a *= n.alpha;
        return c;
    };
    if (f.typing && v.selEnd > v.selStart) {
        if (ID2D1SolidColorBrush* b = Brush(faded(f.selectionColor))) {
            for (const auto& r : ranges(v.selStart, v.selEnd - v.selStart)) dc_->FillRectangle(D2D1::RectF(r.left, r.top, r.left + r.width, r.top + r.height), b);
        }
    }
    if (ID2D1SolidColorBrush* b = Brush(faded(v.placeholder ? f.placeholderColor : style.color))) dc_->DrawTextLayout(at, layout.Get(), b, D2D1_DRAW_TEXT_OPTIONS_NONE);
    // カーソル: 打っている間、0.5 秒ごとに点滅する。
    if (f.typing && std::fmod(time_, 1.0) < 0.5) {
        const UiBox c = CaretBox(lines, v.placeholder ? 0 : v.caret);
        const float cx = at.x + c.x;
        const float top = at.y + c.y, h = c.h > 0 ? c.h : std::max(style.size, 1.f);
        if (ID2D1SolidColorBrush* b = Brush(faded(f.caretColor))) dc_->DrawLine({cx, top}, {cx, top + h}, b, std::max(1.5f, style.size * 0.05f));
    }
    dc_->PopAxisAlignedClip();
    dc_->SetTransform(old);
}

void UiRenderer::DrawKeyboard(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset) {
    const UiScreenKeyboard& k = *n.keyboard;
    const UiKeyboardLayout l = KeyboardLayoutNow(k);
    const UiKeyboardBoxes b = KeyboardBoxes(k, l, n.box);
    const UiText style = n.text ? *n.text : UiText{};
    const Font* font = FontOf(gfx, style.fontFile, asset);
    const std::wstring family = font ? font->family : Utf8ToWide(style.font.empty() ? std::string("Yu Gothic UI") : style.font);
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(ToD2D(full) * old);
    auto faded = [&](Color c) {
        c.a *= n.alpha;
        return c;
    };
    const float round = std::max(2.f, std::min(k.gap, b.cell * 0.2f));
    auto fill = [&](const UiBox& box, Color c) {
        if (box.w <= 0 || box.h <= 0) return;
        if (ID2D1SolidColorBrush* br = Brush(faded(c))) dc_->FillRoundedRectangle(D2D1::RoundedRect(ToD2D(box), round, round), br);
    };
    // 字: 箱の真ん中に (長い名前は箱に入る大きさまで小さく)。
    auto label = [&](const std::wstring& text, const UiBox& box, float size) {
        if (text.empty() || box.w <= 0 || box.h <= 0) return;
        size = std::max(1.f, std::min(size, box.w * 0.9f / std::max<float>(1.f, static_cast<float>(CountChars(text)))));
        IDWriteTextFormat* fmt = Format(gfx, family, font ? font->collection.Get() : nullptr, size, style.bold, style.italic);
        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
        if (!fmt || FAILED(gfx.DWrite()->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), fmt, box.w, box.h, &layout))) return;
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (ID2D1SolidColorBrush* br = Brush(faded(k.labelColor))) dc_->DrawTextLayout({box.x, box.y}, layout.Get(), br, D2D1_DRAW_TEXT_OPTIONS_NONE);
    };
    fill(n.box, k.backColor);
    // 上の列: 読みの候補 (選んでいる物は選んだキーの色)。
    for (const UiCandidateBox& c : CandidateBoxes(k.candidates, b.strip, k.candidate)) {
        fill(c.box, k.row < 0 && c.index == k.candidate ? k.focusColor : k.specialColor);
        label(k.candidates[static_cast<size_t>(c.index)], c.box, b.strip.h * 0.6f);
    }
    const int focused = k.row >= 0 ? KeyAt(l, k.row, k.col) : -1;
    for (size_t i = 0; i < l.keys.size() && i < b.keys.size(); ++i) {
        const UiKey& key = l.keys[i];
        const bool special = key.kind != UiKeyKind::Char && key.kind != UiKeyKind::Dakuten && key.kind != UiKeyKind::Handakuten && key.kind != UiKeyKind::Small;
        const bool here = key.kind == UiKeyKind::Page && key.page == CurrentPage(k);  // (今のページ: 少し明るく)
        Color c = static_cast<int>(i) == focused ? k.focusColor : special ? k.specialColor : k.keyColor;
        if (here && static_cast<int>(i) != focused) c = k.keyColor;
        fill(b.keys[i], c);
        label(key.text, b.keys[i], b.cell * 0.5f);
    }
    dc_->SetTransform(old);
}

void UiRenderer::DrawScrollBars(const UiNode& n, const Affine& full) {
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(ToD2D(full) * old);
    for (const bool vertical : {true, false}) {
        const UiScrollBar bar = ScrollBar(*n.scroll, n.box, n.content, n.scroll->offset, vertical);
        if (!bar.shown) continue;
        const float r = std::min(bar.track.w, bar.track.h) * 0.5f;
        Color back = n.scroll->barBack, thumb = n.scroll->barThumb;
        back.a *= n.alpha;
        thumb.a *= n.alpha;
        if (ID2D1SolidColorBrush* b = Brush(back)) dc_->FillRoundedRectangle(D2D1::RoundedRect(ToD2D(bar.track), r, r), b);
        if (ID2D1SolidColorBrush* b = Brush(thumb)) dc_->FillRoundedRectangle(D2D1::RoundedRect(ToD2D(bar.thumb), r, r), b);
    }
    dc_->SetTransform(old);
}

int UiRenderer::PushClips(const UiTree& tree, int clip, const Affine& toDc) {
    // 外側の枠から順に。
    std::vector<int> chain;
    for (int c = clip; c >= 0 && c < static_cast<int>(tree.nodes.size()) && chain.size() <= tree.nodes.size(); c = tree.nodes[static_cast<size_t>(c)].clip) chain.push_back(c);
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const UiNode& s = tree.nodes[static_cast<size_t>(*it)];
        dc_->SetTransform(ToD2D(toDc * s.self) * old);
        dc_->PushAxisAlignedClip(ToD2D(s.box), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    }
    dc_->SetTransform(old);
    return static_cast<int>(chain.size());
}

void UiRenderer::PopClips(int count) {
    for (int i = 0; i < count; ++i) dc_->PopAxisAlignedClip();
}

namespace {

// 影・発光・ぼかしの値 (その場で描くときと取っておくときで同じ)。
float Deviation(float radius, float k) { return std::max(radius, 0.f) * k * 0.5f; }
// 影のずれ: 一緒に回り、拡大縮小する。
D2D1_POINT_2F ShadowAt(const UiShadow& s, const D2D1_MATRIX_3X2_F& m) {
    return {s.offset.x * m._11 + s.offset.y * m._21, s.offset.x * m._12 + s.offset.y * m._22};
}
bool Blurs(const UiStyle& st) { return st.blur.enabled && st.blur.radius > 0; }

constexpr size_t kMostEffectBytes = size_t{128} << 20;  // 取っておく絵の全部の上限
constexpr double kEffectKeep = 2;                        // 描かれなくなってから捨てるまで (秒)

}  // namespace

Microsoft::WRL::ComPtr<ID2D1CommandList> UiRenderer::RecordBody(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint) {
    Microsoft::WRL::ComPtr<ID2D1Image> target;
    dc_->GetTarget(&target);
    Microsoft::WRL::ComPtr<ID2D1CommandList> list;
    if (!target || FAILED(dc_->CreateCommandList(&list))) return nullptr;
    dc_->SetTarget(list.Get());
    fresh_ = true;
    DrawBody(n, full, gfx, asset, paint);
    fresh_ = false;
    dc_->SetTarget(target.Get());
    if (FAILED(list->Close())) list.Reset();
    return list;
}

bool UiRenderer::LookOf(const UiNode& n, const D2D1_MATRIX_3X2_F& m, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint, EffectLook& out) {
    // 毎コマ変わる物 (動画・虹色・入力欄・画面のキーボード) は取っておかない。
    if (n.video || n.input || n.keyboard || n.style->rainbow.enabled) return false;
    Microsoft::WRL::ComPtr<ID2D1Image> target;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
    dc_->GetTarget(&target);
    if (!target || FAILED(target.As(&bitmap))) return false;
    if (n.image) {
        const AssetRef& ref = n.button ? ButtonImage(*n.button, n.image->image) : n.image->image;
        const Picture* p = PictureOf(gfx, ref, asset);
        const auto it = pictures_.find(ref.guid);
        if (it != pictures_.end() && it->second.live) return false;  // (カメラが映す絵)
        out.picture = p ? p->bitmap.Get() : nullptr;
        out.image = *n.image;
    }
    out.style = *n.style;
    if (n.text) {
        out.text = *n.text;
        out.shown = ShownText(*n.text, book_, language_);
        out.visible = n.text->visible;
        out.textScale = TextScale();
    }
    if (n.bar) out.bar = *n.bar;
    if (n.toggle) {
        out.toggle = *n.toggle;
        out.toggleOn = ToggleShown(*n.toggle);
    }
    if (n.slider) out.slider = *n.slider;
    out.box = n.box;
    out.paint = paint;
    const UiImage* img = n.image;
    const bool sliced = img && (img->sliceTopLeft.x > 0 || img->sliceTopLeft.y > 0 || img->sliceBottomRight.x > 0 || img->sliceBottomRight.y > 0);
    out.fades = img && !sliced && !n.text && !n.bar && !n.toggle && !n.slider && !n.style->background.enabled;
    out.alpha = out.fades ? 1.f : n.alpha;
    out.matrix = m;
    dc_->GetDpi(&out.dpiX, &out.dpiY);
    out.target = bitmap->GetPixelSize();
    out.format = bitmap->GetPixelFormat().format;
    return true;
}

bool UiRenderer::Bake(EffectCache& e, const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint) {
    if (!bakeDc_ && (!gfx.D2D() || FAILED(gfx.D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &bakeDc_)))) return false;
    RM_PROFILE("ゲーム UI: 影・発光・ぼかしを取っておく", profile::Category::Draw);
    const EffectLook& look = e.look;
    UiNode node = n;
    node.alpha = look.alpha;
    UiPaint body = paint;
    body.tint.a *= look.alpha;
    const Microsoft::WRL::ComPtr<ID2D1CommandList> list = RecordBody(node, full, gfx, asset, body);
    if (!list) return false;
    size_t others = 0;
    for (const auto& [id, c] : effects_) others += c->bytes;
    bakeDc_->SetDpi(look.dpiX, look.dpiY);
    const float sx = look.dpiX / 96, sy = look.dpiY / 96;
    size_t bytes = 0;
    // エフェクトの絵の、画面に出る所だけを、画面のピクセルに揃えたビットマップに。
    const auto keep = [&](ID2D1Image* image, D2D1_POINT_2F at, EffectCache::Layer& out) {
        out = {};
        if (!image) return false;
        bakeDc_->SetTransform(D2D1::Matrix3x2F::Identity());
        D2D1_RECT_F r{};
        if (FAILED(bakeDc_->GetImageWorldBounds(image, &r))) return false;
        const float l = std::max(std::floor((r.left + at.x) * sx) - 1, 0.f), top = std::max(std::floor((r.top + at.y) * sy) - 1, 0.f);
        const float right = std::min(std::ceil((r.right + at.x) * sx) + 1, static_cast<float>(look.target.width));
        const float bottom = std::min(std::ceil((r.bottom + at.y) * sy) + 1, static_cast<float>(look.target.height));
        if (!(right > l) || !(bottom > top)) return true;  // (画面の外)
        const D2D1_SIZE_U size{static_cast<UINT32>(right - l), static_cast<UINT32>(bottom - top)};
        bytes += size_t{size.width} * size.height * 4;
        if (others + bytes > kMostEffectBytes) return false;
        const D2D1_BITMAP_PROPERTIES1 props =
            D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(look.format, D2D1_ALPHA_MODE_PREMULTIPLIED), look.dpiX, look.dpiY);
        if (FAILED(bakeDc_->CreateBitmap(size, nullptr, 0, props, &out.bitmap))) return false;
        bakeDc_->SetTarget(out.bitmap.Get());
        bakeDc_->BeginDraw();
        bakeDc_->Clear(D2D1::ColorF(0, 0, 0, 0));
        bakeDc_->SetTransform(D2D1::Matrix3x2F::Translation(-l / sx, -top / sy));
        bakeDc_->DrawImage(image, &at);
        const HRESULT hr = bakeDc_->EndDraw();
        bakeDc_->SetTarget(nullptr);
        out.at = D2D1::RectF(l / sx, top / sy, right / sx, bottom / sy);
        return SUCCEEDED(hr);
    };
    const UiStyle& st = look.style;
    const float k = UnitsToDips(look.matrix);
    bool ok = true;
    if (st.shadow.enabled) {
        Color c = st.shadow.color;
        c.a *= look.alpha;
        ok = keep(Filtered(bakeDc_.Get(), bakeFilters_.shadow, list.Get(), Deviation(st.shadow.blur, k), &c).Get(), ShadowAt(st.shadow, look.matrix), e.shadow);
    }
    if (ok && st.glow.enabled) {
        Color c = st.glow.color;
        c.a *= look.alpha;
        ok = keep(Filtered(bakeDc_.Get(), bakeFilters_.glow, list.Get(), Deviation(st.glow.radius, k), &c).Get(), {0, 0}, e.glow);
    }
    if (ok && Blurs(st)) ok = keep(Filtered(bakeDc_.Get(), bakeFilters_.blur, list.Get(), Deviation(st.blur.radius, k), nullptr).Get(), {0, 0}, e.blur);
    bakeFilters_.Let();
    keep_.clear();
    if (!ok) {
        e.shadow = e.glow = e.blur = {};
        return false;
    }
    e.bytes = bytes;
    return true;
}

void UiRenderer::DrawBaked(const EffectCache& e, const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint) {
    const auto put = [&](const EffectCache::Layer& layer, float opacity) {
        if (layer.bitmap && opacity > 0) dc_->DrawBitmap(layer.bitmap.Get(), layer.at, opacity, D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    };
    // (fades: 形が薄くなる分と、影・発光の色が薄くなる分 = 2 回。DrawWithEffects と同じ)
    const float body = e.look.fades ? n.alpha : 1.f, cast = body * body;
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->SetTransform(D2D1::Matrix3x2F::Identity());
    put(e.shadow, cast);
    if (e.glow.bitmap) {
        dc_->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);
        put(e.glow, cast);
        dc_->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
    }
    if (Blurs(e.look.style)) put(e.blur, body);
    dc_->SetTransform(old);
    if (!Blurs(e.look.style)) DrawBody(n, full, gfx, asset, paint);
}

void UiRenderer::DrawWithEffects(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& base) {
    const UiStyle& st = *n.style;
    UiPaint paint = base;
    paint.tint.a *= n.alpha;
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    const D2D1_MATRIX_3X2_F m = Whole(full, old);
    // 前のコマと同じ見た目なら取っておいた絵で (2 コマ目に取っておく: 動いている物は毎コマ作り直さない)。
    if (EffectLook look; LookOf(n, m, gfx, asset, base, look)) {
        std::unique_ptr<EffectCache>& slot = effects_[static_cast<uint64_t>(static_cast<uint32_t>(n.entity)) * 2 + (ghost_ ? 1 : 0)];
        if (slot && EffectCache::Same(slot->look, look)) {
            slot->used = time_;
            if (!slot->baked && !slot->failed) {
                slot->baked = Bake(*slot, n, full, gfx, asset, base);
                slot->failed = !slot->baked;
                if (slot->baked) ++effectStats_.baked;
            }
            if (slot->baked) {
                ++effectStats_.reused;
                DrawBaked(*slot, n, full, gfx, asset, paint);
                return;
            }
        } else {
            slot = std::make_unique<EffectCache>();
            slot->look = std::move(look);
            slot->used = time_;
        }
    }
    ++effectStats_.filtered;
    // その形を 1 度だけ記録する: 影 と 光 はそれから作り、ぼかし はそれをぼかす。
    const Microsoft::WRL::ComPtr<ID2D1CommandList> list = RecordBody(n, full, gfx, asset, paint);
    if (!list) {
        keep_.clear();
        DrawBody(n, full, gfx, asset, paint);
        return;
    }
    const float k = UnitsToDips(m);
    dc_->SetTransform(D2D1::Matrix3x2F::Identity());  // (リストが描いた場所を持っている)
    if (st.shadow.enabled) {
        Color c = st.shadow.color;
        c.a *= n.alpha;
        if (c.a > 0) {
            const D2D1_POINT_2F at = ShadowAt(st.shadow, m);
            if (const auto out = Filtered(dc_, filters_.shadow, list.Get(), Deviation(st.shadow.blur, k), &c)) dc_->DrawImage(out.Get(), &at);
        }
    }
    if (st.glow.enabled) {
        Color c = Rainbowed(st.glow.color, RainbowFor(n, &UiRainbow::glow));
        c.a *= n.alpha;
        if (c.a > 0) {
            // その色のぼやけたシルエットで、その光を下にあるものへ加える - 本体の下に: その周りで光るように
            // (上に重ねると本体そのものが白くなる: 2026-11-17 画面で確認)。
            if (const auto out = Filtered(dc_, filters_.glow, list.Get(), Deviation(st.glow.radius, k), &c)) {
                dc_->DrawImage(out.Get(), nullptr, nullptr, D2D1_INTERPOLATION_MODE_LINEAR, D2D1_COMPOSITE_MODE_PLUS);
            }
        }
    }
    const Microsoft::WRL::ComPtr<ID2D1Image> blurred = Blurs(st) ? Filtered(dc_, filters_.blur, list.Get(), Deviation(st.blur.radius, k), nullptr) : nullptr;
    dc_->DrawImage(blurred ? blurred.Get() : list.Get());
    filters_.Let();
    dc_->SetTransform(old);
    keep_.clear();
}

std::optional<Color> UiRenderer::RainbowFor(const UiNode& n, bool UiRainbow::* part) const {
    if (!n.style || !n.style->rainbow.enabled || !(n.style->rainbow.*part)) return std::nullopt;
    return RainbowColor(n.style->rainbow, time_);
}

Color UiRenderer::Rainbowed(Color c, const std::optional<Color>& rainbow) { return rainbow ? Color{rainbow->r, rainbow->g, rainbow->b, c.a} : c; }

void UiRenderer::DrawVideo(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint) {
    const UiVideo& v = *n.video;
    if (v.video.Empty()) return;
    Video& slot = videos_[std::to_string(n.entity) + "/" + v.video.guid];
    slot.seen = true;
    if (!slot.player && !slot.failed) {
        std::string why;
        const auto bytes = asset ? asset(v.video) : std::nullopt;
        slot.player = bytes ? VideoPlayer::Open(gfx, *bytes, &why) : nullptr;
        if (!slot.player) {
            slot.failed = true;
            log::Warn("ゲーム UI: 動画 ({}) を流せません: {}", v.video.guid, bytes ? why : std::string("ファイルが見つかりません"));
        }
    }
    if (!slot.player) return;
    if (slot.player->Failed()) {
        if (!slot.failed) log::Warn("ゲーム UI: 動画 ({}) を流せません (この PC で読めない形式か、壊れています)", v.video.guid);
        slot.failed = true;
        slot.player.reset();
        return;
    }
    // ゲームの Play 中だけ再生する (エディター: 最初の絵、音なし)。
    slot.player->Set(playing_ && v.playOnStart, v.loop, std::clamp(v.speed, 0.1f, 8.f), playing_ ? v.volume * std::clamp(v.gain, 0.f, 2.f) : 0.f, v.start, v.end);
    ID2D1Bitmap1* frame = slot.player->Frame(dc_);
    if (!frame) return;
    const D2D1_SIZE_F size = frame->GetSize();
    UiPaint p = paint;
    p.tint = Multiply(v.color, paint.tint);
    DrawPiece(frame, D2D1::RectF(0, 0, size.width, size.height), n.box, full, p);
    if (fresh_) keep_.push_back(Microsoft::WRL::ComPtr<IUnknown>(frame));
}

void UiRenderer::SetPlaying(bool playing) { playing_ = playing; }

void UiRenderer::ResetVideos() { videos_.clear(); }

bool UiRenderer::Animates(const UiTree& tree) {
    for (const UiNode& n : tree.nodes) {
        if (n.video || (n.style && n.style->rainbow.enabled) || (n.input && n.input->typing)) return true;  // (カーソルの点滅)
    }
    return false;
}

void UiRenderer::Draw(ID2D1DeviceContext* dc, platform::Gfx& gfx, const UiTree& tree, const Affine& toDc, const AssetReader& asset) {
    if (!dc) return;
    SameDevice(gfx);
    Begin(dc);
    layouts_.NextFrame();
    time_ = platform::NowSeconds();  // (虹色 は時計に合わせて回る)
    for (auto& [key, v] : videos_) v.seen = false;
    effectStats_ = {};
    std::erase_if(effects_, [&](const auto& kv) { return time_ - kv.second->used > kEffectKeep; });
    // 回したり拡大縮小したテキストは ClearType にできない: 全部グレースケールにする (あとで戻す)。
    const D2D1_TEXT_ANTIALIAS_MODE aa = dc->GetTextAntialiasMode();
    dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    std::vector<int> open;  // 中を描いている途中のスクロール (下の物を全部描いたら、その上にバー)
    for (size_t i = 0; i < tree.nodes.size(); ++i) {
        const UiNode& n = tree.nodes[i];
        if (n.alpha > 0.001f) {  // (全体が消えた物は描かない。子も: その alpha はこの下にある)
            if (n.clip >= 0 && showClipped_) {
                UiNode ghost = n;  // 枠の外の分も薄く (UI タブ)
                ghost.alpha *= 0.25f;
                ghost_ = true;
                DrawNode(ghost, toDc, gfx, asset);
                ghost_ = false;
            }
            const int clips = n.clip >= 0 ? PushClips(tree, n.clip, toDc) : 0;
            DrawNode(n, toDc, gfx, asset);
            PopClips(clips);
            if (n.scroll) open.push_back(static_cast<int>(i));
        }
        while (!open.empty() && tree.nodes[static_cast<size_t>(open.back())].end <= static_cast<int>(i) + 1) {
            const UiNode& s = tree.nodes[static_cast<size_t>(open.back())];
            open.pop_back();
            const int clips = s.clip >= 0 ? PushClips(tree, s.clip, toDc) : 0;
            DrawScrollBars(s, toDc * s.self);
            PopClips(clips);
        }
    }
    dc->SetTextAntialiasMode(aa);
    std::erase_if(videos_, [](const auto& kv) { return !kv.second.seen; });  // (描かれていない: 止める - 音も)
}

void UiRenderer::DrawNode(const UiNode& n, const Affine& toDc, platform::Gfx& gfx, const AssetReader& asset) {
    if (n.keyboard && !n.keyboard->active && playing_) return;  // (画面のキーボード: ゲームでは出ている間だけ)
    const Affine full = toDc * n.self;
    const UiButtonLook look = n.button ? ButtonNow(*n.button) : UiButtonLook{};
    UiPaint paint = PaintOf(look);
    if (const auto rb = RainbowFor(n, &UiRainbow::body)) paint.tint = Multiply(paint.tint, *rb);
    // 順序: 影 - 発光 - 本体 (背景、画像、バー、文字; ぼかし) - 立体 - 枠 - キーの選択 (仕様 §3-4 は
    // 光を本体の上に置く: 本体そのものが白くなった - 2026-11-17 画面で確認)。
    const UiStyle* st = n.style;
    if (st && (st->shadow.enabled || st->glow.enabled || Blurs(*st))) {
        DrawWithEffects(n, full, gfx, asset, paint);
    } else {
        paint.tint.a *= n.alpha;  // (出る・消える動き / FadeTo: 描くものすべて)
        DrawBody(n, full, gfx, asset, paint);
    }
    if (st && BevelShown(*st)) DrawBevel(n, full, BevelInset(*st, n.button));
    if (st && st->border.enabled) {
        // その 枠 を、ボタンの状態の縁取りと混ぜる (UI-2: 自分の枠へ向かい、細くはならない)。
        const UiStroke own{st->border.width, Rainbowed(st->border.color, RainbowFor(n, &UiRainbow::border))};
        UiStroke stroke = n.button ? ButtonOutline(look, own) : own;
        stroke.color.a *= n.alpha;
        DrawBorder(n, full, stroke);
    } else if (n.button) {
        UiStroke stroke = ButtonOutline(look);
        stroke.color.a *= n.alpha;
        DrawOutline(n, full, stroke);
    }
    if (n.button && n.button->focused && n.button->interactable && n.focusFrame) DrawFocus(n, full);
}

}  // namespace rm::game_ui
