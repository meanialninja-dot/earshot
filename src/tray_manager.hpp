#pragma once

#include "types.hpp"

#include <shellapi.h>

#include <string>
#include <vector>

namespace gt {

class TrayManager {
public:
    enum MenuId : UINT {
        IDM_TRAY_OPEN = 40001,
        IDM_TRAY_MIC_MUTE = 40002,
        IDM_TRAY_CLOSE_TO_TRAY = 40003,
        IDM_TRAY_STARTUP = 40004,
        IDM_TRAY_EXIT = 40005,
        IDM_TRAY_COMPACT_MODE = 40006,
        IDM_TRAY_DEVICE_BASE = 41000,
        IDM_TRAY_MIC_BASE = 41100
    };

    static constexpr UINT kMaxTrayDevices = 64;
    static_assert(IDM_TRAY_DEVICE_BASE + kMaxTrayDevices <= IDM_TRAY_MIC_BASE,
                  "Tray playback and microphone menu ID ranges must not overlap");

    TrayManager();
    ~TrayManager();

    TrayManager(const TrayManager&) = delete;
    TrayManager& operator=(const TrayManager&) = delete;

    bool Create(HWND ownerHwnd, HICON icon, const std::wstring& tooltip);
    void UpdateTooltip(const std::wstring& tooltip);
    void ShowMinimizedTipOnce(bool enabled);
    UINT ShowContextMenu(HWND ownerHwnd,
                         const AppConfig& config,
                         const std::vector<DeviceInfo>& renderDevices,
                         const std::vector<DeviceInfo>& captureDevices,
                         bool micMuted);
    void Destroy();

private:
    static std::wstring EscapeMenuText(const std::wstring& text);
    static void CopyWideString(wchar_t* dest, size_t destChars, const std::wstring& src);

    NOTIFYICONDATAW nid_{};
    bool created_ = false;
    bool shownMinimizedTip_ = false;
};

}  // namespace gt
