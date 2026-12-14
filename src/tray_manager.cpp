#include "tray_manager.hpp"

#include <algorithm>
#include <cwchar>

namespace gt {

namespace {

constexpr UINT kTrayIconUid = 1;

void AppendDeviceSubmenu(HMENU parentMenu,
                         const wchar_t* submenuTitle,
                         const wchar_t* emptyLabel,
                         const std::vector<DeviceInfo>& devices,
                         UINT baseId,
                         UINT maxDevices,
                         std::wstring (*escapeFn)(const std::wstring&)) {
    HMENU subMenu = CreatePopupMenu();
    if (!subMenu) {
        return;
    }

    const size_t deviceCount = std::min<size_t>(devices.size(), maxDevices);
    if (deviceCount == 0) {
        AppendMenuW(subMenu, MF_STRING | MF_GRAYED, 0, emptyLabel);
    } else {
        int defaultIndex = -1;
        for (size_t i = 0; i < deviceCount; ++i) {
            const UINT itemId = baseId + static_cast<UINT>(i);
            const std::wstring label = devices[i].name.empty()
                                           ? std::wstring(L"Unnamed Device")
                                           : escapeFn(devices[i].name);
            AppendMenuW(subMenu, MF_STRING, itemId, label.c_str());
            if (devices[i].isDefault) {
                defaultIndex = static_cast<int>(i);
            }
        }
        if (defaultIndex >= 0) {
            CheckMenuRadioItem(subMenu,
                               baseId,
                               baseId + static_cast<UINT>(deviceCount - 1),
                               baseId + static_cast<UINT>(defaultIndex),
                               MF_BYCOMMAND);
        }
    }

    if (!AppendMenuW(parentMenu,
                     MF_POPUP,
                     reinterpret_cast<UINT_PTR>(subMenu),
                     submenuTitle)) {
        DestroyMenu(subMenu);
    }
}

}  // namespace

TrayManager::TrayManager() = default;

TrayManager::~TrayManager() {
    Destroy();
}

void TrayManager::CopyWideString(wchar_t* dest, size_t destChars, const std::wstring& src) {
    if (!dest || destChars == 0) {
        return;
    }
    const size_t copyLen = std::min(src.size(), destChars - 1);
    if (copyLen > 0) {
        std::wmemcpy(dest, src.data(), copyLen);
    }
    dest[copyLen] = L'\0';
}

std::wstring TrayManager::EscapeMenuText(const std::wstring& text) {
    std::wstring escaped;
    escaped.reserve(text.size() + 4);
    for (wchar_t ch : text) {
        if (ch == L'&') {
            escaped.push_back(L'&');
        }
        escaped.push_back(ch);
    }
    return escaped;
}

bool TrayManager::Create(HWND ownerHwnd, HICON icon, const std::wstring& tooltip) {
    if (!ownerHwnd || !IsWindow(ownerHwnd)) {
        return false;
    }

    if (created_) {
        Destroy();
    }

    nid_ = {};
    nid_.cbSize = sizeof(NOTIFYICONDATAW);
    nid_.hWnd = ownerHwnd;
    nid_.uID = kTrayIconUid;
    nid_.uFlags = NIF_MESSAGE | NIF_TIP | (icon != nullptr ? NIF_ICON : 0u);
    nid_.uCallbackMessage = WM_GT_TRAY;
    nid_.hIcon = icon;
    CopyWideString(nid_.szTip, sizeof(nid_.szTip) / sizeof(nid_.szTip[0]), tooltip);

    if (!Shell_NotifyIconW(NIM_ADD, &nid_)) {
        nid_ = {};
        return false;
    }

    created_ = true;
    return true;
}

void TrayManager::UpdateTooltip(const std::wstring& tooltip) {
    if (!created_) {
        return;
    }

    NOTIFYICONDATAW update = nid_;
    update.uFlags = NIF_TIP;
    CopyWideString(update.szTip, sizeof(update.szTip) / sizeof(update.szTip[0]), tooltip);

    if (Shell_NotifyIconW(NIM_MODIFY, &update)) {
        CopyWideString(nid_.szTip, sizeof(nid_.szTip) / sizeof(nid_.szTip[0]), tooltip);
    }
}

void TrayManager::ShowMinimizedTipOnce(bool enabled) {
    if (!enabled || !created_ || shownMinimizedTip_) {
        return;
    }

    NOTIFYICONDATAW info = nid_;
    info.uFlags = NIF_INFO;
    info.dwInfoFlags = NIIF_INFO;
    CopyWideString(info.szInfoTitle,
                   sizeof(info.szInfoTitle) / sizeof(info.szInfoTitle[0]),
                   L"Earshot");
    CopyWideString(info.szInfo,
                   sizeof(info.szInfo) / sizeof(info.szInfo[0]),
                   L"Earshot minimized to tray. Your gaming hotkeys stay active.");

    Shell_NotifyIconW(NIM_MODIFY, &info);
    shownMinimizedTip_ = true;
}

UINT TrayManager::ShowContextMenu(HWND ownerHwnd,
                                  const AppConfig& config,
                                  const std::vector<DeviceInfo>& renderDevices,
                                  const std::vector<DeviceInfo>& captureDevices,
                                  bool micMuted) {
    if (!ownerHwnd || !IsWindow(ownerHwnd)) {
        return 0;
    }

    HMENU menu = CreatePopupMenu();
    if (!menu) {
        return 0;
    }

    AppendMenuW(menu, MF_STRING, IDM_TRAY_OPEN, L"Open Earshot");
    SetMenuDefaultItem(menu, IDM_TRAY_OPEN, FALSE);
    const UINT compactFlags = MF_STRING | (config.compactMixerMode ? MF_CHECKED : MF_UNCHECKED);
    AppendMenuW(menu, compactFlags, IDM_TRAY_COMPACT_MODE, L"Compact Mixer Mode");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendDeviceSubmenu(menu,
                        L"Switch Playback Device",
                        L"No playback devices",
                        renderDevices,
                        IDM_TRAY_DEVICE_BASE,
                        kMaxTrayDevices,
                        &TrayManager::EscapeMenuText);

    AppendDeviceSubmenu(menu,
                        L"Switch Microphone Input",
                        L"No microphone devices",
                        captureDevices,
                        IDM_TRAY_MIC_BASE,
                        kMaxTrayDevices,
                        &TrayManager::EscapeMenuText);

    const UINT micFlags = MF_STRING | (micMuted ? MF_CHECKED : MF_UNCHECKED);
    AppendMenuW(menu, micFlags, IDM_TRAY_MIC_MUTE, L"Toggle Mic Mute");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    const UINT closeToTrayFlags =
        MF_STRING |
        (config.closeBehavior == CloseBehavior::MinimizeToTray ? MF_CHECKED : MF_UNCHECKED);
    AppendMenuW(menu, closeToTrayFlags, IDM_TRAY_CLOSE_TO_TRAY, L"Close (X) to Tray");

    const UINT startupFlags = MF_STRING | (config.startWithWindows ? MF_CHECKED : MF_UNCHECKED);
    AppendMenuW(menu, startupFlags, IDM_TRAY_STARTUP, L"Start with Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT, L"Exit Earshot");

    POINT pt{};
    if (!GetCursorPos(&pt)) {
        pt.x = 0;
        pt.y = 0;
    }

    SetForegroundWindow(ownerHwnd);
    const UINT selectedCmd = static_cast<UINT>(
        TrackPopupMenu(menu,
                       TPM_RIGHTBUTTON | TPM_LEFTALIGN | TPM_BOTTOMALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                       pt.x,
                       pt.y,
                       0,
                       ownerHwnd,
                       nullptr));
    PostMessageW(ownerHwnd, WM_NULL, 0, 0);

    DestroyMenu(menu);
    return selectedCmd;
}

void TrayManager::Destroy() {
    if (created_) {
        NOTIFYICONDATAW del{};
        del.cbSize = sizeof(NOTIFYICONDATAW);
        del.hWnd = nid_.hWnd;
        del.uID = nid_.uID;
        Shell_NotifyIconW(NIM_DELETE, &del);
        created_ = false;
    }
    nid_ = {};
}

}  // namespace gt
