// 絵のファイル .rmillust (plugins/rm_engine/illustration/editor/Picture。docs/PAINT.md 5 章): 保存して読むと同じ絵・
// 知らないキーが残る (憲法 6)・壊れたファイル・合成。PNG の代わりに、ピクセルをそのまま入れる見せかけの形で試す。

#include "Test.h"

#include "core/UndoHistory.h"
#include "base/Utf.h"
#include "core/paint/Stroke.h"
#include "platform/Image.h"
#include "platform/Shell.h"
#include "rm_engine/illustration/editor/AssetOpen.h"
#include "rm_engine/illustration/editor/CanvasView.h"
#include "rm_engine/illustration/editor/BrushSize.h"
#include "rm_engine/illustration/editor/BrushStroke.h"
#include "rm_engine/illustration/editor/IllustSettings.h"
#include "rm_engine/illustration/editor/NewPictureForm.h"
#include "rm_engine/illustration/editor/Picture.h"
#include "rm_engine/illustration/editor/PictureExport.h"

#include <array>
#include <cmath>
#include <filesystem>
#include <cstring>
#include <string>

using namespace rm;
using namespace rm::illustration;

namespace {

// "RAW" + 幅 + 高さ + ピクセル (PNG の代わり)。
std::optional<std::string> FakeEncode(const paint::Raster& r) {
    std::string s = "RAW";
    const int wh[2] = {r.Width(), r.Height()};
    s.append(reinterpret_cast<const char*>(wh), sizeof(wh));
    s.append(reinterpret_cast<const char*>(r.Bytes().data()), r.Bytes().size());
    return s;
}

std::optional<paint::Raster> FakeDecode(std::string_view b) {
    if (b.size() < 3 + 2 * sizeof(int) || b.substr(0, 3) != "RAW") return std::nullopt;
    int wh[2];
    std::memcpy(wh, b.data() + 3, sizeof(wh));
    paint::Raster r(wh[0], wh[1]);
    if (b.size() != 3 + sizeof(wh) + r.Bytes().size()) return std::nullopt;
    std::memcpy(r.Bytes().data(), b.data() + 3 + sizeof(wh), r.Bytes().size());
    return r;
}

}  // namespace

static float RoundTenthExpect(float v) { return std::round(v * 10.f) / 10.f; }

// グラデーションの色の点: 2 色 / 透明へ / 保存したセット (無い・空: 2 色)。
RM_TEST(IllustGradientStops) {
    using namespace rm::illustration;
    const rm::Color draw{1, 0, 0, 1}, sub{0, 0, 1, 1};
    auto two = GradientStops(GradientColors::ToSub, draw, sub, nullptr);
    CHECK(two.size() == 2 && two[0].r == 1.f && two[1].b == 1.f && two[1].pos == 1.f);
    auto clear = GradientStops(GradientColors::ToTransparent, draw, sub, nullptr);
    CHECK(clear.size() == 2 && clear[1].r == 1.f && clear[1].a == 0.f);
    GradientSet set;
    set.points = {{0.f, {1, 1, 1, 1}}, {50.f, {0, 1, 0, 1}}, {100.f, {0, 0, 0, 1}}};
    auto three = GradientStops(GradientColors::Set, draw, sub, &set);
    CHECK(three.size() == 3 && three[1].pos == 0.5f && three[1].g == 1.f);
    GradientSet empty;
    CHECK(GradientStops(GradientColors::Set, draw, sub, &empty).size() == 2);
    const GradientSet made = GradientSetFromColors(draw, sub);
    CHECK(made.points.size() == 2 && made.points[1].pos == 100.f && made.points[1].color.b == 1.f);
}

// [ ] の太さの刻み: 10 より下は整数へ 1 ずつ・10 から上は 1.15 倍 (0.1 の桁)・1〜上限。
RM_TEST(IllustBrushSizeBracketSteps) {
    using rm::illustration::NextBrushSize;
    CHECK(NextBrushSize(6.f, true, 500.f) == 7.f);
    CHECK(NextBrushSize(6.f, false, 500.f) == 5.f);
    CHECK(NextBrushSize(3.4f, true, 500.f) == 4.f);
    CHECK(NextBrushSize(3.4f, false, 500.f) == 3.f);
    CHECK(NextBrushSize(1.f, false, 500.f) == 1.f);
    CHECK(NextBrushSize(1.5f, false, 500.f) == 1.f);
    CHECK(NextBrushSize(9.f, true, 500.f) == 10.f);
    CHECK(NextBrushSize(10.f, true, 500.f) == 11.5f);
    CHECK(NextBrushSize(11.5f, false, 500.f) == 10.f);
    CHECK(NextBrushSize(10.f, false, 500.f) == 9.f);
    CHECK(NextBrushSize(12.f, false, 500.f) == 10.4f);
    CHECK(NextBrushSize(490.f, true, 500.f) == 500.f);
    CHECK(NextBrushSize(190.f, true, 200.f) == 200.f);
    // 0.1 の桁にそろう
    const float s = NextBrushSize(37.3f, true, 500.f);
    CHECK(std::fabs(s * 10.f - std::round(s * 10.f)) < 1e-3f);
    CHECK(rm::illustration::RoundTenth(6.37f) == RoundTenthExpect(6.4f));
    CHECK(rm::illustration::RoundTenth(50.04f) == RoundTenthExpect(50.f));
}

RM_TEST(IllustPictureSaveLoadKeepsLayersAndUnknownKeys) {
    Picture pic = NewPicture(8, 4, "paper", "ink");
    CHECK(pic.layers.size() == 2);
    CHECK(pic.layers[0].pixels->At(3, 2) == (paint::Rgba8{255, 255, 255, 255}));  // 用紙は白
    CHECK(pic.Current() == &pic.layers[1]);
    pic.layers[1].pixels->Set(1, 1, {10, 20, 30, 128});
    pic.layers[1].info.opacity = 40;
    pic.layers[1].info.lockAlpha = true;
    pic.layers[0].info.visible = false;
    pic.doc = json::Value::MakeObject();
    pic.doc.Set("futureKey", "kept");
    pic.layers[1].extra = json::Value::MakeObject();
    pic.layers[1].extra.Set("blend", "multiply");  // (後の版のレイヤーのキー)

    std::string err;
    const auto bytes = SavePicture(pic, FakeEncode, &err);
    CHECK(bytes.has_value());
    std::vector<std::string> warnings;
    const auto back = LoadPicture(*bytes, FakeDecode, &err, &warnings);
    CHECK(back.has_value());
    CHECK(warnings.empty());
    CHECK(back->width == 8 && back->height == 4);
    CHECK(back->layers.size() == 2);
    CHECK(back->current == pic.current);
    CHECK(back->layers[1].id == pic.layers[1].id);
    CHECK(back->layers[1].info.name == "ink");
    CHECK(back->layers[1].info.opacity == 40 && back->layers[1].info.lockAlpha);
    CHECK(!back->layers[0].info.visible);
    CHECK(*back->layers[1].pixels == *pic.layers[1].pixels);
    CHECK(back->doc.Get("futureKey").AsString() == "kept");
    CHECK(back->layers[1].extra.Get("blend").AsString() == "multiply");
    // 書き直しても残る
    const auto again = SavePicture(*back, FakeEncode, &err);
    CHECK(again.has_value() && *again == *bytes);
}

