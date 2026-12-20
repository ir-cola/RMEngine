#include "rm_engine/illustration/editor/Brushes.h"

#include "base/Json.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "editor/lang/Lang.h"

#include <algorithm>

namespace rm::illustration {

using editor::Tr;
using editor::TrKey;

namespace {

Brush Make(const char* builtin, const wchar_t* title, float size, int hardness, ToolPressure pressure) {
    Brush b;
    b.builtin = builtin;
    b.name = WideToUtf8(title);
    b.size = size;
    b.hardness = hardness;
    b.pressure = pressure;
    return b;
}

LineCorrection Taper(float length, int stabilizer = 5) {
    LineCorrection c;
    c.stabilizer = stabilizer;
    c.taper = true;
    c.taperLength = length;
    return c;
}

std::vector<Brush> PenBrushes() {
    constexpr ToolPressure kNoPressure{false, 100, false};
    std::vector<Brush> v;
    v.push_back(Make("pen", TrKey(L"ペン"), 6.f, 90, {true, 10, false}));
    {
        Brush b = Make("gpen", TrKey(L"G ペン"), 8.f, 100, {true, 5, false});
        b.correction = Taper(30.f, 8);
        v.push_back(b);
    }
    {
        Brush b = Make("kabura", TrKey(L"カブラペン"), 6.f, 100, {true, 25, false});
        b.correction = Taper(20.f, 8);
        v.push_back(b);
    }
    {
        Brush b = Make("maru", TrKey(L"丸ペン"), 3.f, 100, {true, 40, false});
        b.correction = Taper(15.f, 8);
        v.push_back(b);
    }
    v.push_back(Make("milli", TrKey(L"ミリペン"), 4.f, 100, kNoPressure));
    {
        Brush b = Make("fudepen", TrKey(L"筆ペン"), 14.f, 95, {true, 3, false});
        b.correction = Taper(80.f, 10);
        b.dry = 60;
        v.push_back(b);
    }
    {
        Brush b = Make("marker", TrKey(L"マーカー"), 16.f, 85, kNoPressure);
        b.tip = TipShape::Flat;
        b.angle = 45;
        b.roundness = 35;
        b.opacity = 75;
        v.push_back(b);
    }
    v.push_back(Make("beta", TrKey(L"ベタ用のペン"), 60.f, 100, kNoPressure));
    {
        Brush b = Make("lassofill", TrKey(L"塗りつぶしペン"), 6.f, 100, kNoPressure);
        b.kind = BrushKind::LassoFill;
        b.correction.stabilizer = 0;
        v.push_back(b);
    }
    // 紙の目と混ざりの筆 (P3。2026-12-20。NEXT_DESIGN 17-e)。
    {
        Brush b = Make("pencil", TrKey(L"鉛筆"), 4.f, 70, {true, 60, true});
        b.texture.grain = PaperGrain::Drawing;
        b.texture.grainStrength = 70;
        b.opacity = 90;
        v.push_back(b);
    }
    {
        Brush b = Make("colorpencil", TrKey(L"色鉛筆"), 7.f, 50, {true, 70, true});
        b.texture.grain = PaperGrain::Drawing;
        b.texture.grainStrength = 80;
        b.opacity = 85;
        b.density = 60;
        v.push_back(b);
    }
    {
        Brush b = Make("crayon", TrKey(L"クレヨン・パステル"), 24.f, 60, {true, 50, true});
        b.texture.grain = PaperGrain::Rough;
        b.texture.grainStrength = 85;
        b.texture.grainScale = 150;
        b.dry = 15;
        v.push_back(b);
    }
    {
        Brush b = Make("airbrush", TrKey(L"エアブラシ"), 80.f, 0, {false, 100, true});
        b.density = 8;
        b.buildUp = true;
        b.correction.stabilizer = 0;
        v.push_back(b);
    }
    {
        Brush b = Make("spray", TrKey(L"スプレー"), 60.f, 100, {false, 100, true});
        b.texture.spray = true;
        b.texture.sprayCount = 24;
        b.texture.spraySize = 5;
        b.spacing = 50;
        b.buildUp = true;
        b.correction.stabilizer = 0;
        v.push_back(b);
    }
    {
        Brush b = Make("watercolor", TrKey(L"水彩筆"), 30.f, 40, {true, 30, false});
        b.opacity = 60;
        b.mix.underMix = 30;
        b.mix.wetEdge = 60;
        b.texture.grain = PaperGrain::Watercolor;
        b.texture.grainStrength = 25;
        v.push_back(b);
    }
    {
        Brush b = Make("oil", TrKey(L"厚塗り"), 24.f, 80, {true, 40, false});
        b.mix.pickup = 50;
        v.push_back(b);
    }
    {
        Brush b = Make("blend", TrKey(L"色混ぜ"), 30.f, 30, {false, 100, true});
        b.kind = BrushKind::Blend;
        b.opacity = 60;
        b.correction.stabilizer = 0;
        v.push_back(b);
    }
    {
        Brush b = Make("blur", TrKey(L"ぼかし"), 40.f, 0, {false, 100, true});
        b.kind = BrushKind::Blur;
        b.opacity = 60;
        b.correction.stabilizer = 0;
        v.push_back(b);
    }
    {
        Brush b = Make("smudge", TrKey(L"指先"), 20.f, 30, {false, 100, true});
        b.kind = BrushKind::Smudge;
        b.opacity = 80;
        b.correction.stabilizer = 0;
        v.push_back(b);
    }
    // 散布 (P3b。2026-12-20)。形は描く色で塗る (緑の葉なら描く色を緑に)。
    auto scatter = [&](const char* id, const wchar_t* title, ScatterShape shape, float size, int spacing, int spread, int sizeJitter, int angleJitter,
                       int hue, int light) {
        Brush b = Make(id, title, size, 100, {true, 50, false});
        b.scatter.shape = shape;
        b.scatter.spread = spread;
        b.scatter.sizeJitter = sizeJitter;
        b.scatter.angleJitter = angleJitter;
        b.scatter.hueJitter = hue;
        b.scatter.lightJitter = light;
        b.spacing = spacing;
        b.correction.stabilizer = 0;
        v.push_back(b);
    };
    scatter("scatter_leaf", TrKey(L"散布 (葉)"), ScatterShape::Leaf, 30.f, 70, 120, 50, 180, 6, 30);
    scatter("scatter_star", TrKey(L"散布 (星)"), ScatterShape::Star, 20.f, 90, 180, 70, 40, 0, 20);
    scatter("scatter_petal", TrKey(L"散布 (花びら)"), ScatterShape::Petal, 24.f, 80, 150, 50, 180, 4, 25);
    scatter("scatter_grass", TrKey(L"散布 (草)"), ScatterShape::Grass, 40.f, 20, 60, 45, 20, 4, 30);
    return v;
}

std::vector<Brush> EraserBrushes() {
    constexpr ToolPressure kNoPressure{false, 100, false};
    std::vector<Brush> v;
    v.push_back(Make("eraser", TrKey(L"消しゴム"), 20.f, 80, kNoPressure));
    v.push_back(Make("eraser_hard", TrKey(L"硬い消しゴム"), 10.f, 100, kNoPressure));
    {
        Brush b = Make("eraser_soft", TrKey(L"柔らかい消しゴム"), 60.f, 0, kNoPressure);
        b.density = 40;
        v.push_back(b);
    }
    v.push_back(Make("eraser_rough", TrKey(L"ざっくり消しゴム"), 120.f, 70, kNoPressure));
    {
        Brush b = Make("eraser_lasso", TrKey(L"囲んで消す"), 6.f, 100, kNoPressure);
        b.kind = BrushKind::LassoFill;
        b.correction.stabilizer = 0;
        v.push_back(b);
    }
    return v;
}

}  // namespace

std::vector<Brush> DefaultBrushes(bool eraser) { return eraser ? EraserBrushes() : PenBrushes(); }

const Brush* DefaultBrush(std::string_view builtin, bool eraser) {
    static const std::vector<Brush> pens = PenBrushes(), erasers = EraserBrushes();
    const std::vector<Brush>& list = eraser ? erasers : pens;
    for (const Brush& b : list) {
        if (!builtin.empty() && b.builtin == builtin) return &b;
    }
    return nullptr;
}

bool GiveNewBrushes(std::vector<Brush>& list, std::vector<std::string>& given, bool eraser) {
    bool added = false;
    for (Brush& b : DefaultBrushes(eraser)) {
        if (std::find(given.begin(), given.end(), b.builtin) != given.end()) continue;
        given.push_back(b.builtin);
        list.push_back(std::move(b));
        added = true;
    }
    return added;
}

std::wstring BrushTitle(const Brush& b, bool eraser) {
    if (const Brush* d = DefaultBrush(b.builtin, eraser); d && d->name == b.name) return Tr(Utf8ToWide(b.name));
    return Utf8ToWide(b.name);
}

std::string UniqueBrushName(const std::vector<Brush>& list, const std::string& base) {
    auto used = [&](const std::string& n) { return std::any_of(list.begin(), list.end(), [&](const Brush& b) { return b.name == n; }); };
    const std::string root = base.empty() ? std::string("筆") : base;
    if (!used(root)) return root;
    for (int i = 2;; ++i) {
        std::string n = root + " " + std::to_string(i);
        if (!used(n)) return n;
    }
}

std::string BrushFileText(const Brush& b, bool eraser) {
    Brush copy = b;
    copy.builtin.clear();
    json::Value doc = json::Value::MakeObject();
    doc.Set("kind", json::Value(kBrushFileKind));
    doc.Set("format", json::Value(1));
    doc.Set("tool", json::Value(eraser ? "eraser" : "pen"));
    doc.Set("brush", reflect::Save(copy));
    return json::Write(doc, true);
}

std::optional<BrushFile> ReadBrushFile(std::string_view text, std::string* error) {
    auto fail = [&](const char* why) -> std::optional<BrushFile> {
        if (error) *error = why;
        return std::nullopt;
    };
    const auto doc = json::Parse(text);
    if (!doc || !doc->IsObject()) return fail("JSON として読めません");
    if (doc->Get("kind").AsString() != kBrushFileKind) return fail("筆のファイル (rm_engine.brush) ではありません");
    if (doc->Get("format").AsInt() > 1) return fail("新しい版のエンジンで作られた筆です");
    const json::Value& body = doc->Get("brush");
    if (!body.IsObject()) return fail("筆の中身がありません");
    BrushFile f;
    f.eraser = doc->Get("tool").AsString() == "eraser";
    reflect::Unknowns ignore;
    reflect::Load(f.brush, body, &ignore);
    f.brush.builtin.clear();
    f.brush.size = std::clamp(f.brush.size, 1.f, 500.f);
    if (f.brush.name.empty()) f.brush.name = "筆";
    return f;
}

std::string BrushFileName(const std::string& name) {
    std::string out;
    for (const char ch : name) out += std::string_view("\\/:*?\"<>|").find(ch) != std::string_view::npos ? '_' : ch;
    return out.empty() ? std::string("brush") : out;
}

}  // namespace rm::illustration
