#include "osd_window.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace gt {

namespace {

constexpr wchar_t kOsdWindowClass[] = L"EarshotOsdOverlayClass";

constexpr DWORD kOsdExStyle =
    WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED;

struct OsdPalette {
    COLORREF bg;
    COLORREF border;
    COLORREF track;
    COLORREF title;
    COLORREF subtitle;
    COLORREF accent;
    COLORREF accentGlow;
    COLORREF muted;
    COLORREF mutedGlow;
    COLORREF mutedBadgeBg;
};

COLORREF LerpColor(COLORREF a, COLORREF b, float t) {
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    const int r = static_cast<int>(std::lround(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * clamped));
    const int g = static_cast<int>(std::lround(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * clamped));
    const int bl = static_cast<int>(std::lround(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * clamped));
    return RGB(std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(bl, 0, 255));
}

OsdPalette LerpPalette(const OsdPalette& a, const OsdPalette& b, float t) {
    OsdPalette out{};
    out.bg = LerpColor(a.bg, b.bg, t);
    out.border = LerpColor(a.border, b.border, t);
    out.track = LerpColor(a.track, b.track, t);
    out.title = LerpColor(a.title, b.title, t);
    out.subtitle = LerpColor(a.subtitle, b.subtitle, t);
    out.accent = LerpColor(a.accent, b.accent, t);
    out.accentGlow = LerpColor(a.accentGlow, b.accentGlow, t);
    out.muted = LerpColor(a.muted, b.muted, t);
    out.mutedGlow = LerpColor(a.mutedGlow, b.mutedGlow, t);
    out.mutedBadgeBg = LerpColor(a.mutedBadgeBg, b.mutedBadgeBg, t);
    return out;
}

OsdPalette BuildPalette(float contrast) {
    // 0.0: Soft Glass
    static constexpr OsdPalette kSoftGlass{
        RGB(0x22, 0x29, 0x38),  // bg #222938
        RGB(0x34, 0x3F, 0x54),  // border #343F54
        RGB(0x2F, 0x3A, 0x4E),  // track #2F3A4E
        RGB(0xE2, 0xE8, 0xF0),  // title #E2E8F0
        RGB(0x88, 0x98, 0xAE),  // subtitle #8898AE
        RGB(0x4C, 0xC2, 0xFF),  // accent #4CC2FF
        RGB(0x88, 0xDB, 0xFF),  // accentGlow #88DBFF
        RGB(0xFF, 0x6B, 0x6B),  // muted #FF6B6B
        RGB(0xFF, 0x94, 0x94),  // mutedGlow #FF9494
        RGB(0x3B, 0x24, 0x2B),  // mutedBadgeBg #3B242B
    };

    // 0.5: Current v3.4 Dark
    static constexpr OsdPalette kDefaultDark{
        RGB(0x16, 0x1B, 0x26),  // bg #161B26
        RGB(0x2C, 0x35, 0x48),  // border #2C3548
        RGB(0x24, 0x2D, 0x3F),  // track #242D3F
        RGB(0xF3, 0xF6, 0xFC),  // title #F3F6FC
        RGB(0x94, 0xA3, 0xB8),  // subtitle #94A3B8
        RGB(0x4C, 0xC2, 0xFF),  // accent #4CC2FF
        RGB(0x88, 0xDB, 0xFF),  // accentGlow #88DBFF
        RGB(0xFF, 0x5C, 0x5C),  // muted #FF5C5C
        RGB(0xFF, 0x8A, 0x8A),  // mutedGlow #FF8A8A
        RGB(0x36, 0x1B, 0x22),  // mutedBadgeBg #361B22
    };

    // 1.0: High Contrast
    static constexpr OsdPalette kHighContrast{
        RGB(0x07, 0x09, 0x0E),  // bg #07090E
        RGB(0x7A, 0x8E, 0xA8),  // border #7A8EA8
        RGB(0x18, 0x20, 0x30),  // track #182030
        RGB(0xFF, 0xFF, 0xFF),  // title #FFFFFF
        RGB(0xCB, 0xD5, 0xE1),  // subtitle #CBD5E1
        RGB(0x70, 0xD6, 0xFF),  // accent #70D6FF
        RGB(0xA8, 0xE7, 0xFF),  // accentGlow #A8E7FF
        RGB(0xFF, 0x6E, 0x6E),  // muted #FF6E6E
        RGB(0xFF, 0x9E, 0x9E),  // mutedGlow #FF9E9E
        RGB(0x33, 0x10, 0x18),  // mutedBadgeBg #331018
    };

    const float c = std::isfinite(contrast) ? std::clamp(contrast, 0.0f, 1.0f) : 0.50f;
    if (c <= 0.5f) {
        return LerpPalette(kSoftGlass, kDefaultDark, c * 2.0f);
    }
    return LerpPalette(kDefaultDark, kHighContrast, (c - 0.5f) * 2.0f);
}

UINT QueryMonitorDpi(HMONITOR hMon, HWND hwnd) {
    if (hMon != nullptr) {
        using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        static GetDpiForMonitorFn s_getDpiForMonitor = []() -> GetDpiForMonitorFn {
            HMODULE hShcore = GetModuleHandleW(L"shcore.dll");
            if (hShcore == nullptr) {
                hShcore = LoadLibraryW(L"shcore.dll");
            }
            if (hShcore == nullptr) {
                return nullptr;
            }
            return reinterpret_cast<GetDpiForMonitorFn>(
                GetProcAddress(hShcore, "GetDpiForMonitor"));
        }();

        if (s_getDpiForMonitor != nullptr) {
            UINT dpiX = 96;
            UINT dpiY = 96;
            if (SUCCEEDED(s_getDpiForMonitor(hMon, 0 /* MDT_EFFECTIVE_DPI */, &dpiX, &dpiY)) &&
                dpiX >= 72 && dpiX <= 480) {
                return dpiX;
            }
        }
    }

    if (hwnd != nullptr) {
        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        static GetDpiForWindowFn s_getDpiForWindow = []() -> GetDpiForWindowFn {
            HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
            if (hUser32 == nullptr) {
                return nullptr;
            }
            return reinterpret_cast<GetDpiForWindowFn>(
                GetProcAddress(hUser32, "GetDpiForWindow"));
        }();

        if (s_getDpiForWindow != nullptr) {
            UINT winDpi = s_getDpiForWindow(hwnd);
            if (winDpi >= 72 && winDpi <= 480) {
                return winDpi;
            }
        }
    }

    return 96;
}

}  // namespace