RM_TEST(IllustPictureRejectsBadFiles) {
    std::string err;
    CHECK(!LoadPicture("not json", FakeDecode, &err, nullptr));
    CHECK(!LoadPicture(R"({"kind":"other","format":1,"width":4,"height":4,"layers":[{}]})", FakeDecode, &err, nullptr));
    CHECK(!LoadPicture(R"({"kind":"rm_engine.illust","format":99,"width":4,"height":4,"layers":[{}]})", FakeDecode, &err, nullptr));
    CHECK(!LoadPicture(R"({"kind":"rm_engine.illust","format":1,"width":0,"height":4,"layers":[{}]})", FakeDecode, &err, nullptr));
    CHECK(!LoadPicture(R"({"kind":"rm_engine.illust","format":1,"width":4,"height":4,"layers":[]})", FakeDecode, &err, nullptr));
    // 絵が読めないレイヤーは透明にして、知らせる。重なった ID は振り直す
    std::vector<std::string> warnings;
    const auto p = LoadPicture(R"({"kind":"rm_engine.illust","format":1,"width":4,"height":4,"layers":[{"id":3,"png":"!!"},{"id":3}]})", FakeDecode,
                               &err, &warnings);
    CHECK(p.has_value());
    size_t transparent = 0;  // (info が無いレイヤーの知らせも出てよい)
    for (const std::string& wmsg : warnings) transparent += wmsg.find("透明にしました") != std::string::npos;
    CHECK(transparent == 2);
    CHECK(p->layers.size() == 2 && p->layers[0].id != p->layers[1].id);
    CHECK(p->layers[0].pixels->At(0, 0).a == 0);
    CHECK(p->Find(p->current) != nullptr);
}

RM_TEST(IllustPictureCompositeSkipsHiddenAndUsesOpacity) {
    Picture pic = NewPicture(2, 1, "paper", "ink");
    pic.layers[1].pixels->Fill({0, 0, 0, 255});
    pic.layers[1].info.opacity = 50;
    paint::Raster flat = Flatten(pic);
    const paint::Rgba8 half = flat.At(0, 0);
    CHECK(half.a == 255 && half.r >= 126 && half.r <= 129);  // 白の上に半分の黒
    pic.layers[1].info.visible = false;
    CHECK(Flatten(pic).At(1, 0) == (paint::Rgba8{255, 255, 255, 255}));
    pic.layers[0].info.visible = false;
    CHECK(Flatten(pic).At(1, 0).a == 0);
}

// トーンのレイヤー (NEXT_DESIGN 17-d): 欄 -> 網点の作り方・線数は絵の dpi で割る・合成と結合用の見た目・保存。
RM_TEST(IllustToneLayer) {
    Picture pic = NewPicture(64, 64, "paper", "tone");
    CHECK(pic.dpi == kDefaultDpi);
    Layer& t = pic.layers[1];
    t.pixels->Fill({0, 0, 0, 255});
    CHECK(!ToneStyleOf(t.info, pic.dpi).has_value());  // (普通のレイヤー)
    t.info.tone.kind = ToneKind::Dot;
    t.info.tone.unit = ToneUnit::Pixels;
    t.info.tone.pixels = 8.f;
    t.info.tone.density = 50.f;
    auto s = ToneStyleOf(t.info, pic.dpi);
    CHECK(s && s->kind == paint::HalftoneKind::Dot && s->period == 8.f && std::abs(s->density - 0.5f) < 1e-6f);
    CHECK(s && s->ink == (paint::Rgba8{0, 0, 0, 255}));
    t.info.tone.unit = ToneUnit::Lpi;
    t.info.tone.lpi = 50.f;
    pic.dpi = 400;
    s = ToneStyleOf(t.info, pic.dpi);
    CHECK(s && std::abs(s->period - 8.f) < 1e-4f);  // 400 dpi / 50 線
    t.info.tone.pixels = 1.f;
    t.info.tone.unit = ToneUnit::Pixels;
    CHECK(ToneStyleOf(t.info, pic.dpi)->period == paint::kMinHalftonePeriod);
    t.info.tone.unit = ToneUnit::Lpi;

    // 白い用紙の上に 50% の網点: 黒と白の点が混ざり、平均は半分くらい。
    const paint::Raster flat = Flatten(pic);
    double dark = 0;
    bool black = false, white = false;
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const paint::Rgba8 p = flat.At(x, y);
            dark += 1.0 - p.r / 255.0;
            black = black || p.r == 0;
            white = white || p.r == 255;
        }
    }
    CHECK(black && white && std::abs(dark / (64.0 * 64.0) - 0.5) < 0.05);
    // 結合などに使う見た目は網点の絵。普通のレイヤーは絵そのもの。
    CHECK(!(LayerLook(t, pic.dpi) == *t.pixels));
    CHECK(LayerLook(pic.layers[0], pic.dpi) == *pic.layers[0].pixels);

    // 保存して読む: dpi とトーンの欄が残る。dpi の無いファイルは既定。
    std::string err;
    const auto bytes = SavePicture(pic, FakeEncode, &err);
    CHECK(bytes.has_value());
    const auto back = LoadPicture(*bytes, FakeDecode, &err, nullptr);
    CHECK(back && back->dpi == 400);
    CHECK(back && back->layers[1].info.tone.kind == ToneKind::Dot && back->layers[1].info.tone.lpi == 50.f);
    const auto old = LoadPicture(R"({"kind":"rm_engine.illust","format":1,"width":4,"height":4,"layers":[{"id":1}]})", FakeDecode, &err, nullptr);
    CHECK(old && old->dpi == kDefaultDpi && old->layers[0].info.tone.kind == ToneKind::None);
}

