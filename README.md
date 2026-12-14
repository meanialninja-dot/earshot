# Earshot

A lightweight, native Win32/WASAPI per-channel volume mixer and global gaming keybind utility for Windows 10 and Windows 11. Built in pure C++20 with zero .NET, Electron, or external runtime dependencies.

## Features

https://github.com/user-attachments/assets/f1ef6e8c-8715-4959-ae0f-c6f982f66563

- **Per-Channel Volume Mixer:** Groups audio apps cleanly under each playback device (including multi-channel setups like SteelSeries Sonar) with per-channel master sliders, Mute toggles, Set Default buttons, and live peak meters.
- **Compact Mixer Mode:** Click **Compact Mode** right on the mixer header (or from the system tray) to collapse Earshot into a slim, resizable pop-out volume mixer. Includes a **Pin** (Always on Top) toggle and 1-click **Full View** restore.
- **Global Gaming Hotkeys:** Adjust your active game, Discord, microphone mute, playback device, or background app ducking without ever Alt-Tabbing.
- **Auto App Scanner:** Detects running and playing audio apps so you can add per-app Volume Up / Down / Mute hotkeys in one click.
- **Customizable OSD Pop-Ups:** 6-point screen placement, Primary or Active monitor targeting, opacity, contrast, duration, margin, and compact OSD size with real-time preview.
- **Zero Bloat:** Runs offline with standard Windows system DLLs only, saves settings to `%AppData%\Earshot\config.ini`, and sits quietly in the system tray.

## Download & Install

1. Download the latest `Earshot-v1.0.0-win64.zip` from [GitHub Releases](https://github.com/meanialninja-dot/earshot/releases).
2. Extract the folder anywhere permanent (for example, `C:\Tools\Earshot`).
3. Run `Earshot.exe` (optional: double-click `Create_Desktop_Shortcut.bat` to add a Desktop shortcut).

> **Note on Windows SmartScreen:** Earshot is an independent, unsigned open-source app. On first launch, Windows SmartScreen may show "Windows protected your PC." You can verify the binary against `SHA256SUMS.txt` or inspect the public GitHub Actions MSVC build log, then click **More info -> Run anyway**.

## Default Global Keybinds

| Shortcut | Action |
| --- | --- |
| `Ctrl + Alt + Up / Down` (or Mouse Wheel) | Active Game Volume +/-5% |
| `Ctrl + Alt + M` | Mute Active Game |
| `Ctrl + Alt + Shift + Up / Down` | Discord Volume +/-5% |
| `Ctrl + Alt + Shift + M` | Mute Discord |
| `Ctrl + Alt + F9` | Mute Microphone |
| `Ctrl + Alt + F10` | Cycle Playback Device |
| `Ctrl + Alt + D` | Duck Background Apps |
| `Ctrl + Alt + O` | Show / Hide Earshot |

## Build From Source (Windows MSVC)

Open an **x64 Native Tools Command Prompt for Visual Studio** in the repo root and run:

```bat
mkdir build
rc /nologo /fo build\Earshot.res src\Earshot.rc
cl /nologo /std:c++20 /O2 /EHsc /W3 /MT /DUNICODE /D_UNICODE /DWINVER=0x0A00 /D_WIN32_WINNT=0x0A00 src\main.cpp src\main_window.cpp src\audio_engine.cpp src\audio_dispatcher.cpp src\config_store.cpp src\crash_guard.cpp src\hotkey_hook.cpp src\osd_window.cpp src\process_tracker.cpp src\tray_manager.cpp build\Earshot.res /Fe:build\Earshot.exe /link /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup ole32.lib oleaut32.lib uuid.lib dwmapi.lib shell32.lib shlwapi.lib advapi32.lib user32.lib gdi32.lib winmm.lib psapi.lib comctl32.lib
```

## Support Development

Earshot is free to use. If it saves you from Alt-Tabbing mid-match and you want to support future updates (and help fund an official Microsoft Store signing certificate), you can leave a tip on [Ko-fi](https://ko-fi.com/meanialninjadot).