OsdWindow::OsdWindow() = default;

OsdWindow::~OsdWindow() {
    Destroy();
}

int OsdWindow::ScaleDip(int dip) const {
    return MulDiv(dip, static_cast<int>(_dpi), 96);
}

bool OsdWindow::Create(HINSTANCE hInstance) {
    if (_hwnd != nullptr && IsWindow(_hwnd)) {
        return true;
    }
    _hwnd = nullptr;

    _hInstance = hInstance != nullptr ? hInstance : GetModuleHandleW(nullptr);

    WNDCLASSEXW existing{};
    existing.cbSize = sizeof(WNDCLASSEXW);
    if (!GetClassInfoExW(_hInstance, kOsdWindowClass, &existing)) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(WNDCLASSEXW);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &OsdWindow::WndProc;
        wc.hInstance = _hInstance;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kOsdWindowClass;

        if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
    }

    constexpr DWORD kStyle = WS_POPUP;

    _hwnd = CreateWindowExW(
        kOsdExStyle,
        kOsdWindowClass,
        L"",
        kStyle,
        0,
        0,
        kStandardWidthDip,
        kStandardHeightDip,
        nullptr,
        nullptr,
        _hInstance,
        this);

    if (_hwnd == nullptr) {
        return false;
    }

    _targetAlpha = static_cast<BYTE>(std::lround(std::clamp(_opacity, 0.25f, 1.0f) * 255.0f));
    _phase = AnimPhase::Hidden;
    _alpha = 0;

    PositionWindow();
    SetLayeredWindowAttributes(_hwnd, 0, _alpha, LWA_ALPHA);
    ShowWindow(_hwnd, SW_HIDE);

    return true;
}