// 本当の PNG (WIC) で書いて読む: 同じピクセル (半透明も)。2026-12-16: WIC の PNG の書き手が RGBA を受け取らず、
// 新しい絵がまったく作れなかった (見せかけの形のテストでは分からなかった)。
RM_TEST(IllustPictureRealPngRoundTrip) {
    IWICImagingFactory* wic = platform::ThreadImagingFactory();
    CHECK(wic != nullptr);
    if (!wic) return;
    const EncodePng encode = [wic](const paint::Raster& r) -> std::optional<std::string> {
        const platform::Image img{static_cast<uint32_t>(r.Width()), static_cast<uint32_t>(r.Height()), r.Bytes()};
        std::string err;
        return platform::EncodeRgbaPng(wic, img, &err);
    };
    const DecodePng decode = [wic](std::string_view b) -> std::optional<paint::Raster> {
        std::string err;
        auto img = platform::DecodeImage(wic, std::span(reinterpret_cast<const uint8_t*>(b.data()), b.size()), platform::PixelOrder::Rgba,
                                         {paint::Raster::kMaxSide, paint::Raster::kMaxSide}, &err);
        if (!img) return std::nullopt;
        paint::Raster r(static_cast<int>(img->width), static_cast<int>(img->height));
        if (r.Bytes().size() != img->pixels.size()) return std::nullopt;
        r.Bytes() = std::move(img->pixels);
        return r;
    };
    Picture pic = NewPicture(70, 33, "paper", "ink");  // (タイルの 64 をまたぐ大きさ)
    pic.layers[1].pixels->Set(1, 2, {200, 100, 50, 128});
    pic.layers[1].pixels->Set(69, 32, {10, 20, 30, 255});
    std::string err;
    const auto bytes = SavePicture(pic, encode, &err);
    CHECK(bytes.has_value());
    if (!bytes) return;
    std::vector<std::string> warnings;
    const auto back = LoadPicture(*bytes, decode, &err, &warnings);
    CHECK(back.has_value());
    CHECK(warnings.empty());
    if (!back) return;
    CHECK(back->layers.size() == 2);
    CHECK(back->layers[0].pixels->Bytes() == pic.layers[0].pixels->Bytes());
    CHECK(back->layers[1].pixels->Bytes() == pic.layers[1].pixels->Bytes());
    CHECK(back->layers[1].pixels->At(1, 2) == (paint::Rgba8{200, 100, 50, 128}));
}

namespace {
bool Near(float a, float b) { return std::fabs(a - b) < 1e-3f; }
}  // namespace

// 表示 (反転・拡大・ずらし) と、ペンの点 -> 絵の点が同じ式: 絵の点を見える所へ出して戻すと同じ点。
RM_TEST(IllustCanvasViewScreenAndPictureAgree) {
    const ui::Rect area{37, 52, 800, 600};
    const int w = 300, h = 200;
    for (int flips = 0; flips < 4; ++flips) {
        View v;
        v.zoom = 1.75f;
        v.panX = -23.5f;
        v.panY = 41;
        v.flipH = (flips & 1) != 0;
        v.flipV = (flips & 2) != 0;
        for (const Pt p : {Pt{0, 0}, Pt{12.25f, 190}, Pt{299, 3.5f}}) {
            const Pt s = ToScreen(v, area, w, h, p.x, p.y);
            const Pt back = ToPicture(v, area, w, h, s.x, s.y);
            CHECK(Near(back.x, p.x) && Near(back.y, p.y));
            // 見える所: 反転は絵の四角の真ん中を軸に裏返す (w::DrawCanvasPicture の変形と同じ)
            const ui::Rect pr = PictureRect(v, area, w, h);
            const float plainX = pr.x + p.x * v.zoom, plainY = pr.y + p.y * v.zoom;
            const float cx = pr.x + pr.w * 0.5f, cy = pr.y + pr.h * 0.5f;
            CHECK(Near(s.x, v.flipH ? 2 * cx - plainX : plainX));
            CHECK(Near(s.y, v.flipV ? 2 * cy - plainY : plainY));
        }
        // 左右反転: 画面の左端に見えるのは絵の右端
        const Pt left = ToPicture(v, area, w, h, PictureRect(v, area, w, h).x, PictureRect(v, area, w, h).y);
        CHECK(Near(left.x, v.flipH ? static_cast<float>(w) : 0.f));
        CHECK(Near(left.y, v.flipV ? static_cast<float>(h) : 0.f));
    }
}

// ホイールの拡大: カーソルの下の絵の点は動かない (反転していても)。
RM_TEST(IllustCanvasViewZoomKeepsPointUnderCursor) {
    const ui::Rect area{0, 34, 1000, 700};
    for (int flips = 0; flips < 4; ++flips) {
        View v;
        v.zoom = 0.8f;
        v.panX = 15;
        v.flipH = (flips & 1) != 0;
        v.flipV = (flips & 2) != 0;
        const Pt before = ToPicture(v, area, 640, 480, 321, 222);
        ZoomAt(v, area, 640, 480, 321, 222, 1.25f);
        ZoomAt(v, area, 640, 480, 321, 222, 1.25f);
        const Pt after = ToPicture(v, area, 640, 480, 321, 222);
        CHECK(Near(v.zoom, 1.25f));
        CHECK(Near(before.x, after.x) && Near(before.y, after.y));
    }
}

// 描いた線の Undo / Redo: 戻すと描く前、やり直すと描いた後。レイヤーが消えていたら何もしない。
RM_TEST(IllustPixelsCommandUndoRedo) {
    Picture pic = NewPicture(100, 80, "paper", "ink");
    Layer* ink = pic.Current();
    CHECK(ink != nullptr);
    const std::vector<uint8_t> blank = ink->pixels->Bytes();
    paint::MaskedPaint painter;
    paint::MaskedPaint::Paint paint;
    paint.color = {255, 0, 0, 255};
    painter.Begin(ink->pixels.get(), paint);
    for (int i = 0; i < 20; ++i) painter.Dab(10.f + i * 4.f, 40.f, 6.f, 1.f, 1.f);
    paint::TileEdit edit = painter.End();
    const std::vector<uint8_t> drawn = ink->pixels->Bytes();
    CHECK(drawn != blank);

    UndoHistory history;
    const uint64_t id = ink->id;
    paint::IRect changed;
    int applied = 0;
    history.Push(MakePixelsCommand("ペンで描く", [&pic, id]() -> Layer* { return pic.Find(id); }, std::move(edit),
                                   [&](paint::IRect r) {
                                       changed = r;
                                       ++applied;
                                   }));
    CHECK(applied == 0);  // (もう描いてある: 積むときには当てない)
    CHECK(history.CanUndo());
    history.Undo();
    CHECK(pic.Find(id)->pixels->Bytes() == blank);
    CHECK(applied == 1);
    CHECK(!changed.Empty());
    CHECK(changed.x1 <= 100 && changed.y1 <= 80);  // (絵の外のタイルの端は入れない)
    history.Redo();
    CHECK(pic.Find(id)->pixels->Bytes() == drawn);
    history.Undo();
    pic.layers.pop_back();  // レイヤーを消した
    history.Redo();          // 落ちない・何もしない
    CHECK(applied == 3);
}

