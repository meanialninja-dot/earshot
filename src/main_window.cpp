#include "main_window.hpp"
#include "crash_guard.hpp"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <unordered_map>

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

namespace gt {

namespace {

// Color Palette (Monitor Brightness v4 + EarTrumpet dark theme)
constexpr COLORREF kColCanvas        = RGB(0x13, 0x17, 0x22);
constexpr COLORREF kColFooter        = RGB(0x10, 0x14, 0x1E);
constexpr COLORREF kColCard          = RGB(0x1C, 0x22, 0x30);
constexpr COLORREF kColChannelCard   = RGB(0x14, 0x19, 0x25);
constexpr COLORREF kColCardRow       = RGB(0x17, 0x1D, 0x2A);
constexpr COLORREF kColCardRowHover  = RGB(0x20, 0x28, 0x3A);
constexpr COLORREF kColCardActiveRow = RGB(0x1B, 0x28, 0x3D);
constexpr COLORREF kColPill          = RGB(0x23, 0x2B, 0x3D);
constexpr COLORREF kColPillHover     = RGB(0x2B, 0x35, 0x4B);
constexpr COLORREF kColBorder        = RGB(0x2B, 0x34, 0x47);
constexpr COLORREF kColBorderBright  = RGB(0x3D, 0x4B, 0x66);

constexpr COLORREF kColAccent        = RGB(0x4C, 0xC2, 0xFF);
constexpr COLORREF kColAccentBright  = RGB(0x74, 0xD3, 0xFF);
constexpr COLORREF kColAccentDark    = RGB(0x1A, 0x38, 0x4D);
constexpr COLORREF kColAccentGlow    = RGB(0x1D, 0x4E, 0x6E);

constexpr COLORREF kColRed           = RGB(0xFF, 0x5C, 0x5C);
constexpr COLORREF kColRedFill       = RGB(0x3D, 0x1D, 0x24);
constexpr COLORREF kColRedFillHover  = RGB(0x52, 0x23, 0x2D);

constexpr COLORREF kColGreen         = RGB(0x2E, 0xE5, 0x9D);
constexpr COLORREF kColGreenFill     = RGB(0x16, 0x38, 0x2F);
constexpr COLORREF kColGreenHover    = RGB(0x1D, 0x4A, 0x3E);
constexpr COLORREF kColAmber         = RGB(0xFF, 0xB8, 0x4D);
constexpr COLORREF kColAmberFill     = RGB(0x3F, 0x2E, 0x17);

constexpr COLORREF kColTrackBg       = RGB(0x26, 0x30, 0x44);
constexpr COLORREF kColPeakBg        = RGB(0x12, 0x17, 0x22);

constexpr COLORREF kColTextPrimary   = RGB(0xF0, 0xF4, 0xFC);
constexpr COLORREF kColTextSecondary = RGB(0x8E, 0x9B, 0xB5);
constexpr COLORREF kColTextMuted     = RGB(0x5C, 0x69, 0x82);

// Base layout metrics in 96-DPI DIPs (scaled dynamically by S())
constexpr int kPadXDip           = 18;
constexpr int kHeaderHDip        = 74;
constexpr int kFooterHDip        = 92;
constexpr int kMasterCardHDip    = 138;
constexpr int kChannelHeaderHDip = 52;
constexpr int kAppRowHDip        = 64;
constexpr int kAppRowGapDip      = 6;
constexpr int kChannelPaddingDip        = 8;
constexpr int kChannelGapDip            = 12;
constexpr int kCompactHeaderHDip        = 44;
constexpr int kCompactPadXDip           = 10;
constexpr int kCompactChannelHeaderHDip = 44;
constexpr int kCompactAppRowHDip        = 46;
constexpr int kCompactAppRowGapDip      = 4;
constexpr int kCompactChannelPadDip     = 6;
constexpr int kCompactChannelGapDip     = 8;

constexpr wchar_t kWindowClassName[] = L"EarshotMainWindowClass";

constexpr DWORD kDwmwaUseImmersiveDarkModeOld = 19;
constexpr DWORD kDwmwaUseImmersiveDarkMode    = 20;
constexpr DWORD kDwmwaWindowCornerPreference  = 33;
constexpr DWORD kDwmwcpRound                  = 2;

using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
using GetDpiForSystemFn = UINT(WINAPI*)();
using AdjustWindowRectExForDpiFn = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);

struct ModalMenuGuard {
    bool& flag;
    explicit ModalMenuGuard(bool& f) : flag(f) { flag = true; }
    ~ModalMenuGuard() { flag = false; }
    ModalMenuGuard(const ModalMenuGuard&) = delete;
    ModalMenuGuard& operator=(const ModalMenuGuard&) = delete;
};

int ClampInt(int v, int lo, int hi) {
    return (std::max)(lo, (std::min)(v, hi));
}

float Clamp01(float v) {
    return (std::max)(0.0f, (std::min)(v, 1.0f));
}

std::wstring ToLowerWide(const std::wstring& in) {
    std::wstring out = in;
    for (wchar_t& ch : out) {
        ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
    }
    return out;
}

std::wstring StripExeSuffix(const std::wstring& in) {
    if (in.size() >= 4) {
        std::wstring tail = ToLowerWide(in.substr(in.size() - 4));
        if (tail == L".exe") {
            return in.substr(0, in.size() - 4);
        }
    }
    return in;
}

std::wstring TrimWideStr(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(static_cast<wint_t>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::iswspace(static_cast<wint_t>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::wstring EscapeAmpersands(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 4);
    for (wchar_t ch : s) {
        if (ch == L'&') {
            out.push_back(L'&');
        }
        out.push_back(ch);
    }
    return out;
}

bool IsSonarMicDeviceName(const std::wstring& devName) {
    const std::wstring lower = ToLowerWide(devName);
    return lower.find(L"sonar") != std::wstring::npos &&
           lower.find(L"microphone") != std::wstring::npos;
}

std::vector<DeviceInfo> FilterPlaybackDevices(const std::vector<DeviceInfo>& raw) {
    std::vector<DeviceInfo> filtered;
    filtered.reserve(raw.size());
    for (const auto& d : raw) {
        if (!IsSonarMicDeviceName(d.name)) {
            filtered.push_back(d);
        }
    }
    if (filtered.empty()) {
        return raw;
    }
    return filtered;
}

}  // namespace

MainWindow::MainWindow(AudioEngine& audio,
                       AudioDispatcher& dispatcher,
                       HotkeyHook& hotkey,
                       OsdWindow& osd,
                       TrayManager& tray,
                       AppConfig& config)
    : _audio(audio),
      _dispatcher(dispatcher),
      _hotkey(hotkey),
      _osd(osd),
      _tray(tray),
      _config(config) {}

MainWindow::~MainWindow() {
    CancelRecording();
    StopRefreshTimer();
    DestroyFonts();
}

int MainWindow::S(int dip) const {
    return MulDiv(dip, static_cast<int>(_dpi), 96);
}

UINT MainWindow::QueryWindowDpi(HWND hwnd) {
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        if (hwnd) {
            auto fn = reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(user32, "GetDpiForWindow"));
            if (fn) {
                const UINT d = fn(hwnd);
                if (d >= 72 && d <= 480) {
                    return d;
                }
            }
        }
        auto sysFn = reinterpret_cast<GetDpiForSystemFn>(GetProcAddress(user32, "GetDpiForSystem"));
        if (sysFn) {
            const UINT d = sysFn();
            if (d >= 72 && d <= 480) {
                return d;
            }
        }
    }

    HDC hdc = GetDC(hwnd);
    UINT dpi = 96;
    if (hdc) {
        const int logX = GetDeviceCaps(hdc, LOGPIXELSX);
        if (logX >= 72 && logX <= 480) {
            dpi = static_cast<UINT>(logX);
        }
        ReleaseDC(hwnd, hdc);
    }
    return dpi;
}

void MainWindow::AdjustRectForDpi(RECT& rc, DWORD style, DWORD exStyle, UINT dpi) {
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        auto fn = reinterpret_cast<AdjustWindowRectExForDpiFn>(
            GetProcAddress(user32, "AdjustWindowRectExForDpi"));
        if (fn && fn(&rc, style, FALSE, exStyle, dpi)) {
            return;
        }
    }
    AdjustWindowRectEx(&rc, style, FALSE, exStyle);
}

