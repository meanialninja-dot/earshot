#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace gt {

// Custom Win32 application messages
constexpr UINT WM_GT_TRAY = WM_APP + 101;
constexpr UINT WM_GT_HOTKEY_FIRED = WM_APP + 102;   // WPARAM = index in config.keybinds
constexpr UINT WM_GT_KEY_CAPTURED = WM_APP + 103;   // WPARAM = packed modifiers | (mouseTrigger << 8), LPARAM = vkCode
constexpr UINT WM_GT_OSD_UPDATE = WM_APP + 104;
constexpr UINT WM_GT_AUDIO_REFRESH = WM_APP + 105;
constexpr UINT WM_GT_SHOW_MAIN = WM_APP + 106;

enum class DeviceFlow {
    Render = 0,
    Capture = 1
};

enum class CloseBehavior {
    MinimizeToTray = 0,
    ExitApplication = 1
};

enum class OsdPosition : uint8_t {
    TopLeft = 0,
    TopCenter = 1,
    TopRight = 2,
    BottomLeft = 3,
    BottomCenter = 4,
    BottomRight = 5
};

enum class OsdMonitorMode : uint8_t {
    Primary = 0,
    ActiveWindow = 1
};

enum class MouseTrigger : uint8_t {
    None = 0,
    WheelUp = 1,
    WheelDown = 2,
    XButton1 = 3,
    XButton2 = 4,
    MiddleClick = 5
};

enum ModFlags : uint8_t {
    ModNone = 0,
    ModAlt = 1,
    ModCtrl = 2,
    ModShift = 4,
    ModWin = 8
};

enum class HotkeyAction {
    VolumeUp,
    VolumeDown,
    ToggleMute,
    ToggleMicMute,
    CyclePlaybackDevice,
    ToggleDucking,
    ToggleMainWindow,
    CycleMicDevice
};

enum class HotkeyTarget {
    ActiveGame,
    SpecificApp,
    MasterOutput,
    DefaultMic,
    AllOtherApps
};

enum class AppDiscoveryState : uint8_t {
    Playing = 0,
    AudioIdle = 1,
    RunningNoAudio = 2,
    Offline = 3
};

struct DeviceInfo {
    std::wstring id;
    std::wstring name;
    DeviceFlow flow = DeviceFlow::Render;
    bool isDefault = false;
    float volume = 1.0f;
    bool isMuted = false;
    float peak = 0.0f;
};

enum class SessionState : uint8_t {
    Inactive = 0,
    Active = 1
};

struct SessionInfo {
    std::wstring sessionId;
    DWORD processId = 0;
    std::wstring processName;
    std::wstring displayName;
    float volume = 1.0f;
    bool isMuted = false;
    float peak = 0.0f;
    bool isSystemSounds = false;
    bool isAudioActive = false;
    SessionState state = SessionState::Inactive;
    std::wstring deviceId;
    std::wstring deviceName;
    bool isDefaultDevice = false;
};

struct DiscoveredApp {
    std::wstring processName;
    std::wstring displayName;
    std::wstring deviceName;
    DWORD samplePid = 0;
    float volume = 1.0f;
    bool isMuted = false;
    float peak = 0.0f;
    bool isCurrentlyPlaying = false;
    bool hasKeybinds = false;
    AppDiscoveryState state = AppDiscoveryState::Offline;
};

struct KeyBind {
    std::wstring id;
    std::wstring name;
    uint8_t modifiers = 0;
    UINT vkCode = 0;
    MouseTrigger mouse = MouseTrigger::None;
    HotkeyAction action = HotkeyAction::VolumeUp;
    HotkeyTarget target = HotkeyTarget::ActiveGame;
    std::wstring targetApp;
    float stepPercent = 5.0f;
    bool enabled = true;
};

struct OsdPayload {
    std::wstring title;
    std::wstring subtitle;
    int volumePercent = -1;
    bool isMuted = false;
    bool isMic = false;
    bool isDeviceSwitch = false;
};

struct AppConfig {
    CloseBehavior closeBehavior = CloseBehavior::MinimizeToTray;
    bool startWithWindows = false;
    bool playAudioCues = true;
    bool osdEnabled = true;
    bool showTrayTip = true;
    float duckPercent = 50.0f;
    OsdPosition osdPosition = OsdPosition::TopRight;
    OsdMonitorMode osdMonitorMode = OsdMonitorMode::Primary;
    float osdOpacity = 0.95f;              // 0.25f .. 1.0f
    float osdContrast = 0.50f;             // 0.0f .. 1.0f
    int osdDurationMs = 1800;              // 600 .. 4000
    bool osdCompact = false;               // false = 320x74 DIP, true = 256x54 DIP
    int osdEdgeMarginDip = 24;             // 8 .. 96
    float defaultVolumeStepPercent = 5.0f; // 1.0f .. 25.0f
    bool compactMixerMode = false;
    bool compactAlwaysOnTop = false;
    std::vector<KeyBind> keybinds;
    std::vector<std::wstring> scannedApps;
};

}  // namespace gt
