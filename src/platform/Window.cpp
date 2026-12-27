#include "platform/Window.h"

#include <dwmapi.h>
#include <shellscalingapi.h>

#include <algorithm>

#include "resource.h"

namespace rm::platform {

namespace {

constexpr wchar_t kClassName[] = L"RMEngineWindow";

void RegisterClassOnce(WNDPROC proc) {
    static bool done = false;
    if (done) return;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(0x1B, 0x1C, 0x1F));
    wc.lpszClassName = kClassName;
    wc.hIcon = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                             GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    wc.hIconSm = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                               GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    RegisterClassExW(&wc);
    done = true;
}

DWORD StyleFor(const WindowDesc& d) {
    if (d.frameless) return WS_POPUP | WS_THICKFRAME;  // (THICKFRAME: 縁でサイズを変えられる。枠そのものは取り去る: WM_NCCALCSIZE)
    if (d.tool) return WS_OVERLAPPEDWINDOW & ~WS_MINIMIZEBOX;
    return d.resizable ? WS_OVERLAPPEDWINDOW : (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX);
}

DWORD ExStyleFor(const WindowDesc& d) { return d.tool ? WS_EX_TOOLWINDOW : 0; }

// 作業領域 wa の真ん中に置く窓の矩形 (枠こみ。中が widthDip x heightDip。入らなければ縮める)。
RECT CenteredFrame(const WindowDesc& d, int widthDip, int heightDip, const RECT& wa, UINT dpi) {
    const float s = dpi / 96.f;
    RECT r{0, 0, static_cast<LONG>(widthDip * s), static_cast<LONG>(heightDip * s)};
    if (!d.frameless) AdjustWindowRectExForDpi(&r, StyleFor(d), FALSE, ExStyleFor(d), dpi);
    const LONG w = std::min(r.right - r.left, wa.right - wa.left), h = std::min(r.bottom - r.top, wa.bottom - wa.top);
    const LONG x = wa.left + (wa.right - wa.left - w) / 2, y = wa.top + (wa.bottom - wa.top - h) / 2;
    return {x, y, x + w, y + h};
}

}  // namespace

bool Window::Create(const WindowDesc& desc, WindowListener* listener) {
    desc_ = desc;
    listener_ = listener;
    RegisterClassOnce(&Window::WndProc);

    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR mon = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);

    const DWORD style = StyleFor(desc);
    const DWORD exStyle = ExStyleFor(desc);
    const RECT& wa = mi.rcWork;
    const RECT r = CenteredFrame(desc, desc.widthDip, desc.heightDip, wa, dpiX);
    int x = r.left, y = r.top, w = r.right - r.left, h = r.bottom - r.top;
    if (desc.hasRect) {
        const RECT want{desc.x, desc.y, desc.x + desc.w, desc.y + desc.h};
        if (HMONITOR on = MonitorFromRect(&want, MONITOR_DEFAULTTONULL)) {
            // 今いるモニターの作業領域の中に収める (タスクバーの下や画面の外にならない)。
            MONITORINFO om{sizeof(om)};
            GetMonitorInfoW(on, &om);
            const RECT& owa = om.rcWork;
            w = std::min(desc.w, static_cast<int>(owa.right - owa.left));
            h = std::min(desc.h, static_cast<int>(owa.bottom - owa.top));
            x = std::clamp(desc.x, static_cast<int>(owa.left), static_cast<int>(owa.right) - w);
            y = std::clamp(desc.y, static_cast<int>(owa.top), static_cast<int>(owa.bottom) - h);
        } else {
            w = std::min(desc.w, static_cast<int>(wa.right - wa.left));
            h = std::min(desc.h, static_cast<int>(wa.bottom - wa.top));
            x = wa.left + (wa.right - wa.left - w) / 2;
            y = wa.top + (wa.bottom - wa.top - h) / 2;
        }
    }

    hwnd_ = CreateWindowExW(exStyle, kClassName, desc.title.c_str(), style, x, y, w, h, desc.owner, nullptr,
                            GetModuleHandleW(nullptr), this);
    if (!hwnd_) return false;
    dpi_ = GetDpiForWindow(hwnd_);

    SetCaption(desc.darkCaption, desc.captionRgb);
    return true;
}