void OsdWindow::ApplyConfig(const AppConfig& config) {
    _position = config.osdPosition;
    _monitorMode = config.osdMonitorMode;
    _opacity = std::isfinite(config.osdOpacity) ? std::clamp(config.osdOpacity, 0.25f, 1.0f) : 0.95f;
    _contrast = std::isfinite(config.osdContrast) ? std::clamp(config.osdContrast, 0.0f, 1.0f) : 0.50f;
    _durationMs = std::clamp(config.osdDurationMs, 600, 4000);
    _compact = config.osdCompact;
    _edgeMarginDip = std::clamp(config.osdEdgeMarginDip, 8, 96);
    _targetAlpha = static_cast<BYTE>(std::lround(std::clamp(_opacity, 0.25f, 1.0f) * 255.0f));

    if (_hwnd != nullptr && IsWindow(_hwnd) && _phase != AnimPhase::Hidden && IsWindowVisible(_hwnd)) {
        PositionWindow();
        if (_phase == AnimPhase::Holding) {
            _alpha = _targetAlpha;
            SetLayeredWindowAttributes(_hwnd, 0, _alpha, LWA_ALPHA);
        }
        InvalidateRect(_hwnd, nullptr, FALSE);
        UpdateWindow(_hwnd);
    }
}

void OsdWindow::Show(const OsdPayload& payload, int timeoutMs) {
    if (_hwnd == nullptr || !IsWindow(_hwnd)) {
        return;
    }

    _payload = payload;
    if (_payload.volumePercent >= 0) {
        _payload.volumePercent = std::clamp(_payload.volumePercent, 0, 100);
    } else {
        _payload.volumePercent = -1;
    }

    const int effectiveTimeout = (timeoutMs > 0) ? timeoutMs : _durationMs;
    _currentHoldMs = std::clamp(effectiveTimeout, 100, 60000);

    // Strictly enforce non-activating, click-through, topmost layered ex-styles
    const LONG_PTR currentExStyle = GetWindowLongPtrW(_hwnd, GWL_EXSTYLE);
    if ((static_cast<DWORD>(currentExStyle) & kOsdExStyle) != kOsdExStyle) {
        SetWindowLongPtrW(_hwnd, GWL_EXSTYLE, currentExStyle | static_cast<LONG_PTR>(kOsdExStyle));
    }

    const bool wasHidden = (_phase == AnimPhase::Hidden || !IsWindowVisible(_hwnd));

    // Reset any in-flight hold or animation timers cleanly
    KillTimer(_hwnd, kTimerHoldId);
    KillTimer(_hwnd, kTimerAnimId);

    PositionWindow();

    if (wasHidden) {
        _phase = AnimPhase::FadingIn;
        _alpha = 0;
        _fadeStartAlpha = 0;
        _animStartTick = GetTickCount64();
        SetLayeredWindowAttributes(_hwnd, 0, _alpha, LWA_ALPHA);
        ShowWindow(_hwnd, SW_SHOWNOACTIVATE);
        InvalidateRect(_hwnd, nullptr, FALSE);
        UpdateWindow(_hwnd);
        SetTimer(_hwnd, kTimerAnimId, kAnimIntervalMs, nullptr);
    } else {
        // Already visible: skip fade-in so dragging Settings sliders or rapid hotkeys never flicker
        _phase = AnimPhase::Holding;
        _alpha = _targetAlpha;
        SetLayeredWindowAttributes(_hwnd, 0, _alpha, LWA_ALPHA);
        ShowWindow(_hwnd, SW_SHOWNOACTIVATE);
        InvalidateRect(_hwnd, nullptr, FALSE);
        UpdateWindow(_hwnd);
        SetTimer(_hwnd, kTimerHoldId, static_cast<UINT>(_currentHoldMs), nullptr);
    }
}

void OsdWindow::ShowPreview(const AppConfig& config, int holdMs) {
    ApplyConfig(config);

    OsdPayload previewPayload{};
    previewPayload.title = L"Earshot Preview";
    previewPayload.subtitle = config.osdEnabled
                                  ? L"Active Game Volume"
                                  : L"Pop-ups Disabled (Preview)";
    previewPayload.volumePercent = 72;
    previewPayload.isMuted = false;

    Show(previewPayload, holdMs);
}

void OsdWindow::HideImmediate() {
    _phase = AnimPhase::Hidden;
    _alpha = 0;
    if (_hwnd != nullptr && IsWindow(_hwnd)) {
        KillTimer(_hwnd, kTimerHoldId);
        KillTimer(_hwnd, kTimerAnimId);
        SetLayeredWindowAttributes(_hwnd, 0, 0, LWA_ALPHA);
        ShowWindow(_hwnd, SW_HIDE);
    }
}

