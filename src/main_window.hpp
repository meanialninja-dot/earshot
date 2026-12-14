#pragma once

#include "types.hpp"
#include "audio_engine.hpp"
#include "audio_dispatcher.hpp"
#include "config_store.hpp"
#include "hotkey_hook.hpp"
#include "osd_window.hpp"
#include "process_tracker.hpp"
#include "tray_manager.hpp"

#include <string>
#include <vector>

namespace gt {

class MainWindow {
public:
    MainWindow(AudioEngine& audio,
               AudioDispatcher& dispatcher,
               HotkeyHook& hotkey,
               OsdWindow& osd,
               TrayManager& tray,
               AppConfig& config);
    ~MainWindow();

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    bool Create(HINSTANCE hInstance, HICON icon, UINT showWindowMsg, bool startMinimized);
    void ShowAndActivate();
    void ForceExit();

    HWND GetHwnd() const { return _hwnd; }

private:
    enum class Tab {
        Mixer = 0,
        ScanApps = 1,
        Keybinds = 2,
        Settings = 3
    };

    enum class SettingsSubTab {
        Notifications = 0,
        General = 1
    };

    enum class DragTarget {
        None = 0,
        MasterSlider = 1,
        ChannelSlider = 2,
        SessionSlider = 3,
        SettingsOpacitySlider = 4,
        SettingsContrastSlider = 5,
        SettingsDurationSlider = 6,
        SettingsMarginSlider = 7,
        SettingsVolStepSlider = 8,
        SettingsDuckSlider = 9
    };

    enum class HitKind {
        None = 0,
        TabMixer,
        TabScanApps,
        TabKeybinds,
        TabSettings,
        DeviceSelector,
        DeviceNext,
        MasterMute,
        MasterSlider,
        MicMute,
        MicSelector,
        ChannelSetDefault,
        ChannelMute,
        ChannelSlider,
        SessionMute,
        SessionSlider,
        ScanAppsNow,
        ScanAddKeybinds,
        KeybindToggle,
        KeybindRebind,
        KeybindDelete,
        ResetDefaults,
        SettingsSubTabNotifications,
        SettingsSubTabGeneral,
        SettingsOsdEnabled,
        SettingsOsdCompact,
        SettingsOsdPreview,
        SettingsOsdMonitorPrimary,
        SettingsOsdMonitorActive,
        SettingsOsdPosition,
        SettingsOpacitySlider,
        SettingsContrastSlider,
        SettingsDurationSlider,
        SettingsMarginSlider,
        SettingsVolStepSlider,
        SettingsDuckSlider,
        SettingsAudioCues,
        SettingsTrayTip,
        SettingsReset,
        StartupCheckbox,
        CloseMinimize,
        CloseExit,
        ExitCompletely,
        ToggleCompactMode,
        CompactPinTop
    };

    struct HitZone {
        RECT rect{};
        HitKind kind = HitKind::None;
        int index = -1;
        bool clippedToScroll = false;
    };

    struct MixerAppRow {
        std::wstring key;
        std::wstring processName;
        std::wstring displayName;
        std::wstring deviceId;
        std::wstring deviceName;
        bool isDefaultDevice = false;
        bool isSystemSounds = false;
        bool isAudioActive = false;
        float volume = 1.0f;
        bool isMuted = false;
        float peak = 0.0f;
        std::vector<std::wstring> sessionIds;
        std::vector<DWORD> pids;
    };

    struct MixerChannelGroup {
        std::wstring deviceId;
        std::wstring deviceName;
        std::wstring shortName;
        bool isDefault = false;
        bool hasEndpointInfo = false;
        float volume = 1.0f;
        bool isMuted = false;
        float peak = 0.0f;
        bool hasActiveAudio = false;
        bool hasForegroundApp = false;
        size_t firstRowIndex = 0;
        size_t rowCount = 0;
    };

    static constexpr int kBaseClientWidth = 660;
    static constexpr int kBaseClientHeight = 760;
    static constexpr int kMinClientWidth = 560;
    static constexpr int kMinClientHeight = 580;
    static constexpr int kCompactClientWidth = 360;
    static constexpr int kCompactClientHeight = 480;
    static constexpr int kCompactMinClientWidth = 300;
    static constexpr int kCompactMinClientHeight = 260;
    static constexpr UINT_PTR kTimerRefreshId = 101;
    static constexpr UINT kTimerRefreshMs = 100;
    static constexpr UINT_PTR kTimerAutoScanId = 102;
    static constexpr UINT kTimerAutoScanMs = 2000;
    static constexpr UINT kIdmPopupDeviceBase = 42000;
    static constexpr UINT kIdmPopupMicBase = 42100;

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    int S(int dip) const;
    static UINT QueryWindowDpi(HWND hwnd);
    static void AdjustRectForDpi(RECT& rc, DWORD style, DWORD exStyle, UINT dpi);

    void CreateFonts();
    void DestroyFonts();
    void ApplyDarkTitleBar();

    void StartRefreshTimer();
    void StopRefreshTimer();
    void RefreshAudioState();
    void RebuildMixerRows();
    void AutoRememberAudioApps();
    void RefreshDiscoveredApps(bool forceRunningScan = false);