// 新規作成の縦・横の欄: 打った文字を数に (全角の数字・px・区切りも)。数でない・小数・負は読まない。
RM_TEST(IllustNewFormParsesPixels) {
    CHECK(ParsePixels("1920") == 1920);
    CHECK(ParsePixels("  4093 ") == 4093);
    CHECK(ParsePixels("2894px") == 2894);
    CHECK(ParsePixels("2894 px") == 2894);
    CHECK(ParsePixels("\xEF\xBC\x91\xEF\xBC\x92\xEF\xBC\x90\xEF\xBC\x90") == 1200);  // 全角の １２００
    CHECK(ParsePixels("\xE3\x80\x80" "500" "\xE3\x80\x80") == 500);                        // 全角の空白
    CHECK(ParsePixels("1,920") == 1920);
    CHECK(ParsePixels("0") == 0);
    CHECK(!ParsePixels(""));
    CHECK(!ParsePixels("px"));
    CHECK(!ParsePixels("abc"));
    CHECK(!ParsePixels("12.5"));
    CHECK(!ParsePixels("-5"));
    CHECK(!ParsePixels("1 2"));
    CHECK(!ParsePixels(",5"));
    CHECK(!ParsePixels("99999999999999"));
}

// 作れるか: 名前・縦・横の順に、最初の問題を 1 つ。上限は絵の上限 (paint::Raster::kMaxSide) と同じ。
RM_TEST(IllustNewFormChecksNameAndRange) {
    NewPictureForm f{"新しい絵", "4093", "2894"};
    FormCheck chk = CheckForm(f);
    CHECK(chk.Ok() && chk.height == 4093 && chk.width == 2894 && chk.name == "新しい絵");
    f.name = "  ";
    CHECK(CheckForm(f).problem == FormProblem::NameEmpty);
    f.name = "a/b";
    CHECK(CheckForm(f).problem == FormProblem::NameBadChar);
    f.name = "end.";
    CHECK(CheckForm(f).problem == FormProblem::NameBadChar);
    f.name = " 表紙 ";
    CHECK(CheckForm(f).name == "表紙");
    f.height = "x";
    CHECK(CheckForm(f).problem == FormProblem::HeightNotNumber);
    f.height = "0";
    CHECK(CheckForm(f).problem == FormProblem::HeightTooSmall);
    f.height = std::to_string(paint::Raster::kMaxSide + 1);
    CHECK(CheckForm(f).problem == FormProblem::HeightTooLarge);
    f.height = std::to_string(paint::Raster::kMaxSide);
    CHECK(CheckForm(f).Ok());
    f.width = "";
    CHECK(CheckForm(f).problem == FormProblem::WidthNotNumber);
    f.width = "0";
    CHECK(CheckForm(f).problem == FormProblem::WidthTooSmall);
    f.width = "9000";
    CHECK(CheckForm(f).problem == FormProblem::WidthTooLarge);
}

// テンプレート 9 つ (横 x 縦) と、入れ替え。選ぶと欄に入り、そのあと欄は自由に直せる。
RM_TEST(IllustNewFormPresetsAndSwap) {
    const auto presets = SizePresets();
    CHECK(presets.size() == 9);
    CHECK(presets[8].width == 1920 && presets[8].height == 1080);  // フル HD (横長)
    for (const SizePreset& p : presets) {
        CHECK(p.width >= 1 && p.height >= 1 && p.width <= paint::Raster::kMaxSide && p.height <= paint::Raster::kMaxSide);
    }
    CHECK(presets[0].width == 2894 && presets[0].height == 4093);  // A4 350dpi (縦長)
    CHECK(presets[4].width == 4000 && presets[4].height == 7000);  // Live2D
    CHECK(presets[5].width == 1500 && presets[5].height == 500);   // Twitter のヘッダー (横長)
    CHECK(presets[2].width == 3840 && presets[2].height == 2160);  // 4K (横長)
    CHECK(presets[3].width == 2048 && presets[3].height == 1080);  // 2K (DCI。横長)
    // 新しい絵の最初の大きさ: 前に作った大きさ。おかしな値はフル HD。
    const NewPictureForm remembered = FormForSize(800, 600);
    CHECK(remembered.width == "800" && remembered.height == "600" && remembered.name.empty());
    for (const auto& [bw, bh] : {std::pair{0, 0}, std::pair{-5, 100}, std::pair{100, paint::Raster::kMaxSide + 1}}) {
        const NewPictureForm d = FormForSize(bw, bh);
        CHECK(d.width == "1920" && d.height == "1080");
    }
    CHECK(FormForSize(IllustSettings{}.lastNewSize.width, IllustSettings{}.lastNewSize.height).MatchingPreset() == 8);  // (初めて: フル HD)
    NewPictureForm f{"a", "1", "1"};
    f.Apply(presets[5]);
    CHECK(f.width == "1500" && f.height == "500");
    CHECK(f.Matches(presets[5]) && !f.Matches(presets[0]));
    CHECK(f.MatchingPreset() == 5);
    f.Apply(presets[8]);
    CHECK(f.width == "1920" && f.height == "1080" && f.MatchingPreset() == 8);
    f.Apply(presets[5]);
    f.Swap();
    CHECK(f.MatchingPreset() == -1);  // (500 x 1500 はどれでもない)
    CHECK(f.width == "500" && f.height == "1500");
    CHECK(!f.Matches(presets[5]));
    f.height = "abc";  // (打ちかけの文字もそのまま入れ替える)
    f.Swap();
    CHECK(f.width == "abc" && f.height == "500");
    // 一番大きいテンプレートの 1 レイヤーのメモリ: 4000 x 7000 x 4 = 約 107 MB
    CHECK(LayerBytes(4000, 7000) == 112'000'000ull);
}