void OsdWindow::Destroy() {
    _phase = AnimPhase::Hidden;
    _alpha = 0;
    if (_hwnd != nullptr) {
        HWND hwnd = _hwnd;
        KillTimer(hwnd, kTimerHoldId);
        KillTimer(hwnd, kTimerAnimId);
        DestroyWindow(hwnd);
        _hwnd = nullptr;
    }
    _regionWidthPx = 0;
    _regionHeightPx = 0;
    _regionRadiusPx = 0;
    DestroyFonts();
}

void OsdWindow::UpdateWindowRegion() {
    if (_hwnd == nullptr) {
        return;
    }

    HRGN rgn = CreateRoundRectRgn(0, 0, _widthPx + 1, _heightPx + 1, _cornerRadiusPx, _cornerRadiusPx);
    if (rgn != nullptr) {
        if (SetWindowRgn(_hwnd, rgn, FALSE) == 0) {
            DeleteObject(rgn);
        } else {
            _regionWidthPx = _widthPx;
            _regionHeightPx = _heightPx;
            _regionRadiusPx = _cornerRadiusPx;
        }
    }
}

void OsdWindow::PositionWindow() {
    if (_hwnd == nullptr) {
        return;
    }

    HMONITOR hMon = nullptr;
    if (_monitorMode == OsdMonitorMode::ActiveWindow) {
        HWND fg = GetForegroundWindow();
        if (fg != nullptr && fg != _hwnd && IsWindow(fg)) {
            hMon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
        }
    }
    if (hMon == nullptr) {
        hMon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    }

    RECT rcWork{};
    MONITORINFO mi{};
    mi.cbSize = sizeof(MONITORINFO);
    if (hMon != nullptr && GetMonitorInfoW(hMon, &mi)) {
        rcWork = mi.rcWork;
    } else if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &rcWork, 0)) {
        rcWork.left = 0;
        rcWork.top = 0;
        rcWork.right = GetSystemMetrics(SM_CXSCREEN);
        rcWork.bottom = GetSystemMetrics(SM_CYSCREEN);
    }

    _dpi = QueryMonitorDpi(hMon, _hwnd);

    const int baseW = _compact ? kCompactWidthDip : kStandardWidthDip;
    const int baseH = _compact ? kCompactHeightDip : kStandardHeightDip;
    const int baseR = _compact ? kCompactCornerRadiusDip : kStandardCornerRadiusDip;

    _widthPx = std::max(1, ScaleDip(baseW));
    _heightPx = std::max(1, ScaleDip(baseH));
    _cornerRadiusPx = std::max(2, ScaleDip(baseR));

    if (_fontsDpi != _dpi || _fontsCompact != _compact || _fontTitle == nullptr) {
        CreateFonts();
    }

    if (_regionWidthPx != _widthPx || _regionHeightPx != _heightPx || _regionRadiusPx != _cornerRadiusPx) {
        UpdateWindowRegion();
    }

    const int marginPx = ScaleDip(_edgeMarginDip);
    const int workWidth = rcWork.right - rcWork.left;

    int x = rcWork.right - _widthPx - marginPx;
    int y = rcWork.top + marginPx;

    switch (_position) {
        case OsdPosition::TopLeft:
            x = rcWork.left + marginPx;
            y = rcWork.top + marginPx;
            break;
        case OsdPosition::TopCenter:
            x = rcWork.left + (workWidth - _widthPx) / 2;
            y = rcWork.top + marginPx;
            break;
        case OsdPosition::TopRight:
        default:
            x = rcWork.right - _widthPx - marginPx;
            y = rcWork.top + marginPx;
            break;
        case OsdPosition::BottomLeft:
            x = rcWork.left + marginPx;
            y = rcWork.bottom - _heightPx - marginPx;
            break;
        case OsdPosition::BottomCenter:
            x = rcWork.left + (workWidth - _widthPx) / 2;
            y = rcWork.bottom - _heightPx - marginPx;
            break;
        case OsdPosition::BottomRight:
            x = rcWork.right - _widthPx - marginPx;
            y = rcWork.bottom - _heightPx - marginPx;
            break;
    }

    const int maxX = std::max<int>(rcWork.left, rcWork.right - _widthPx);
    const int maxY = std::max<int>(rcWork.top, rcWork.bottom - _heightPx);
    x = std::clamp<int>(x, rcWork.left, maxX);
    y = std::clamp<int>(y, rcWork.top, maxY);

    SetWindowPos(
        _hwnd,
        HWND_TOPMOST,
        x,
        y,
        _widthPx,
        _heightPx,
        SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void OsdWindow::CreateFonts() {
    DestroyFonts();

    const int titleH = ScaleDip(_compact ? -14 : -15);
    const int subtitleH = ScaleDip(_compact ? -11 : -12);
    const int valueH = ScaleDip(_compact ? -18 : -22);
    const int badgeH = ScaleDip(_compact ? -11 : -13);

    _fontTitle = CreateFontW(
        titleH, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    _fontSubtitle = CreateFontW(
        subtitleH, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    _fontValue = CreateFontW(
        valueH, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    _fontBadge = CreateFontW(
        badgeH, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    _fontsDpi = _dpi;
    _fontsCompact = _compact;
}

void OsdWindow::DestroyFonts() {
    if (_fontTitle != nullptr) {
        DeleteObject(_fontTitle);
        _fontTitle = nullptr;
    }
    if (_fontSubtitle != nullptr) {
        DeleteObject(_fontSubtitle);
        _fontSubtitle = nullptr;
    }
    if (_fontValue != nullptr) {
        DeleteObject(_fontValue);
        _fontValue = nullptr;
    }
    if (_fontBadge != nullptr) {
        DeleteObject(_fontBadge);
        _fontBadge = nullptr;
    }
    _fontsDpi = 0;
}

LRESULT CALLBACK OsdWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    OsdWindow* self = nullptr;

    if (msg == WM_NCCREATE) {
        auto* createStruct = reinterpret_cast<CREATESTRUCTW*>(lParam);
        if (createStruct != nullptr) {
            self = static_cast<OsdWindow*>(createStruct->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            if (self != nullptr) {
                self->_hwnd = hwnd;
            }
        }
    } else {
        self = reinterpret_cast<OsdWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self != nullptr) {
        return self->HandleMessage(msg, wParam, lParam);
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT OsdWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_NCHITTEST:
            return HTTRANSPARENT;

        case WM_TIMER: {
            if (wParam == kTimerHoldId) {
                KillTimer(_hwnd, kTimerHoldId);
                _phase = AnimPhase::FadingOut;
                _fadeStartAlpha = _alpha;
                _animStartTick = GetTickCount64();
                SetTimer(_hwnd, kTimerAnimId, kAnimIntervalMs, nullptr);
                return 0;
            }
            if (wParam == kTimerAnimId) {
                const ULONGLONG now = GetTickCount64();
                const ULONGLONG elapsed = (now >= _animStartTick) ? (now - _animStartTick) : 0;

                if (_phase == AnimPhase::FadingIn) {
                    if (elapsed >= kFadeInDurationMs) {
                        _alpha = _targetAlpha;
                        SetLayeredWindowAttributes(_hwnd, 0, _alpha, LWA_ALPHA);
                        KillTimer(_hwnd, kTimerAnimId);
                        _phase = AnimPhase::Holding;
                        SetTimer(_hwnd, kTimerHoldId, static_cast<UINT>(_currentHoldMs), nullptr);
                    } else {
                        const float t = static_cast<float>(elapsed) / static_cast<float>(kFadeInDurationMs);
                        _alpha = static_cast<BYTE>(std::lround(t * static_cast<float>(_targetAlpha)));
                        SetLayeredWindowAttributes(_hwnd, 0, _alpha, LWA_ALPHA);
                    }
                } else if (_phase == AnimPhase::FadingOut) {
                    if (elapsed >= kFadeOutDurationMs) {
                        _alpha = 0;
                        KillTimer(_hwnd, kTimerAnimId);
                        _phase = AnimPhase::Hidden;
                        SetLayeredWindowAttributes(_hwnd, 0, 0, LWA_ALPHA);
                        ShowWindow(_hwnd, SW_HIDE);
                    } else {
                        const float t = static_cast<float>(elapsed) / static_cast<float>(kFadeOutDurationMs);
                        const float startA = static_cast<float>(_fadeStartAlpha);
                        _alpha = static_cast<BYTE>(std::lround(startA * (1.0f - t)));
                        SetLayeredWindowAttributes(_hwnd, 0, _alpha, LWA_ALPHA);
                    }
                } else {
                    KillTimer(_hwnd, kTimerAnimId);
                }
                return 0;
            }
            break;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(_hwnd, &ps);
            if (hdc != nullptr) {
                Paint(hdc);
            }
            EndPaint(_hwnd, &ps);
            return 0;
        }

        case WM_DESTROY:
            KillTimer(_hwnd, kTimerHoldId);
            KillTimer(_hwnd, kTimerAnimId);
            _phase = AnimPhase::Hidden;
            return 0;

        case WM_NCDESTROY:
            SetWindowLongPtrW(_hwnd, GWLP_USERDATA, 0);
            _hwnd = nullptr;
            return 0;

        default:
            break;
    }

    return DefWindowProcW(_hwnd, msg, wParam, lParam);
}

void OsdWindow::Paint(HDC hdc) {
    HDC memDc = CreateCompatibleDC(hdc);
    if (memDc == nullptr) {
        return;
    }

    HBITMAP memBmp = CreateCompatibleBitmap(hdc, _widthPx, _heightPx);
    if (memBmp == nullptr) {
        DeleteDC(memDc);
        return;
    }

    HGDIOBJ oldBmp = SelectObject(memDc, memBmp);
    if (oldBmp == nullptr || oldBmp == HGDI_ERROR) {
        DeleteObject(memBmp);
        DeleteDC(memDc);
        return;
    }

    const OsdPalette palette = BuildPalette(_contrast);
    const int borderThickness = (_contrast >= 0.80f)
                                    ? std::max(2, ScaleDip(2))
                                    : std::max(1, ScaleDip(1));
    const int borderInset = borderThickness / 2;

    // Fill outer background and draw pill body with contrast-adapted border
    RECT fullRect{0, 0, _widthPx, _heightPx};
    HBRUSH bgBrush = CreateSolidBrush(palette.bg);
    HPEN borderPen = CreatePen(PS_SOLID, borderThickness, palette.border);
    if (bgBrush != nullptr) {
        FillRect(memDc, &fullRect, bgBrush);
    }
    HGDIOBJ oldBrush = bgBrush != nullptr ? SelectObject(memDc, bgBrush) : nullptr;
    HGDIOBJ oldPen = borderPen != nullptr ? SelectObject(memDc, borderPen) : nullptr;

    RoundRect(
        memDc,
        borderInset,
        borderInset,
        _widthPx - borderInset,
        _heightPx - borderInset,
        _cornerRadiusPx,
        _cornerRadiusPx);

    if (oldPen != nullptr) {
        SelectObject(memDc, oldPen);
    }
    if (oldBrush != nullptr) {
        SelectObject(memDc, oldBrush);
    }
    if (borderPen != nullptr) {
        DeleteObject(borderPen);
    }
    if (bgBrush != nullptr) {
        DeleteObject(bgBrush);
    }

    const COLORREF accentColor = _payload.isMuted ? palette.muted : palette.accent;
    const COLORREF glowColor = _payload.isMuted ? palette.mutedGlow : palette.accentGlow;

    // Subtle left accent indicator bar
    {
        HBRUSH accentBrush = CreateSolidBrush(accentColor);
        HPEN nullPen = static_cast<HPEN>(GetStockObject(NULL_PEN));
        HGDIOBJ prevBrush = accentBrush != nullptr ? SelectObject(memDc, accentBrush) : nullptr;
        HGDIOBJ prevPen = SelectObject(memDc, nullPen);

        const int barLeftPx = ScaleDip(_compact ? 9 : 10);
        const int barRightPx = ScaleDip(_compact ? 13 : 14);
        const int barPadYPx = ScaleDip(_compact ? 10 : 14);
        const int barRadPx = std::max(2, ScaleDip(4));

        RoundRect(
            memDc,
            barLeftPx,
            barPadYPx,
            std::max(barLeftPx + 2, barRightPx),
            _heightPx - barPadYPx,
            barRadPx,
            barRadPx);

        if (prevPen != nullptr) {
            SelectObject(memDc, prevPen);
        }
        if (prevBrush != nullptr) {
            SelectObject(memDc, prevBrush);
        }
        if (accentBrush != nullptr) {
            DeleteObject(accentBrush);
        }
    }

    SetBkMode(memDc, TRANSPARENT);

    const int textLeft = ScaleDip(_compact ? 20 : 22);
    const int badgeAreaLeft = ScaleDip(_compact ? 178 : 224);
    const int textRight = badgeAreaLeft - ScaleDip(_compact ? 6 : 8);

    HGDIOBJ oldFont = GetCurrentObject(memDc, OBJ_FONT);

    // Title text
    RECT titleRect{
        textLeft,
        ScaleDip(_compact ? 9 : 12),
        textRight,
        ScaleDip(_compact ? 33 : 32)};
    if (_fontTitle != nullptr) {
        SelectObject(memDc, _fontTitle);
    }
    SetTextColor(memDc, palette.title);
    const wchar_t* titlePtr = _payload.title.empty() ? L"Earshot" : _payload.title.c_str();
    const int titleLen = _payload.title.empty() ? -1 : static_cast<int>(_payload.title.size());
    DrawTextW(
        memDc,
        titlePtr,
        titleLen,
        &titleRect,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    // Subtitle text (standard layout only)
    if (!_compact && !_payload.subtitle.empty()) {
        RECT subRect{
            textLeft,
            ScaleDip(32),
            textRight,
            ScaleDip(49)};
        if (_fontSubtitle != nullptr) {
            SelectObject(memDc, _fontSubtitle);
        }
        SetTextColor(memDc, palette.subtitle);
        DrawTextW(
            memDc,
            _payload.subtitle.c_str(),
            static_cast<int>(_payload.subtitle.size()),
            &subRect,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    // Right-side status badge: MUTED pill, large % value, or AUDIO/MIC pill
    const int badgeStroke = std::max(1, ScaleDip(1));
    const int badgeRadius = std::max(4, ScaleDip(_compact ? 8 : 10));

    if (_payload.isMuted) {
        RECT badgeRect{
            ScaleDip(_compact ? 184 : 236),
            ScaleDip(_compact ? 10 : 15),
            _widthPx - ScaleDip(_compact ? 12 : 14),
            ScaleDip(_compact ? 32 : 41)};
        HBRUSH badgeBrush = CreateSolidBrush(palette.mutedBadgeBg);
        HPEN badgePen = CreatePen(PS_SOLID, badgeStroke, palette.muted);
        HGDIOBJ prevBrush = badgeBrush != nullptr ? SelectObject(memDc, badgeBrush) : nullptr;
        HGDIOBJ prevPen = badgePen != nullptr ? SelectObject(memDc, badgePen) : nullptr;

        RoundRect(memDc, badgeRect.left, badgeRect.top, badgeRect.right, badgeRect.bottom, badgeRadius, badgeRadius);

        if (prevPen != nullptr) {
            SelectObject(memDc, prevPen);
        }
        if (prevBrush != nullptr) {
            SelectObject(memDc, prevBrush);
        }
        if (badgePen != nullptr) {
            DeleteObject(badgePen);
        }
        if (badgeBrush != nullptr) {
            DeleteObject(badgeBrush);
        }

        if (_fontBadge != nullptr) {
            SelectObject(memDc, _fontBadge);
        }
        SetTextColor(memDc, palette.muted);
        DrawTextW(memDc, L"MUTED", 5, &badgeRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else if (_payload.volumePercent >= 0) {
        const int clampedPct = std::clamp(_payload.volumePercent, 0, 100);
        const std::wstring pctStr = std::to_wstring(clampedPct) + L"%";
        RECT valueRect{
            badgeAreaLeft,
            ScaleDip(_compact ? 8 : 11),
            _widthPx - ScaleDip(_compact ? 14 : 16),
            ScaleDip(_compact ? 34 : 45)};
        if (_fontValue != nullptr) {
            SelectObject(memDc, _fontValue);
        }
        SetTextColor(memDc, palette.accent);
        DrawTextW(
            memDc,
            pctStr.c_str(),
            static_cast<int>(pctStr.size()),
            &valueRect,
            DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else if (_payload.isDeviceSwitch || _payload.isMic) {
        const wchar_t* tag = _payload.isMic ? L"MIC" : L"AUDIO";
        RECT badgeRect{
            ScaleDip(_compact ? 190 : 244),
            ScaleDip(_compact ? 10 : 15),
            _widthPx - ScaleDip(_compact ? 12 : 14),
            ScaleDip(_compact ? 32 : 41)};
        HPEN badgePen = CreatePen(PS_SOLID, badgeStroke, palette.border);
        HBRUSH badgeBrush = CreateSolidBrush(palette.track);
        HGDIOBJ prevBrush = badgeBrush != nullptr ? SelectObject(memDc, badgeBrush) : nullptr;
        HGDIOBJ prevPen = badgePen != nullptr ? SelectObject(memDc, badgePen) : nullptr;

        RoundRect(memDc, badgeRect.left, badgeRect.top, badgeRect.right, badgeRect.bottom, badgeRadius, badgeRadius);

        if (prevPen != nullptr) {
            SelectObject(memDc, prevPen);
        }
        if (prevBrush != nullptr) {
            SelectObject(memDc, prevBrush);
        }
        if (badgePen != nullptr) {
            DeleteObject(badgePen);
        }
        if (badgeBrush != nullptr) {
            DeleteObject(badgeBrush);
        }

        if (_fontBadge != nullptr) {
            SelectObject(memDc, _fontBadge);
        }
        SetTextColor(memDc, palette.accent);
        DrawTextW(memDc, tag, -1, &badgeRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    if (oldFont != nullptr) {
        SelectObject(memDc, oldFont);
    }

    // Bottom glowing accent volume bar
    const int barLeft = textLeft;
    const int barTop = ScaleDip(_compact ? 40 : 56);
    const int barRight = _widthPx - ScaleDip(_compact ? 14 : 16);
    const int barBottom = ScaleDip(_compact ? 46 : 63);
    const int barWidth = std::max(1, barRight - barLeft);
    const int barRadius = std::max(2, ScaleDip(6));

    {
        HPEN nullPen = static_cast<HPEN>(GetStockObject(NULL_PEN));
        HBRUSH trackBrush = CreateSolidBrush(palette.track);
        HGDIOBJ prevBrush = trackBrush != nullptr ? SelectObject(memDc, trackBrush) : nullptr;
        HGDIOBJ prevPen = SelectObject(memDc, nullPen);

        RoundRect(memDc, barLeft, barTop, barRight + 1, barBottom + 1, barRadius, barRadius);

        int fillPct = 0;
        if (_payload.volumePercent >= 0) {
            fillPct = std::clamp(_payload.volumePercent, 0, 100);
        } else if (_payload.isMuted || _payload.isDeviceSwitch || _payload.isMic) {
            fillPct = 100;
        }

        if (_payload.isMuted && fillPct == 0) {
            fillPct = 100;
        }

        const int fillWidth = (barWidth * fillPct) / 100;
        if (fillWidth > 0) {
            const int minDrawWidth = std::max(4, ScaleDip(6));
            const int drawWidth = std::max(fillWidth, minDrawWidth);
            const int fillRight = std::min(barLeft + drawWidth, barRight);

            HBRUSH fillBrush = CreateSolidBrush(accentColor);
            HGDIOBJ prevFillBrush = fillBrush != nullptr ? SelectObject(memDc, fillBrush) : nullptr;
            RoundRect(memDc, barLeft, barTop, fillRight + 1, barBottom + 1, barRadius, barRadius);

            // Subtle top highlight inside the accent bar for a crisp glowing feel
            const int glowPadX = std::max(1, ScaleDip(2));
            const int glowOffsetY = std::max(1, ScaleDip(1));
            if (fillRight - barLeft > glowPadX * 2) {
                HPEN glowPen = CreatePen(PS_SOLID, std::max(1, ScaleDip(1)), glowColor);
                HGDIOBJ prevGlowPen = glowPen != nullptr ? SelectObject(memDc, glowPen) : nullptr;
                MoveToEx(memDc, barLeft + glowPadX, barTop + glowOffsetY, nullptr);
                LineTo(memDc, fillRight - glowPadX, barTop + glowOffsetY);
                if (prevGlowPen != nullptr) {
                    SelectObject(memDc, prevGlowPen);
                }
                if (glowPen != nullptr) {
                    DeleteObject(glowPen);
                }
            }

            if (prevFillBrush != nullptr) {
                SelectObject(memDc, prevFillBrush);
            }
            if (fillBrush != nullptr) {
                DeleteObject(fillBrush);
            }
        }

        if (prevPen != nullptr) {
            SelectObject(memDc, prevPen);
        }
        if (prevBrush != nullptr) {
            SelectObject(memDc, prevBrush);
        }
        if (trackBrush != nullptr) {
            DeleteObject(trackBrush);
        }
    }

    BitBlt(hdc, 0, 0, _widthPx, _heightPx, memDc, 0, 0, SRCCOPY);

    SelectObject(memDc, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDc);
}

}  // namespace gt
