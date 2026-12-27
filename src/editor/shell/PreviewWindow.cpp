#include "editor/shell/PreviewWindow.h"

#include "editor/lang/Lang.h"
#include "editor/shell/EditorScreen.h"
#include "editor/widgets/Theme.h"

namespace rm::editor {

bool PreviewWindow::Open(const PreviewView::WindowRect& rect, HWND owner) {
    platform::WindowDesc d;
    d.title = Tr(L"プレビュー");
    d.widthDip = 640;
    d.heightDip = 480;
    d.minWidthDip = 260;
    d.minHeightDip = 200;
    d.owner = owner;
    d.captionRgb = theme::CaptionRgb;
    d.darkCaption = !theme::IsLight;
    if (rect.w > 0) {
        d.hasRect = true;
        d.x = rect.x;
        d.y = rect.y;
        d.w = rect.w;
        d.h = rect.h;
    }
    if (!CreateScreenWindow(d, SW_SHOW)) return false;
    Rect();
    return true;
}

PreviewView::WindowRect PreviewWindow::Rect() {
    RECT r{};
    if (Hwnd() && !IsIconic(Hwnd()) && !IsZoomed(Hwnd()) && GetWindowRect(Hwnd(), &r)) rect_ = {r.left, r.top, r.right - r.left, r.bottom - r.top};
    return rect_;
}

void PreviewWindow::OnLookChanged() {
    SetTitle(Tr(L"プレビュー"));
    ScreenWindow::OnLookChanged();
}

void PreviewWindow::OnFrame(ui::Context& c, float width, float height) { editor_.DrawPreviewWindow(c, width, height, *this); }

void PreviewWindow::OnCloseRequested() { editor_.ReturnPreview(); }

}  // namespace rm::editor