bool MainWindow::Create(HINSTANCE hInstance, HICON icon, UINT showWindowMsg, bool startMinimized) {
    _hInstance = hInstance;
    _icon = icon;
    _showWindowMsg = showWindowMsg;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = &MainWindow::WndProc;
    wc.hInstance = _hInstance;
    wc.hIcon = _icon;
    wc.hIconSm = _icon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClassName;

    if (!RegisterClassExW(&wc)) {
        const DWORD err = GetLastError();
        if (err != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
    }

    _dpi = QueryWindowDpi(nullptr);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_THICKFRAME;
    const DWORD exStyle = WS_EX_APPWINDOW;

    RECT workArea{0, 0, 1920, 1080};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const int workW = (std::max)(400, static_cast<int>(workArea.right - workArea.left));
    const int workH = (std::max)(400, static_cast<int>(workArea.bottom - workArea.top));

    const int initDipW = _config.compactMixerMode ? kCompactClientWidth : kBaseClientWidth;
    const int initDipH = _config.compactMixerMode ? kCompactClientHeight : kBaseClientHeight;
    RECT wr{0, 0, S(initDipW), S(initDipH)};
    AdjustRectForDpi(wr, style, exStyle, _dpi);
    int winW = (std::min)(static_cast<int>(wr.right - wr.left), (workW * 92) / 100);
    int winH = (std::min)(static_cast<int>(wr.bottom - wr.top), (workH * 92) / 100);

    const int posX = workArea.left + (workW - winW) / 2;
    const int posY = workArea.top + (workH - winH) / 2;

    _hwnd = CreateWindowExW(
        exStyle,
        kWindowClassName,
        L"Earshot",
        style,
        posX,
        posY,
        winW,
        winH,
        nullptr,
        nullptr,
        _hInstance,
        this);

    if (!_hwnd) {
        return false;
    }

    // Re-query exact monitor DPI for the newly created window
    const UINT actualDpi = QueryWindowDpi(_hwnd);
    if (actualDpi != _dpi) {
        _dpi = actualDpi;
        RECT wr2{0, 0, S(initDipW), S(initDipH)};
        AdjustRectForDpi(wr2, style, exStyle, _dpi);
        winW = (std::min)(static_cast<int>(wr2.right - wr2.left), (workW * 92) / 100);
        winH = (std::min)(static_cast<int>(wr2.bottom - wr2.top), (workH * 92) / 100);
        SetWindowPos(_hwnd, nullptr,
                     workArea.left + (workW - winW) / 2,
                     workArea.top + (workH - winH) / 2,
                     winW, winH,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }

    RECT clientRc{};
    if (GetClientRect(_hwnd, &clientRc)) {
        _clientW = (std::max)(1, static_cast<int>(clientRc.right - clientRc.left));
        _clientH = (std::max)(1, static_cast<int>(clientRc.bottom - clientRc.top));
    }

    if (_icon) {
        SendMessageW(_hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(_icon));
        SendMessageW(_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(_icon));
    }

    ApplyDarkTitleBar();
    ApplyCompactTopMost();
    CreateFonts();

    _tray.Create(_hwnd, _icon, L"Earshot - Gaming Audio Mixer");

    // Sync startup checkbox with actual registry state
    _config.startWithWindows = ConfigStore::IsStartWithWindowsEnabled();
    _osd.ApplyConfig(_config);

    RefreshAudioState();
    RefreshDiscoveredApps(true);

    // Always-on background auto-scanner (runs every 2s even when minimized to tray)
    SetTimer(_hwnd, kTimerAutoScanId, kTimerAutoScanMs, nullptr);

    if (!startMinimized) {
        ShowWindow(_hwnd, SW_SHOW);
        UpdateWindow(_hwnd);
        StartRefreshTimer();
    } else {
        ShowWindow(_hwnd, SW_HIDE);
    }

    return true;
}

void MainWindow::ShowAndActivate() {
    if (!_hwnd || !IsWindow(_hwnd)) {
        return;
    }

    if (IsIconic(_hwnd)) {
        ShowWindow(_hwnd, SW_RESTORE);
    } else {
        ShowWindow(_hwnd, SW_SHOW);
    }

    SetForegroundWindow(_hwnd);
    BringWindowToTop(_hwnd);

    if (!_inModalMenu) {
        RefreshAudioState();
        if (_activeTab == Tab::ScanApps) {
            RefreshDiscoveredApps(true);
        }
        StartRefreshTimer();
    }
    InvalidateRect(_hwnd, nullptr, FALSE);
}

void MainWindow::ForceExit() {
    _forceExit = true;
    CancelRecording();
    StopRefreshTimer();
    if (_hwnd && IsWindow(_hwnd)) {
        DestroyWindow(_hwnd);
    }
}

void MainWindow::ApplyDarkTitleBar() {
    if (!_hwnd) {
        return;
    }
    BOOL useDark = TRUE;
    if (FAILED(DwmSetWindowAttribute(_hwnd, kDwmwaUseImmersiveDarkMode, &useDark, sizeof(useDark)))) {
        DwmSetWindowAttribute(_hwnd, kDwmwaUseImmersiveDarkModeOld, &useDark, sizeof(useDark));
    }
    DWORD cornerPref = kDwmwcpRound;
    DwmSetWindowAttribute(_hwnd, kDwmwaWindowCornerPreference, &cornerPref, sizeof(cornerPref));
}

void MainWindow::CreateFonts() {
    DestroyFonts();
    auto makeFont = [this](int dipHeight, int weight, const wchar_t* face) -> HFONT {
        return CreateFontW(
            -S(dipHeight), 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, face);
    };

    _fontTitle     = makeFont(22, FW_BOLD,     L"Segoe UI");
    _fontSubtitle  = makeFont(12, FW_NORMAL,   L"Segoe UI");
    _fontSection   = makeFont(11, FW_BOLD,     L"Segoe UI");
    _fontBody      = makeFont(14, FW_NORMAL,   L"Segoe UI");
    _fontBodyBold  = makeFont(14, FW_SEMIBOLD, L"Segoe UI");
    _fontSmall     = makeFont(12, FW_NORMAL,   L"Segoe UI");
    _fontSmallBold = makeFont(12, FW_SEMIBOLD, L"Segoe UI");
    _fontMono      = makeFont(12, FW_SEMIBOLD, L"Consolas");
}

void MainWindow::DestroyFonts() {
    auto del = [](HFONT& f) {
        if (f) {
            DeleteObject(f);
            f = nullptr;
        }
    };
    del(_fontTitle);
    del(_fontSubtitle);
    del(_fontSection);
    del(_fontBody);
    del(_fontBodyBold);
    del(_fontSmall);
    del(_fontSmallBold);
    del(_fontMono);
}

void MainWindow::StartRefreshTimer() {
    if (_hwnd && IsWindow(_hwnd) && !_timerActive && !_inModalMenu) {
        if (SetTimer(_hwnd, kTimerRefreshId, kTimerRefreshMs, nullptr) != 0) {
            _timerActive = true;
        }
    }
}

void MainWindow::StopRefreshTimer() {
    if (_hwnd && _timerActive) {
        KillTimer(_hwnd, kTimerRefreshId);
        _timerActive = false;
    }
}

void MainWindow::RefreshAudioState() {
    // Remember last non-Earshot foreground process for highlighting in mixer
    const ForegroundApp fg = ProcessTracker::GetForegroundApp();
    if (fg.pid != 0 && fg.pid != GetCurrentProcessId()) {
        _lastForegroundPid = fg.pid;
        _lastForegroundProcess = fg.processName;
    }

    _renderDevices = FilterPlaybackDevices(_audio.GetDevices(DeviceFlow::Render));
    _captureDevices = _audio.GetDevices(DeviceFlow::Capture);

    DeviceInfo defRender{};
    if (_audio.GetDefaultDevice(DeviceFlow::Render, defRender)) {
        if (_dragTarget == DragTarget::MasterSlider && _hasMasterDevice) {
            defRender.volume = _masterDevice.volume;
        }
        _masterDevice = std::move(defRender);
        _hasMasterDevice = true;
    } else {
        _masterDevice = DeviceInfo{};
        _hasMasterDevice = false;
    }

    DeviceInfo defMic{};
    if (_audio.GetDefaultDevice(DeviceFlow::Capture, defMic)) {
        _micMuted = defMic.isMuted;
        _micDevice = std::move(defMic);
        _hasMicDevice = true;
    } else {
        _micDevice = DeviceInfo{};
        _hasMicDevice = false;
        _micMuted = false;
    }

    _sessions = _audio.GetActiveSessions();
    RebuildMixerRows();
    AutoRememberAudioApps();

    if (_activeTab == Tab::ScanApps) {
        RefreshDiscoveredApps(false);
    }

    ClampScrollOffsets();
}

void MainWindow::RebuildMixerRows() {
    float preservedDragVol = -1.0f;
    if (_dragTarget == DragTarget::SessionSlider && !_dragAppKey.empty()) {
        for (const auto& row : _mixerRows) {
            if (row.key == _dragAppKey) {
                preservedDragVol = row.volume;
                break;
            }
        }
    }

    float preservedChannelDragVol = -1.0f;
    if (_dragTarget == DragTarget::ChannelSlider && !_dragChannelDeviceId.empty()) {
        for (const auto& ch : _mixerChannels) {
            if (ch.deviceId == _dragChannelDeviceId) {
                preservedChannelDragVol = ch.volume;
                break;
            }
        }
    }

    struct GroupAcc {
        MixerAppRow row;
        int bestRepScore = -1;
        float bestRepPeak = -1.0f;
    };

    auto scoreSession = [](const SessionInfo& s) -> int {
        int score = 0;
        if (s.peak > 0.001f) score += 8;
        if (s.isAudioActive) score += 4;
        if (s.isDefaultDevice) score += 1;
        return score;
    };

    std::vector<GroupAcc> groups;
    std::unordered_map<std::wstring, size_t> keyToIdx;

    for (const auto& s : _sessions) {
        if (IsSonarMicDeviceName(s.deviceName)) {
            continue;
        }
        std::wstring baseName = !s.processName.empty() ? s.processName : s.displayName;
        if (baseName.empty()) {
            continue;
        }
        if (!s.isSystemSounds && ProcessTracker::IsIgnoredSystemProcess(baseName)) {
            continue;
        }

        // Strictly per-channel grouping: merge same-app multi-process sessions ONLY on the same deviceId
        const std::wstring stem = StripExeSuffix(baseName);
        const std::wstring lowerStem = ToLowerWide(!stem.empty() ? stem : baseName);
        std::wstring key = s.isSystemSounds
                               ? (L"sys|" + s.deviceId)
                               : (L"app|" + s.deviceId + L"|" + lowerStem);

        const int repScore = scoreSession(s);
        auto it = keyToIdx.find(key);
        if (it == keyToIdx.end()) {
            GroupAcc acc{};
            acc.row.key = key;
            acc.row.processName = s.processName;
            acc.row.displayName = !s.displayName.empty() ? s.displayName : stem;
            acc.row.deviceId = s.deviceId;
            acc.row.deviceName = s.deviceName;
            acc.row.isDefaultDevice = s.isDefaultDevice;
            acc.row.isSystemSounds = s.isSystemSounds;
            acc.row.isAudioActive = s.isAudioActive;
            acc.row.volume = s.volume;
            acc.row.isMuted = s.isMuted;
            acc.row.peak = s.peak;
            if (!s.sessionId.empty()) {
                acc.row.sessionIds.push_back(s.sessionId);
            }
            if (s.processId != 0 && !s.isSystemSounds) {
                acc.row.pids.push_back(s.processId);
            }
            acc.bestRepScore = repScore;
            acc.bestRepPeak = s.peak;
            keyToIdx.emplace(std::move(key), groups.size());
            groups.push_back(std::move(acc));
        } else {
            GroupAcc& acc = groups[it->second];
            if (!s.sessionId.empty() &&
                std::find(acc.row.sessionIds.begin(), acc.row.sessionIds.end(), s.sessionId) == acc.row.sessionIds.end()) {
                acc.row.sessionIds.push_back(s.sessionId);
            }
            if (s.processId != 0 && !s.isSystemSounds &&
                std::find(acc.row.pids.begin(), acc.row.pids.end(), s.processId) == acc.row.pids.end()) {
                acc.row.pids.push_back(s.processId);
            }
            if (s.isAudioActive) {
                acc.row.isAudioActive = true;
            }
            if (s.isDefaultDevice) {
                acc.row.isDefaultDevice = true;
            }
            if (s.peak > acc.row.peak) {
                acc.row.peak = s.peak;
            }
            // App on this channel is considered muted only if all its sessions on this channel are muted
            acc.row.isMuted = acc.row.isMuted && s.isMuted;

            const bool betterRep =
                (repScore > acc.bestRepScore) ||
                (repScore == acc.bestRepScore && s.peak > acc.bestRepPeak);
            if (betterRep) {
                acc.bestRepScore = repScore;
                acc.bestRepPeak = s.peak;
                acc.row.volume = s.volume;
            }
        }
    }

    auto isRowFg = [&](const MixerAppRow& r) {
        if (r.isSystemSounds) {
            return false;
        }
        if (_lastForegroundPid != 0 &&
            std::find(r.pids.begin(), r.pids.end(), _lastForegroundPid) != r.pids.end()) {
            return true;
        }
        return !_lastForegroundProcess.empty() &&
               (EqualsIgnoreCase(r.processName, _lastForegroundProcess) ||
                EqualsIgnoreCase(StripExeSuffix(r.processName), StripExeSuffix(_lastForegroundProcess)));
    };

    struct ChannelAcc {
        MixerChannelGroup group;
        std::vector<MixerAppRow> rows;
    };

    std::vector<ChannelAcc> channels;
    std::unordered_map<std::wstring, size_t> devToIdx;

    for (auto& g : groups) {
        if (preservedDragVol >= 0.0f && g.row.key == _dragAppKey) {
            g.row.volume = preservedDragVol;
        }

        const std::wstring& devId = g.row.deviceId;
        auto it = devToIdx.find(devId);
        if (it == devToIdx.end()) {
            ChannelAcc chAcc{};
            chAcc.group.deviceId = devId;
            chAcc.group.deviceName = g.row.deviceName;
            chAcc.group.isDefault = g.row.isDefaultDevice;
            devToIdx.emplace(devId, channels.size());
            channels.push_back(std::move(chAcc));
            it = devToIdx.find(devId);
        }

        ChannelAcc& chAcc = channels[it->second];
        if (chAcc.group.deviceName.empty() && !g.row.deviceName.empty()) {
            chAcc.group.deviceName = g.row.deviceName;
        }
        if (g.row.isDefaultDevice) {
            chAcc.group.isDefault = true;
        }
        if (g.row.isAudioActive || g.row.peak > 0.005f) {
            chAcc.group.hasActiveAudio = true;
        }
        if (isRowFg(g.row)) {
            chAcc.group.hasForegroundApp = true;
        }
        chAcc.rows.push_back(std::move(g.row));
    }

    // Attach endpoint volume, mute, peak, and default state from _renderDevices
    for (auto& chAcc : channels) {
        for (const auto& dev : _renderDevices) {
            if (dev.id == chAcc.group.deviceId) {
                chAcc.group.hasEndpointInfo = true;
                if (!dev.name.empty()) {
                    chAcc.group.deviceName = dev.name;
                }
                chAcc.group.isDefault = dev.isDefault;
                chAcc.group.volume = dev.volume;
                chAcc.group.isMuted = dev.isMuted;
                chAcc.group.peak = dev.peak;
                break;
            }
        }
        if (!chAcc.group.hasEndpointInfo && _hasMasterDevice && _masterDevice.id == chAcc.group.deviceId) {
            chAcc.group.hasEndpointInfo = true;
            if (!_masterDevice.name.empty()) {
                chAcc.group.deviceName = _masterDevice.name;
            }
            chAcc.group.isDefault = true;
            chAcc.group.volume = _masterDevice.volume;
            chAcc.group.isMuted = _masterDevice.isMuted;
            chAcc.group.peak = _masterDevice.peak;
        }

        chAcc.group.shortName = FormatShortDeviceTag(chAcc.group.deviceName);
        if (chAcc.group.shortName.empty()) {
            chAcc.group.shortName = !chAcc.group.deviceName.empty() ? chAcc.group.deviceName : L"Audio Channel";
        }

        if (preservedChannelDragVol >= 0.0f && chAcc.group.deviceId == _dragChannelDeviceId) {
            chAcc.group.volume = preservedChannelDragVol;
        }
    }

    // Sort channels deterministically: (1) isDefault, (2) hasActiveAudio, (3) hasForegroundApp, (4) alphabetical shortName
    std::stable_sort(channels.begin(), channels.end(), [](const ChannelAcc& a, const ChannelAcc& b) {
        if (a.group.isDefault != b.group.isDefault) {
            return a.group.isDefault;
        }
        if (a.group.hasActiveAudio != b.group.hasActiveAudio) {
            return a.group.hasActiveAudio;
        }
        if (a.group.hasForegroundApp != b.group.hasForegroundApp) {
            return a.group.hasForegroundApp;
        }
        return ToLowerWide(a.group.shortName) < ToLowerWide(b.group.shortName);
    });

    // Sort rows within each channel and flatten into _mixerRows
    std::vector<MixerChannelGroup> finalChannels;
    std::vector<MixerAppRow> finalRows;
    finalChannels.reserve(channels.size());
    finalRows.reserve(groups.size());

    for (auto& chAcc : channels) {
        std::stable_sort(chAcc.rows.begin(), chAcc.rows.end(), [&](const MixerAppRow& a, const MixerAppRow& b) {
            auto tier = [&](const MixerAppRow& r) -> int {
                if (r.isSystemSounds) return 3;
                if (isRowFg(r)) return 0;
                if (r.isAudioActive || r.peak > 0.005f) return 1;
                return 2;
            };
            const int ta = tier(a);
            const int tb = tier(b);
            if (ta != tb) {
                return ta < tb;
            }
            return ToLowerWide(a.displayName) < ToLowerWide(b.displayName);
        });

        chAcc.group.firstRowIndex = finalRows.size();
        chAcc.group.rowCount = chAcc.rows.size();
        for (auto& r : chAcc.rows) {
            finalRows.push_back(std::move(r));
        }
        finalChannels.push_back(std::move(chAcc.group));
    }

    _mixerChannels = std::move(finalChannels);
    _mixerRows = std::move(finalRows);
}

void MainWindow::AutoRememberAudioApps() {
    bool addedAny = false;
    for (const auto& s : _sessions) {
        if (s.isSystemSounds) {
            continue;
        }
        const std::wstring name = !s.displayName.empty() ? s.displayName : s.processName;
        if (name.empty() || ProcessTracker::IsIgnoredSystemProcess(name)) {
            continue;
        }
        if (name.rfind(L"PID ", 0) == 0) {
            continue;
        }
        if (ConfigStore::RememberScannedApp(_config, name)) {
            addedAny = true;
        }
    }
    if (addedAny) {
        ConfigStore::Save(_config);
    }
}

void MainWindow::RefreshDiscoveredApps(bool forceRunningScan) {
    const ULONGLONG now = GetTickCount64();
    if (forceRunningScan || _lastRunningScanMs == 0 || (now >= _lastRunningScanMs && (now - _lastRunningScanMs) >= 2000ULL)) {
        _runningCandidates = ProcessTracker::ScanRunningAudioCandidateApps(_config);
        _lastRunningScanMs = now;
    }
    _discoveredApps = ProcessTracker::BuildDiscoveredAppList(_sessions, _runningCandidates, _config);
    ClampScrollOffsets();
}

void MainWindow::CancelRecording() {
    if (_recordingIndex >= 0 || _hotkey.IsRecording()) {
        _recordingIndex = -1;
        _hotkey.SetRecordingMode(false);
    }
}

void MainWindow::SelectPlaybackDevice(DeviceInfo dev) {
    if (dev.id.empty()) {
        return;
    }
    gt::LogBreadcrumb("SwitchPlayback");
    if (_audio.SetDefaultDeviceForFlow(dev.id, DeviceFlow::Render)) {
        if (_config.osdEnabled) {
            OsdPayload osd{};
            osd.title = L"Playback Device";
            osd.subtitle = dev.name;
            osd.volumePercent = static_cast<int>(std::lround(Clamp01(dev.volume) * 100.0f));
            osd.isMuted = dev.isMuted;
            osd.isDeviceSwitch = true;
            _osd.Show(osd);
        }
        RefreshAudioState();
        if (_hwnd && IsWindow(_hwnd) && IsWindowVisible(_hwnd)) {
            InvalidateRect(_hwnd, nullptr, FALSE);
        }
    }
}

void MainWindow::SelectMicDevice(DeviceInfo dev) {
    if (dev.id.empty()) {
        return;
    }
    gt::LogBreadcrumb("SwitchMic");
    if (_audio.SetDefaultDeviceForFlow(dev.id, DeviceFlow::Capture)) {
        if (_config.osdEnabled) {
            OsdPayload osd{};
            osd.title = L"Microphone Input";
            osd.subtitle = dev.name;
            osd.volumePercent = static_cast<int>(std::lround(Clamp01(dev.volume) * 100.0f));
            osd.isMuted = dev.isMuted;
            osd.isMic = true;
            osd.isDeviceSwitch = true;
            _osd.Show(osd);
        }
        RefreshAudioState();
        if (_hwnd && IsWindow(_hwnd) && IsWindowVisible(_hwnd)) {
            InvalidateRect(_hwnd, nullptr, FALSE);
        }
    }
}

void MainWindow::SelectPlaybackDeviceFromList(const std::vector<DeviceInfo>& devices, size_t index) {
    if (index >= devices.size()) {
        return;
    }
    DeviceInfo copy = devices[index];
    SelectPlaybackDevice(std::move(copy));
}

void MainWindow::SelectMicDeviceFromList(const std::vector<DeviceInfo>& devices, size_t index) {
    if (index >= devices.size()) {
        return;
    }
    DeviceInfo copy = devices[index];
    SelectMicDevice(std::move(copy));
}

void MainWindow::HandleTrayCommand(UINT cmd,
                                   const std::vector<DeviceInfo>& renderSnapshot,
                                   const std::vector<DeviceInfo>& captureSnapshot) {
    if (cmd == 0) {
        return;
    }
    if (cmd == TrayManager::IDM_TRAY_OPEN) {
        ShowAndActivate();
        return;
    }
    if (cmd == TrayManager::IDM_TRAY_COMPACT_MODE) {
        SetCompactMode(!_config.compactMixerMode, true);
        ShowAndActivate();
        return;
    }
    if (cmd == TrayManager::IDM_TRAY_MIC_MUTE) {
        gt::LogBreadcrumb("ToggleMicMute");
        OsdPayload osd{};
        if (_dispatcher.ToggleMicMute(_config, osd)) {
            if (_config.osdEnabled && !osd.title.empty()) {
                _osd.Show(osd);
            }
            RefreshAudioState();
            if (_hwnd && IsWindowVisible(_hwnd)) {
                InvalidateRect(_hwnd, nullptr, FALSE);
            }
        }
        return;
    }
    if (cmd == TrayManager::IDM_TRAY_CLOSE_TO_TRAY) {
        _config.closeBehavior = (_config.closeBehavior == CloseBehavior::MinimizeToTray)
                                    ? CloseBehavior::ExitApplication
                                    : CloseBehavior::MinimizeToTray;
        ConfigStore::Save(_config);
        if (_hwnd && IsWindowVisible(_hwnd)) {
            InvalidateRect(_hwnd, nullptr, FALSE);
        }
        return;
    }
    if (cmd == TrayManager::IDM_TRAY_STARTUP) {
        const bool target = !_config.startWithWindows;
        if (ConfigStore::SetStartWithWindows(target)) {
            _config.startWithWindows = target;
        } else {
            _config.startWithWindows = ConfigStore::IsStartWithWindowsEnabled();
        }
        ConfigStore::Save(_config);
        if (_hwnd && IsWindowVisible(_hwnd)) {
            InvalidateRect(_hwnd, nullptr, FALSE);
        }
        return;
    }
    if (cmd == TrayManager::IDM_TRAY_EXIT) {
        ForceExit();
        return;
    }
    if (cmd >= TrayManager::IDM_TRAY_DEVICE_BASE &&
        cmd < TrayManager::IDM_TRAY_DEVICE_BASE + TrayManager::kMaxTrayDevices) {
        const size_t idx = static_cast<size_t>(cmd - TrayManager::IDM_TRAY_DEVICE_BASE);
        SelectPlaybackDeviceFromList(renderSnapshot, idx);
        return;
    }
    if (cmd >= TrayManager::IDM_TRAY_MIC_BASE &&
        cmd < TrayManager::IDM_TRAY_MIC_BASE + TrayManager::kMaxTrayDevices) {
        const size_t idx = static_cast<size_t>(cmd - TrayManager::IDM_TRAY_MIC_BASE);
        SelectMicDeviceFromList(captureSnapshot, idx);
        return;
    }
}

void MainWindow::ShowDevicePopupMenu(int screenX, int screenY) {
    if (_inModalMenu || !_hwnd || !IsWindow(_hwnd)) {
        return;
    }

    gt::LogBreadcrumb("OpenPlaybackMenu");
    UINT selectedCmd = 0;
    std::vector<DeviceInfo> snapshot;
    {
        ModalMenuGuard guard(_inModalMenu);
        StopRefreshTimer();

        snapshot = FilterPlaybackDevices(_audio.GetDevices(DeviceFlow::Render));
        _renderDevices = snapshot;

        HMENU menu = CreatePopupMenu();
        if (menu) {
            if (snapshot.empty()) {
                AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"No playback devices found");
            } else {
                const size_t count = (std::min)(snapshot.size(), static_cast<size_t>(TrayManager::kMaxTrayDevices));
                for (size_t i = 0; i < count; ++i) {
                    UINT flags = MF_STRING;
                    if (snapshot[i].isDefault) {
                        flags |= MF_CHECKED;
                    }
                    AppendMenuW(menu, flags, kIdmPopupDeviceBase + static_cast<UINT>(i),
                                EscapeAmpersands(snapshot[i].name).c_str());
                }
            }

            SetForegroundWindow(_hwnd);
            selectedCmd = static_cast<UINT>(
                TrackPopupMenu(menu,
                               TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                               screenX,
                               screenY,
                               0,
                               _hwnd,
                               nullptr));
            PostMessageW(_hwnd, WM_NULL, 0, 0);
            DestroyMenu(menu);
        }
    }

    if (!_hwnd || !IsWindow(_hwnd)) {
        return;
    }

    if (selectedCmd >= kIdmPopupDeviceBase &&
        selectedCmd < kIdmPopupDeviceBase + TrayManager::kMaxTrayDevices) {
        const size_t idx = static_cast<size_t>(selectedCmd - kIdmPopupDeviceBase);
        if (idx < snapshot.size()) {
            SelectPlaybackDevice(snapshot[idx]);
        }
    }

    if (_hwnd && IsWindow(_hwnd) && IsWindowVisible(_hwnd) && !IsIconic(_hwnd)) {
        StartRefreshTimer();
    }
}

void MainWindow::ShowMicPopupMenu(int screenX, int screenY) {
    if (_inModalMenu || !_hwnd || !IsWindow(_hwnd)) {
        return;
    }

    gt::LogBreadcrumb("OpenMicMenu");
    UINT selectedCmd = 0;
    std::vector<DeviceInfo> snapshot;
    {
        ModalMenuGuard guard(_inModalMenu);
        StopRefreshTimer();

        snapshot = _audio.GetDevices(DeviceFlow::Capture);
        _captureDevices = snapshot;

        HMENU menu = CreatePopupMenu();
        if (menu) {
            if (snapshot.empty()) {
                AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"No microphone inputs found");
            } else {
                const size_t count = (std::min)(snapshot.size(), static_cast<size_t>(TrayManager::kMaxTrayDevices));
                for (size_t i = 0; i < count; ++i) {
                    UINT flags = MF_STRING;
                    if (snapshot[i].isDefault) {
                        flags |= MF_CHECKED;
                    }
                    AppendMenuW(menu, flags, kIdmPopupMicBase + static_cast<UINT>(i),
                                EscapeAmpersands(snapshot[i].name).c_str());
                }
            }

            SetForegroundWindow(_hwnd);
            selectedCmd = static_cast<UINT>(
                TrackPopupMenu(menu,
                               TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                               screenX,
                               screenY,
                               0,
                               _hwnd,
                               nullptr));
            PostMessageW(_hwnd, WM_NULL, 0, 0);
            DestroyMenu(menu);
        }
    }

    if (!_hwnd || !IsWindow(_hwnd)) {
        return;
    }

    if (selectedCmd >= kIdmPopupMicBase &&
        selectedCmd < kIdmPopupMicBase + TrayManager::kMaxTrayDevices) {
        const size_t idx = static_cast<size_t>(selectedCmd - kIdmPopupMicBase);
        if (idx < snapshot.size()) {
            SelectMicDevice(snapshot[idx]);
        }
    }

    if (_hwnd && IsWindow(_hwnd) && IsWindowVisible(_hwnd) && !IsIconic(_hwnd)) {
        StartRefreshTimer();
    }
}

RECT MainWindow::GetMixerViewportRect() const {
    if (_config.compactMixerMode) {
        const int padX = S(kCompactPadXDip);
        return RECT{
            padX,
            S(kCompactHeaderHDip + 6),
            _clientW - padX + S(2),
            _clientH - S(8)
        };
    }
    const int padX = S(kPadXDip);
    const int contentTop = S(kHeaderHDip + 8);
    const int contentBottom = _clientH - S(kFooterHDip + 8);
    const int appsTop = contentTop + S(kMasterCardHDip) + S(12);
    return RECT{
        padX + S(12),
        appsTop + S(36),
        _clientW - padX - S(10),
        contentBottom - S(12)
    };
}

int MainWindow::ComputeMixerContentHeight() const {
    if (_mixerChannels.empty()) {
        return 0;
    }
    const int headerH = S(_config.compactMixerMode ? kCompactChannelHeaderHDip : kChannelHeaderHDip);
    const int rowH = S(_config.compactMixerMode ? kCompactAppRowHDip : kAppRowHDip);
    const int rowGap = S(_config.compactMixerMode ? kCompactAppRowGapDip : kAppRowGapDip);
    const int pad = S(_config.compactMixerMode ? kCompactChannelPadDip : kChannelPaddingDip);
    const int chGap = S(_config.compactMixerMode ? kCompactChannelGapDip : kChannelGapDip);

    int totalH = 0;
    for (size_t c = 0; c < _mixerChannels.size(); ++c) {
        const size_t rc = _mixerChannels[c].rowCount;
        int cardH = headerH + pad;
        if (rc > 0) {
            cardH += static_cast<int>(rc) * rowH + static_cast<int>(rc - 1) * rowGap + pad;
        }
        totalH += cardH;
        if (c + 1 < _mixerChannels.size()) {
            totalH += chGap;
        }
    }
    return totalH;
}

void MainWindow::UpdateSliderFromMouse(int mouseX) {
    const int trackW = _dragSliderRect.right - _dragSliderRect.left;
    if (trackW <= 0) {
        return;
    }
    const float vol = Clamp01(static_cast<float>(mouseX - _dragSliderRect.left) / static_cast<float>(trackW));

    if (_dragTarget == DragTarget::MasterSlider && _hasMasterDevice) {
        _masterDevice.volume = vol;
        _audio.SetDeviceVolume(_masterDevice.id, vol);
        for (auto& ch : _mixerChannels) {
            if (ch.deviceId == _masterDevice.id) {
                ch.volume = vol;
                break;
            }
        }
        InvalidateRect(_hwnd, nullptr, FALSE);
    } else if (_dragTarget == DragTarget::ChannelSlider && !_dragChannelDeviceId.empty()) {
        for (auto& ch : _mixerChannels) {
            if (ch.deviceId == _dragChannelDeviceId) {
                ch.volume = vol;
                _audio.SetDeviceVolume(ch.deviceId, vol);
                if (_hasMasterDevice && _masterDevice.id == ch.deviceId) {
                    _masterDevice.volume = vol;
                }
                InvalidateRect(_hwnd, nullptr, FALSE);
                break;
            }
        }
    } else if (_dragTarget == DragTarget::SessionSlider) {
        for (auto& row : _mixerRows) {
            if (row.key == _dragAppKey) {
                row.volume = vol;
                bool applied = false;
                if (!row.sessionIds.empty()) {
                    applied = _audio.SetDeviceSessionVolumesByIds(row.deviceId, row.sessionIds, vol);
                }
                if (!applied && !row.isSystemSounds) {
                    for (DWORD pid : row.pids) {
                        if (pid != 0 && _audio.SetSessionVolumeOnDevice(row.deviceId, pid, vol)) {
                            applied = true;
                        }
                    }
                }
                InvalidateRect(_hwnd, nullptr, FALSE);
                break;
            }
        }
    } else if (_dragTarget == DragTarget::SettingsOpacitySlider) {
        const int pct = ClampInt(static_cast<int>(std::lround(25.0f + vol * 75.0f)), 25, 100);
        _config.osdOpacity = static_cast<float>(pct) / 100.0f;
        _settingsDragDirty = true;
        const ULONGLONG now = GetTickCount64();
        if (now - _lastOsdPreviewMs >= 50ULL) {
            _lastOsdPreviewMs = now;
            _osd.ShowPreview(_config);
        }
        InvalidateRect(_hwnd, nullptr, FALSE);
    } else if (_dragTarget == DragTarget::SettingsContrastSlider) {
        const int pct = ClampInt(static_cast<int>(std::lround(vol * 100.0f)), 0, 100);
        _config.osdContrast = static_cast<float>(pct) / 100.0f;
        _settingsDragDirty = true;
        const ULONGLONG now = GetTickCount64();
        if (now - _lastOsdPreviewMs >= 50ULL) {
            _lastOsdPreviewMs = now;
            _osd.ShowPreview(_config);
        }
        InvalidateRect(_hwnd, nullptr, FALSE);
    } else if (_dragTarget == DragTarget::SettingsDurationSlider) {
        const int steps = ClampInt(static_cast<int>(std::lround(vol * 34.0f)), 0, 34);
        _config.osdDurationMs = 600 + steps * 100;
        _settingsDragDirty = true;
        InvalidateRect(_hwnd, nullptr, FALSE);
    } else if (_dragTarget == DragTarget::SettingsMarginSlider) {
        _config.osdEdgeMarginDip = ClampInt(static_cast<int>(std::lround(8.0f + vol * 88.0f)), 8, 96);
        _settingsDragDirty = true;
        const ULONGLONG now = GetTickCount64();
        if (now - _lastOsdPreviewMs >= 50ULL) {
            _lastOsdPreviewMs = now;
            _osd.ShowPreview(_config);
        }
        InvalidateRect(_hwnd, nullptr, FALSE);
    } else if (_dragTarget == DragTarget::SettingsVolStepSlider) {
        const int step = ClampInt(static_cast<int>(std::lround(1.0f + vol * 24.0f)), 1, 25);
        _config.defaultVolumeStepPercent = static_cast<float>(step);
        for (auto& kb : _config.keybinds) {
            if (kb.action == HotkeyAction::VolumeUp || kb.action == HotkeyAction::VolumeDown) {
                kb.stepPercent = _config.defaultVolumeStepPercent;
            }
        }
        _settingsDragDirty = true;
        InvalidateRect(_hwnd, nullptr, FALSE);
    } else if (_dragTarget == DragTarget::SettingsDuckSlider) {
        const int duck = ClampInt(static_cast<int>(std::lround(5.0f + vol * 90.0f)), 5, 95);
        _config.duckPercent = static_cast<float>(duck);
        _settingsDragDirty = true;
        InvalidateRect(_hwnd, nullptr, FALSE);
    }
}

