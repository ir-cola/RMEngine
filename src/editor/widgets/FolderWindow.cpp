#include "editor/widgets/FolderWindow.h"

#include <algorithm>

namespace rm::editor::w {

using ui::Rect;

FolderWindowLayout LayoutFolderWindow(float w, float h, int tabCount) {
    FolderWindowLayout l;
    l.tabCount = std::clamp(tabCount, 1, kFolderMaxTabs);
    const float n = static_cast<float>(l.tabCount);
    const float tabW = std::clamp((w - kFolderTabGap * (n - 1)) / n, 60.f, 150.f);
    for (int i = 0; i < l.tabCount; ++i) l.tabs[i] = {(tabW + kFolderTabGap) * static_cast<float>(i), 0, tabW, kFolderTabH};
    l.body = {0, kFolderTabH, w, std::max(0.f, h - kFolderTabH)};
    l.close = {l.body.Right() - 34, l.body.y + 6, 26, 24};
    l.grip = {l.body.x, l.body.y, std::max(0.f, l.close.x - l.body.x - 4), 34};
    l.content = {l.body.x + 4, l.grip.Bottom(), std::max(0.f, l.body.w - 8), std::max(0.f, l.body.Bottom() - l.grip.Bottom() - 8)};
    return l;
}

std::vector<ToolRoundRect> FolderWindowShape(float w, float h, int tabCount) {
    const FolderWindowLayout l = LayoutFolderWindow(w, h, tabCount);
    std::vector<ToolRoundRect> parts{{l.body, kFolderBodyRadius}};
    // (各タブはシートの奥まで届く: タブ自身の下の丸い角はそこに隠れる)
    for (int i = 0; i < l.tabCount; ++i) {
        const Rect& t = l.tabs[i];
        parts.push_back({{t.x, t.y, t.w, t.h + kFolderBodyRadius * 2}, kFolderTabRadius});
    }
    return parts;
}

ToolHit HitFolderWindow(const FolderWindowLayout& l, float x, float y) {
    constexpr float kEdge = 6;
    if (l.close.Contains(x, y)) return ToolHit::Client;
    for (int i = 0; i < l.tabCount; ++i) {
        if (l.tabs[i].Contains(x, y)) return ToolHit::Client;
    }
    if (y < l.body.y) return ToolHit::Nowhere;  // (タブの間と右: ウィンドウではない)
    const bool left = x < l.body.x + kEdge, right = x >= l.body.Right() - kEdge, bottom = y >= l.body.Bottom() - kEdge;
    const bool top = y < l.body.y + 4 && l.tabCount > 0 && x > l.tabs[l.tabCount - 1].Right();
    if (bottom && left) return ToolHit::BottomLeft;
    if (bottom && right) return ToolHit::BottomRight;
    if (top && right) return ToolHit::TopRight;
    if (bottom) return ToolHit::Bottom;
    if (left) return ToolHit::Left;
    if (right) return ToolHit::Right;
    if (top) return ToolHit::Top;
    if (l.grip.Contains(x, y)) return ToolHit::Caption;
    return ToolHit::Client;
}

void UseFolderWindowShape(ToolWindowSpec& spec, int tabCount) {
    spec.shape = [tabCount](float w, float h) { return FolderWindowShape(w, h, tabCount); };
    spec.hit = [tabCount](float x, float y, float w, float h) { return HitFolderWindow(LayoutFolderWindow(w, h, tabCount), x, y); };
}

}  // namespace rm::editor::w