// 書き出しの保存先: アセットに保存する = 絵と同じフォルダー (絵が Assets/ の外・まだファイルが無いなら Assets/Illustrations/)。
RM_TEST(IllustExportFolderAndTarget) {
    namespace fs = std::filesystem;
    const fs::path assets = L"C:/P/Assets";
    PictureExportSettings s;
    CHECK(s.toAssets && s.format == ExportFormat::Png);  // (既定はアセットに保存する)
    CHECK(ExportFolder(s, L"C:/P/Assets/Art/a.rmillust", assets) == fs::path(L"C:/P/Assets/Art"));
    CHECK(ExportFolder(s, L"c:/p/assets/b.rmillust", assets) == fs::path(L"c:/p/assets"));  // (大文字小文字は見ない)
    CHECK(ExportFolder(s, L"D:/Other/a.rmillust", assets) == assets / L"Illustrations");
    CHECK(ExportFolder(s, L"C:/P/AssetsX/a.rmillust", assets) == assets / L"Illustrations");  // (名前が続くだけの別のフォルダー)
    CHECK(ExportFolder(s, {}, assets) == assets / L"Illustrations");
    s.folder = "D:/Out";
    CHECK(ExportFolder(s, L"C:/P/Assets/a.rmillust", assets) == fs::path(L"C:/P/Assets"));  // (オンの間は保存先の欄を使わない)
    s.toAssets = false;
    CHECK(ExportFolder(s, L"C:/P/Assets/a.rmillust", assets) == fs::path(L"D:/Out"));
    CHECK(ExportTarget(L"D:/Out", "表紙", ExportFormat::Png) == fs::path(L"D:/Out/表紙.png"));
    CHECK(ExportTarget(L"D:/Out", " 表紙.PNG ", ExportFormat::Png) == fs::path(L"D:/Out/表紙.PNG"));
    CHECK(ExportTarget(L"D:/Out", ".png", ExportFormat::Png) == fs::path(L"D:/Out/.png.png"));
    CHECK(std::string(FormatInfo(ExportFormat::Png).extension) == ".png");
    CHECK(!ExportFormats().empty());
}

// 書き出せるか: ファイル名と (アセットに保存しないときの) 保存先。
RM_TEST(IllustExportChecks) {
    PictureExportSettings s;
    CHECK(CheckExport(s, "表紙") == ExportProblem::None);
    CHECK(CheckExport(s, "  ") == ExportProblem::NameEmpty);
    CHECK(CheckExport(s, "a:b") == ExportProblem::NameBadChar);
    CHECK(CheckExport(s, "a.") == ExportProblem::NameBadChar);
    s.folder = "relative";
    CHECK(CheckExport(s, "a") == ExportProblem::None);  // (オンの間は保存先を見ない)
    s.toAssets = false;
    CHECK(CheckExport(s, "a") == ExportProblem::FolderNotAbsolute);
    s.folder = "";
    CHECK(CheckExport(s, "a") == ExportProblem::FolderEmpty);
    s.folder = "C:/Out";
    CHECK(CheckExport(s, "a") == ExportProblem::None);
}

// 通しで: 新しい絵 (白い用紙) -> エディターと同じ道で線を描く (なめらかにする -> 間を埋める -> 丸い筆) -> 本物の WIC で PNG に
// 書き出してファイルに書く -> ファイルを読み戻すと、線の所に描いた色、ほかは用紙の白がある。
RM_TEST(IllustNewDrawExportPngEndToEnd) {
    namespace fs = std::filesystem;
    IWICImagingFactory* wic = platform::ThreadImagingFactory();
    CHECK(wic != nullptr);
    if (!wic) return;
    const EncodePng encode = [wic](const paint::Raster& r) -> std::optional<std::string> {
        const platform::Image img{static_cast<uint32_t>(r.Width()), static_cast<uint32_t>(r.Height()), r.Bytes()};
        std::string err;
        return platform::EncodeRgbaPng(wic, img, &err);
    };
    Picture pic = NewPicture(300, 200, "paper", "ink");
    Layer* ink = pic.Current();
    CHECK(ink != nullptr && ink->info.name == "ink");
    if (!ink) return;
    paint::MaskedPaint painter;
    paint::MaskedPaint::Paint paint;
    paint.color = {200, 30, 40, 255};
    painter.Begin(ink->pixels.get(), paint);
    paint::StrokeShape shape;
    shape.size = 12;
    paint::StrokeSpacer spacer;
    spacer.Begin(shape);
    paint::CurveSmoother smoother;
    smoother.Begin();
    paint::RoundTip tip(0.9f);
    std::vector<paint::StrokePoint> smoothed;
    std::vector<paint::Dab> dabs;
    auto stamp = [&] {
        for (const paint::StrokePoint& q : smoothed) {
            dabs.clear();
            spacer.Add(q, dabs);
            for (const paint::Dab& d : dabs) tip.Stamp(painter, d);
        }
        smoothed.clear();
    };
    for (int i = 0; i <= 26; ++i) {  // (横に 10 px ずつ: 間は曲線で埋まる)
        smoother.Add({20.f + static_cast<float>(i) * 10.f, 100.f, 1.f}, smoothed);
        stamp();
    }
    smoother.Finish(smoothed);
    stamp();
    const paint::TileEdit edit = painter.End();
    CHECK(edit.Bytes() > 0);

    const fs::path dir = rmtest::TempPath(L"rm_illust_export");
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    PictureExportSettings s;
    s.toAssets = false;
    s.folder = PathToUtf8(dir);
    CHECK(CheckExport(s, "線") == ExportProblem::None);
    const fs::path target = ExportTarget(ExportFolder(s, {}, {}), "線", s.format);
    CHECK(target == dir / L"線.png");
    const auto bytes = EncodeExport(pic, s.format, encode);
    CHECK(bytes.has_value());
    if (!bytes) return;
    std::string err;
    CHECK(platform::WriteFileAtomic(target, *bytes, &err));
    const auto back = platform::ReadFileBytes(target, &err);
    CHECK(back.has_value());
    if (!back) return;
    const auto img = platform::DecodeImage(wic, std::span(reinterpret_cast<const uint8_t*>(back->data()), back->size()), platform::PixelOrder::Rgba,
                                           {paint::Raster::kMaxSide, paint::Raster::kMaxSide}, &err);
    CHECK(img.has_value());
    if (!img) return;
    CHECK(img->width == 300 && img->height == 200);
    auto px = [&](int x, int y) {
        const size_t i = (static_cast<size_t>(y) * img->width + static_cast<size_t>(x)) * 4;
        return std::array<int, 4>{img->pixels[i], img->pixels[i + 1], img->pixels[i + 2], img->pixels[i + 3]};
    };
    for (int x : {20, 100, 150, 222, 280}) CHECK((px(x, 100) == std::array<int, 4>{200, 30, 40, 255}));  // (線の真ん中: 途切れない)
    CHECK((px(150, 20) == std::array<int, 4>{255, 255, 255, 255}));   // (用紙の白)
    CHECK((px(5, 195) == std::array<int, 4>{255, 255, 255, 255}));
    CHECK((px(150, 112) == std::array<int, 4>{255, 255, 255, 255}));  // (太さ 12: 6 px より外は白のまま)
    fs::remove_all(dir, ec);
}