bool MainWindow::IsOsdSettingsDrag(DragTarget target) {
    return target == DragTarget::SettingsOpacitySlider ||
           target == DragTarget::SettingsContrastSlider ||
           target == DragTarget::SettingsDurationSlider ||
           target == DragTarget::SettingsMarginSlider;
}

void MainWindow::FinishSliderDrag(bool releaseCapture) {
    if (_dragTarget == DragTarget::None) {
        return;
    }
    const DragTarget finishedTarget = _dragTarget;
    _dragTarget = DragTarget::None;
    _dragSessionIndex = -1;
    _dragAppKey.clear();
    _dragChannelDeviceId.clear();

    if (releaseCapture && GetCapture() == _hwnd) {
        ReleaseCapture();
    }

    if (_settingsDragDirty) {
        _settingsDragDirty = false;
        ConfigStore::Save(_config);
        if (finishedTarget == DragTarget::SettingsVolStepSlider) {
            _hotkey.UpdateBindings(_config.keybinds);
        }
        _osd.ApplyConfig(_config);
        if (IsOsdSettingsDrag(finishedTarget)) {
            _lastOsdPreviewMs = GetTickCount64();
            _osd.ShowPreview(_config);
        }
    }

    InvalidateRect(_hwnd, nullptr, FALSE);
}

void MainWindow::ClampScrollOffsets() {
    const int contentTop = S(kHeaderHDip + 8);
    const int contentBottom = _clientH - S(kFooterHDip + 8);

    _mixerContentHeight = ComputeMixerContentHeight();
    const RECT mixerViewport = GetMixerViewportRect();
    const int mixerViewportH = (std::max)(1, static_cast<int>(mixerViewport.bottom - mixerViewport.top));
    const int maxMixerScroll = (std::max)(0, _mixerContentHeight - mixerViewportH);
    _mixerScroll = ClampInt(_mixerScroll, 0, maxMixerScroll);

    const int scanViewportH = (std::max)(1, (contentBottom - S(12)) - (contentTop + S(62)));
    const int maxScanScroll = (std::max)(0, _scanContentHeight - scanViewportH);
    _scanScroll = ClampInt(_scanScroll, 0, maxScanScroll);

    const int recordingBannerOffset = (_recordingIndex >= 0) ? S(38) : 0;
    const int keybindsViewportH = (std::max)(1, (contentBottom - S(12)) - (contentTop + S(44) + recordingBannerOffset));
    const int maxKeybindsScroll = (std::max)(0, _keybindsContentHeight - keybindsViewportH);
    _keybindsScroll = ClampInt(_keybindsScroll, 0, maxKeybindsScroll);

    const int settingsViewportH = (std::max)(1, (contentBottom - S(12)) - (contentTop + S(52)));
    const int maxSettingsScroll = (std::max)(0, _settingsContentHeight - settingsViewportH);
    _settingsScroll = ClampInt(_settingsScroll, 0, maxSettingsScroll);
}

const MainWindow::HitZone* MainWindow::HitTest(POINT pt) const {
    for (auto it = _hitZones.rbegin(); it != _hitZones.rend(); ++it) {
        if (it->clippedToScroll && !PtInRect(&_scrollViewportRect, pt)) {
            continue;
        }
        if (PtInRect(&it->rect, pt)) {
            return &(*it);
        }
    }
    return nullptr;
}

void MainWindow::AddHitZone(const RECT& rc, HitKind kind, int index, bool clippedToScroll) {
    _hitZones.push_back(HitZone{rc, kind, index, clippedToScroll});
}

void MainWindow::FillRoundRect(HDC hdc, const RECT& rc, int radius, COLORREF fill, COLORREF border, int borderWidth) {
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = (borderWidth > 0) ? CreatePen(PS_SOLID, borderWidth, border)
                                 : static_cast<HPEN>(GetStockObject(NULL_PEN));
    HGDIOBJ oldBrush = SelectObject(hdc, brush);
    HGDIOBJ oldPen = SelectObject(hdc, pen);

    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);

    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(brush);
    if (borderWidth > 0) {
        DeleteObject(pen);
    }
}

void MainWindow::DrawTextClipped(HDC hdc, const std::wstring& text, const RECT& rc, HFONT font, COLORREF color, UINT format) {
    RECT r = rc;
    HGDIOBJ oldFont = SelectObject(hdc, font);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, color);
    DrawTextW(hdc, text.c_str(), static_cast<int>(text.size()), &r, format | DT_NOPREFIX);
    SelectObject(hdc, oldFont);
}

std::wstring MainWindow::FormatShortDeviceTag(const std::wstring& deviceName) {
    if (deviceName.empty()) {
        return {};
    }
    const std::wstring lower = ToLowerWide(deviceName);

    // Compact SteelSeries Sonar names: "SteelSeries Sonar - Media (SteelSeries Sonar Virtual Audio Device)" -> "Sonar Media"
    const std::wstring sonarPrefix = L"steelseries sonar - ";
    if (lower.rfind(sonarPrefix, 0) == 0) {
        std::wstring rest = deviceName.substr(sonarPrefix.size());
        const size_t paren = rest.find(L'(');
        if (paren != std::wstring::npos) {
            rest = TrimWideStr(rest.substr(0, paren));
        }
        if (!rest.empty()) {
            return L"Sonar " + rest;
        }
        return L"Sonar";
    }

    // Compact standard Windows names like "Speakers (3- Schiit Modi 3+)" -> "Schiit Modi 3+"
    const size_t openParen = deviceName.find(L'(');
    const size_t closeParen = deviceName.rfind(L')');
    if (openParen != std::wstring::npos && closeParen != std::wstring::npos && closeParen > openParen + 1) {
        std::wstring inner = TrimWideStr(deviceName.substr(openParen + 1, closeParen - openParen - 1));
        // Strip leading Windows USB enumeration prefix like "3- " or "2- "
        size_t dashPos = inner.find(L"- ");
        if (dashPos != std::wstring::npos && dashPos <= 3) {
            bool allDigits = true;
            for (size_t i = 0; i < dashPos; ++i) {
                if (inner[i] < L'0' || inner[i] > L'9') {
                    allDigits = false;
                    break;
                }
            }
            if (allDigits) {
                inner = TrimWideStr(inner.substr(dashPos + 2));
            }
        }
        const std::wstring innerLower = ToLowerWide(inner);
        if (!inner.empty() &&
            innerLower.find(L"high definition audio") == std::wstring::npos &&
            innerLower.find(L"virtual audio device") == std::wstring::npos) {
            return inner;
        }
        std::wstring outer = TrimWideStr(deviceName.substr(0, openParen));
        if (!outer.empty()) {
            return outer;
        }
    }

    return deviceName;
}

std::wstring MainWindow::FormatTargetSubtitle(const KeyBind& kb) {
    std::wstring targetStr;
    switch (kb.target) {
        case HotkeyTarget::ActiveGame:   targetStr = L"Active Game"; break;
        case HotkeyTarget::SpecificApp:  targetStr = kb.targetApp.empty() ? L"Specific App" : kb.targetApp; break;
        case HotkeyTarget::MasterOutput: targetStr = L"Master Output"; break;
        case HotkeyTarget::DefaultMic:   targetStr = L"Default Mic"; break;
        case HotkeyTarget::AllOtherApps: targetStr = L"Background Apps"; break;
    }

    if (kb.action == HotkeyAction::VolumeUp || kb.action == HotkeyAction::VolumeDown) {
        const int step = static_cast<int>(std::lround(kb.stepPercent));
        targetStr += L"  \u2022  \u00B1" + std::to_wstring(step) + L"%";
    } else if (kb.action == HotkeyAction::CyclePlaybackDevice) {
        targetStr = L"Playback Devices";
    } else if (kb.action == HotkeyAction::CycleMicDevice) {
        targetStr = L"Microphone Inputs";
    } else if (kb.action == HotkeyAction::ToggleDucking) {
        targetStr = L"Background Apps";
    } else if (kb.action == HotkeyAction::ToggleMainWindow) {
        targetStr = L"Earshot Window";
    }
    return targetStr;
}

bool MainWindow::EqualsIgnoreCase(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(a[i]) != std::towlower(b[i])) {
            return false;
        }
    }
    return true;
}

void MainWindow::PaintToggleSwitch(HDC hdc, const RECT& rc, bool enabled, bool hovered) {
    const int h = rc.bottom - rc.top;
    const int rad = (std::max)(6, h / 2);
    FillRoundRect(hdc, rc, rad,
                  enabled ? kColAccentDark : (hovered ? kColPillHover : kColTrackBg),
                  enabled ? kColAccent : (hovered ? kColAccent : kColBorderBright), 1);

    const int inset = (std::max)(3, S(3));
    const int knobR = (std::max)(4, (h - inset * 2) / 2);
    const int knobCy = (rc.top + rc.bottom) / 2;
    const int knobCx = enabled ? (rc.right - inset - knobR) : (rc.left + inset + knobR);
    RECT knobRc{knobCx - knobR, knobCy - knobR, knobCx + knobR, knobCy + knobR};
    FillRoundRect(hdc, knobRc, knobR * 2,
                  enabled ? kColAccent : kColTextSecondary,
                  enabled ? kColAccentBright : kColTextSecondary, 0);
}

void MainWindow::PaintSlider(HDC hdc, const RECT& trackRect, float value01, bool muted, bool hovered, bool dragging) {
    const float v = Clamp01(value01);
    const int cy = (trackRect.top + trackRect.bottom) / 2;
    const int trackH = (std::max)(4, S(6));

    RECT bg{trackRect.left, cy - trackH / 2, trackRect.right, cy + trackH / 2};
    FillRoundRect(hdc, bg, trackH, kColTrackBg, kColTrackBg, 0);

    const int width = trackRect.right - trackRect.left;
    const int fillW = static_cast<int>(std::lround(static_cast<float>(width) * v));
    const COLORREF fillCol = muted ? kColRed : (dragging || hovered ? kColAccentBright : kColAccent);

    if (fillW > 2) {
        RECT fg{trackRect.left, bg.top, trackRect.left + fillW, bg.bottom};
        FillRoundRect(hdc, fg, trackH, fillCol, fillCol, 0);
    }

    // Circular thumb
    const int thumbR = S((dragging || hovered) ? 8 : 7);
    const int thumbX = ClampInt(trackRect.left + fillW, trackRect.left + thumbR, trackRect.right - thumbR);
    RECT thumb{thumbX - thumbR, cy - thumbR, thumbX + thumbR, cy + thumbR};

    if (dragging || hovered) {
        const int glowPad = S(2);
        RECT glow{thumb.left - glowPad, thumb.top - glowPad, thumb.right + glowPad, thumb.bottom + glowPad};
        FillRoundRect(hdc, glow, (thumbR + glowPad) * 2, muted ? kColRedFill : kColAccentGlow, kColAccentGlow, 0);
    }
    FillRoundRect(hdc, thumb, thumbR * 2, kColTextPrimary, fillCol, (std::max)(1, S(2)));
}

void MainWindow::PaintPeakMeter(HDC hdc, const RECT& meterRect, float peak01, bool muted) {
    const int rad = S(4);
    FillRoundRect(hdc, meterRect, rad, kColPeakBg, kColPeakBg, 0);
    if (muted || peak01 <= 0.005f) {
        return;
    }
    const float p = Clamp01(peak01);
    const int totalW = meterRect.right - meterRect.left;
    const int fillW = (std::max)(S(3), static_cast<int>(std::lround(static_cast<float>(totalW) * p)));

    COLORREF col = kColGreen;
    if (p > 0.88f) {
        col = kColRed;
    } else if (p > 0.65f) {
        col = kColAccent;
    }

    RECT fg{meterRect.left, meterRect.top, meterRect.left + fillW, meterRect.bottom};
    FillRoundRect(hdc, fg, rad, col, col, 0);
}

void MainWindow::PaintScrollbar(HDC hdc, const RECT& viewport, int contentHeight, int scrollOffset) {
    const int viewH = viewport.bottom - viewport.top;
    if (contentHeight <= viewH || viewH <= 0) {
        return;
    }
    const int maxScroll = contentHeight - viewH;
    const int barW = (std::max)(3, S(4));
    const int trackX = viewport.right - S(6);
    const int thumbH = (std::max)(S(28), static_cast<int>(static_cast<float>(viewH) * (static_cast<float>(viewH) / static_cast<float>(contentHeight))));
    const int travel = viewH - thumbH;
    const int thumbY = viewport.top + (maxScroll > 0 ? static_cast<int>(static_cast<float>(scrollOffset) / static_cast<float>(maxScroll) * static_cast<float>(travel)) : 0);

    RECT track{trackX, viewport.top + S(2), trackX + barW, viewport.bottom - S(2)};
    FillRoundRect(hdc, track, barW, kColPeakBg, kColPeakBg, 0);

    RECT thumb{trackX, thumbY, trackX + barW, thumbY + thumbH};
    FillRoundRect(hdc, thumb, barW, kColBorderBright, kColBorderBright, 0);
}

