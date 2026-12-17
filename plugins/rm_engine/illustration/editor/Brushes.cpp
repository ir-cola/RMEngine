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