// アセットから開く・落とす: 落とした物の種類と落とした所で決まる。
//   キャンバス (ダブルクリックも): 絵は切り替え・同じ絵は何もしない・画像は聞く・ほかは受け付けない
//   レイヤー: 画像は新しいレイヤー (絵が開いていなければ受け付けない)・絵とほかは受け付けない
RM_TEST(IllustAssetDropDecision) {
    constexpr auto C = DropPlace::Canvas, L = DropPlace::Layers;
    CHECK(DecideDrop(L"C:/P/Assets/表紙.rmillust", C, false, true) == OpenAction::OpenPicture);
    CHECK(DecideDrop(L"C:/P/Assets/表紙.rmillust", C, false, false) == OpenAction::OpenPicture);  // (空のキャンバス)
    CHECK(DecideDrop(L"C:/P/Assets/表紙.RMILLUST", C, false, true) == OpenAction::OpenPicture);  // (大文字の拡張子)
    CHECK(DecideDrop(L"C:/P/Assets/表紙.rmillust", C, true, true) == OpenAction::Ignore);        // (もう開いている絵)
    CHECK(DecideDrop(L"C:/P/Assets/空.png", C, false, true) == OpenAction::AskImage);
    CHECK(DecideDrop(L"C:/P/Assets/空.JPG", C, false, false) == OpenAction::AskImage);
    CHECK(DecideDrop(L"C:/P/Assets/音.wav", C, false, true) == OpenAction::Ignore);
    CHECK(DecideDrop(L"C:/P/Assets/Scene.rmscene", C, false, true) == OpenAction::Ignore);
    CHECK(DecideDrop(L"C:/P/Assets/rmillust", C, false, true) == OpenAction::Ignore);  // (拡張子が無い)

    CHECK(DecideDrop(L"C:/P/Assets/空.png", L, false, true) == OpenAction::AddLayer);
    CHECK(DecideDrop(L"C:/P/Assets/写真.jpeg", L, false, true) == OpenAction::AddLayer);
    CHECK(DecideDrop(L"C:/P/Assets/空.png", L, false, false) == OpenAction::Ignore);         // (絵が開いていない)
    CHECK(DecideDrop(L"C:/P/Assets/表紙.rmillust", L, false, true) == OpenAction::Ignore);   // (絵はレイヤーにしない)
    CHECK(DecideDrop(L"C:/P/Assets/model.glb", L, false, true) == OpenAction::Ignore);

    CHECK(LowerExtension(L"a/B.RmIllust") == ".rmillust");
    CHECK(IsReadableImage(L"a/b.TIFF"));
    CHECK(IsReadableImage(L"a/b.psd") && IsReadableImage(L"a/b.TGA"));  // (自分で読む: platform/ImageFormats)
    CHECK(!IsReadableImage(L"a/b.hdr"));
}

// 階層の表示の順 (上 = 手前が 0) で入れる所 → layers (下が 0) の位置。
RM_TEST(IllustLayerInsertIndex) {
    CHECK(LayerInsertIndex(0, 3) == 3u);  // 一番上 (手前) に
    CHECK(LayerInsertIndex(1, 3) == 2u);  // 上から 1 枚目の下
    CHECK(LayerInsertIndex(3, 3) == 0u);  // 一番下に
    CHECK(LayerInsertIndex(9, 3) == 0u);  // (はみ出しは一番下)
    CHECK(LayerInsertIndex(0, 0) == 0u);
}

// 別の絵に移る前に聞くのは、絵が開いていて保存していない変更があるときだけ。
RM_TEST(IllustLeaveConfirm) {
    CHECK(NeedsLeaveConfirm(true, true));
    CHECK(!NeedsLeaveConfirm(true, false));
    CHECK(!NeedsLeaveConfirm(false, false));
    CHECK(!NeedsLeaveConfirm(false, true));
}

// イラストの設定: 前の版の値を引き継ぐ (Hub のペンの読み方・道具の設定の筆圧の欄)。
RM_TEST(IllustSettingsLegacy) {
    auto parse = [](std::string_view text) { return *json::Parse(text); };
    CHECK(LegacyPenReading(parse(R"({"options": {"penInput": "WinTab", "theme": "Dark"}})")) == PenReading::WinTab);
    CHECK(LegacyPenReading(parse(R"({"options": {"penInput": "WindowsInk"}})")) == PenReading::WindowsInk);
    CHECK(!LegacyPenReading(parse(R"({"options": {"theme": "Dark"}})")));
    CHECK(!LegacyPenReading(parse(R"({"options": {"penInput": "Something"}})")));
    CHECK(!LegacyPenReading(parse("[]")));

    const ToolPressure base{true, 10, false};
    const auto pen = LegacyToolPressure(parse(R"({"size": 6, "pressureSize": false, "minSize": 35, "pressureOpacity": true})"), base);
    CHECK(pen.has_value());
    CHECK(!pen->size);
    CHECK(pen->minSize == 35);
    CHECK(pen->opacity);
    const auto only = LegacyToolPressure(parse(R"({"pressureOpacity": true})"), base);  // (ある欄だけ書き替える)
    CHECK(only && only->size && only->minSize == 10 && only->opacity);
    CHECK(!LegacyToolPressure(parse(R"({"size": 6})"), base));
    CHECK(LegacyToolPressure(parse(R"({"minSize": 900})"), base)->minSize == 100);
}

// カーブは使える形にして持ち、Undo の上限は範囲に収める。
RM_TEST(IllustSettingsCurveAndUndo) {
    IllustSettings s;
    CHECK(CurveOf(s) == paint::LinearCurve());  // (空: まっすぐ)
    SetCurve(s, {{0.7f, 0.3f}, {0, 0}, {1, 1}});
    CHECK(s.curve.size() == 3u);
    CHECK(s.curve[1].x == 0.7f);
    CHECK(UndoBytes(s) == size_t{256} << 20);
    s.undoMB = 1;
    CHECK(UndoBytes(s) == size_t{kUndoMinMB} << 20);
    s.undoMB = 99999;
    CHECK(UndoBytes(s) == size_t{kUndoMaxMB} << 20);
    // 保存して読むと同じ (RM_STRUCT)。
    s.undoMB = 512;
    s.penReading = PenReading::WinTab;
    PrepareBrushes(s);
    CurrentBrush(s, true).pressure.size = true;
    IllustSettings back;
    reflect::Load(back, reflect::Save(s));
    CHECK(back.undoMB == 512);
    CHECK(back.penReading == PenReading::WinTab);
    CHECK(back.eraserBrushes.size() == s.eraserBrushes.size() && CurrentBrush(back, true).pressure.size);
    CHECK(CurveOf(back) == CurveOf(s));
}