void Window::SetCaption(bool dark, uint32_t rgb) {
    if (!hwnd_) return;
    const BOOL d = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &d, sizeof(d));
    const COLORREF caption = RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
    DwmSetWindowAttribute(hwnd_, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
}

void Window::SetPlace(bool cover, int widthDip, int heightDip) {
    MONITORINFO mi{sizeof(mi)};
    if (!hwnd_ || !GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi)) return;
    if (IsZoomed(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);  // (最大化の印を残したまま形を変えない)
    const LONG_PTR shown = GetWindowLongPtrW(hwnd_, GWL_STYLE) & WS_VISIBLE;
    SetWindowLongPtrW(hwnd_, GWL_STYLE, static_cast<LONG_PTR>(cover ? WS_POPUP : StyleFor(desc_)) | shown);
    const RECT r = cover ? mi.rcMonitor : CenteredFrame(desc_, widthDip, heightDip, mi.rcWork, GetDpiForWindow(hwnd_));
    SetWindowPos(hwnd_, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | SWP_NOACTIVATE);
}

SIZE LargestWindowClient(HWND near_) {
    const POINT origin{0, 0};
    HMONITOR mon = near_ ? MonitorFromWindow(near_, MONITOR_DEFAULTTONEAREST) : MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) return {0, 0};
    UINT dpi = 96, dpiY = 96;
    GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpi, &dpiY);
    RECT frame{0, 0, 0, 0};
    AdjustWindowRectExForDpi(&frame, StyleFor(WindowDesc{}), FALSE, 0, dpi);
    const float s = dpi / 96.f;
    return {static_cast<LONG>((mi.rcWork.right - mi.rcWork.left - (frame.right - frame.left)) / s),
            static_cast<LONG>((mi.rcWork.bottom - mi.rcWork.top - (frame.bottom - frame.top)) / s)};
}

void Window::Destroy() {
    listener_ = nullptr;
    if (hwnd_) {
        HWND h = hwnd_;
        hwnd_ = nullptr;
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        DestroyWindow(h);
    }
}

void Window::SetTitle(std::wstring_view title) {
    if (hwnd_) SetWindowTextW(hwnd_, std::wstring(title).c_str());
}

LRESULT CALLBACK Window::WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) {
        // CreateWindowExW がまだ動いている: 以後のメッセージのために、オブジェクトを覚えておく。
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(l);
        auto* created = static_cast<Window*>(cs->lpCreateParams);
        created->hwnd_ = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
        return DefWindowProcW(h, m, w, l);
    }
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!self) return DefWindowProcW(h, m, w, l);  // WM_NCCREATE の前、または Destroy() の後

    switch (m) {
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(l);
            const UINT dpi = GetDpiForWindow(h);
            const float s = dpi / 96.f;
            RECT r{0, 0, static_cast<LONG>(self->desc_.minWidthDip * s), static_cast<LONG>(self->desc_.minHeightDip * s)};
            // (枠なし: ウィンドウ全体がクライアント領域 - 作ったとおり)
            if (!self->desc_.frameless) AdjustWindowRectExForDpi(&r, StyleFor(self->desc_), FALSE, ExStyleFor(self->desc_), dpi);
            mmi->ptMinTrackSize = {r.right - r.left, r.bottom - r.top};
            return 0;
        }
        case WM_DPICHANGED: {
            self->dpi_ = HIWORD(w);
            if (self->listener_) {
                bool handled = false;
                self->listener_->OnMessage(h, m, w, l, handled);
            }
            const RECT* rc = reinterpret_cast<const RECT*>(l);
            SetWindowPos(h, nullptr, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;  // 全部 Direct2D で描く
        default:
            break;
    }

    if (self->listener_) {
        bool handled = false;
        const LRESULT r = self->listener_->OnMessage(h, m, w, l, handled);
        if (handled) return r;
    }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace rm::platform
