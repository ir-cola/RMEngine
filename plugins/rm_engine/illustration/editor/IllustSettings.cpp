#include "rm_engine/illustration/editor/IllustSettings.h"

#include "core/reflect/Data.h"

#include <algorithm>

namespace rm::illustration {

std::vector<paint::CurvePoint> CurveOf(const IllustSettings& s) {
    std::vector<paint::CurvePoint> pts;
    for (const PressurePoint& p : s.curve) pts.push_back({p.x, p.y});
    return paint::NormalizeCurve(std::move(pts));
}

void SetCurve(IllustSettings& s, const std::vector<paint::CurvePoint>& points) {
    s.curve.clear();
    for (const paint::CurvePoint& p : paint::NormalizeCurve(points)) s.curve.push_back({p.x, p.y});
}

size_t UndoBytes(const IllustSettings& s) { return static_cast<size_t>(std::clamp(s.undoMB, kUndoMinMB, kUndoMaxMB)) << 20; }

std::optional<PenReading> LegacyPenReading(const json::Value& hubDoc) {
    const json::Value& v = hubDoc.Get("options").Get("penInput");
    if (!v.IsString()) return std::nullopt;
    const std::string& s = v.AsString();
    if (s == "Auto") return PenReading::Auto;
    if (s == "WindowsInk") return PenReading::WindowsInk;
    if (s == "WinTab") return PenReading::WinTab;
    return std::nullopt;
}

std::vector<paint::GradientStop> GradientStops(GradientColors mode, const Color& draw, const Color& sub, const GradientSet* set) {
    auto stop = [](float pos, const Color& c, float a) { return paint::GradientStop{pos, c.r, c.g, c.b, a}; };
    if (mode == GradientColors::Set && set && !set->points.empty()) {
        std::vector<paint::GradientStop> out;
        for (const GradientPoint& p : set->points) out.push_back(stop(std::clamp(p.pos, 0.f, 100.f) / 100.f, p.color, p.color.a));
        return out;
    }
    if (mode == GradientColors::ToTransparent) return {stop(0, draw, draw.a), stop(1, draw, 0.f)};
    return {stop(0, draw, draw.a), stop(1, sub, sub.a)};
}

GradientSet GradientSetFromColors(const Color& draw, const Color& sub) {
    GradientSet s;
    s.points = {{0.f, draw}, {100.f, sub}};
    return s;
}

std::optional<ToolPressure> LegacyToolPressure(const json::Value& toolJson, ToolPressure base) {
    bool any = false;
    if (const json::Value* v = toolJson.Find("pressureSize"); v && v->IsBool()) {
        base.size = v->AsBool();
        any = true;
    }
    if (const json::Value* v = toolJson.Find("minSize"); v && v->IsNumber()) {
        base.minSize = static_cast<int>(std::clamp<int64_t>(v->AsInt(), 0, 100));
        any = true;
    }
    if (const json::Value* v = toolJson.Find("pressureOpacity"); v && v->IsBool()) {
        base.opacity = v->AsBool();
        any = true;
    }
    if (!any) return std::nullopt;
    return base;
}

bool PrepareBrushes(IllustSettings& s) {
    const bool fresh = s.penBrushes.empty() && s.eraserBrushes.empty() && s.givenBrushes.empty();
    GiveNewBrushes(s.penBrushes, s.givenBrushes, false);
    GiveNewBrushes(s.eraserBrushes, s.givenBrushes, true);
    // (自分で全部消していたら、用意した最初の筆を 1 本: 一覧は空にしない)
    if (s.penBrushes.empty()) s.penBrushes.push_back(DefaultBrushes(false).front());
    if (s.eraserBrushes.empty()) s.eraserBrushes.push_back(DefaultBrushes(true).front());
    s.penBrush = std::clamp(s.penBrush, 0, static_cast<int>(s.penBrushes.size()) - 1);
    s.eraserBrush = std::clamp(s.eraserBrush, 0, static_cast<int>(s.eraserBrushes.size()) - 1);
    return fresh;
}

void MigrateBrushes(IllustSettings& s, const json::Value& settingsDoc, const json::Value& toolsView) {
    for (const bool eraser : {false, true}) {
        std::vector<Brush>& list = eraser ? s.eraserBrushes : s.penBrushes;
        const char* key = eraser ? "eraser" : "pen";
        auto it = std::find_if(list.begin(), list.end(), [&](const Brush& b) { return b.builtin == key; });
        if (it == list.end()) continue;
        Brush& b = *it;
        // 道具の設定 (太さ・不透明度・濃度・硬さ・線の補正: 名前が同じ欄だけ読む。ほかの欄は捨てる)。
        if (const json::Value& t = toolsView.Get(key); t.IsObject()) {
            reflect::Unknowns ignore;
            for (const char* field : {"size", "opacity", "density", "hardness", "correction"}) {
                if (const json::Value* v = t.Find(field)) {
                    json::Value one = json::Value::MakeObject();
                    one.Set(field, *v);
                    reflect::Load(b, one, &ignore);
                }
            }
            if (const auto tp = LegacyToolPressure(t, b.pressure)) b.pressure = *tp;
        }
        // 前の版のイラストの設定の「道具の筆圧」(こちらが新しい)。
        if (const json::Value& tp = settingsDoc.Get(key); tp.IsObject()) {
            reflect::Unknowns ignore;
            reflect::Load(b.pressure, tp, &ignore);
        }
    }
}

Brush& CurrentBrush(IllustSettings& s, bool eraser) {
    std::vector<Brush>& list = eraser ? s.eraserBrushes : s.penBrushes;
    const int i = eraser ? s.eraserBrush : s.penBrush;
    return list[static_cast<size_t>(std::clamp(i, 0, static_cast<int>(list.size()) - 1))];
}

}  // namespace rm::illustration
