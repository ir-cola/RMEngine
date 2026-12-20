#include "rm_engine/illustration/editor/Picture.h"

#include "base/Base64.h"
#include "rm_engine/illustration/editor/BrushSize.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace rm::illustration {

int Picture::IndexOf(uint64_t id) const {
    for (size_t i = 0; i < layers.size(); ++i) {
        if (layers[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

Layer* Picture::Find(uint64_t id) {
    const int i = IndexOf(id);
    return i < 0 ? nullptr : &layers[static_cast<size_t>(i)];
}

const Layer* Picture::Find(uint64_t id) const {
    const int i = IndexOf(id);
    return i < 0 ? nullptr : &layers[static_cast<size_t>(i)];
}

Picture NewPicture(int width, int height, std::string paperName, std::string layerName) {
    Picture pic;
    pic.width = std::clamp(width, 1, paint::Raster::kMaxSide);
    pic.height = std::clamp(height, 1, paint::Raster::kMaxSide);
    Layer paper;
    paper.id = pic.NewId();
    paper.info.name = std::move(paperName);
    paper.pixels = std::make_shared<paint::Raster>(pic.width, pic.height, paint::Rgba8{255, 255, 255, 255});
    Layer top;
    top.id = pic.NewId();
    top.info.name = std::move(layerName);
    top.pixels = std::make_shared<paint::Raster>(pic.width, pic.height);
    pic.current = top.id;
    pic.layers.push_back(std::move(paper));
    pic.layers.push_back(std::move(top));
    return pic;
}

Picture PictureFromRaster(paint::Raster raster, std::string layerName) {
    Picture pic;
    pic.width = raster.Width();
    pic.height = raster.Height();
    Layer l;
    l.id = pic.NewId();
    l.info.name = std::move(layerName);
    l.pixels = std::make_shared<paint::Raster>(std::move(raster));
    pic.current = l.id;
    pic.layers.push_back(std::move(l));
    return pic;
}

std::optional<std::string> SavePicture(const Picture& pic, const EncodePng& encode, std::string* error) {
    json::Value doc = pic.doc.IsObject() ? pic.doc : json::Value::MakeObject();
    doc.Set("kind", kIllustKind);
    doc.Set("format", kIllustFormat);
    doc.Set("width", pic.width);
    doc.Set("height", pic.height);
    doc.Set("dpi", pic.dpi);
    doc.Set("current", pic.current);
    json::Value layers = json::Value::MakeArray();
    for (const Layer& l : pic.layers) {
        json::Value o = l.extra.IsObject() ? l.extra : json::Value::MakeObject();
        o.Set("id", l.id);
        o.Set("info", reflect::Save(reflect::TypeOf<LayerInfo>(), &l.info, &l.infoUnknowns));
        const auto png = l.pixels ? encode(*l.pixels) : std::nullopt;
        if (!png) {
            if (error) *error = std::format("レイヤー「{}」を PNG にできませんでした", l.info.name);
            return std::nullopt;
        }
        o.Set("png", EncodeBase64(*png));
        layers.Push(std::move(o));
    }
    doc.Set("layers", std::move(layers));
    return json::Write(doc, false);
}

std::optional<Picture> LoadPicture(std::string_view bytes, const DecodePng& decode, std::string* error, std::vector<std::string>* warnings) {
    auto fail = [&](std::string why) -> std::optional<Picture> {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    json::ParseError pe;
    auto doc = json::Parse(bytes, &pe);
    if (!doc || !doc->IsObject()) return fail("JSON として読めません");
    if (doc->Get("kind").AsString() != kIllustKind) return fail("絵のファイル (.rmillust) ではありません");
    if (doc->Get("format").AsInt(0) > kIllustFormat) return fail("新しい版の RM Engine で保存された絵です (この版では開けません)");
    Picture pic;
    pic.width = static_cast<int>(doc->Get("width").AsInt(0));
    pic.height = static_cast<int>(doc->Get("height").AsInt(0));
    if (pic.width < 1 || pic.height < 1 || pic.width > paint::Raster::kMaxSide || pic.height > paint::Raster::kMaxSide) {
        return fail(std::format("絵の大きさ {} x {} は扱えません", pic.width, pic.height));
    }
    pic.dpi = static_cast<int>(std::clamp<int64_t>(doc->Get("dpi").AsInt(kDefaultDpi), kMinDpi, kMaxDpi));
    for (const json::Value& o : doc->Get("layers").Items()) {
        if (!o.IsObject()) continue;
        Layer l;
        l.id = static_cast<uint64_t>(o.Get("id").AsInt(0));
        if (l.id == 0 || pic.Find(l.id)) l.id = 0;  // (無い・重なる: 後で振り直す)
        reflect::Warnings w;
        reflect::Load(reflect::TypeOf<LayerInfo>(), &l.info, o.Get("info"), &l.infoUnknowns, &w);
        l.info.opacity = std::clamp(RoundTenth(l.info.opacity), 0.f, 100.f);  // (0.1 の桁: PaintSettings.h)
        if (warnings) {
            for (auto& s : w) warnings->push_back(std::move(s));
        }
        l.extra = o;
        l.extra.Erase("id");
        l.extra.Erase("info");
        l.extra.Erase("png");
        std::optional<paint::Raster> raster;
        if (const auto png = DecodeBase64(o.Get("png").AsString())) {
            raster = decode(std::string_view(reinterpret_cast<const char*>(png->data()), png->size()));
        }
        if (!raster || raster->Width() != pic.width || raster->Height() != pic.height) {
            if (warnings) warnings->push_back(std::format("レイヤー「{}」の絵を読めなかったので、透明にしました", l.info.name));
            raster = paint::Raster(pic.width, pic.height);
        }
        l.pixels = std::make_shared<paint::Raster>(std::move(*raster));
        pic.layers.push_back(std::move(l));
    }
    if (pic.layers.empty()) return fail("レイヤーが 1 枚もありません");
    for (const Layer& l : pic.layers) pic.nextId = std::max(pic.nextId, l.id + 1);
    for (Layer& l : pic.layers) {
        if (l.id == 0) l.id = pic.NewId();
    }
    pic.current = static_cast<uint64_t>(doc->Get("current").AsInt(0));
    if (!pic.Find(pic.current)) pic.current = pic.layers.back().id;
    pic.doc = std::move(*doc);
    pic.doc.Erase("layers");  // (大きい: 持っておかない。書くときに作り直す)
    return pic;
}

std::unique_ptr<ICommand> MakePixelsCommand(std::string label, std::function<Layer*()> find, paint::TileEdit edit,
                                            std::function<void(paint::IRect)> applied) {
    auto e = std::make_shared<const paint::TileEdit>(std::move(edit));
    const size_t bytes = e->Bytes();
    auto apply = [find = std::move(find), applied = std::move(applied), e](bool after) {
        Layer* l = find();
        if (!l || !l->pixels) return;
        e->Apply(*l->pixels, after);
        if (applied) applied(e->Bounds().Intersect(l->pixels->Bounds()));
    };
    return std::make_unique<FnCommand>(std::move(label), [apply] { apply(true); }, [apply] { apply(false); }, bytes);
}

void Composite(const Picture& pic, paint::Raster& out, paint::IRect r, const LayerOverride* over) {
    r = r.Intersect(out.Bounds());
    for (int y = r.y0; y < r.y1; ++y) std::fill(out.Row(y) + static_cast<size_t>(r.x0) * 4, out.Row(y) + static_cast<size_t>(r.x1) * 4, uint8_t{0});
    for (const Layer& l : pic.layers) {
        if (!l.info.visible || l.info.opacity <= 0 || !l.pixels) continue;
        const paint::Raster* px = over && over->layer == l.id && over->pixels && over->pixels->Width() == l.pixels->Width() &&
                                          over->pixels->Height() == l.pixels->Height()
                                      ? over->pixels
                                      : l.pixels.get();
        if (const auto tone = ToneStyleOf(l.info, pic.dpi)) {
            paint::ToneOver(out, *px, *tone, l.info.opacity / 100.f, r);
        } else {
            paint::CompositeOver(out, *px, l.info.opacity / 100.f, r);
        }
    }
}

std::optional<paint::ToneStyle> ToneStyleOf(const LayerInfo& info, int dpi) {
    const LayerTone& t = info.tone;
    paint::ToneStyle s;
    switch (t.kind) {
        case ToneKind::None: return std::nullopt;
        case ToneKind::Dot: s.kind = paint::HalftoneKind::Dot; break;
        case ToneKind::Square: s.kind = paint::HalftoneKind::Square; break;
        case ToneKind::Line: s.kind = paint::HalftoneKind::Line; break;
        case ToneKind::Cross: s.kind = paint::HalftoneKind::Cross; break;
        case ToneKind::Sand: s.kind = paint::HalftoneKind::Sand; break;
    }
    s.period = t.unit == ToneUnit::Lpi ? paint::HalftonePeriod(static_cast<float>(dpi), t.lpi) : std::max(paint::kMinHalftonePeriod, t.pixels);
    s.angle = t.angle;
    s.density = std::clamp(t.density / 100.f, 0.f, 1.f);
    auto byte = [](float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)); };
    s.ink = {byte(t.color.r), byte(t.color.g), byte(t.color.b), 255};
    return s;
}

paint::Raster LayerLook(const Layer& layer, int dpi) {
    if (!layer.pixels) return {};
    if (const auto tone = ToneStyleOf(layer.info, dpi)) return paint::ToneRaster(*layer.pixels, *tone);
    return *layer.pixels;
}

paint::Raster Flatten(const Picture& pic) {
    paint::Raster out(pic.width, pic.height);
    Composite(pic, out, out.Bounds());
    return out;
}

}  // namespace rm::illustration
