Earshot v1.0 (Native Windows 11 64-bit)
=======================================

Lightweight native Win32/WASAPI per-channel volume mixer and global gaming
keybind utility for Windows 10/11. Zero .NET or external runtime dependencies.

Key Features
------------
- Per-Channel Volume Mixer: Groups audio apps into separate bordered sections
  for each playback device (including SteelSeries Sonar virtual channels) with
  per-channel master volume, Mute, and Set Default controls.
- Compact Mixer Mode: Click "Compact Mode" in the App Volume Mixer header (or
  toggle it from the system tray) to collapse Earshot into a slim, resizable
  pop-out volume mixer with a "Pin" (Always on Top) toggle and 1-click
  "Full View" restore.
- Global Gaming Keybinds: Adjust active game volume, Discord volume, mic mute,
  playback device cycling, or background app ducking from inside any game.
- Auto Audio App Scanner: Detects playing and open apps so you can generate
  per-app volume and mute hotkeys in one click.
- Customizable On-Screen Display (OSD): 6-point screen placement, Primary vs.
  Active monitor targeting, opacity, contrast, duration, margin, and compact
  OSD mode with live preview.

Quick Start
-----------
1. Extract this folder to a permanent location (for example, C:\Tools\Earshot).
2. Double-click Earshot.exe to launch.
   (If Windows SmartScreen prompts on first run because this build is unsigned,
   click "More info" -> "Run anyway".)
3. Optional: Double-click Create_Desktop_Shortcut.bat to add a Desktop shortcut.

Default Global Keybinds
-----------------------
- Ctrl + Alt + Up / Down (or Mouse Wheel): Active Game Volume +/-5%
- Ctrl + Alt + M: Mute Active Game
- Ctrl + Alt + Shift + Up / Down: Discord Volume +/-5%
- Ctrl + Alt + Shift + M: Mute Discord
- Ctrl + Alt + F9: Mute Microphone
- Ctrl + Alt + F10: Cycle Playback Device
- Ctrl + Alt + D: Duck Background Apps
- Ctrl + Alt + O: Show / Hide Earshot

Configuration & Diagnostics
---------------------------
- Settings file: %AppData%\Earshot\config.ini
- Crash log (if any): %AppData%\Earshot\crash.log