void MainWindow::ApplyCompactTopMost() {
    if (!_hwnd || !IsWindow(_hwnd)) {
        return;
    }
    const bool pinTop = _config.compactMixerMode && _config.compactAlwaysOnTop;
    SetWindowPos(_hwnd,
                 pinTop ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void MainWindow::SetCompactMode(bool compact, bool saveConfig) {
    if (_config.compactMixerMode == compact) {
        ApplyCompactTopMost();
        return;
    }

    CancelRecording();
    FinishSliderDrag(true);

    RECT workArea{0, 0, 1920, 1080};
    if (_hwnd && IsWindow(_hwnd)) {
        HMONITOR mon = MonitorFromWindow(_hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (mon && GetMonitorInfoW(mon, &mi)) {
            workArea = mi.rcWork;
        } else {
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        }
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    }

    const int workW = (std::max)(360, static_cast<int>(workArea.right - workArea.left));
    const int workH = (std::max)(320, static_cast<int>(workArea.bottom - workArea.top));
    const DWORD style = _hwnd ? static_cast<DWORD>(GetWindowLongPtrW(_hwnd, GWL_STYLE))
                              : (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_THICKFRAME);
    const DWORD exStyle = _hwnd ? static_cast<DWORD>(GetWindowLongPtrW(_hwnd, GWL_EXSTYLE)) : WS_EX_APPWINDOW;

    if (compact) {
        if (_hwnd && IsWindow(_hwnd)) {
            if (IsZoomed(_hwnd)) {
                ShowWindow(_hwnd, SW_RESTORE);
            }
            if (GetWindowRect(_hwnd, &_savedFullRect)) {
                _hasSavedFullRect = true;
            }
        }

        _config.compactMixerMode = true;
        _activeTab = Tab::Mixer;
        _mixerScroll = 0;

        RECT wr{0, 0, S(kCompactClientWidth), S(kCompactClientHeight)};
        AdjustRectForDpi(wr, style, exStyle, _dpi);
        int targetW = (_savedCompactW > 0) ? _savedCompactW : static_cast<int>(wr.right - wr.left);
        int targetH = (_savedCompactH > 0) ? _savedCompactH : static_cast<int>(wr.bottom - wr.top);
        targetW = (std::min)(targetW, (workW * 92) / 100);
        targetH = (std::min)(targetH, (workH * 92) / 100);

        int newX = workArea.left + (workW - targetW) / 2;
        int newY = workArea.top + (workH - targetH) / 2;
        if (_hasSavedFullRect) {
            newX = _savedFullRect.right - targetW;
            newY = _savedFullRect.top;
        }
        newX = ClampInt(newX, workArea.left, (std::max)(workArea.left, workArea.right - targetW));
        newY = ClampInt(newY, workArea.top, (std::max)(workArea.top, workArea.bottom - targetH));

        if (_hwnd && IsWindow(_hwnd)) {
            SetWindowPos(_hwnd,
                         _config.compactAlwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST,
                         newX, newY, targetW, targetH,
                         SWP_NOACTIVATE);
        }
    } else {
        if (_hwnd && IsWindow(_hwnd)) {
            if (IsZoomed(_hwnd)) {
                ShowWindow(_hwnd, SW_RESTORE);
            }
            RECT curRc{};
            if (GetWindowRect(_hwnd, &curRc)) {
                _savedCompactW = curRc.right - curRc.left;
                _savedCompactH = curRc.bottom - curRc.top;
            }
        }

        _config.compactMixerMode = false;
        _mixerScroll = 0;

        RECT wr{0, 0, S(kBaseClientWidth), S(kBaseClientHeight)};
        AdjustRectForDpi(wr, style, exStyle, _dpi);
        int targetW = static_cast<int>(wr.right - wr.left);
        int targetH = static_cast<int>(wr.bottom - wr.top);
        int newX = workArea.left + (workW - targetW) / 2;
        int newY = workArea.top + (workH - targetH) / 2;

        if (_hasSavedFullRect) {
            targetW = _savedFullRect.right - _savedFullRect.left;
            targetH = _savedFullRect.bottom - _savedFullRect.top;
            newX = _savedFullRect.left;
            newY = _savedFullRect.top;
        }
        targetW = (std::min)(targetW, (workW * 92) / 100);
        targetH = (std::min)(targetH, (workH * 92) / 100);
        newX = ClampInt(newX, workArea.left, (std::max)(workArea.left, workArea.right - targetW));
        newY = ClampInt(newY, workArea.top, (std::max)(workArea.top, workArea.bottom - targetH));

        if (_hwnd && IsWindow(_hwnd)) {
            SetWindowPos(_hwnd,
                         HWND_NOTOPMOST,
                         newX, newY, targetW, targetH,
                         SWP_NOACTIVATE);
        }
    }

    if (_hwnd && IsWindow(_hwnd)) {
        RECT clientRc{};
        if (GetClientRect(_hwnd, &clientRc)) {
            _clientW = (std::max)(1, static_cast<int>(clientRc.right - clientRc.left));
            _clientH = (std::max)(1, static_cast<int>(clientRc.bottom - clientRc.top));
        }
    }

    if (saveConfig) {
        ConfigStore::Save(_config);
    }

    RefreshAudioState();
    ClampScrollOffsets();
    if (_hwnd && IsWindow(_hwnd)) {
        InvalidateRect(_hwnd, nullptr, FALSE);
    }
}

void MainWindow::PaintCompactHeader(HDC hdc) {
    const int padX = S(kCompactPadXDip);
    const int hdrH = S(kCompactHeaderHDip);

    // Subtle top accent line
    RECT topGlow{0, 0, _clientW, (std::max)(2, S(2))};
    HBRUSH accentBrush = CreateSolidBrush(kColAccent);
    FillRect(hdc, &topGlow, accentBrush);
    DeleteObject(accentBrush);

    // Header background
    RECT hdrBg{0, (std::max)(2, S(2)), _clientW, hdrH};
    HBRUSH hdrBrush = CreateSolidBrush(kColFooter);
    FillRect(hdc, &hdrBg, hdrBrush);
    DeleteObject(hdrBrush);

    // Bottom divider
    HPEN divPen = CreatePen(PS_SOLID, 1, kColBorder);
    HGDIOBJ oldPen = SelectObject(hdc, divPen);
    MoveToEx(hdc, 0, hdrH - 1, nullptr);
    LineTo(hdc, _clientW, hdrH - 1);
    SelectObject(hdc, oldPen);
    DeleteObject(divPen);

    // Right buttons: [Pin] [Full View]
    const int btnTop = S(9);
    const int btnBottom = hdrH - S(9);

    RECT fullBtn{_clientW - padX - S(74), btnTop, _clientW - padX, btnBottom};
    const bool fullHover = (_hoverKind == HitKind::ToggleCompactMode);
    FillRoundRect(hdc, fullBtn, S(7),
                  fullHover ? kColAccentGlow : kColAccentDark,
                  fullHover ? kColAccentBright : kColAccent, 1);
    DrawTextClipped(hdc, L"Full View", fullBtn, _fontSmallBold,
                    kColAccentBright, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(fullBtn, HitKind::ToggleCompactMode);

    RECT pinBtn{fullBtn.left - S(6) - S(58), btnTop, fullBtn.left - S(6), btnBottom};
    const bool pinHover = (_hoverKind == HitKind::CompactPinTop);
    const bool pinned = _config.compactAlwaysOnTop;
    FillRoundRect(hdc, pinBtn, S(7),
                  pinned ? (pinHover ? kColAccentGlow : kColAccentDark)
                         : (pinHover ? kColPillHover : kColPill),
                  pinned ? kColAccent : (pinHover ? kColBorderBright : kColBorder), 1);
    DrawTextClipped(hdc, pinned ? L"Pinned" : L"Pin", pinBtn, _fontSmallBold,
                    pinned ? kColAccentBright : (pinHover ? kColTextPrimary : kColTextSecondary),
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(pinBtn, HitKind::CompactPinTop);

    // Left title
    RECT titleRc{padX, S(6), pinBtn.left - S(8), hdrH - S(6)};
    DrawTextClipped(hdc, L"Mixer", titleRc, _fontBodyBold, kColTextPrimary,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

void MainWindow::PaintCompactMixer(HDC hdc) {
    const RECT viewport = GetMixerViewportRect();
    _scrollViewportRect = viewport;
    ClampScrollOffsets();

    if (_mixerChannels.empty() || _mixerRows.empty()) {
        RECT emptyRc{viewport.left + S(12), viewport.top + S(32), viewport.right - S(12), viewport.top + S(100)};
        DrawTextClipped(hdc,
                        L"No active audio apps.\nPlay audio in any game or app to adjust its volume here.",
                        emptyRc, _fontSmall, kColTextMuted, DT_CENTER | DT_WORDBREAK);
        return;
    }

    const int savedDc = SaveDC(hdc);
    IntersectClipRect(hdc, viewport.left, viewport.top, viewport.right, viewport.bottom);

    const int headerH = S(kCompactChannelHeaderHDip);
    const int rowH = S(kCompactAppRowHDip);
    const int rowGap = S(kCompactAppRowGapDip);
    const int pad = S(kCompactChannelPadDip);
    const int chGap = S(kCompactChannelGapDip);
    const int cardRight = viewport.right - ((_mixerContentHeight > (viewport.bottom - viewport.top)) ? S(10) : S(2));

    int curY = viewport.top - _mixerScroll;

    for (size_t c = 0; c < _mixerChannels.size(); ++c) {
        const MixerChannelGroup& ch = _mixerChannels[c];
        int cardH = headerH + pad;
        if (ch.rowCount > 0) {
            cardH += static_cast<int>(ch.rowCount) * rowH + static_cast<int>(ch.rowCount - 1) * rowGap + pad;
        }

        const int chTop = curY;
        const int chBottom = curY + cardH;
        curY = chBottom + chGap;

        if (chBottom < viewport.top || chTop > viewport.bottom) {
            continue;
        }

        RECT chCard{viewport.left, chTop, cardRight, chBottom};
        FillRoundRect(hdc, chCard, S(9), kColChannelCard, ch.isDefault ? kColAccent : kColBorderBright, 1);

        // Channel Header Line 1: shortName, compact DEF / Default pill, %
        const int chPct = static_cast<int>(std::lround(Clamp01(ch.volume) * 100.0f));
        RECT chPctRc{chCard.right - S(42), chTop + S(3), chCard.right - S(8), chTop + S(21)};
        DrawTextClipped(hdc, std::to_wstring(chPct) + L"%", chPctRc, _fontSmallBold,
                        ch.isMuted ? kColRed : kColTextPrimary, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        int chNameRight = chPctRc.left - S(6);
        if (ch.isDefault) {
            RECT defBadge{chPctRc.left - S(40), chTop + S(4), chPctRc.left - S(4), chTop + S(19)};
            FillRoundRect(hdc, defBadge, S(6), kColAccentDark, kColAccent, 1);
            DrawTextClipped(hdc, L"DEF", defBadge, _fontSection, kColAccentBright,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            chNameRight = defBadge.left - S(6);
        } else {
            RECT setDefBtn{chPctRc.left - S(60), chTop + S(3), chPctRc.left - S(4), chTop + S(20)};
            const bool setDefHover = (_hoverKind == HitKind::ChannelSetDefault && _hoverIndex == static_cast<int>(c));
            FillRoundRect(hdc, setDefBtn, S(6),
                          setDefHover ? kColAccentDark : kColPill,
                          setDefHover ? kColAccent : kColBorderBright, 1);
            DrawTextClipped(hdc, L"Default", setDefBtn, _fontSmallBold,
                            setDefHover ? kColAccentBright : kColTextSecondary,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            AddHitZone(setDefBtn, HitKind::ChannelSetDefault, static_cast<int>(c), true);
            chNameRight = setDefBtn.left - S(6);
        }

        RECT chNameRc{chCard.left + S(8), chTop + S(3), chNameRight, chTop + S(21)};
        DrawTextClipped(hdc, ch.shortName, chNameRc, _fontSmallBold,
                        ch.isDefault ? kColAccentBright : kColTextPrimary,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // Channel Header Line 2: compact Mute button + channel slider
        RECT chMute{chCard.left + S(8), chTop + S(23), chCard.left + S(54), chTop + S(40)};
        const bool chMuteHover = (_hoverKind == HitKind::ChannelMute && _hoverIndex == static_cast<int>(c));
        FillRoundRect(hdc, chMute, S(5),
                      ch.isMuted ? (chMuteHover ? kColRedFillHover : kColRedFill)
                                 : (chMuteHover ? kColPillHover : kColPill),
                      ch.isMuted ? kColRed : (chMuteHover ? kColBorderBright : kColBorder), 1);
        DrawTextClipped(hdc, ch.isMuted ? L"Muted" : L"Mute", chMute, _fontSmallBold,
                        ch.isMuted ? kColRed : kColTextSecondary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        AddHitZone(chMute, HitKind::ChannelMute, static_cast<int>(c), true);

        RECT chSlider{chMute.right + S(8), chTop + S(23), chCard.right - S(8), chTop + S(40)};
        const bool chSliderHover = (_hoverKind == HitKind::ChannelSlider && _hoverIndex == static_cast<int>(c));
        const bool chSliderDrag = (_dragTarget == DragTarget::ChannelSlider && _dragChannelDeviceId == ch.deviceId);
        PaintSlider(hdc, chSlider, ch.volume, ch.isMuted, chSliderHover, chSliderDrag);
        AddHitZone(chSlider, HitKind::ChannelSlider, static_cast<int>(c), true);

        // Subtle divider
        HPEN divPen = CreatePen(PS_SOLID, 1, kColBorder);
        HGDIOBJ oldPen = SelectObject(hdc, divPen);
        MoveToEx(hdc, chCard.left + pad, chTop + headerH, nullptr);
        LineTo(hdc, chCard.right - pad, chTop + headerH);
        SelectObject(hdc, oldPen);
        DeleteObject(divPen);

        // Compact nested per-app rows
        for (size_t r = 0; r < ch.rowCount; ++r) {
            const size_t rowIdx = ch.firstRowIndex + r;
            if (rowIdx >= _mixerRows.size()) {
                break;
            }
            const MixerAppRow& row = _mixerRows[rowIdx];
            const int ry = chTop + headerH + pad + static_cast<int>(r) * (rowH + rowGap);
            if (ry + rowH < viewport.top || ry > viewport.bottom) {
                continue;
            }

            const bool isActiveFg =
                (!row.isSystemSounds) &&
                ((_lastForegroundPid != 0 &&
                  std::find(row.pids.begin(), row.pids.end(), _lastForegroundPid) != row.pids.end()) ||
                 (!_lastForegroundProcess.empty() &&
                  (EqualsIgnoreCase(row.processName, _lastForegroundProcess) ||
                   EqualsIgnoreCase(StripExeSuffix(row.processName), StripExeSuffix(_lastForegroundProcess)))));
            const bool isPlaying = !row.isMuted && (row.isAudioActive || row.peak > 0.005f);

            RECT rowRc{chCard.left + pad, ry, chCard.right - pad, ry + rowH};
            FillRoundRect(hdc, rowRc, S(7),
                          isActiveFg ? kColCardActiveRow : kColCardRow,
                          isActiveFg ? kColAccent : kColBorder, 1);

            // Live audio dot
            RECT dotRc{rowRc.left + S(7), rowRc.top + S(8), rowRc.left + S(13), rowRc.top + S(14)};
            FillRoundRect(hdc, dotRc, S(6), isPlaying ? kColGreen : kColTextMuted, isPlaying ? kColGreen : kColTextMuted, 0);

            // Percentage readout
            const int pct = static_cast<int>(std::lround(Clamp01(row.volume) * 100.0f));
            RECT rowPctRc{rowRc.right - S(42), rowRc.top + S(3), rowRc.right - S(7), rowRc.top + S(20)};
            DrawTextClipped(hdc, std::to_wstring(pct) + L"%", rowPctRc, _fontSmallBold,
                            row.isMuted ? kColRed : kColTextPrimary, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            // App name
            std::wstring label = !row.displayName.empty() ? row.displayName : row.processName;
            if (label.empty()) {
                label = L"Audio App";
            }
            RECT nameRc{rowRc.left + S(18), rowRc.top + S(3), rowPctRc.left - S(6), rowRc.top + S(20)};
            DrawTextClipped(hdc, label, nameRc, _fontSmallBold,
                            isActiveFg ? kColAccentBright : kColTextPrimary,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            // Compact Mute button + App slider
            RECT rowMute{rowRc.left + S(7), rowRc.top + S(22), rowRc.left + S(53), rowRc.top + S(39)};
            const bool isMuteHover = (_hoverKind == HitKind::SessionMute && _hoverIndex == static_cast<int>(rowIdx));
            FillRoundRect(hdc, rowMute, S(5),
                          row.isMuted ? (isMuteHover ? kColRedFillHover : kColRedFill)
                                      : (isMuteHover ? kColPillHover : kColPill),
                          row.isMuted ? kColRed : (isMuteHover ? kColBorderBright : kColBorder), 1);
            DrawTextClipped(hdc, row.isMuted ? L"Muted" : L"Mute", rowMute, _fontSmallBold,
                            row.isMuted ? kColRed : kColTextSecondary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            AddHitZone(rowMute, HitKind::SessionMute, static_cast<int>(rowIdx), true);

            RECT rowSlider{rowMute.right + S(8), rowRc.top + S(22), rowRc.right - S(8), rowRc.top + S(38)};
            const bool isSliderHover = (_hoverKind == HitKind::SessionSlider && _hoverIndex == static_cast<int>(rowIdx));
            const bool isSliderDrag = (_dragTarget == DragTarget::SessionSlider && _dragAppKey == row.key);
            PaintSlider(hdc, rowSlider, row.volume, row.isMuted, isSliderHover, isSliderDrag);
            AddHitZone(rowSlider, HitKind::SessionSlider, static_cast<int>(rowIdx), true);

            // Slim 3-DIP live peak meter under slider
            RECT rowPeak{rowSlider.left, rowRc.top + S(40), rowSlider.right, rowRc.top + S(43)};
            PaintPeakMeter(hdc, rowPeak, row.peak, row.isMuted);
        }
    }

    RestoreDC(hdc, savedDc);
    PaintScrollbar(hdc, viewport, _mixerContentHeight, _mixerScroll);
}

void MainWindow::PaintHeader(HDC hdc) {
    const int padX = S(kPadXDip);

    // Subtle top accent line
    RECT topGlow{0, 0, _clientW, (std::max)(2, S(2))};
    HBRUSH accentBrush = CreateSolidBrush(kColAccent);
    FillRect(hdc, &topGlow, accentBrush);
    DeleteObject(accentBrush);

    // Right-aligned 4-Tab Switcher: Mixer | Scan Apps | Keybinds | Settings
    const int tabBgW = S(316);
    RECT tabBg{_clientW - padX - tabBgW, S(20), _clientW - padX, S(54)};
    FillRoundRect(hdc, tabBg, S(10), kColCard, kColBorder, 1);

    const int titleMaxRight = (std::max)(padX + S(120), static_cast<int>(tabBg.left - S(10)));

    // Glowing title "Earshot"
    RECT titleRc{padX, S(14), titleMaxRight, S(44)};
    RECT glow1{titleRc.left + 1, titleRc.top + 1, titleRc.right + 1, titleRc.bottom + 1};
    RECT glow2{titleRc.left - 1, titleRc.top, titleRc.right - 1, titleRc.bottom};
    DrawTextClipped(hdc, L"Earshot", glow1, _fontTitle, kColAccentGlow, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextClipped(hdc, L"Earshot", glow2, _fontTitle, kColAccentDark, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextClipped(hdc, L"Earshot", titleRc, _fontTitle, kColTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Subtitle
    RECT subRc{padX + 1, S(44), titleMaxRight, S(62)};
    DrawTextClipped(hdc, L"Gaming Audio Mixer & Global Keybinds", subRc, _fontSubtitle, kColTextSecondary,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    const int pad3 = S(3);
    const int gap2 = S(2);
    const int wMixer = S(66);
    const int wScan = S(86);
    const int wKeybinds = S(78);
    RECT tabMixer{tabBg.left + pad3, tabBg.top + pad3, tabBg.left + pad3 + wMixer, tabBg.bottom - pad3};
    RECT tabScan{tabMixer.right + gap2, tabBg.top + pad3, tabMixer.right + gap2 + wScan, tabBg.bottom - pad3};
    RECT tabKeybinds{tabScan.right + gap2, tabBg.top + pad3, tabScan.right + gap2 + wKeybinds, tabBg.bottom - pad3};
    RECT tabSettings{tabKeybinds.right + gap2, tabBg.top + pad3, tabBg.right - pad3, tabBg.bottom - pad3};

    auto paintTab = [&](const RECT& rc, const wchar_t* label, Tab tab, HitKind kind) {
        const bool active = (_activeTab == tab);
        const bool hover = (_hoverKind == kind);
        if (active) {
            FillRoundRect(hdc, rc, S(8), kColAccentDark, kColAccent, 1);
        } else if (hover) {
            FillRoundRect(hdc, rc, S(8), kColPillHover, kColBorder, 1);
        }
        DrawTextClipped(hdc, label, rc, _fontSmallBold,
                        active ? kColAccentBright : kColTextSecondary,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        AddHitZone(rc, kind);
    };

    paintTab(tabMixer, L"Mixer", Tab::Mixer, HitKind::TabMixer);
    paintTab(tabScan, L"Scan Apps", Tab::ScanApps, HitKind::TabScanApps);
    paintTab(tabKeybinds, L"Keybinds", Tab::Keybinds, HitKind::TabKeybinds);
    paintTab(tabSettings, L"Settings", Tab::Settings, HitKind::TabSettings);
}

void MainWindow::PaintMixerTab(HDC hdc) {
    const int padX = S(kPadXDip);
    const int contentTop = S(kHeaderHDip + 8);
    const int contentBottom = _clientH - S(kFooterHDip + 8);
    const int masterCardH = S(kMasterCardHDip);

    // =========================================================================
    // 1. MASTER OUTPUT & MICROPHONE CARD
    // =========================================================================
    RECT masterCard{padX, contentTop, _clientW - padX, contentTop + masterCardH};
    FillRoundRect(hdc, masterCard, S(12), kColCard, kColBorder, 1);

    // Header row inside Master card
    RECT secRc{masterCard.left + S(16), masterCard.top + S(12), masterCard.left + S(146), masterCard.top + S(30)};
    DrawTextClipped(hdc, L"MASTER OUTPUT", secRc, _fontSection, kColAccent, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Output Device selector pill + quick cycle button
    RECT nextBtn{masterCard.right - S(44), masterCard.top + S(9), masterCard.right - S(14), masterCard.top + S(35)};
    RECT devPill{masterCard.left + S(148), masterCard.top + S(9), nextBtn.left - S(6), masterCard.top + S(35)};

    const bool devHover = (_hoverKind == HitKind::DeviceSelector);
    const bool nextHover = (_hoverKind == HitKind::DeviceNext);
    FillRoundRect(hdc, devPill, S(8), devHover ? kColPillHover : kColPill, devHover ? kColAccent : kColBorder, 1);

    std::wstring devLabel = _hasMasterDevice ? _masterDevice.name : L"No Playback Device";
    RECT devTextRc{devPill.left + S(10), devPill.top, devPill.right - S(22), devPill.bottom};
    DrawTextClipped(hdc, devLabel, devTextRc, _fontSmallBold, kColTextPrimary,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    RECT chevronRc{devPill.right - S(20), devPill.top, devPill.right - S(6), devPill.bottom};
    DrawTextClipped(hdc, L"\u25BE", chevronRc, _fontSmallBold, kColAccent, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(devPill, HitKind::DeviceSelector);

    FillRoundRect(hdc, nextBtn, S(8), nextHover ? kColPillHover : kColPill, nextHover ? kColAccent : kColBorder, 1);
    DrawTextClipped(hdc, L"\u203A", nextBtn, _fontBodyBold, nextHover ? kColAccentBright : kColTextSecondary,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(nextBtn, HitKind::DeviceNext);

    // Master Mute button + Master Volume Slider + % Readout
    const int sliderRowY = masterCard.top + S(48);
    RECT muteBtn{masterCard.left + S(16), sliderRowY, masterCard.left + S(84), sliderRowY + S(28)};
    const bool masterMuted = _hasMasterDevice && _masterDevice.isMuted;
    const bool muteHover = (_hoverKind == HitKind::MasterMute);
    FillRoundRect(hdc, muteBtn, S(8),
                  masterMuted ? (muteHover ? kColRedFillHover : kColRedFill) : (muteHover ? kColPillHover : kColPill),
                  masterMuted ? kColRed : (muteHover ? kColBorderBright : kColBorder), 1);
    DrawTextClipped(hdc, masterMuted ? L"Muted" : L"Mute", muteBtn, _fontSmallBold,
                    masterMuted ? kColRed : kColTextPrimary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(muteBtn, HitKind::MasterMute);

    RECT pctRc{masterCard.right - S(60), sliderRowY, masterCard.right - S(14), sliderRowY + S(28)};
    const int masterPct = _hasMasterDevice ? static_cast<int>(std::lround(Clamp01(_masterDevice.volume) * 100.0f)) : 0;
    DrawTextClipped(hdc, std::to_wstring(masterPct) + L"%", pctRc, _fontBodyBold,
                    masterMuted ? kColRed : kColTextPrimary, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    RECT masterSlider{muteBtn.right + S(14), sliderRowY + S(2), pctRc.left - S(12), sliderRowY + S(26)};
    PaintSlider(hdc, masterSlider,
                _hasMasterDevice ? _masterDevice.volume : 0.0f,
                masterMuted,
                _hoverKind == HitKind::MasterSlider,
                _dragTarget == DragTarget::MasterSlider);
    AddHitZone(masterSlider, HitKind::MasterSlider);

    // Live Peak Meter under Master slider
    RECT masterPeak{masterSlider.left, sliderRowY + S(30), masterSlider.right, sliderRowY + S(36)};
    PaintPeakMeter(hdc, masterPeak, _hasMasterDevice ? _masterDevice.peak : 0.0f, masterMuted);

    // Bottom row inside Master Card: Mic Mute Pill + Microphone Input Selector Pill (+ Ducking badge)
    const int micRowTop = masterCard.bottom - S(38);
    const int micRowBottom = masterCard.bottom - S(12);

    RECT micPill{masterCard.left + S(16), micRowTop, masterCard.left + S(146), micRowBottom};
    const bool micHover = (_hoverKind == HitKind::MicMute);
    const COLORREF micFill = !_hasMicDevice
                                 ? kColPill
                                 : (_micMuted
                                        ? (micHover ? kColRedFillHover : kColRedFill)
                                        : (micHover ? kColGreenHover : kColGreenFill));
    const COLORREF micBorder = !_hasMicDevice ? kColBorder : (_micMuted ? kColRed : kColGreen);
    FillRoundRect(hdc, micPill, S(13), micFill, micBorder, 1);

    std::wstring micText = !_hasMicDevice ? L"Mic: N/A"
                                          : (_micMuted ? L"\u25CF  Mic: Muted" : L"\u25CF  Mic: Live");
    DrawTextClipped(hdc, micText, micPill, _fontSmallBold,
                    !_hasMicDevice ? kColTextMuted : (_micMuted ? kColRed : kColGreen),
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(micPill, HitKind::MicMute);

    const bool ducking = _dispatcher.IsDuckingActive();
    const int micSelectorRight = ducking ? (masterCard.right - S(134)) : (masterCard.right - S(14));
    RECT micSelPill{micPill.right + S(8), micRowTop, micSelectorRight, micRowBottom};
    const bool micSelHover = (_hoverKind == HitKind::MicSelector);
    FillRoundRect(hdc, micSelPill, S(8),
                  micSelHover ? kColPillHover : kColPill,
                  micSelHover ? kColAccent : kColBorder, 1);

    std::wstring micDevLabel = _hasMicDevice ? (L"Mic: " + _micDevice.name) : L"No Microphone Input";
    RECT micSelTextRc{micSelPill.left + S(10), micSelPill.top, micSelPill.right - S(22), micSelPill.bottom};
    DrawTextClipped(hdc, micDevLabel, micSelTextRc, _fontSmallBold,
                    _hasMicDevice ? kColTextPrimary : kColTextMuted,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    RECT micChevronRc{micSelPill.right - S(20), micSelPill.top, micSelPill.right - S(6), micSelPill.bottom};
    DrawTextClipped(hdc, L"\u25BE", micChevronRc, _fontSmallBold, kColAccent, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(micSelPill, HitKind::MicSelector);

    if (ducking) {
        RECT duckPill{micSelPill.right + S(8), micRowTop, masterCard.right - S(14), micRowBottom};
        FillRoundRect(hdc, duckPill, S(13), kColAmberFill, kColAmber, 1);
        DrawTextClipped(hdc, L"Ducking Active", duckPill, _fontSmallBold, kColAmber,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // =========================================================================
    // 2. PER-CHANNEL EARTRUMPET-STYLE VOLUME MIXER CARD
    // =========================================================================
    const int appsTop = masterCard.bottom + S(12);
    RECT appsCard{padX, appsTop, _clientW - padX, contentBottom};
    FillRoundRect(hdc, appsCard, S(12), kColCard, kColBorder, 1);

    RECT appsHeader{appsCard.left + S(16), appsCard.top + S(11), appsCard.left + S(178), appsCard.top + S(31)};
    DrawTextClipped(hdc, L"APP VOLUME MIXER", appsHeader, _fontSection, kColAccent,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    RECT compactBtn{appsCard.right - S(124), appsCard.top + S(8), appsCard.right - S(14), appsCard.top + S(32)};
    const bool compactHover = (_hoverKind == HitKind::ToggleCompactMode);
    FillRoundRect(hdc, compactBtn, S(7),
                  compactHover ? kColAccentGlow : kColAccentDark,
                  compactHover ? kColAccentBright : kColAccent, 1);
    DrawTextClipped(hdc, L"Compact Mode", compactBtn, _fontSmallBold,
                    kColAccentBright, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(compactBtn, HitKind::ToggleCompactMode);

    std::wstring countBadge =
        std::to_wstring(_mixerChannels.size()) + (_mixerChannels.size() == 1 ? L" ch" : L" chs") +
        L" · " +
        std::to_wstring(_mixerRows.size()) + (_mixerRows.size() == 1 ? L" app" : L" apps");
    RECT countRc{appsHeader.right + S(6), appsCard.top + S(11), compactBtn.left - S(10), appsCard.top + S(31)};
    DrawTextClipped(hdc, countBadge, countRc, _fontSmall, kColTextSecondary,
                    DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    const RECT viewport = GetMixerViewportRect();
    _scrollViewportRect = viewport;
    ClampScrollOffsets();

    if (_mixerChannels.empty() || _mixerRows.empty()) {
        RECT emptyRc{viewport.left + S(20), viewport.top + S(40), viewport.right - S(20), viewport.top + S(110)};
        DrawTextClipped(hdc,
                        L"No active audio apps.\nPlay audio in any game or app to control its volume here.",
                        emptyRc, _fontBody, kColTextMuted, DT_CENTER | DT_WORDBREAK);
        return;
    }

    const int savedDc = SaveDC(hdc);
    IntersectClipRect(hdc, viewport.left, viewport.top, viewport.right, viewport.bottom);

    const int headerH = S(kChannelHeaderHDip);
    const int rowH = S(kAppRowHDip);
    const int rowGap = S(kAppRowGapDip);
    const int pad = S(kChannelPaddingDip);
    const int chGap = S(kChannelGapDip);
    const int cardRight = viewport.right - ((_mixerContentHeight > (viewport.bottom - viewport.top)) ? S(12) : S(2));

    int curY = viewport.top - _mixerScroll;

    for (size_t c = 0; c < _mixerChannels.size(); ++c) {
        const MixerChannelGroup& ch = _mixerChannels[c];
        int cardH = headerH + pad;
        if (ch.rowCount > 0) {
            cardH += static_cast<int>(ch.rowCount) * rowH + static_cast<int>(ch.rowCount - 1) * rowGap + pad;
        }

        const int chTop = curY;
        const int chBottom = curY + cardH;
        curY = chBottom + chGap;

        if (chBottom < viewport.top || chTop > viewport.bottom) {
            continue;
        }

        // Bordered EarTrumpet-style channel container card
        RECT chCard{viewport.left, chTop, cardRight, chBottom};
        FillRoundRect(hdc, chCard, S(10), kColChannelCard, ch.isDefault ? kColAccent : kColBorderBright, 1);

        // Channel Header Line 1: shortName, DEFAULT badge or clickable Set Default pill, and channel %
        const int chPct = static_cast<int>(std::lround(Clamp01(ch.volume) * 100.0f));
        RECT chPctRc{chCard.right - S(54), chTop + S(5), chCard.right - S(10), chTop + S(25)};
        DrawTextClipped(hdc, std::to_wstring(chPct) + L"%", chPctRc, _fontSmallBold,
                        ch.isMuted ? kColRed : kColTextPrimary, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        int chNameRight = chPctRc.left - S(8);
        if (ch.isDefault) {
            RECT defBadge{chPctRc.left - S(68), chTop + S(6), chPctRc.left - S(6), chTop + S(23)};
            FillRoundRect(hdc, defBadge, S(7), kColAccentDark, kColAccent, 1);
            DrawTextClipped(hdc, L"DEFAULT", defBadge, _fontSection, kColAccentBright,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            chNameRight = defBadge.left - S(8);
        } else {
            RECT setDefBtn{chPctRc.left - S(84), chTop + S(5), chPctRc.left - S(6), chTop + S(24)};
            const bool setDefHover = (_hoverKind == HitKind::ChannelSetDefault && _hoverIndex == static_cast<int>(c));
            FillRoundRect(hdc, setDefBtn, S(7),
                          setDefHover ? kColAccentDark : kColPill,
                          setDefHover ? kColAccent : kColBorderBright, 1);
            DrawTextClipped(hdc, L"Set Default", setDefBtn, _fontSmallBold,
                            setDefHover ? kColAccentBright : kColTextSecondary,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            AddHitZone(setDefBtn, HitKind::ChannelSetDefault, static_cast<int>(c), true);
            chNameRight = setDefBtn.left - S(8);
        }

        RECT chNameRc{chCard.left + S(12), chTop + S(5), chNameRight, chTop + S(25)};
        DrawTextClipped(hdc, ch.shortName, chNameRc, _fontBodyBold,
                        ch.isDefault ? kColAccentBright : kColTextPrimary,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // Channel Header Line 2: compact Mute pill + channel master slider
        RECT chMute{chCard.left + S(12), chTop + S(28), chCard.left + S(68), chTop + S(48)};
        const bool chMuteHover = (_hoverKind == HitKind::ChannelMute && _hoverIndex == static_cast<int>(c));
        FillRoundRect(hdc, chMute, S(6),
                      ch.isMuted ? (chMuteHover ? kColRedFillHover : kColRedFill)
                                 : (chMuteHover ? kColPillHover : kColPill),
                      ch.isMuted ? kColRed : (chMuteHover ? kColBorderBright : kColBorder), 1);
        DrawTextClipped(hdc, ch.isMuted ? L"Muted" : L"Mute", chMute, _fontSmallBold,
                        ch.isMuted ? kColRed : kColTextSecondary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        AddHitZone(chMute, HitKind::ChannelMute, static_cast<int>(c), true);

        RECT chSlider{chMute.right + S(10), chTop + S(28), chCard.right - S(12), chTop + S(48)};
        const bool chSliderHover = (_hoverKind == HitKind::ChannelSlider && _hoverIndex == static_cast<int>(c));
        const bool chSliderDrag = (_dragTarget == DragTarget::ChannelSlider && _dragChannelDeviceId == ch.deviceId);
        PaintSlider(hdc, chSlider, ch.volume, ch.isMuted, chSliderHover, chSliderDrag);
        AddHitZone(chSlider, HitKind::ChannelSlider, static_cast<int>(c), true);

        // Subtle divider between channel header and nested app rows
        HPEN divPen = CreatePen(PS_SOLID, 1, kColBorder);
        HGDIOBJ oldPen = SelectObject(hdc, divPen);
        MoveToEx(hdc, chCard.left + pad, chTop + headerH, nullptr);
        LineTo(hdc, chCard.right - pad, chTop + headerH);
        SelectObject(hdc, oldPen);
        DeleteObject(divPen);

        // Nested per-app rows for this channel
        for (size_t r = 0; r < ch.rowCount; ++r) {
            const size_t rowIdx = ch.firstRowIndex + r;
            if (rowIdx >= _mixerRows.size()) {
                break;
            }
            const MixerAppRow& row = _mixerRows[rowIdx];
            const int ry = chTop + headerH + pad + static_cast<int>(r) * (rowH + rowGap);
            if (ry + rowH < viewport.top || ry > viewport.bottom) {
                continue;
            }

            const bool isActiveFg =
                (!row.isSystemSounds) &&
                ((_lastForegroundPid != 0 &&
                  std::find(row.pids.begin(), row.pids.end(), _lastForegroundPid) != row.pids.end()) ||
                 (!_lastForegroundProcess.empty() &&
                  (EqualsIgnoreCase(row.processName, _lastForegroundProcess) ||
                   EqualsIgnoreCase(StripExeSuffix(row.processName), StripExeSuffix(_lastForegroundProcess)))));
            const bool isPlaying = !row.isMuted && (row.isAudioActive || row.peak > 0.005f);

            RECT rowRc{chCard.left + pad, ry, chCard.right - pad, ry + rowH};
            const COLORREF rowBg = isActiveFg ? kColCardActiveRow : kColCardRow;
            const COLORREF rowBorder = isActiveFg ? kColAccent : kColBorder;
            FillRoundRect(hdc, rowRc, S(8), rowBg, rowBorder, 1);

            // Live audio dot (green when actively playing, muted gray when idle)
            RECT dotRc{rowRc.left + S(10), rowRc.top + S(12), rowRc.left + S(18), rowRc.top + S(20)};
            FillRoundRect(hdc, dotRc, S(8), isPlaying ? kColGreen : kColTextMuted, isPlaying ? kColGreen : kColTextMuted, 0);

            // Clean app name (no cross-device suffix)
            std::wstring label = !row.displayName.empty() ? row.displayName : row.processName;
            if (label.empty()) {
                label = L"Audio App";
            }
            const int nameRight = isActiveFg ? (rowRc.right - S(124)) : (rowRc.right - S(64));
            RECT nameRc{rowRc.left + S(24), rowRc.top + S(6), nameRight, rowRc.top + S(26)};
            DrawTextClipped(hdc, label, nameRc, _fontBodyBold,
                            isActiveFg ? kColAccentBright : kColTextPrimary,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            if (isActiveFg) {
                RECT badgeRc{rowRc.right - S(118), rowRc.top + S(8), rowRc.right - S(60), rowRc.top + S(24)};
                FillRoundRect(hdc, badgeRc, S(7), kColAccentDark, kColAccent, 1);
                DrawTextClipped(hdc, L"ACTIVE", badgeRc, _fontSection, kColAccentBright,
                                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }

            // Percentage readout
            const int pct = static_cast<int>(std::lround(Clamp01(row.volume) * 100.0f));
            RECT rowPctRc{rowRc.right - S(54), rowRc.top + S(6), rowRc.right - S(10), rowRc.top + S(26)};
            DrawTextClipped(hdc, std::to_wstring(pct) + L"%", rowPctRc, _fontSmallBold,
                            row.isMuted ? kColRed : kColTextPrimary, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            // Mute pill
            RECT rowMute{rowRc.left + S(10), rowRc.top + S(31), rowRc.left + S(68), rowRc.top + S(53)};
            const bool isMuteHover = (_hoverKind == HitKind::SessionMute && _hoverIndex == static_cast<int>(rowIdx));
            FillRoundRect(hdc, rowMute, S(6),
                          row.isMuted ? (isMuteHover ? kColRedFillHover : kColRedFill)
                                      : (isMuteHover ? kColPillHover : kColPill),
                          row.isMuted ? kColRed : (isMuteHover ? kColBorderBright : kColBorder), 1);
            DrawTextClipped(hdc, row.isMuted ? L"Muted" : L"Mute", rowMute, _fontSmallBold,
                            row.isMuted ? kColRed : kColTextSecondary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            AddHitZone(rowMute, HitKind::SessionMute, static_cast<int>(rowIdx), true);

            // Session slider
            RECT rowSlider{rowMute.right + S(10), rowRc.top + S(31), rowRc.right - S(12), rowRc.top + S(51)};
            const bool isSliderHover = (_hoverKind == HitKind::SessionSlider && _hoverIndex == static_cast<int>(rowIdx));
            const bool isSliderDrag = (_dragTarget == DragTarget::SessionSlider && _dragAppKey == row.key);
            PaintSlider(hdc, rowSlider, row.volume, row.isMuted, isSliderHover, isSliderDrag);
            AddHitZone(rowSlider, HitKind::SessionSlider, static_cast<int>(rowIdx), true);

            // Session peak meter
            RECT rowPeak{rowSlider.left, rowRc.top + S(55), rowSlider.right, rowRc.top + S(60)};
            PaintPeakMeter(hdc, rowPeak, row.peak, row.isMuted);
        }
    }

    RestoreDC(hdc, savedDc);
    PaintScrollbar(hdc, viewport, _mixerContentHeight, _mixerScroll);
}

void MainWindow::PaintScanAppsTab(HDC hdc) {
    const int padX = S(kPadXDip);
    const int contentTop = S(kHeaderHDip + 8);
    const int contentBottom = _clientH - S(kFooterHDip + 8);

    RECT card{padX, contentTop, _clientW - padX, contentBottom};
    FillRoundRect(hdc, card, S(12), kColCard, kColBorder, 1);

    // Top bar: title + live detection count + "Rescan Now" button
    RECT headerRc{card.left + S(16), card.top + S(11), card.right - S(190), card.top + S(29)};
    DrawTextClipped(hdc, L"AUTO AUDIO APP SCANNER (LIVE)", headerRc, _fontSection, kColAccent,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    size_t playingCount = 0;
    size_t runningCount = 0;
    for (const auto& app : _discoveredApps) {
        if (app.state == AppDiscoveryState::Playing) {
            ++playingCount;
        } else if (app.state == AppDiscoveryState::AudioIdle || app.state == AppDiscoveryState::RunningNoAudio) {
            ++runningCount;
        }
    }
    std::wstring statusText = std::to_wstring(_discoveredApps.size()) +
                              (_discoveredApps.size() == 1 ? L" app (" : L" apps (") +
                              std::to_wstring(playingCount) + L" playing, " +
                              std::to_wstring(runningCount) + L" open)";
    RECT statusRc{card.left + S(16), card.top + S(30), card.right - S(190), card.top + S(48)};
    DrawTextClipped(hdc, statusText, statusRc, _fontSmall, kColTextSecondary,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    RECT scanBtn{card.right - S(178), card.top + S(14), card.right - S(14), card.top + S(44)};
    const bool scanHover = (_hoverKind == HitKind::ScanAppsNow);
    FillRoundRect(hdc, scanBtn, S(8),
                  scanHover ? kColAccentGlow : kColAccentDark,
                  kColAccent, 1);
    DrawTextClipped(hdc, L"Rescan Now", scanBtn, _fontSmallBold,
                    kColAccentBright, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(scanBtn, HitKind::ScanAppsNow);

    RECT viewport{card.left + S(12), card.top + S(62), card.right - S(10), card.bottom - S(12)};
    _scrollViewportRect = viewport;

    const int rowH = S(74);
    const int rowGap = S(8);
    _scanContentHeight = static_cast<int>(_discoveredApps.size()) * (rowH + rowGap);
    ClampScrollOffsets();

    if (_discoveredApps.empty()) {
        RECT emptyRc{viewport.left + S(24), viewport.top + S(56), viewport.right - S(24), viewport.top + S(130)};
        DrawTextClipped(hdc,
                        L"No audio apps detected yet.\nLaunch a game, browser, Discord, Spotify, or OBS and click \"Rescan Now\".",
                        emptyRc, _fontBody, kColTextMuted, DT_CENTER | DT_WORDBREAK);
        return;
    }

    const int savedDc = SaveDC(hdc);
    IntersectClipRect(hdc, viewport.left, viewport.top, viewport.right, viewport.bottom);

    const int rowRight = viewport.right - ((_scanContentHeight > (viewport.bottom - viewport.top)) ? S(12) : S(2));

    for (size_t i = 0; i < _discoveredApps.size(); ++i) {
        const DiscoveredApp& app = _discoveredApps[i];
        const int y = viewport.top + static_cast<int>(i) * (rowH + rowGap) - _scanScroll;
        if (y + rowH < viewport.top || y > viewport.bottom) {
            continue;
        }

        RECT rowRc{viewport.left, y, rowRight, y + rowH};
        FillRoundRect(hdc, rowRc, S(10),
                      app.state == AppDiscoveryState::Playing ? kColCardActiveRow : kColCardRow,
                      app.state == AppDiscoveryState::Playing ? kColGreen : kColBorder, 1);

        // Action button on right: "+ Add Keybinds" or "Keybinds"
        RECT addBtn{rowRc.right - S(132), rowRc.top + S(20), rowRc.right - S(12), rowRc.top + S(52)};
        const bool addHover = (_hoverKind == HitKind::ScanAddKeybinds && _hoverIndex == static_cast<int>(i));
        const std::wstring targetName = !app.displayName.empty() ? app.displayName : app.processName;
        const bool justAdded = !_recentlyAddedApp.empty() && EqualsIgnoreCase(_recentlyAddedApp, targetName);

        if (app.hasKeybinds) {
            FillRoundRect(hdc, addBtn, S(8),
                          addHover ? kColGreenHover : kColGreenFill,
                          kColGreen, 1);
            DrawTextClipped(hdc, justAdded ? L"\u2713 Added!" : L"\u2713 Keybinds", addBtn, _fontSmallBold,
                            kColGreen, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            FillRoundRect(hdc, addBtn, S(8),
                          addHover ? kColAccentGlow : kColAccentDark,
                          addHover ? kColAccentBright : kColAccent, 1);
            DrawTextClipped(hdc, L"+ Add Keybinds", addBtn, _fontSmallBold,
                            kColAccentBright, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        AddHitZone(addBtn, HitKind::ScanAddKeybinds, static_cast<int>(i), true);

        // Status badge pill (PLAYING / IDLE / RUNNING / SAVED / OFFLINE)
        RECT badgeRc{addBtn.left - S(80), rowRc.top + S(11), addBtn.left - S(10), rowRc.top + S(29)};
        if (app.state == AppDiscoveryState::Playing) {
            FillRoundRect(hdc, badgeRc, S(8), kColGreenFill, kColGreen, 1);
            DrawTextClipped(hdc, L"PLAYING", badgeRc, _fontSection, kColGreen,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (app.state == AppDiscoveryState::RunningNoAudio) {
            FillRoundRect(hdc, badgeRc, S(8), kColAmberFill, kColAmber, 1);
            DrawTextClipped(hdc, L"RUNNING", badgeRc, _fontSection, kColAmber,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (app.state == AppDiscoveryState::AudioIdle) {
            FillRoundRect(hdc, badgeRc, S(8), kColPill, kColBorderBright, 1);
            DrawTextClipped(hdc, L"IDLE", badgeRc, _fontSection, kColTextSecondary,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (app.hasKeybinds) {
            FillRoundRect(hdc, badgeRc, S(8), kColAccentDark, kColAccent, 1);
            DrawTextClipped(hdc, L"SAVED", badgeRc, _fontSection, kColAccentBright,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            FillRoundRect(hdc, badgeRc, S(8), kColPill, kColBorder, 1);
            DrawTextClipped(hdc, L"OFFLINE", badgeRc, _fontSection, kColTextMuted,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        // App display name
        RECT nameRc{rowRc.left + S(12), rowRc.top + S(9), badgeRc.left - S(8), rowRc.top + S(29)};
        DrawTextClipped(hdc, targetName.empty() ? L"Unknown App" : targetName, nameRc, _fontBodyBold,
                        kColTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // Output device + process name subtitle
        std::wstring deviceLabel;
        if (app.state == AppDiscoveryState::RunningNoAudio) {
            deviceLabel = L"Running (awaiting audio)";
        } else if (app.state == AppDiscoveryState::Offline) {
            deviceLabel = L"Not currently running";
        } else if (!app.deviceName.empty()) {
            deviceLabel = FormatShortDeviceTag(app.deviceName);
        } else {
            deviceLabel = _hasMasterDevice ? FormatShortDeviceTag(_masterDevice.name) : L"Default Output";
        }

        std::wstring subLine = deviceLabel;
        if (!app.processName.empty() && !EqualsIgnoreCase(app.processName, targetName)) {
            subLine += L"  \u2022  " + app.processName;
        }
        RECT devRc{rowRc.left + S(12), rowRc.top + S(31), addBtn.left - S(10), rowRc.top + S(48)};
        DrawTextClipped(hdc, subLine, devRc, _fontSmall, kColTextSecondary,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // Live peak meter bar
        RECT peakRc{rowRc.left + S(12), rowRc.top + S(55), addBtn.left - S(10), rowRc.top + S(62)};
        PaintPeakMeter(hdc, peakRc, app.peak, app.isMuted);
    }

    RestoreDC(hdc, savedDc);
    PaintScrollbar(hdc, viewport, _scanContentHeight, _scanScroll);
}

void MainWindow::PaintKeybindsTab(HDC hdc) {
    const int padX = S(kPadXDip);
    const int contentTop = S(kHeaderHDip + 8);
    const int contentBottom = _clientH - S(kFooterHDip + 8);

    RECT card{padX, contentTop, _clientW - padX, contentBottom};
    FillRoundRect(hdc, card, S(12), kColCard, kColBorder, 1);

    RECT headerRc{card.left + S(16), card.top + S(13), card.left + S(156), card.top + S(33)};
    DrawTextClipped(hdc, L"GLOBAL KEYBINDS", headerRc, _fontSection, kColAccent,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    std::wstring kbCount = std::to_wstring(_config.keybinds.size()) +
                           (_config.keybinds.size() == 1 ? L" binding" : L" bindings");
    RECT kbCountRc{card.left + S(156), card.top + S(13), card.right - S(134), card.top + S(33)};
    DrawTextClipped(hdc, kbCount, kbCountRc, _fontSmall, kColTextSecondary,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Reset Defaults button
    RECT resetBtn{card.right - S(124), card.top + S(10), card.right - S(14), card.top + S(36)};
    const bool resetHover = (_hoverKind == HitKind::ResetDefaults);
    FillRoundRect(hdc, resetBtn, S(8), resetHover ? kColPillHover : kColPill,
                  resetHover ? kColAccent : kColBorder, 1);
    DrawTextClipped(hdc, L"Reset Defaults", resetBtn, _fontSmallBold,
                    resetHover ? kColAccentBright : kColTextSecondary,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(resetBtn, HitKind::ResetDefaults);

    // Clamp recording index if keybinds list shrank
    if (_recordingIndex >= static_cast<int>(_config.keybinds.size())) {
        CancelRecording();
    }

    int viewportTop = card.top + S(44);
    if (_recordingIndex >= 0) {
        RECT bannerRc{card.left + S(12), card.top + S(44), card.right - S(12), card.top + S(74)};
        FillRoundRect(hdc, bannerRc, S(8), kColAmberFill, kColAmber, 1);
        const std::wstring& kbName = _config.keybinds[static_cast<size_t>(_recordingIndex)].name;
        std::wstring bannerText = L"\u25CF  Listening for key/mouse combo for \"" + kbName + L"\"... Press ESC to cancel";
        RECT bannerTextRc{bannerRc.left + S(10), bannerRc.top, bannerRc.right - S(10), bannerRc.bottom};
        DrawTextClipped(hdc, bannerText, bannerTextRc, _fontSmallBold, kColAmber,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        viewportTop = bannerRc.bottom + S(8);
    }

    RECT viewport{card.left + S(12), viewportTop, card.right - S(10), card.bottom - S(12)};
    _scrollViewportRect = viewport;

    const int rowH = S(70);
    const int rowGap = S(8);
    _keybindsContentHeight = static_cast<int>(_config.keybinds.size()) * (rowH + rowGap);
    ClampScrollOffsets();

    const int savedDc = SaveDC(hdc);
    IntersectClipRect(hdc, viewport.left, viewport.top, viewport.right, viewport.bottom);

    const int rowRight = viewport.right - ((_keybindsContentHeight > (viewport.bottom - viewport.top)) ? S(12) : S(2));

    for (size_t i = 0; i < _config.keybinds.size(); ++i) {
        const KeyBind& kb = _config.keybinds[i];
        const int y = viewport.top + static_cast<int>(i) * (rowH + rowGap) - _keybindsScroll;
        if (y + rowH < viewport.top || y > viewport.bottom) {
            continue;
        }

        const bool isRecording = (_recordingIndex == static_cast<int>(i));
        const bool canDelete = (kb.target == HotkeyTarget::SpecificApp);

        RECT rowRc{viewport.left, y, rowRight, y + rowH};
        FillRoundRect(hdc, rowRc, S(10),
                      isRecording ? kColAmberFill : kColCardRow,
                      isRecording ? kColAmber : kColBorder, 1);

        // Right-aligned controls: [Toggle] [Rebind] [X (for SpecificApp)]
        int rightEdge = rowRc.right - S(12);

        if (canDelete) {
            RECT delBtn{rightEdge - S(28), rowRc.top + S(21), rightEdge, rowRc.top + S(49)};
            const bool delHover = (_hoverKind == HitKind::KeybindDelete && _hoverIndex == static_cast<int>(i));
            FillRoundRect(hdc, delBtn, S(7),
                          delHover ? kColRedFillHover : kColRedFill,
                          kColRed, 1);
            DrawTextClipped(hdc, L"X", delBtn, _fontSmallBold, kColRed,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            AddHitZone(delBtn, HitKind::KeybindDelete, static_cast<int>(i), true);
            rightEdge = delBtn.left - S(8);
        }

        RECT rebindBtn{rightEdge - S(88), rowRc.top + S(21), rightEdge, rowRc.top + S(49)};
        const bool rebindHover = (_hoverKind == HitKind::KeybindRebind && _hoverIndex == static_cast<int>(i));
        FillRoundRect(hdc, rebindBtn, S(8),
                      isRecording ? kColAmber : (rebindHover ? kColAccentDark : kColPill),
                      isRecording ? kColAmber : (rebindHover ? kColAccent : kColBorderBright), 1);
        DrawTextClipped(hdc, isRecording ? L"Press keys..." : L"Rebind", rebindBtn, _fontSmallBold,
                        isRecording ? kColCanvas : (rebindHover ? kColAccentBright : kColTextPrimary),
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        AddHitZone(rebindBtn, HitKind::KeybindRebind, static_cast<int>(i), true);

        RECT toggleBtn{rebindBtn.left - S(56), rowRc.top + S(23), rebindBtn.left - S(8), rowRc.top + S(47)};
        const bool toggleHover = (_hoverKind == HitKind::KeybindToggle && _hoverIndex == static_cast<int>(i));
        FillRoundRect(hdc, toggleBtn, S(12),
                      kb.enabled ? kColAccentDark : (toggleHover ? kColPillHover : kColTrackBg),
                      kb.enabled ? kColAccent : kColBorderBright, 1);

        const int knobR = S(8);
        const int knobCy = (toggleBtn.top + toggleBtn.bottom) / 2;
        const int knobCx = kb.enabled ? (toggleBtn.right - S(12)) : (toggleBtn.left + S(12));
        RECT knobRc{knobCx - knobR, knobCy - knobR, knobCx + knobR, knobCy + knobR};
        FillRoundRect(hdc, knobRc, knobR * 2, kb.enabled ? kColAccent : kColTextSecondary,
                      kb.enabled ? kColAccentBright : kColTextSecondary, 0);
        AddHitZone(toggleBtn, HitKind::KeybindToggle, static_cast<int>(i), true);

        const int leftContentRight = toggleBtn.left - S(12);

        // Action Name + Target Subtitle (top left)
        RECT nameRc{rowRc.left + S(12), rowRc.top + S(8), leftContentRight, rowRc.top + S(28)};
        DrawTextClipped(hdc, kb.name, nameRc, _fontBodyBold,
                        kb.enabled ? kColTextPrimary : kColTextMuted,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        RECT subRc{rowRc.left + S(12), rowRc.top + S(26), leftContentRight, rowRc.top + S(42)};
        DrawTextClipped(hdc, FormatTargetSubtitle(kb), subRc, _fontSmall, kColTextSecondary,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // Shortcut pill (bottom left)
        std::wstring shortcut = ConfigStore::FormatShortcut(kb.modifiers, kb.vkCode, kb.mouse);
        const bool isUnbound = shortcut.empty() || EqualsIgnoreCase(shortcut, L"Unbound");
        if (shortcut.empty()) {
            shortcut = L"Unbound";
        }
        RECT pillRc{rowRc.left + S(12), rowRc.top + S(44), leftContentRight, rowRc.top + S(64)};
        FillRoundRect(hdc, pillRc, S(6), kColPill,
                      (!isUnbound && kb.enabled) ? kColBorderBright : kColBorder, 1);
        RECT pillTextRc{pillRc.left + S(8), pillRc.top, pillRc.right - S(8), pillRc.bottom};
        DrawTextClipped(hdc, shortcut, pillTextRc, _fontMono,
                        (!isUnbound && kb.enabled) ? kColAccentBright : kColTextMuted,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    RestoreDC(hdc, savedDc);
    PaintScrollbar(hdc, viewport, _keybindsContentHeight, _keybindsScroll);
}

void MainWindow::PaintSettingsTab(HDC hdc) {
    const int padX = S(kPadXDip);
    const int contentTop = S(kHeaderHDip + 8);
    const int contentBottom = _clientH - S(kFooterHDip + 8);

    RECT card{padX, contentTop, _clientW - padX, contentBottom};
    FillRoundRect(hdc, card, S(12), kColCard, kColBorder, 1);

    // Header (48 DIP): Left "SETTINGS" + Right 2-segment sub-tab switcher (226x28)
    RECT headerRc{card.left + S(16), card.top + S(10), card.right - S(250), card.top + S(38)};
    DrawTextClipped(hdc, L"SETTINGS", headerRc, _fontSection, kColAccent,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    RECT subBg{card.right - S(14) - S(226), card.top + S(10), card.right - S(14), card.top + S(38)};
    FillRoundRect(hdc, subBg, S(8), kColChannelCard, kColBorder, 1);

    const int subPad = S(2);
    const int subGap = S(2);
    RECT subNotif{subBg.left + subPad, subBg.top + subPad, subBg.left + subPad + S(106), subBg.bottom - subPad};
    RECT subGen{subNotif.right + subGap, subBg.top + subPad, subBg.right - subPad, subBg.bottom - subPad};

    auto paintSubTab = [&](const RECT& rc, const wchar_t* label, SettingsSubTab sub, HitKind kind) {
        const bool active = (_settingsSubTab == sub);
        const bool hover = (_hoverKind == kind);
        if (active) {
            FillRoundRect(hdc, rc, S(6), kColAccentDark, kColAccent, 1);
        } else if (hover) {
            FillRoundRect(hdc, rc, S(6), kColPillHover, kColBorder, 1);
        }
        DrawTextClipped(hdc, label, rc, _fontSmallBold,
                        active ? kColAccentBright : (hover ? kColTextPrimary : kColTextSecondary),
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        AddHitZone(rc, kind, -1, false);
    };

    paintSubTab(subNotif, L"Notifications", SettingsSubTab::Notifications, HitKind::SettingsSubTabNotifications);
    paintSubTab(subGen, L"General & Audio", SettingsSubTab::General, HitKind::SettingsSubTabGeneral);

    // Subtle header divider at card.top + S(48)
    HPEN divPen = CreatePen(PS_SOLID, 1, kColBorder);
    HGDIOBJ oldPen = SelectObject(hdc, divPen);
    MoveToEx(hdc, card.left + S(12), card.top + S(48), nullptr);
    LineTo(hdc, card.right - S(12), card.top + S(48));
    SelectObject(hdc, oldPen);
    DeleteObject(divPen);

    RECT viewport{card.left + S(12), card.top + S(52), card.right - S(10), card.bottom - S(12)};
    _scrollViewportRect = viewport;

    const int cardGap = S(10);
    if (_settingsSubTab == SettingsSubTab::Notifications) {
        _settingsContentHeight = S(52) + cardGap + S(172) + cardGap + S(246) + S(4);
    } else {
        _settingsContentHeight = S(176) + cardGap + S(114) + cardGap + S(68) + S(4);
    }
    ClampScrollOffsets();

    const int savedDc = SaveDC(hdc);
    IntersectClipRect(hdc, viewport.left, viewport.top, viewport.right, viewport.bottom);

    const int cardRight = viewport.right - ((_settingsContentHeight > (viewport.bottom - viewport.top)) ? S(12) : S(2));
    int curY = viewport.top - _settingsScroll;

    if (_settingsSubTab == SettingsSubTab::Notifications) {
        // =====================================================================
        // Card 1 (52 DIP): Enable Pop-ups | Compact Size | Preview OSD
        // =====================================================================
        RECT c1{viewport.left, curY, cardRight, curY + S(52)};
        FillRoundRect(hdc, c1, S(10), kColCardRow, kColBorder, 1);

        RECT enToggle{c1.left + S(12), c1.top + S(15), c1.left + S(52), c1.top + S(37)};
        const bool enHover = (_hoverKind == HitKind::SettingsOsdEnabled);
        PaintToggleSwitch(hdc, enToggle, _config.osdEnabled, enHover);
        RECT enLbl{enToggle.right + S(8), c1.top + S(10), c1.left + S(162), c1.bottom - S(10)};
        DrawTextClipped(hdc, L"Enable Pop-ups", enLbl, _fontSmallBold,
                        enHover ? kColAccentBright : (_config.osdEnabled ? kColTextPrimary : kColTextSecondary),
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT enHit{c1.left + S(10), c1.top + S(8), enLbl.right, c1.bottom - S(8)};
        AddHitZone(enHit, HitKind::SettingsOsdEnabled, -1, true);

        RECT cmpToggle{c1.left + S(174), c1.top + S(15), c1.left + S(214), c1.top + S(37)};
        const bool cmpHover = (_hoverKind == HitKind::SettingsOsdCompact);
        PaintToggleSwitch(hdc, cmpToggle, _config.osdCompact, cmpHover);
        RECT cmpLbl{cmpToggle.right + S(8), c1.top + S(10), c1.left + S(320), c1.bottom - S(10)};
        DrawTextClipped(hdc, L"Compact Size", cmpLbl, _fontSmallBold,
                        cmpHover ? kColAccentBright : (_config.osdCompact ? kColTextPrimary : kColTextSecondary),
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT cmpHit{c1.left + S(172), c1.top + S(8), cmpLbl.right, c1.bottom - S(8)};
        AddHitZone(cmpHit, HitKind::SettingsOsdCompact, -1, true);

        RECT prevBtn{c1.right - S(118), c1.top + S(11), c1.right - S(12), c1.bottom - S(11)};
        const bool prevHover = (_hoverKind == HitKind::SettingsOsdPreview);
        FillRoundRect(hdc, prevBtn, S(8),
                      prevHover ? kColAccentGlow : kColAccentDark,
                      prevHover ? kColAccentBright : kColAccent, 1);
        DrawTextClipped(hdc, L"Preview OSD", prevBtn, _fontSmallBold,
                        kColAccentBright, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        AddHitZone(prevBtn, HitKind::SettingsOsdPreview, -1, true);

        curY = c1.bottom + cardGap;

        // =====================================================================
        // Card 2 (172 DIP): SCREEN PLACEMENT + Monitor Switch + 2x3 Grid
        // =====================================================================
        RECT c2{viewport.left, curY, cardRight, curY + S(172)};
        FillRoundRect(hdc, c2, S(10), kColCardRow, kColBorder, 1);

        RECT placeHdr{c2.left + S(14), c2.top + S(10), c2.right - S(254), c2.top + S(32)};
        DrawTextClipped(hdc, L"SCREEN PLACEMENT", placeHdr, _fontSection, kColAccent,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        // Primary Monitor | Active Monitor segmented switch
        RECT monBg{c2.right - S(12) - S(236), c2.top + S(8), c2.right - S(12), c2.top + S(34)};
        FillRoundRect(hdc, monBg, S(7), kColChannelCard, kColBorder, 1);
        const int monPad = S(2);
        const int monMid = (monBg.left + monBg.right) / 2;
        RECT monPrimary{monBg.left + monPad, monBg.top + monPad, monMid - S(1), monBg.bottom - monPad};
        RECT monActive{monMid + S(1), monBg.top + monPad, monBg.right - monPad, monBg.bottom - monPad};

        const bool isPrimary = (_config.osdMonitorMode == OsdMonitorMode::Primary);
        const bool priHover = (_hoverKind == HitKind::SettingsOsdMonitorPrimary);
        const bool actHover = (_hoverKind == HitKind::SettingsOsdMonitorActive);

        if (isPrimary) {
            FillRoundRect(hdc, monPrimary, S(5), kColAccentDark, kColAccent, 1);
        } else if (priHover) {
            FillRoundRect(hdc, monPrimary, S(5), kColPillHover, kColBorder, 1);
        }
        DrawTextClipped(hdc, L"Primary Monitor", monPrimary, _fontSmallBold,
                        isPrimary ? kColAccentBright : (priHover ? kColTextPrimary : kColTextSecondary),
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        AddHitZone(monPrimary, HitKind::SettingsOsdMonitorPrimary, -1, true);

        if (!isPrimary) {
            FillRoundRect(hdc, monActive, S(5), kColAccentDark, kColAccent, 1);
        } else if (actHover) {
            FillRoundRect(hdc, monActive, S(5), kColPillHover, kColBorder, 1);
        }
        DrawTextClipped(hdc, L"Active Monitor", monActive, _fontSmallBold,
                        !isPrimary ? kColAccentBright : (actHover ? kColTextPrimary : kColTextSecondary),
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        AddHitZone(monActive, HitKind::SettingsOsdMonitorActive, -1, true);

        // Interactive visual mini-screen bezel
        RECT screenRc{c2.left + S(14), c2.top + S(44), c2.right - S(14), c2.bottom - S(12)};
        FillRoundRect(hdc, screenRc, S(10), kColCanvas, kColBorderBright, 1);

        // Subtle taskbar bar at bottom of mini-screen bezel
        RECT taskbarRc{screenRc.left + S(6), screenRc.bottom - S(12), screenRc.right - S(6), screenRc.bottom - S(4)};
        FillRoundRect(hdc, taskbarRc, S(3), kColCard, kColBorder, 1);
        const int tbCx = (taskbarRc.left + taskbarRc.right) / 2;
        const int tbCy = (taskbarRc.top + taskbarRc.bottom) / 2;
        for (int d = -1; d <= 1; ++d) {
            const int dotX = tbCx + d * S(10);
            RECT dotRc{dotX - S(2), tbCy - S(1), dotX + S(2), tbCy + S(2)};
            FillRoundRect(hdc, dotRc, S(2), d == 0 ? kColAccent : kColTextMuted, d == 0 ? kColAccent : kColTextMuted, 0);
        }

        // 2x3 clickable position grid
        static constexpr const wchar_t* kPosLabels[6] = {
            L"Top Left", L"Top Center", L"Top Right",
            L"Bottom Left", L"Bottom Center", L"Bottom Right"
        };
        const int gridL = screenRc.left + S(10);
        const int gridR = screenRc.right - S(10);
        const int gridT = screenRc.top + S(8);
        const int gridB = taskbarRc.top - S(6);
        const int colGap = S(8);
        const int rowGap = S(6);
        const int cellW = (gridR - gridL - colGap * 2) / 3;
        const int cellH = (gridB - gridT - rowGap) / 2;

        for (int idx = 0; idx < 6; ++idx) {
            const int row = idx / 3;
            const int col = idx % 3;
            const int px = gridL + col * (cellW + colGap);
            const int py = gridT + row * (cellH + rowGap);
            const int pr = (col == 2) ? gridR : (px + cellW);
            const int pb = (row == 1) ? gridB : (py + cellH);
            RECT padRc{px, py, pr, pb};

            const bool selected = (static_cast<int>(_config.osdPosition) == idx);
            const bool hovered = (_hoverKind == HitKind::SettingsOsdPosition && _hoverIndex == idx);
            FillRoundRect(hdc, padRc, S(7),
                          selected ? kColAccentDark : (hovered ? kColPillHover : kColCardRow),
                          selected ? kColAccent : (hovered ? kColBorderBright : kColBorder), 1);

            RECT lblRc = padRc;
            if (selected) {
                const int barW = (std::min)(S(38), static_cast<int>(padRc.right - padRc.left) - S(16));
                const int barH = (std::max)(4, S(5));
                int barL = padRc.left + S(8);
                if (col == 1) {
                    barL = (padRc.left + padRc.right - barW) / 2;
                } else if (col == 2) {
                    barL = padRc.right - S(8) - barW;
                }
                const int barT = (row == 0) ? (padRc.top + S(5)) : (padRc.bottom - S(5) - barH);
                RECT osdBar{barL, barT, barL + barW, barT + barH};
                FillRoundRect(hdc, osdBar, barH, kColAccentBright, kColAccentBright, 0);

                if (row == 0) {
                    lblRc.top += S(8);
                } else {
                    lblRc.bottom -= S(8);
                }
            }

            DrawTextClipped(hdc, kPosLabels[idx], lblRc, _fontSmallBold,
                            selected ? kColAccentBright : (hovered ? kColTextPrimary : kColTextSecondary),
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            AddHitZone(padRc, HitKind::SettingsOsdPosition, idx, true);
        }

        curY = c2.bottom + cardGap;

        // =====================================================================
        // Card 3 (246 DIP): APPEARANCE & TIMING + 4 smooth sliders
        // =====================================================================
        RECT c3{viewport.left, curY, cardRight, curY + S(246)};
        FillRoundRect(hdc, c3, S(10), kColCardRow, kColBorder, 1);

        RECT appHdr{c3.left + S(14), c3.top + S(10), c3.right - S(14), c3.top + S(28)};
        DrawTextClipped(hdc, L"APPEARANCE & TIMING", appHdr, _fontSection, kColAccent,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        auto paintAppearanceSlider = [&](int rowTop, const wchar_t* label, const std::wstring& valueText,
                                         float val01, HitKind hitKind, DragTarget dragTarget) {
            RECT lblRc{c3.left + S(14), rowTop, c3.right - S(150), rowTop + S(20)};
            DrawTextClipped(hdc, label, lblRc, _fontSmallBold, kColTextPrimary,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            RECT valRc{c3.right - S(150), rowTop, c3.right - S(14), rowTop + S(20)};
            DrawTextClipped(hdc, valueText, valRc, _fontSmallBold, kColAccentBright,
                            DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            RECT trackRc{c3.left + S(14), rowTop + S(22), c3.right - S(14), rowTop + S(44)};
            PaintSlider(hdc, trackRc, val01, false,
                        _hoverKind == hitKind,
                        _dragTarget == dragTarget);
            AddHitZone(trackRc, hitKind, -1, true);
        };

        const int opPct = ClampInt(static_cast<int>(std::lround(_config.osdOpacity * 100.0f)), 25, 100);
        paintAppearanceSlider(c3.top + S(34),
                              L"Opacity (See-Through)",
                              std::to_wstring(opPct) + L"%",
                              Clamp01((_config.osdOpacity - 0.25f) / 0.75f),
                              HitKind::SettingsOpacitySlider,
                              DragTarget::SettingsOpacitySlider);

        const int conPct = ClampInt(static_cast<int>(std::lround(Clamp01(_config.osdContrast) * 100.0f)), 0, 100);
        std::wstring conLabel = std::to_wstring(conPct) + L"%";
        if (conPct < 35) {
            conLabel += L" (Soft)";
        } else if (conPct <= 65) {
            conLabel += L" (Default)";
        } else {
            conLabel += L" (High)";
        }
        paintAppearanceSlider(c3.top + S(86),
                              L"Contrast",
                              conLabel,
                              Clamp01(_config.osdContrast),
                              HitKind::SettingsContrastSlider,
                              DragTarget::SettingsContrastSlider);

        const int durTenths = ClampInt(static_cast<int>(std::lround(static_cast<double>(_config.osdDurationMs) / 100.0)), 6, 40);
        std::wstring durText = std::to_wstring(durTenths / 10) + L"." + std::to_wstring(durTenths % 10) + L"s";
        paintAppearanceSlider(c3.top + S(138),
                              L"Display Duration",
                              durText,
                              Clamp01(static_cast<float>(_config.osdDurationMs - 600) / 3400.0f),
                              HitKind::SettingsDurationSlider,
                              DragTarget::SettingsDurationSlider);

        const int marginPx = ClampInt(_config.osdEdgeMarginDip, 8, 96);
        paintAppearanceSlider(c3.top + S(190),
                              L"Screen Edge Margin",
                              std::to_wstring(marginPx) + L" px",
                              Clamp01(static_cast<float>(marginPx - 8) / 88.0f),
                              HitKind::SettingsMarginSlider,
                              DragTarget::SettingsMarginSlider);
    } else {
        // =====================================================================
        // Sub-tab 2: General & Audio
        // Card 1 (176 DIP): AUDIO & HOTKEY BEHAVIOR + 2 smooth sliders
        // =====================================================================
        RECT c1{viewport.left, curY, cardRight, curY + S(176)};
        FillRoundRect(hdc, c1, S(10), kColCardRow, kColBorder, 1);

        RECT audHdr{c1.left + S(14), c1.top + S(10), c1.right - S(14), c1.top + S(28)};
        DrawTextClipped(hdc, L"AUDIO & HOTKEY BEHAVIOR", audHdr, _fontSection, kColAccent,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        auto paintGeneralSlider = [&](int rowTop, const wchar_t* label, const wchar_t* subtitle,
                                      const std::wstring& valueText, float val01,
                                      HitKind hitKind, DragTarget dragTarget) {
            RECT lblRc{c1.left + S(14), rowTop, c1.right - S(110), rowTop + S(20)};
            DrawTextClipped(hdc, label, lblRc, _fontBodyBold, kColTextPrimary,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            RECT valRc{c1.right - S(110), rowTop, c1.right - S(14), rowTop + S(20)};
            DrawTextClipped(hdc, valueText, valRc, _fontBodyBold, kColAccentBright,
                            DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            RECT subRc{c1.left + S(14), rowTop + S(20), c1.right - S(14), rowTop + S(35)};
            DrawTextClipped(hdc, subtitle, subRc, _fontSmall, kColTextSecondary,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            RECT trackRc{c1.left + S(14), rowTop + S(38), c1.right - S(14), rowTop + S(60)};
            PaintSlider(hdc, trackRc, val01, false,
                        _hoverKind == hitKind,
                        _dragTarget == dragTarget);
            AddHitZone(trackRc, hitKind, -1, true);
        };

        const int volStep = ClampInt(static_cast<int>(std::lround(_config.defaultVolumeStepPercent)), 1, 25);
        paintGeneralSlider(c1.top + S(34),
                           L"Volume Step",
                           L"Step size applied to all Volume Up / Down keybinds",
                           L"±" + std::to_wstring(volStep) + L"%",
                           Clamp01((static_cast<float>(volStep) - 1.0f) / 24.0f),
                           HitKind::SettingsVolStepSlider,
                           DragTarget::SettingsVolStepSlider);

        const int duckPct = ClampInt(static_cast<int>(std::lround(_config.duckPercent)), 5, 95);
        paintGeneralSlider(c1.top + S(104),
                           L"Ducking Level",
                           L"Target volume for background apps when ducking is active",
                           std::to_wstring(duckPct) + L"%",
                           Clamp01((static_cast<float>(duckPct) - 5.0f) / 90.0f),
                           HitKind::SettingsDuckSlider,
                           DragTarget::SettingsDuckSlider);

        curY = c1.bottom + cardGap;

        // =====================================================================
        // Card 2 (114 DIP): FEEDBACK & TRAY + 2 toggle rows
        // =====================================================================
        RECT c2{viewport.left, curY, cardRight, curY + S(114)};
        FillRoundRect(hdc, c2, S(10), kColCardRow, kColBorder, 1);

        RECT fbHdr{c2.left + S(14), c2.top + S(10), c2.right - S(14), c2.top + S(28)};
        DrawTextClipped(hdc, L"FEEDBACK & TRAY", fbHdr, _fontSection, kColAccent,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        auto paintToggleRow = [&](int rowTop, const wchar_t* title, bool enabled, HitKind hitKind) {
            RECT rowRc{c2.left + S(10), rowTop, c2.right - S(10), rowTop + S(34)};
            const bool hover = (_hoverKind == hitKind);
            if (hover) {
                FillRoundRect(hdc, rowRc, S(7), kColCardRowHover, kColBorder, 1);
            }
            RECT lblRc{rowRc.left + S(6), rowRc.top, rowRc.right - S(64), rowRc.bottom};
            DrawTextClipped(hdc, title, lblRc, _fontBodyBold,
                            hover ? kColAccentBright : kColTextPrimary,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            RECT toggleRc{rowRc.right - S(50), rowRc.top + S(5), rowRc.right - S(6), rowRc.bottom - S(5)};
            PaintToggleSwitch(hdc, toggleRc, enabled, hover);
            AddHitZone(rowRc, hitKind, -1, true);
        };

        paintToggleRow(c2.top + S(34), L"Audio Cues / Beeps", _config.playAudioCues, HitKind::SettingsAudioCues);
        paintToggleRow(c2.top + S(72), L"Tray Minimize Tip", _config.showTrayTip, HitKind::SettingsTrayTip);

        curY = c2.bottom + cardGap;

        // =====================================================================
        // Card 3 (68 DIP): Reset Settings to Defaults
        // =====================================================================
        RECT c3{viewport.left, curY, cardRight, curY + S(68)};
        FillRoundRect(hdc, c3, S(10), kColCardRow, kColBorder, 1);

        RECT rstBtn{c3.right - S(132), c3.top + S(19), c3.right - S(14), c3.bottom - S(19)};
        const bool rstHover = (_hoverKind == HitKind::SettingsReset);
        FillRoundRect(hdc, rstBtn, S(8),
                      rstHover ? kColPillHover : kColPill,
                      rstHover ? kColAccent : kColBorderBright, 1);
        DrawTextClipped(hdc, L"Reset Settings", rstBtn, _fontSmallBold,
                        rstHover ? kColAccentBright : kColTextPrimary,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        AddHitZone(rstBtn, HitKind::SettingsReset, -1, true);

        RECT rstTitle{c3.left + S(14), c3.top + S(13), rstBtn.left - S(12), c3.top + S(33)};
        DrawTextClipped(hdc, L"Reset Settings to Defaults", rstTitle, _fontBodyBold, kColTextPrimary,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT rstSub{c3.left + S(14), c3.top + S(34), rstBtn.left - S(12), c3.top + S(54)};
        DrawTextClipped(hdc, L"Restores notification & audio defaults (keeps keybinds & scanned apps)",
                        rstSub, _fontSmall, kColTextSecondary,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    RestoreDC(hdc, savedDc);
    PaintScrollbar(hdc, viewport, _settingsContentHeight, _settingsScroll);
}

void MainWindow::PaintBottomBar(HDC hdc) {
    const int padX = S(kPadXDip);
    const int footerH = S(kFooterHDip);
    const int barTop = _clientH - footerH;

    RECT barRc{0, barTop, _clientW, _clientH};
    HBRUSH bgBrush = CreateSolidBrush(kColFooter);
    FillRect(hdc, &barRc, bgBrush);
    DeleteObject(bgBrush);

    // Top divider border
    HPEN divPen = CreatePen(PS_SOLID, 1, kColBorder);
    HGDIOBJ oldPen = SelectObject(hdc, divPen);
    MoveToEx(hdc, 0, barTop, nullptr);
    LineTo(hdc, _clientW, barTop);
    SelectObject(hdc, oldPen);
    DeleteObject(divPen);

    // Row 1: [x] Start with Windows  |  Exit Completely (red button)
    const int row1Y = barTop + S(12);
    RECT startupHit{padX, row1Y, padX + S(190), row1Y + S(28)};
    const bool startupHover = (_hoverKind == HitKind::StartupCheckbox);
    RECT boxRc{startupHit.left, row1Y + S(5), startupHit.left + S(18), row1Y + S(23)};
    FillRoundRect(hdc, boxRc, S(5),
                  _config.startWithWindows ? kColAccentDark : (startupHover ? kColPillHover : kColCard),
                  _config.startWithWindows ? kColAccent : (startupHover ? kColAccent : kColBorderBright), 1);
    if (_config.startWithWindows) {
        DrawTextClipped(hdc, L"\u2713", boxRc, _fontSmallBold, kColAccentBright,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    RECT startupLbl{boxRc.right + S(10), row1Y, startupHit.right, row1Y + S(28)};
    DrawTextClipped(hdc, L"Start with Windows", startupLbl, _fontSmallBold,
                    startupHover ? kColAccentBright : kColTextPrimary,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(startupHit, HitKind::StartupCheckbox);

    // Exit Completely button (red accented)
    RECT exitBtn{_clientW - padX - S(136), row1Y, _clientW - padX, row1Y + S(30)};
    const bool exitHover = (_hoverKind == HitKind::ExitCompletely);
    FillRoundRect(hdc, exitBtn, S(8), exitHover ? kColRedFillHover : kColRedFill, kColRed, 1);
    DrawTextClipped(hdc, L"Exit Completely", exitBtn, _fontSmallBold, kColRed,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(exitBtn, HitKind::ExitCompletely);

    // Row 2: Close (X): [ Minimize to Tray | Exit App ]
    const int row2Y = barTop + S(50);
    RECT closeLbl{padX, row2Y, padX + S(76), row2Y + S(30)};
    DrawTextClipped(hdc, L"Close (X):", closeLbl, _fontSmallBold, kColTextSecondary,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    RECT segBg{closeLbl.right + S(4), row2Y, closeLbl.right + S(260), row2Y + S(30)};
    FillRoundRect(hdc, segBg, S(8), kColCard, kColBorder, 1);

    const int pad3 = S(3);
    RECT segMin{segBg.left + pad3, segBg.top + pad3, segBg.left + S(145), segBg.bottom - pad3};
    RECT segExit{segMin.right + pad3, segBg.top + pad3, segBg.right - pad3, segBg.bottom - pad3};

    const bool minSelected = (_config.closeBehavior == CloseBehavior::MinimizeToTray);
    const bool minHover = (_hoverKind == HitKind::CloseMinimize);
    const bool exitSegHover = (_hoverKind == HitKind::CloseExit);

    if (minSelected) {
        FillRoundRect(hdc, segMin, S(6), kColAccentDark, kColAccent, 1);
    } else if (minHover) {
        FillRoundRect(hdc, segMin, S(6), kColPillHover, kColBorder, 1);
    }
    DrawTextClipped(hdc, L"Minimize to Tray", segMin, _fontSmallBold,
                    minSelected ? kColAccentBright : kColTextSecondary,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(segMin, HitKind::CloseMinimize);

    if (!minSelected) {
        FillRoundRect(hdc, segExit, S(6), kColRedFill, kColRed, 1);
    } else if (exitSegHover) {
        FillRoundRect(hdc, segExit, S(6), kColPillHover, kColBorder, 1);
    }
    DrawTextClipped(hdc, L"Exit App", segExit, _fontSmallBold,
                    !minSelected ? kColRed : kColTextSecondary,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHitZone(segExit, HitKind::CloseExit);
}

void MainWindow::Paint(HDC hdc) {
    RECT client{};
    GetClientRect(_hwnd, &client);
    const int w = client.right - client.left;
    const int h = client.bottom - client.top;
    if (w <= 0 || h <= 0) {
        return;
    }
    _clientW = w;
    _clientH = h;

    // Double-buffered offscreen DC (zero flicker) with null guards
    HDC memDc = CreateCompatibleDC(hdc);
    if (!memDc) {
        return;
    }
    HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
    if (!memBmp) {
        DeleteDC(memDc);
        return;
    }
    HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

    HBRUSH canvasBrush = CreateSolidBrush(kColCanvas);
    FillRect(memDc, &client, canvasBrush);
    DeleteObject(canvasBrush);

    _hitZones.clear();
    _hitZones.reserve(64);

    if (_config.compactMixerMode) {
        PaintCompactHeader(memDc);
        PaintCompactMixer(memDc);
    } else {
        PaintHeader(memDc);
        if (_activeTab == Tab::Mixer) {
            PaintMixerTab(memDc);
        } else if (_activeTab == Tab::ScanApps) {
            PaintScanAppsTab(memDc);
        } else if (_activeTab == Tab::Keybinds) {
            PaintKeybindsTab(memDc);
        } else {
            PaintSettingsTab(memDc);
        }
        PaintBottomBar(memDc);
    }

    BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);

    SelectObject(memDc, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDc);
}

LRESULT CALLBACK MainWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        if (cs != nullptr) {
            self = static_cast<MainWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            if (self != nullptr) {
                self->_hwnd = hwnd;
            }
        }
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT MainWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    // Prevent re-entrant timer/paint/hotkey callbacks if a fatal crash dialog is pumping messages
    if (gt::IsCrashInProgress()) {
        return DefWindowProcW(_hwnd, msg, wParam, lParam);
    }

    if ((_showWindowMsg != 0 && msg == _showWindowMsg) || msg == WM_GT_SHOW_MAIN) {
        ShowAndActivate();
        return 0;
    }

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            if (mmi) {
                const int minDipW = _config.compactMixerMode ? kCompactMinClientWidth : kMinClientWidth;
                const int minDipH = _config.compactMixerMode ? kCompactMinClientHeight : kMinClientHeight;
                RECT minRc{0, 0, S(minDipW), S(minDipH)};
                const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(_hwnd, GWL_STYLE));
                const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(_hwnd, GWL_EXSTYLE));
                AdjustRectForDpi(minRc, style, exStyle, _dpi);
                mmi->ptMinTrackSize.x = minRc.right - minRc.left;
                mmi->ptMinTrackSize.y = minRc.bottom - minRc.top;
            }
            return 0;
        }

        case WM_DPICHANGED: {
            const UINT newDpi = HIWORD(wParam);
            if (newDpi >= 72 && newDpi <= 480) {
                _dpi = newDpi;
                CreateFonts();
            }
            if (const auto* suggested = reinterpret_cast<const RECT*>(lParam)) {
                SetWindowPos(_hwnd,
                             nullptr,
                             suggested->left,
                             suggested->top,
                             suggested->right - suggested->left,
                             suggested->bottom - suggested->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            RECT clientRc{};
            if (GetClientRect(_hwnd, &clientRc)) {
                _clientW = (std::max)(1, static_cast<int>(clientRc.right - clientRc.left));
                _clientH = (std::max)(1, static_cast<int>(clientRc.bottom - clientRc.top));
            }
            ClampScrollOffsets();
            InvalidateRect(_hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(_hwnd, &ps);
            if (hdc) {
                Paint(hdc);
            }
            EndPaint(_hwnd, &ps);
            return 0;
        }

        case WM_TIMER: {
            if (wParam == kTimerRefreshId) {
                if (_inModalMenu) {
                    return 0;
                }
                if (IsWindowVisible(_hwnd) && !IsIconic(_hwnd)) {
                    RefreshAudioState();
                    InvalidateRect(_hwnd, nullptr, FALSE);
                } else {
                    StopRefreshTimer();
                }
            } else if (wParam == kTimerAutoScanId) {
                // Background automatic audio app scanner (runs even while minimized to tray)
                if (_inModalMenu) {
                    return 0;
                }
                if (!IsWindowVisible(_hwnd) || IsIconic(_hwnd)) {
                    _sessions = _audio.GetActiveSessions();
                    AutoRememberAudioApps();
                } else if (_activeTab == Tab::ScanApps) {
                    RefreshDiscoveredApps(true);
                    InvalidateRect(_hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }

        case WM_SIZE: {
            if (wParam == SIZE_MINIMIZED) {
                StopRefreshTimer();
            } else {
                const int newW = LOWORD(lParam);
                const int newH = HIWORD(lParam);
                if (newW > 0 && newH > 0) {
                    _clientW = newW;
                    _clientH = newH;
                    ClampScrollOffsets();
                    InvalidateRect(_hwnd, nullptr, FALSE);
                }
                if (IsWindowVisible(_hwnd) && !_inModalMenu) {
                    StartRefreshTimer();
                }
            }
            return 0;
        }

        case WM_SHOWWINDOW: {
            if (wParam == FALSE) {
                StopRefreshTimer();
            } else if (!_inModalMenu) {
                StartRefreshTimer();
            }
            return 0;
        }

        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                const bool interactive = (_hoverKind != HitKind::None) || (_dragTarget != DragTarget::None);
                SetCursor(LoadCursorW(nullptr, interactive ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        }

        case WM_MOUSEMOVE: {
            if (!_trackingMouse) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(TRACKMOUSEEVENT);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = _hwnd;
                TrackMouseEvent(&tme);
                _trackingMouse = true;
            }

            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            _hoverPoint = pt;

            if (_dragTarget != DragTarget::None) {
                UpdateSliderFromMouse(pt.x);
                return 0;
            }

            const HitZone* hz = HitTest(pt);
            const HitKind newKind = hz ? hz->kind : HitKind::None;
            const int newIdx = hz ? hz->index : -1;
            if (newKind != _hoverKind || newIdx != _hoverIndex) {
                _hoverKind = newKind;
                _hoverIndex = newIdx;
                InvalidateRect(_hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            _trackingMouse = false;
            if (_hoverKind != HitKind::None || _hoverIndex != -1) {
                _hoverKind = HitKind::None;
                _hoverIndex = -1;
                InvalidateRect(_hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            const int step = MulDiv(-delta, S(44), WHEEL_DELTA);
            if (_config.compactMixerMode || _activeTab == Tab::Mixer) {
                _mixerScroll += step;
            } else if (_activeTab == Tab::ScanApps) {
                _scanScroll += step;
            } else if (_activeTab == Tab::Keybinds) {
                _keybindsScroll += step;
            } else {
                _settingsScroll += step;
            }
            ClampScrollOffsets();
            InvalidateRect(_hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONDOWN: {
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            const HitZone* hzPtr = HitTest(pt);
            if (!hzPtr) {
                if (_recordingIndex >= 0) {
                    CancelRecording();
                    InvalidateRect(_hwnd, nullptr, FALSE);
                }
                return 0;
            }

            // Copy hit zone by value so synchronous repaints or modal menus cannot invalidate the pointer
            const HitZone hit = *hzPtr;

            switch (hit.kind) {
                case HitKind::TabMixer:
                    if (_activeTab != Tab::Mixer) {
                        CancelRecording();
                        _activeTab = Tab::Mixer;
                        RefreshAudioState();
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::TabScanApps:
                    if (_activeTab != Tab::ScanApps) {
                        CancelRecording();
                        _activeTab = Tab::ScanApps;
                        _recentlyAddedApp.clear();
                        gt::LogBreadcrumb("ScanApps");
                        RefreshAudioState();
                        RefreshDiscoveredApps(true);
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::TabKeybinds:
                    if (_activeTab != Tab::Keybinds) {
                        _activeTab = Tab::Keybinds;
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::TabSettings:
                    if (_activeTab != Tab::Settings) {
                        CancelRecording();
                        _activeTab = Tab::Settings;
                        ClampScrollOffsets();
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::DeviceSelector: {
                    POINT menuPt{hit.rect.left, hit.rect.bottom + 2};
                    ClientToScreen(_hwnd, &menuPt);
                    ShowDevicePopupMenu(menuPt.x, menuPt.y);
                    break;
                }

                case HitKind::DeviceNext: {
                    gt::LogBreadcrumb("SwitchPlayback");
                    OsdPayload osd{};
                    if (_dispatcher.CyclePlaybackDevice(_config, osd)) {
                        if (_config.osdEnabled && !osd.title.empty()) {
                            _osd.Show(osd);
                        }
                        RefreshAudioState();
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;
                }

                case HitKind::MasterMute:
                    if (_hasMasterDevice) {
                        _masterDevice.isMuted = !_masterDevice.isMuted;
                        _audio.SetDeviceMute(_masterDevice.id, _masterDevice.isMuted);
                        for (auto& ch : _mixerChannels) {
                            if (ch.deviceId == _masterDevice.id) {
                                ch.isMuted = _masterDevice.isMuted;
                                break;
                            }
                        }
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::MasterSlider:
                    if (_hasMasterDevice) {
                        _dragTarget = DragTarget::MasterSlider;
                        _dragSliderRect = hit.rect;
                        SetCapture(_hwnd);
                        UpdateSliderFromMouse(pt.x);
                    }
                    break;

                case HitKind::MicMute: {
                    gt::LogBreadcrumb("ToggleMicMute");
                    OsdPayload osd{};
                    if (_dispatcher.ToggleMicMute(_config, osd)) {
                        if (_config.osdEnabled && !osd.title.empty()) {
                            _osd.Show(osd);
                        }
                        RefreshAudioState();
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;
                }

                case HitKind::MicSelector: {
                    POINT menuPt{hit.rect.left, hit.rect.bottom + 2};
                    ClientToScreen(_hwnd, &menuPt);
                    ShowMicPopupMenu(menuPt.x, menuPt.y);
                    break;
                }

                case HitKind::ChannelSetDefault:
                    if (hit.index >= 0 && static_cast<size_t>(hit.index) < _mixerChannels.size()) {
                        const MixerChannelGroup chCopy = _mixerChannels[static_cast<size_t>(hit.index)];
                        DeviceInfo targetDev{};
                        bool found = false;
                        for (const auto& d : _renderDevices) {
                            if (d.id == chCopy.deviceId) {
                                targetDev = d;
                                found = true;
                                break;
                            }
                        }
                        if (!found) {
                            targetDev.id = chCopy.deviceId;
                            targetDev.name = !chCopy.deviceName.empty() ? chCopy.deviceName : chCopy.shortName;
                            targetDev.flow = DeviceFlow::Render;
                            targetDev.volume = chCopy.volume;
                            targetDev.isMuted = chCopy.isMuted;
                        }
                        SelectPlaybackDevice(std::move(targetDev));
                    }
                    break;

                case HitKind::ChannelMute:
                    if (hit.index >= 0 && static_cast<size_t>(hit.index) < _mixerChannels.size()) {
                        MixerChannelGroup& ch = _mixerChannels[static_cast<size_t>(hit.index)];
                        ch.isMuted = !ch.isMuted;
                        _audio.SetDeviceMute(ch.deviceId, ch.isMuted);
                        if (_hasMasterDevice && _masterDevice.id == ch.deviceId) {
                            _masterDevice.isMuted = ch.isMuted;
                        }
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::ChannelSlider:
                    if (hit.index >= 0 && static_cast<size_t>(hit.index) < _mixerChannels.size()) {
                        _dragTarget = DragTarget::ChannelSlider;
                        _dragChannelDeviceId = _mixerChannels[static_cast<size_t>(hit.index)].deviceId;
                        _dragSliderRect = hit.rect;
                        SetCapture(_hwnd);
                        UpdateSliderFromMouse(pt.x);
                    }
                    break;

                case HitKind::SessionMute:
                    if (hit.index >= 0 && static_cast<size_t>(hit.index) < _mixerRows.size()) {
                        MixerAppRow& row = _mixerRows[static_cast<size_t>(hit.index)];
                        row.isMuted = !row.isMuted;
                        bool applied = false;
                        if (!row.sessionIds.empty()) {
                            applied = _audio.SetDeviceSessionMutesByIds(row.deviceId, row.sessionIds, row.isMuted);
                        }
                        if (!applied && !row.isSystemSounds) {
                            for (DWORD pid : row.pids) {
                                if (pid != 0 && _audio.SetSessionMuteOnDevice(row.deviceId, pid, row.isMuted)) {
                                    applied = true;
                                }
                            }
                        }
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::SessionSlider:
                    if (hit.index >= 0 && static_cast<size_t>(hit.index) < _mixerRows.size()) {
                        _dragTarget = DragTarget::SessionSlider;
                        _dragSessionIndex = hit.index;
                        _dragAppKey = _mixerRows[static_cast<size_t>(hit.index)].key;
                        _dragSliderRect = hit.rect;
                        SetCapture(_hwnd);
                        UpdateSliderFromMouse(pt.x);
                    }
                    break;

                case HitKind::ScanAppsNow: {
                    gt::LogBreadcrumb("ScanApps");
                    _recentlyAddedApp.clear();
                    RefreshAudioState();
                    RefreshDiscoveredApps(true);
                    InvalidateRect(_hwnd, nullptr, FALSE);
                    break;
                }

                case HitKind::ScanAddKeybinds: {
                    if (hit.index >= 0 && static_cast<size_t>(hit.index) < _discoveredApps.size()) {
                        const DiscoveredApp appCopy = _discoveredApps[static_cast<size_t>(hit.index)];
                        const std::wstring targetName = !appCopy.displayName.empty()
                                                            ? appCopy.displayName
                                                            : appCopy.processName;
                        if (appCopy.hasKeybinds) {
                            _activeTab = Tab::Keybinds;
                            InvalidateRect(_hwnd, nullptr, FALSE);
                        } else if (!targetName.empty()) {
                            gt::LogBreadcrumb("AddScannedAppKeybinds");
                            ConfigStore::AddAppKeybindBundle(_config, targetName);
                            ConfigStore::Save(_config);
                            _hotkey.UpdateBindings(_config.keybinds);
                            _recentlyAddedApp = targetName;
                            RefreshDiscoveredApps(false);
                            InvalidateRect(_hwnd, nullptr, FALSE);
                        }
                    }
                    break;
                }

                case HitKind::KeybindToggle:
                    if (hit.index >= 0 && static_cast<size_t>(hit.index) < _config.keybinds.size()) {
                        _config.keybinds[static_cast<size_t>(hit.index)].enabled =
                            !_config.keybinds[static_cast<size_t>(hit.index)].enabled;
                        ConfigStore::Save(_config);
                        _hotkey.UpdateBindings(_config.keybinds);
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::KeybindRebind:
                    if (hit.index >= 0 && static_cast<size_t>(hit.index) < _config.keybinds.size()) {
                        if (_recordingIndex == hit.index) {
                            CancelRecording();
                        } else {
                            gt::LogBreadcrumb("RebindKey");
                            _recordingIndex = hit.index;
                            _hotkey.SetRecordingMode(true);
                        }
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::KeybindDelete:
                    if (hit.index >= 0 && static_cast<size_t>(hit.index) < _config.keybinds.size()) {
                        const KeyBind& kb = _config.keybinds[static_cast<size_t>(hit.index)];
                        if (kb.target == HotkeyTarget::SpecificApp) {
                            gt::LogBreadcrumb("DeleteKeybind");
                            const std::wstring idToRemove = kb.id;
                            CancelRecording();
                            if (ConfigStore::RemoveKeybindById(_config, idToRemove)) {
                                ConfigStore::Save(_config);
                                _hotkey.UpdateBindings(_config.keybinds);
                                RefreshDiscoveredApps(false);
                                ClampScrollOffsets();
                                InvalidateRect(_hwnd, nullptr, FALSE);
                            }
                        }
                    }
                    break;

                case HitKind::ResetDefaults: {
                    CancelRecording();
                    AppConfig def = ConfigStore::CreateDefaultConfig();
                    _config.keybinds = std::move(def.keybinds);
                    ConfigStore::Save(_config);
                    _hotkey.UpdateBindings(_config.keybinds);
                    _keybindsScroll = 0;
                    _recentlyAddedApp.clear();
                    RefreshDiscoveredApps(false);
                    InvalidateRect(_hwnd, nullptr, FALSE);
                    break;
                }

                case HitKind::SettingsSubTabNotifications:
                    if (_settingsSubTab != SettingsSubTab::Notifications) {
                        _settingsSubTab = SettingsSubTab::Notifications;
                        _settingsScroll = 0;
                        ClampScrollOffsets();
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::SettingsSubTabGeneral:
                    if (_settingsSubTab != SettingsSubTab::General) {
                        _settingsSubTab = SettingsSubTab::General;
                        _settingsScroll = 0;
                        ClampScrollOffsets();
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::SettingsOsdEnabled:
                    _config.osdEnabled = !_config.osdEnabled;
                    ConfigStore::Save(_config);
                    _osd.ApplyConfig(_config);
                    if (_config.osdEnabled) {
                        _lastOsdPreviewMs = GetTickCount64();
                        _osd.ShowPreview(_config);
                    } else {
                        _osd.HideImmediate();
                    }
                    InvalidateRect(_hwnd, nullptr, FALSE);
                    break;

                case HitKind::SettingsOsdCompact:
                    _config.osdCompact = !_config.osdCompact;
                    ConfigStore::Save(_config);
                    _osd.ApplyConfig(_config);
                    _lastOsdPreviewMs = GetTickCount64();
                    _osd.ShowPreview(_config);
                    InvalidateRect(_hwnd, nullptr, FALSE);
                    break;

                case HitKind::SettingsOsdPreview:
                    ConfigStore::Save(_config);
                    _osd.ApplyConfig(_config);
                    _lastOsdPreviewMs = GetTickCount64();
                    _osd.ShowPreview(_config);
                    break;

                case HitKind::SettingsOsdMonitorPrimary:
                    _config.osdMonitorMode = OsdMonitorMode::Primary;
                    ConfigStore::Save(_config);
                    _osd.ApplyConfig(_config);
                    _lastOsdPreviewMs = GetTickCount64();
                    _osd.ShowPreview(_config);
                    InvalidateRect(_hwnd, nullptr, FALSE);
                    break;

                case HitKind::SettingsOsdMonitorActive:
                    _config.osdMonitorMode = OsdMonitorMode::ActiveWindow;
                    ConfigStore::Save(_config);
                    _osd.ApplyConfig(_config);
                    _lastOsdPreviewMs = GetTickCount64();
                    _osd.ShowPreview(_config);
                    InvalidateRect(_hwnd, nullptr, FALSE);
                    break;

                case HitKind::SettingsOsdPosition:
                    if (hit.index >= 0 && hit.index <= 5) {
                        _config.osdPosition = static_cast<OsdPosition>(hit.index);
                        ConfigStore::Save(_config);
                        _osd.ApplyConfig(_config);
                        _lastOsdPreviewMs = GetTickCount64();
                        _osd.ShowPreview(_config);
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::SettingsOpacitySlider:
                    _dragTarget = DragTarget::SettingsOpacitySlider;
                    _dragSliderRect = hit.rect;
                    SetCapture(_hwnd);
                    UpdateSliderFromMouse(pt.x);
                    break;

                case HitKind::SettingsContrastSlider:
                    _dragTarget = DragTarget::SettingsContrastSlider;
                    _dragSliderRect = hit.rect;
                    SetCapture(_hwnd);
                    UpdateSliderFromMouse(pt.x);
                    break;

                case HitKind::SettingsDurationSlider:
                    _dragTarget = DragTarget::SettingsDurationSlider;
                    _dragSliderRect = hit.rect;
                    SetCapture(_hwnd);
                    UpdateSliderFromMouse(pt.x);
                    break;

                case HitKind::SettingsMarginSlider:
                    _dragTarget = DragTarget::SettingsMarginSlider;
                    _dragSliderRect = hit.rect;
                    SetCapture(_hwnd);
                    UpdateSliderFromMouse(pt.x);
                    break;

                case HitKind::SettingsVolStepSlider:
                    _dragTarget = DragTarget::SettingsVolStepSlider;
                    _dragSliderRect = hit.rect;
                    SetCapture(_hwnd);
                    UpdateSliderFromMouse(pt.x);
                    break;

                case HitKind::SettingsDuckSlider:
                    _dragTarget = DragTarget::SettingsDuckSlider;
                    _dragSliderRect = hit.rect;
                    SetCapture(_hwnd);
                    UpdateSliderFromMouse(pt.x);
                    break;

                case HitKind::SettingsAudioCues:
                    _config.playAudioCues = !_config.playAudioCues;
                    ConfigStore::Save(_config);
                    InvalidateRect(_hwnd, nullptr, FALSE);
                    break;

                case HitKind::SettingsTrayTip:
                    _config.showTrayTip = !_config.showTrayTip;
                    ConfigStore::Save(_config);
                    InvalidateRect(_hwnd, nullptr, FALSE);
                    break;

                case HitKind::SettingsReset: {
                    AppConfig def = ConfigStore::CreateDefaultConfig();
                    _config.osdEnabled = def.osdEnabled;
                    _config.osdCompact = def.osdCompact;
                    _config.osdPosition = def.osdPosition;
                    _config.osdMonitorMode = def.osdMonitorMode;
                    _config.osdOpacity = def.osdOpacity;
                    _config.osdContrast = def.osdContrast;
                    _config.osdDurationMs = def.osdDurationMs;
                    _config.osdEdgeMarginDip = def.osdEdgeMarginDip;
                    _config.playAudioCues = def.playAudioCues;
                    _config.showTrayTip = def.showTrayTip;
                    _config.duckPercent = def.duckPercent;
                    _config.defaultVolumeStepPercent = def.defaultVolumeStepPercent;
                    for (auto& kb : _config.keybinds) {
                        if (kb.action == HotkeyAction::VolumeUp || kb.action == HotkeyAction::VolumeDown) {
                            kb.stepPercent = _config.defaultVolumeStepPercent;
                        }
                    }
                    ConfigStore::Save(_config);
                    _hotkey.UpdateBindings(_config.keybinds);
                    _osd.ApplyConfig(_config);
                    if (_config.osdEnabled) {
                        _lastOsdPreviewMs = GetTickCount64();
                        _osd.ShowPreview(_config);
                    } else {
                        _osd.HideImmediate();
                    }
                    InvalidateRect(_hwnd, nullptr, FALSE);
                    break;
                }

                case HitKind::StartupCheckbox: {
                    const bool target = !_config.startWithWindows;
                    if (ConfigStore::SetStartWithWindows(target)) {
                        _config.startWithWindows = target;
                    } else {
                        _config.startWithWindows = ConfigStore::IsStartWithWindowsEnabled();
                    }
                    ConfigStore::Save(_config);
                    InvalidateRect(_hwnd, nullptr, FALSE);
                    break;
                }

                case HitKind::CloseMinimize:
                    if (_config.closeBehavior != CloseBehavior::MinimizeToTray) {
                        _config.closeBehavior = CloseBehavior::MinimizeToTray;
                        ConfigStore::Save(_config);
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::CloseExit:
                    if (_config.closeBehavior != CloseBehavior::ExitApplication) {
                        _config.closeBehavior = CloseBehavior::ExitApplication;
                        ConfigStore::Save(_config);
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                    break;

                case HitKind::ExitCompletely:
                    ForceExit();
                    break;

                case HitKind::ToggleCompactMode:
                    SetCompactMode(!_config.compactMixerMode, true);
                    break;

                case HitKind::CompactPinTop:
                    _config.compactAlwaysOnTop = !_config.compactAlwaysOnTop;
                    ApplyCompactTopMost();
                    ConfigStore::Save(_config);
                    InvalidateRect(_hwnd, nullptr, FALSE);
                    break;

                case HitKind::None:
                    break;
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            FinishSliderDrag(true);
            return 0;
        }

        case WM_CAPTURECHANGED: {
            FinishSliderDrag(false);
            return 0;
        }

        case WM_GT_TRAY: {
            const UINT ev = LOWORD(lParam);
            if (ev == WM_LBUTTONUP || ev == WM_LBUTTONDBLCLK || ev == NIN_SELECT || ev == NIN_KEYSELECT) {
                ShowAndActivate();
            } else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) {
                if (!_inModalMenu && _hwnd && IsWindow(_hwnd)) {
                    gt::LogBreadcrumb("OpenTrayMenu");
                    UINT selectedCmd = 0;
                    std::vector<DeviceInfo> renderSnapshot;
                    std::vector<DeviceInfo> captureSnapshot;
                    {
                        ModalMenuGuard guard(_inModalMenu);
                        StopRefreshTimer();

                        RefreshAudioState();
                        renderSnapshot = _renderDevices;
                        captureSnapshot = _captureDevices;
                        _trayRenderSnapshot = renderSnapshot;
                        _trayCaptureSnapshot = captureSnapshot;

                        selectedCmd = _tray.ShowContextMenu(_hwnd, _config, renderSnapshot, captureSnapshot, _micMuted);
                    }

                    if (!_hwnd || !IsWindow(_hwnd)) {
                        return 0;
                    }

                    if (selectedCmd != 0) {
                        HandleTrayCommand(selectedCmd, renderSnapshot, captureSnapshot);
                    }

                    if (_hwnd && IsWindow(_hwnd) && IsWindowVisible(_hwnd) && !IsIconic(_hwnd)) {
                        StartRefreshTimer();
                    }
                }
            }
            return 0;
        }

        case WM_COMMAND: {
            const UINT cmd = LOWORD(wParam);
            if (cmd >= kIdmPopupDeviceBase &&
                cmd < kIdmPopupDeviceBase + TrayManager::kMaxTrayDevices) {
                SelectPlaybackDeviceFromList(_renderDevices, static_cast<size_t>(cmd - kIdmPopupDeviceBase));
                return 0;
            }
            if (cmd >= kIdmPopupMicBase &&
                cmd < kIdmPopupMicBase + TrayManager::kMaxTrayDevices) {
                SelectMicDeviceFromList(_captureDevices, static_cast<size_t>(cmd - kIdmPopupMicBase));
                return 0;
            }
            HandleTrayCommand(cmd,
                              !_trayRenderSnapshot.empty() ? _trayRenderSnapshot : _renderDevices,
                              !_trayCaptureSnapshot.empty() ? _trayCaptureSnapshot : _captureDevices);
            break;
        }

        case WM_GT_HOTKEY_FIRED: {
            if (_inModalMenu) {
                return 0;
            }
            const size_t idx = static_cast<size_t>(wParam);
            if (idx < _config.keybinds.size()) {
                gt::LogBreadcrumb("ExecuteHotkey");
                const KeyBind kbCopy = _config.keybinds[idx];
                OsdPayload osd{};
                bool toggleMain = false;
                const bool executed = _dispatcher.Execute(kbCopy, _config, osd, toggleMain);
                if (executed) {
                    if (toggleMain) {
                        if (IsWindowVisible(_hwnd) && !IsIconic(_hwnd)) {
                            CancelRecording();
                            StopRefreshTimer();
                            ShowWindow(_hwnd, SW_HIDE);
                        } else {
                            ShowAndActivate();
                        }
                    } else if (_config.osdEnabled && !osd.title.empty()) {
                        _osd.Show(osd);
                    }
                    if (!_inModalMenu && IsWindowVisible(_hwnd)) {
                        RefreshAudioState();
                        InvalidateRect(_hwnd, nullptr, FALSE);
                    }
                } else if (_config.osdEnabled && !osd.title.empty() && !osd.subtitle.empty()) {
                    // Show clear feedback (e.g., "No Active Audio" / "App Not Playing") when a hotkey targets an idle app
                    _osd.Show(osd);
                }
            }
            return 0;
        }

        case WM_GT_KEY_CAPTURED: {
            if (_recordingIndex >= 0 && static_cast<size_t>(_recordingIndex) < _config.keybinds.size()) {
                const uint8_t mods = static_cast<uint8_t>(wParam & 0xFF);
                const MouseTrigger mouse = static_cast<MouseTrigger>((wParam >> 8) & 0xFF);
                const UINT vkCode = static_cast<UINT>(lParam);

                // (0, 0) signals Escape / cancelled
                if (vkCode != 0 || mouse != MouseTrigger::None) {
                    const size_t recIdx = static_cast<size_t>(_recordingIndex);

                    // Prevent duplicate shortcut collisions by unbinding any other keybind using the same combo
                    for (size_t i = 0; i < _config.keybinds.size(); ++i) {
                        if (i == recIdx) {
                            continue;
                        }
                        KeyBind& other = _config.keybinds[i];
                        const bool sameMouse = (mouse != MouseTrigger::None && other.mouse == mouse);
                        const bool sameKey = (mouse == MouseTrigger::None && other.mouse == MouseTrigger::None &&
                                              other.vkCode != 0 && other.vkCode == vkCode);
                        if (other.modifiers == mods && (sameMouse || sameKey)) {
                            other.modifiers = ModNone;
                            other.vkCode = 0;
                            other.mouse = MouseTrigger::None;
                        }
                    }

                    KeyBind& kb = _config.keybinds[recIdx];
                    kb.modifiers = mods;
                    kb.vkCode = vkCode;
                    kb.mouse = mouse;
                    ConfigStore::Save(_config);
                    _hotkey.UpdateBindings(_config.keybinds);
                }
            }
            _recordingIndex = -1;
            _hotkey.SetRecordingMode(false);
            InvalidateRect(_hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_GT_AUDIO_REFRESH: {
            if (!_inModalMenu && IsWindowVisible(_hwnd)) {
                RefreshAudioState();
                InvalidateRect(_hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_CLOSE: {
            if (!_forceExit && _config.closeBehavior == CloseBehavior::MinimizeToTray) {
                CancelRecording();
                StopRefreshTimer();
                ShowWindow(_hwnd, SW_HIDE);
                _tray.ShowMinimizedTipOnce(_config.showTrayTip);
                return 0;
            }
            DestroyWindow(_hwnd);
            return 0;
        }

        case WM_DESTROY: {
            CancelRecording();
            StopRefreshTimer();
            KillTimer(_hwnd, kTimerAutoScanId);
            _tray.Destroy();
            DestroyFonts();
            _hwnd = nullptr;
            PostQuitMessage(0);
            return 0;
        }
    }

    return DefWindowProcW(_hwnd, msg, wParam, lParam);
}

}  // namespace gt
