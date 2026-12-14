#pragma once

#include "types.hpp"

namespace gt {

class OsdWindow {
public:
    OsdWindow();
    ~OsdWindow();

    OsdWindow(const OsdWindow&) = delete;
    OsdWindow& operator=(const OsdWindow&) = delete;

    bool Create(HINSTANCE hInstance);
    void ApplyConfig(const AppConfig& config);
    void Show(const OsdPayload& payload, int timeoutMs = -1);
    void ShowPreview(const AppConfig& config, int holdMs = 2400);
    void HideImmediate();
    void Destroy();

private:
    enum class AnimPhase : uint8_t {
        Hidden = 0,
        FadingIn = 1,
        Holding = 2,
        FadingOut = 3
    };

    static constexpr int kStandardWidthDip = 320;
    static constexpr int kStandardHeightDip = 74;
    static constexpr int kStandardCornerRadiusDip = 18;

    static constexpr int kCompactWidthDip = 256;
    static constexpr int kCompactHeightDip = 54;
    static constexpr int kCompactCornerRadiusDip = 14;

    static constexpr UINT kAnimIntervalMs = 16;
    static constexpr DWORD kFadeInDurationMs = 110;
    static constexpr DWORD kFadeOutDurationMs = 220;

    static constexpr UINT_PTR kTimerHoldId = 1;
    static constexpr UINT_PTR kTimerAnimId = 2;

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    int ScaleDip(int dip) const;
    void PositionWindow();
    void UpdateWindowRegion();
    void Paint(HDC hdc);
    void CreateFonts();
    void DestroyFonts();

    HINSTANCE _hInstance = nullptr;
    HWND _hwnd = nullptr;
    OsdPayload _payload{};

    OsdPosition _position = OsdPosition::TopRight;
    OsdMonitorMode _monitorMode = OsdMonitorMode::Primary;
    float _opacity = 0.95f;
    float _contrast = 0.50f;
    int _durationMs = 1800;
    bool _compact = false;
    int _edgeMarginDip = 24;

    UINT _dpi = 96;
    int _widthPx = kStandardWidthDip;
    int _heightPx = kStandardHeightDip;
    int _cornerRadiusPx = kStandardCornerRadiusDip;
    int _regionWidthPx = 0;
    int _regionHeightPx = 0;
    int _regionRadiusPx = 0;
    UINT _fontsDpi = 0;
    bool _fontsCompact = false;

    AnimPhase _phase = AnimPhase::Hidden;
    BYTE _alpha = 0;
    BYTE _targetAlpha = 242;
    BYTE _fadeStartAlpha = 0;
    ULONGLONG _animStartTick = 0;
    int _currentHoldMs = 1800;

    HFONT _fontTitle = nullptr;
    HFONT _fontSubtitle = nullptr;
    HFONT _fontValue = nullptr;
    HFONT _fontBadge = nullptr;
};

}  // namespace gt