// 筆: 用意した筆は印が重ならない・初めての一覧・新しい版で足した筆だけ足す・前の版の値を引き継ぐ。
RM_TEST(IllustBrushesDefaultsAndMigrate) {
    for (const bool eraser : {false, true}) {
        const std::vector<Brush> list = DefaultBrushes(eraser);
        CHECK(!list.empty());
        for (size_t i = 0; i < list.size(); ++i) {
            CHECK(!list[i].builtin.empty() && !list[i].name.empty());
            CHECK(DefaultBrush(list[i].builtin, eraser) != nullptr);
            for (size_t j = i + 1; j < list.size(); ++j) CHECK(list[i].builtin != list[j].builtin);
        }
    }
    CHECK(DefaultBrush("gpen", false) && DefaultBrush("gpen", false)->correction.taper);
    CHECK(DefaultBrush("milli", false) && !DefaultBrush("milli", false)->pressure.size);
    CHECK(DefaultBrush("marker", false) && DefaultBrush("marker", false)->tip == TipShape::Flat);
    CHECK(!DefaultBrush("nothing", false));

    IllustSettings s;
    CHECK(PrepareBrushes(s));  // (初めて)
    CHECK(s.penBrushes.size() == DefaultBrushes(false).size() && s.eraserBrushes.size() == DefaultBrushes(true).size());
    CHECK(!PrepareBrushes(s));  // (2 度目は何も足さない)
    CHECK(s.penBrushes.size() == DefaultBrushes(false).size());
    // 消した用意した筆は戻らない・新しい版の筆 (印がまだ渡していない) だけ足す。
    s.penBrushes.erase(s.penBrushes.begin() + 1);
    std::erase(s.givenBrushes, std::string("marker"));
    const size_t before = s.penBrushes.size();
    PrepareBrushes(s);
    CHECK(s.penBrushes.size() == before + 1 && s.penBrushes.back().builtin == "marker");
    // 選んでいる番号は一覧の中に・全部消しても 1 本は残る。
    s.penBrush = 999;
    s.eraserBrushes.clear();
    PrepareBrushes(s);
    CHECK(s.penBrush == static_cast<int>(s.penBrushes.size()) - 1);
    CHECK(s.eraserBrushes.size() == 1u && s.eraserBrush == 0);

    // 前の版: 道具の設定 (太さなど・もっと前の筆圧の欄) と、イラストの設定の道具の筆圧 (こちらが勝つ)。
    auto parse = [](std::string_view text) { return *json::Parse(text); };
    IllustSettings m;
    PrepareBrushes(m);
    MigrateBrushes(m, parse(R"({"pen": {"size": false, "minSize": 40}})"),
                   parse(R"({"pen": {"size": 12.5, "opacity": 70, "hardness": 30, "pressureSize": true, "minSize": 5, "tool": "x"},
                             "eraser": {"size": 33, "density": 50}})"));
    const Brush& pen = m.penBrushes.front();
    CHECK(pen.builtin == "pen" && pen.size == 12.5f && pen.opacity == 70 && pen.hardness == 30);
    CHECK(!pen.pressure.size && pen.pressure.minSize == 40);
    const Brush& eraser = m.eraserBrushes.front();
    CHECK(eraser.builtin == "eraser" && eraser.size == 33.f && eraser.density == 50);
    CHECK(m.penBrushes[1].size == DefaultBrush("gpen", false)->size);  // (ほかの筆はそのまま)
}

// 筆を人に渡すファイル (.rmbrush) と、重ならない名前。
RM_TEST(IllustBrushFileAndNames) {
    std::vector<Brush> list = DefaultBrushes(false);
    CHECK(UniqueBrushName(list, "新しい筆") == "新しい筆");
    CHECK(UniqueBrushName(list, "G ペン") == "G ペン 2");
    list.push_back(list[1]);
    list.back().name = "G ペン 2";
    CHECK(UniqueBrushName(list, "G ペン") == "G ペン 3");
    CHECK(UniqueBrushName(list, "") == "筆");
    CHECK(BrushFileName("a/b:c*?") == "a_b_c__" && BrushFileName("") == "brush");

    // 書いて読むと同じ値 (用意した筆の印は書かない)・消しゴムの筆は消しゴム。
    Brush b = *DefaultBrush("marker", false);
    b.size = 23.5f;
    b.angle = 30;
    std::string err;
    const auto back = ReadBrushFile(BrushFileText(b, false), &err);
    CHECK(back && !back->eraser && err.empty());
    CHECK(back->brush.builtin.empty() && back->brush.name == b.name && back->brush.size == 23.5f && back->brush.angle == 30);
    CHECK(back->brush.tip == TipShape::Flat);
    const auto er = ReadBrushFile(BrushFileText(*DefaultBrush("eraser_soft", true), true), &err);
    CHECK(er && er->eraser && er->brush.hardness == 0);
    // 読めないファイル。
    CHECK(!ReadBrushFile("not json", &err) && !err.empty());
    CHECK(!ReadBrushFile(R"({"kind": "rm_engine.illust", "brush": {}})", &err));
    CHECK(!ReadBrushFile(R"({"kind": "rm_engine.brush", "format": 9, "brush": {}})", &err));
    CHECK(!ReadBrushFile(R"({"kind": "rm_engine.brush", "format": 1})", &err));
    // 欄が足りない・おかしい値: 既定と、収めた値。
    const auto odd = ReadBrushFile(R"({"kind": "rm_engine.brush", "format": 1, "brush": {"size": 9999, "name": "", "extra": 1}})", &err);
    CHECK(odd && odd->brush.size == 500.f && odd->brush.name == "筆" && odd->brush.opacity == 100);
}