    void CancelRecording();
    void SelectPlaybackDevice(DeviceInfo dev);
    void SelectMicDevice(DeviceInfo dev);
    void SelectPlaybackDeviceFromList(const std::vector<DeviceInfo>& devices, size_t index);
    void SelectMicDeviceFromList(const std::vector<DeviceInfo>& devices, size_t index);
    void HandleTrayCommand(UINT cmd,
                           const std::vector<DeviceInfo>& renderSnapshot,
                           const std::vector<DeviceInfo>& captureSnapshot);
    void ShowDevicePopupMenu(int screenX, int screenY);
    void ShowMicPopupMenu(int screenX, int screenY);

    RECT GetMixerViewportRect() const;
    int ComputeMixerContentHeight() const;
    void UpdateSliderFromMouse(int mouseX);
    void FinishSliderDrag(bool releaseCapture);
    static bool IsOsdSettingsDrag(DragTarget target);
    void ClampScrollOffsets();
    const HitZone* HitTest(POINT pt) const;

    void Paint(HDC hdc);
    void SetCompactMode(bool compact, bool saveConfig = true);
    void ApplyCompactTopMost();

    void PaintHeader(HDC hdc);
    void PaintCompactHeader(HDC hdc);
    void PaintCompactMixer(HDC hdc);
    void PaintMixerTab(HDC hdc);
    void PaintScanAppsTab(HDC hdc);
    void PaintKeybindsTab(HDC hdc);
    void PaintSettingsTab(HDC hdc);
    void PaintBottomBar(HDC hdc);
    void PaintToggleSwitch(HDC hdc, const RECT& rc, bool enabled, bool hovered);
    void PaintSlider(HDC hdc, const RECT& trackRect, float value01, bool muted, bool hovered, bool dragging);
    void PaintPeakMeter(HDC hdc, const RECT& meterRect, float peak01, bool muted);
    void PaintScrollbar(HDC hdc, const RECT& viewport, int contentHeight, int scrollOffset);

    void AddHitZone(const RECT& rc, HitKind kind, int index = -1, bool clippedToScroll = false);
    static void FillRoundRect(HDC hdc, const RECT& rc, int radius, COLORREF fill, COLORREF border, int borderWidth = 1);
    static void DrawTextClipped(HDC hdc, const std::wstring& text, const RECT& rc, HFONT font, COLORREF color, UINT format);
    static std::wstring FormatShortDeviceTag(const std::wstring& deviceName);
    static std::wstring FormatTargetSubtitle(const KeyBind& kb);
    static bool EqualsIgnoreCase(const std::wstring& a, const std::wstring& b);

    AudioEngine& _audio;
    AudioDispatcher& _dispatcher;
    HotkeyHook& _hotkey;
    OsdWindow& _osd;
    TrayManager& _tray;
    AppConfig& _config;

    HINSTANCE _hInstance = nullptr;
    HWND _hwnd = nullptr;
    HICON _icon = nullptr;
    UINT _showWindowMsg = 0;

    UINT _dpi = 96;
    int _clientW = kBaseClientWidth;
    int _clientH = kBaseClientHeight;
    RECT _savedFullRect{};
    bool _hasSavedFullRect = false;
    int _savedCompactW = 0;
    int _savedCompactH = 0;

    bool _forceExit = false;
    bool _timerActive = false;
    bool _inModalMenu = false;
    bool _trackingMouse = false;

    Tab _activeTab = Tab::Mixer;
    SettingsSubTab _settingsSubTab = SettingsSubTab::Notifications;
    int _mixerScroll = 0;
    int _scanScroll = 0;
    int _keybindsScroll = 0;
    int _settingsScroll = 0;
    int _mixerContentHeight = 0;
    int _scanContentHeight = 0;
    int _keybindsContentHeight = 0;
    int _settingsContentHeight = 0;

    int _recordingIndex = -1;
    std::wstring _recentlyAddedApp;

    // Cached audio snapshot
    std::vector<DeviceInfo> _renderDevices;
    std::vector<DeviceInfo> _captureDevices;
    std::vector<DeviceInfo> _trayRenderSnapshot;
    std::vector<DeviceInfo> _trayCaptureSnapshot;
    DeviceInfo _masterDevice{};
    bool _hasMasterDevice = false;
    DeviceInfo _micDevice{};
    bool _micMuted = false;
    bool _hasMicDevice = false;
    std::vector<SessionInfo> _sessions;
    std::vector<MixerChannelGroup> _mixerChannels;
    std::vector<MixerAppRow> _mixerRows;
    std::vector<RunningAppInfo> _runningCandidates;
    ULONGLONG _lastRunningScanMs = 0;
    std::vector<DiscoveredApp> _discoveredApps;

    // Last non-Earshot foreground app for highlighting
    DWORD _lastForegroundPid = 0;
    std::wstring _lastForegroundProcess;

    // Mouse / drag / hover state
    POINT _hoverPoint{-1, -1};
    HitKind _hoverKind = HitKind::None;
    int _hoverIndex = -1;

    DragTarget _dragTarget = DragTarget::None;
    int _dragSessionIndex = -1;
    std::wstring _dragAppKey;
    std::wstring _dragChannelDeviceId;
    RECT _dragSliderRect{};
    RECT _scrollViewportRect{};
    bool _settingsDragDirty = false;
    ULONGLONG _lastOsdPreviewMs = 0;

    std::vector<HitZone> _hitZones;

    // GDI Fonts
    HFONT _fontTitle = nullptr;
    HFONT _fontSubtitle = nullptr;
    HFONT _fontSection = nullptr;
    HFONT _fontBody = nullptr;
    HFONT _fontBodyBold = nullptr;
    HFONT _fontSmall = nullptr;
    HFONT _fontSmallBold = nullptr;
    HFONT _fontMono = nullptr;
};

}  // namespace gt
