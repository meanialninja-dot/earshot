# Community Launch Posts & 15-Second Demo Shot List

## 15-Second Demo Clip Shot List (Record with OBS or Win+G)
1. **0:00 - 0:04:** Start in Full View showing multiple apps grouped cleanly under your playback channels with live green peak meters bouncing.
2. **0:04 - 0:08:** Click **Compact Mode** -> show the window snap cleanly down to the slim pop-out mixer -> click **Pin** -> drag two app sliders smoothly.
3. **0:08 - 0:12:** Click **Full View** to pop back -> press a global hotkey (`Ctrl+Alt+Up/Down`) to show the translucent OSD volume pop-up on screen.
4. **0:12 - 0:15:** Show the system tray right-click menu with **Compact Mixer Mode** and quick playback device switching.

*(Export as MP4 or GIF under 15 seconds so Reddit auto-plays it cleanly in feeds.)*

---

## Reddit Post 1: r/Windows11 or r/pcgaming
**Title:** I built a lightweight native C++ volume mixer for Windows 11 with a pinnable Compact Pop-Out Mode and in-game hotkeys (Free / Open Source)

**Body:**
I got tired of Alt-Tabbing out of games to adjust Discord, browser audio, or individual game volumes, so I built **Earshot**, a tiny native Win32/WASAPI volume mixer in C++20 (no Electron, no .NET, zero telemetry).

**Main things it does:**
- Groups apps cleanly per output channel (works great with multi-channel setups too) with per-channel master sliders, mute, and 1-click Set Default.
- **Compact Mode:** One click collapses the app into a slim, resizable pop-out volume mixer with a **Pin (Always on Top)** button so you can tweak sliders on a second monitor or over a window, then hit **Full View** to expand it back.
- **Global hotkeys + customizable OSD:** Control your active game, Discord, mic mute, playback device, or background app ducking from any game, with a 6-position translucent overlay.
- **Auto App Scanner:** Detects running audio apps so you can bind per-app volume/mute shortcuts in one click.

It is completely free on GitHub (and Pay What You Want on GitHub Releases if anyone wants to support a future signed Microsoft Store build):
- GitHub (source + releases): https://github.com/meanialninja-dot/earshot
- Support / Tips (optional): https://ko-fi.com/meanialninjadot
- VirusTotal: [Paste your VirusTotal link]

Would love feedback on what features or tweaks would make it more useful for your setup!

---

## Reddit Post 2: r/coolgithubprojects
**Title:** Earshot: Native Win32/WASAPI per-channel volume mixer for Windows 10/11 with Compact Pop-Out Mode and global hotkeys (C++20, MIT)

**Body:**
Sharing **Earshot v1.0**, a standalone native C++20 Windows audio mixer and global hotkey utility with zero external runtime dependencies.

Highlights:
- Per-channel app grouping (strict per-device session isolation) with live WASAPI peak meters
- Toggleable Compact Mixer Mode with Always-on-Top Pin and saved window geometry
- Global low-level hotkey hook + customizable layered OSD window
- Built publicly via GitHub Actions (MSVC x64) with `SHA256SUMS.txt` included

Repo: https://github.com/meanialninja-dot/earshot