// 筆の線の見本: 線が出る・平たい筆も・囲んで塗るは中が塗られる。
RM_TEST(IllustBrushPreview) {
    for (const char* id : {"pen", "gpen", "fudepen", "marker", "lassofill", "pencil", "colorpencil", "crayon", "airbrush", "spray", "watercolor",
                           "oil", "blend", "blur", "smudge", "scatter_leaf", "scatter_star", "scatter_petal", "scatter_grass"}) {
        paint::Raster img(120, 30);
        RenderBrushPreview(*DefaultBrush(id, false), img, {0, 0, 0, 255});
        int inked = 0;
        for (int y = 0; y < img.Height(); ++y) {
            for (int x = 0; x < img.Width(); ++x) inked += img.At(x, y).a > 0;
        }
        CHECK(inked > 60);
        if (std::string_view(id) == "lassofill") CHECK(img.At(60, 15).a == 255);
    }
}


// 紙の目と混ざりの筆 (P3): 筆の値が核の筆先・混ぜ方になる・止めていても濃くなる。
RM_TEST(IllustBrushesTextureAndMix) {
    const Brush& pencil = *DefaultBrush("pencil", false);
    const paint::TipStyle ps = TipStyleOf(pencil, 1);
    CHECK(ps.grain == paint::GrainKind::Drawing && ps.grainAmount > 0.f && !ps.Plain());
    CHECK(TipStyleOf(*DefaultBrush("spray", false), 1).sprayCount > 0);
    CHECK(TipStyleOf(*DefaultBrush("pen", false), 1).Plain());
    CHECK(StrokeShapeOf(*DefaultBrush("spray", false)).spacing == 0.5f);
    paint::MixMode mode{};
    CHECK(MixingBrush(*DefaultBrush("smudge", false), false, &mode) && mode == paint::MixMode::Smudge);
    CHECK(MixingBrush(*DefaultBrush("blur", false), false, &mode) && mode == paint::MixMode::Blur);
    CHECK(MixingBrush(*DefaultBrush("blend", false), false, &mode) && mode == paint::MixMode::Blend);
    CHECK(MixingBrush(*DefaultBrush("oil", false), false, &mode) && mode == paint::MixMode::Pickup);
    CHECK(!MixingBrush(*DefaultBrush("watercolor", false), false));
    CHECK(!MixingBrush(*DefaultBrush("smudge", false), true));  // (消しゴムでは混ぜない)

    // エアブラシ: 押したまま止めていると濃くなる。
    auto airbrush = [](float holdSeconds) {
        paint::Raster r(100, 100);
        paint::MaskedPaint painter;
        BrushStroke stroke;
        paint::MaskedPaint::Paint how;
        stroke.Begin(*DefaultBrush("airbrush", false), painter, &r, how, 1.f, 5u);
        stroke.Add({50, 50, 1.f});
        for (int i = 0; i < 30; ++i) stroke.Hold(holdSeconds / 30.f);
        stroke.Finish();
        (void)painter.End();
        return r.At(50, 50).a;
    };
    CHECK(airbrush(1.f) > airbrush(0.f) + 30);
    // 止めていても濃くならない筆は変わらない。
    paint::Raster a(40, 40), b(40, 40);
    for (paint::Raster* r : {&a, &b}) {
        paint::MaskedPaint painter;
        BrushStroke stroke;
        stroke.Begin(*DefaultBrush("pen", false), painter, r, {}, 1.f, 5u);
        stroke.Add({20, 20, 1.f});
        if (r == &b) stroke.Hold(1.f);
        stroke.Finish();
        (void)painter.End();
    }
    CHECK(a == b);

    // .rmbrush に新しい欄も入る。
    std::string err;
    const auto back = ReadBrushFile(BrushFileText(*DefaultBrush("watercolor", false), false), &err);
    CHECK(back && back->brush.mix.wetEdge == DefaultBrush("watercolor", false)->mix.wetEdge && back->brush.texture.grain == PaperGrain::Watercolor);
}

// 散布の筆 (P3b): 用意した形で描ける・形が「画像」は読んだ絵で (無ければ何も置かない)・.rmbrush に画像も入る。
RM_TEST(IllustBrushesScatter) {
    CHECK(BuiltinScatterImage(ScatterShape::Leaf) && BuiltinScatterImage(ScatterShape::Leaf)->Width() == 128);
    CHECK(BuiltinScatterImage(ScatterShape::Leaf) == BuiltinScatterImage(ScatterShape::Leaf));  // (1 度だけ作る)
    CHECK(!BuiltinScatterImage(ScatterShape::None) && !BuiltinScatterImage(ScatterShape::Image));
    auto draw = [](const Brush& b, const paint::Raster* image) {
        paint::Raster r(200, 80);
        paint::MaskedPaint painter;
        BrushStroke stroke;
        paint::MaskedPaint::Paint how;
        how.color = {40, 160, 40, 255};
        stroke.Begin(b, painter, &r, how, 1.f, 3u, image);
        for (int x = 20; x <= 180; x += 4) stroke.Add({static_cast<float>(x), 40.f, 1.f});
        stroke.Finish();
        (void)painter.End();
        int inked = 0, greenish = 0;
        for (int y = 0; y < r.Height(); ++y) {
            for (int x = 0; x < r.Width(); ++x) {
                const paint::Rgba8 p = r.At(x, y);
                inked += p.a > 0;
                greenish += p.a > 0 && p.g > p.r && p.g > p.b;
            }
        }
        return std::pair{inked, greenish};
    };
    const auto [leafInk, leafGreen] = draw(*DefaultBrush("scatter_leaf", false), nullptr);
    CHECK(leafInk > 300 && leafGreen > leafInk * 9 / 10);  // (描く色のまわりの色で塗る)
    Brush img = *DefaultBrush("scatter_star", false);
    img.scatter.shape = ScatterShape::Image;
    CHECK(draw(img, nullptr).first == 0);  // (画像が無い)
    paint::Raster red(16, 16, {255, 0, 0, 255});
    CHECK(draw(img, &red).first > 300 && draw(img, &red).second > 300);  // (描く色で塗る)
    img.scatter.color = ScatterColor::Image;
    img.scatter.lightJitter = 0;
    CHECK(draw(img, &red).first > 300 && draw(img, &red).second == 0);  // (画像の色のまま: 赤)
    // 散布の筆は混ぜない (色を拾うがあっても)。
    img.mix.pickup = 80;
    CHECK(draw(img, &red).first > 300);
    // .rmbrush: 画像と名前も入る。
    img.scatter.image = "iVBORw0KGgo=";
    img.scatter.imageName = "leaf.png";
    std::string err;
    const auto back = ReadBrushFile(BrushFileText(img, false), &err);
    CHECK(back && back->brush.scatter.image == img.scatter.image && back->brush.scatter.imageName == "leaf.png" &&
          back->brush.scatter.shape == ScatterShape::Image && back->brush.scatter.color == ScatterColor::Image);
}
