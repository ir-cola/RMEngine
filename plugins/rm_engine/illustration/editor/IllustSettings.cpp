#include "rm_engine/illustration/editor/IllustSettings.h"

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

}  // namespace rm::illustration
