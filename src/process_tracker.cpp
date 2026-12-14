#include "process_tracker.hpp"

#include <dwmapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace gt {
namespace {

class ScopedHandle {
public:
    explicit ScopedHandle(HANDLE handle = nullptr) noexcept : handle_(handle) {}
    ~ScopedHandle() {
        Reset();
    }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    ScopedHandle(ScopedHandle&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    ScopedHandle& operator=(ScopedHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    bool IsValid() const noexcept {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }

    HANDLE Get() const noexcept {
        return handle_;
    }

    void Reset() noexcept {
        if (IsValid()) {
            CloseHandle(handle_);
        }
        handle_ = nullptr;
    }

private:
    HANDLE handle_ = nullptr;
};

bool IsValidUserPid(DWORD pid) noexcept {
    return pid != 0 && pid != 4 && pid != static_cast<DWORD>(-1);
}

float SanitizePeak(float peak) noexcept {
    if (!std::isfinite(peak) || peak < 0.0f) {
        return 0.0f;
    }
    return peak;
}

std::wstring ToLower(std::wstring_view str) {
    std::wstring out;
    out.reserve(str.size());
    for (wchar_t ch : str) {
        out.push_back(static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch))));
    }
    return out;
}

bool EqualsIgnoreCase(std::wstring_view a, std::wstring_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(static_cast<wint_t>(a[i])) !=
            std::towlower(static_cast<wint_t>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool ContainsIgnoreCase(std::wstring_view haystack, std::wstring_view needle) {
    if (needle.empty() || haystack.size() < needle.size()) {
        return false;
    }
    const std::wstring lowerHaystack = ToLower(haystack);
    const std::wstring lowerNeedle = ToLower(needle);
    return lowerHaystack.find(lowerNeedle) != std::wstring::npos;
}

std::wstring TrimWhitespace(std::wstring_view str) {
    size_t start = 0;
    while (start < str.size() && std::iswspace(static_cast<wint_t>(str[start]))) {
        ++start;
    }
    size_t end = str.size();
    while (end > start && std::iswspace(static_cast<wint_t>(str[end - 1]))) {
        --end;
    }
    return std::wstring(str.substr(start, end - start));
}

std::wstring ExtractFileName(std::wstring_view fullPath) {
    const size_t pos = fullPath.find_last_of(L"\\/");
    if (pos == std::wstring_view::npos) {
        return std::wstring(fullPath);
    }
    return std::wstring(fullPath.substr(pos + 1));
}

std::wstring StripExeExtension(std::wstring_view name) {
    if (name.size() >= 4 &&
        EqualsIgnoreCase(name.substr(name.size() - 4), L".exe")) {
        return std::wstring(name.substr(0, name.size() - 4));
    }
    return std::wstring(name);
}

std::wstring QueryProcessImagePath(DWORD pid) {
    if (!IsValidUserPid(pid)) {
        return {};
    }

    ScopedHandle hProcess(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!hProcess.IsValid()) {
        return {};
    }

    std::wstring buffer(1024, L'\0');
    std::wstring result;

    for (int attempt = 0; attempt < 4; ++attempt) {
        DWORD size = static_cast<DWORD>(buffer.size());
        if (QueryFullProcessImageNameW(hProcess.Get(), 0, buffer.data(), &size) != 0) {
            if (size > 0 && size <= buffer.size()) {
                result.assign(buffer.data(), size);
            }
            break;
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || buffer.size() >= 32768) {
            break;
        }
        buffer.resize(buffer.size() * 2);
    }

    return result;
}

// Fallback for elevated or anti-cheat protected processes (EAC, BattlEye, Vanguard, etc.)
// where OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION) fails with ERROR_ACCESS_DENIED.
std::wstring QueryProcessNameViaToolhelp(DWORD pid) {
    if (!IsValidUserPid(pid)) {
        return {};
    }

    ScopedHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot.IsValid()) {
        return {};
    }

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(PROCESSENTRY32W);
    if (!Process32FirstW(snapshot.Get(), &entry)) {
        return {};
    }

    do {
        if (entry.th32ProcessID == pid) {
            return ExtractFileName(entry.szExeFile);
        }
    } while (Process32NextW(snapshot.Get(), &entry));

    return {};
}

std::wstring ResolveProcessName(DWORD pid) {
    if (!IsValidUserPid(pid)) {
        return {};
    }

    const std::wstring imagePath = QueryProcessImagePath(pid);
    if (!imagePath.empty()) {
        return ExtractFileName(imagePath);
    }

    return QueryProcessNameViaToolhelp(pid);
}

std::wstring GetWindowTitleText(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) {
        return {};
    }
    const int length = GetWindowTextLengthW(hwnd);
    if (length <= 0) {
        return {};
    }

    std::wstring title(static_cast<size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(hwnd, title.data(), length + 1);
    if (copied <= 0) {
        return {};
    }
    const size_t clamped = std::min(static_cast<size_t>(copied), static_cast<size_t>(length));
    title.resize(clamped);
    return title;
}

struct UwpEnumContext {
    DWORD hostPid = 0;
    DWORD childPid = 0;
};

BOOL CALLBACK EnumUwpChildProc(HWND childHwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<UwpEnumContext*>(lParam);
    if (!ctx) {
        return FALSE;
    }
    if (!childHwnd || !IsWindow(childHwnd)) {
        return TRUE;
    }

    DWORD childPid = 0;
    const DWORD tid = GetWindowThreadProcessId(childHwnd, &childPid);
    if (tid != 0 && IsValidUserPid(childPid) && childPid != ctx->hostPid) {
        ctx->childPid = childPid;
        return FALSE;
    }
    return TRUE;
}

DWORD ResolveUwpChildPid(HWND hostHwnd, DWORD hostPid) {
    if (!hostHwnd || !IsWindow(hostHwnd) || !IsValidUserPid(hostPid)) {
        return hostPid;
    }

    UwpEnumContext ctx{};
    ctx.hostPid = hostPid;
    EnumChildWindows(hostHwnd, EnumUwpChildProc, reinterpret_cast<LPARAM>(&ctx));
    return IsValidUserPid(ctx.childPid) ? ctx.childPid : hostPid;
}

bool IsWindowCoveringMonitor(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || IsIconic(hwnd)) {
        return false;
    }
    if (hwnd == GetDesktopWindow() || hwnd == GetShellWindow()) {
        return false;
    }

    RECT winRect{};
    if (!GetWindowRect(hwnd, &winRect)) {
        return false;
    }

    HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!monitor) {
        return false;
    }

    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(MONITORINFO);
    if (!GetMonitorInfoW(monitor, &monitorInfo)) {
        return false;
    }

    const RECT& monRect = monitorInfo.rcMonitor;
    if (monRect.right <= monRect.left || monRect.bottom <= monRect.top) {
        return false;
    }

    return winRect.left <= monRect.left &&
           winRect.top <= monRect.top &&
           winRect.right >= monRect.right &&
           winRect.bottom >= monRect.bottom;
}

bool KeyBindMatchesApp(const KeyBind& kb, const DiscoveredApp& app) {
    if (kb.target != HotkeyTarget::SpecificApp) {
        return false;
    }

    const std::wstring target = TrimWhitespace(kb.targetApp);
    if (target.empty()) {
        return false;
    }

    const std::wstring targetStem = StripExeExtension(target);
    const std::wstring procStem = StripExeExtension(app.processName);

    if (!app.processName.empty() && EqualsIgnoreCase(target, app.processName)) {
        return true;
    }
    if (!app.displayName.empty() && EqualsIgnoreCase(target, app.displayName)) {
        return true;
    }
    if (!targetStem.empty() && !procStem.empty() && EqualsIgnoreCase(targetStem, procStem)) {
        return true;
    }
    if (!targetStem.empty() && !app.displayName.empty() &&
        EqualsIgnoreCase(targetStem, app.displayName)) {
        return true;
    }

    return false;
}

bool IsKnownAudioCandidateStem(const std::wstring& lowerStem) {
    static const std::unordered_set<std::wstring> kKnown = {
        L"spotify", L"discord", L"discordptb", L"discordcanary",
        L"chrome", L"brave", L"firefox", L"msedge", L"opera", L"operagx", L"vivaldi", L"zen", L"floorp",
        L"obs64", L"obs32", L"streamlabs obs",
        L"vlc", L"foobar2000", L"musicbee", L"itunes", L"applemusic", L"tidal", L"amazon music",
        L"youtubemusic", L"winamp", L"aimp", L"mpv", L"potplayermini64", L"wmplayer",
        L"teamspeak", L"ts3client_win64", L"ts5client", L"mumble", L"teams", L"ms-teams",
        L"zoom", L"slack", L"telegram", L"whatsapp",
        L"steam", L"steamwebhelper", L"epicgameslauncher", L"battle.net", L"riotclientservices",
        L"aces", L"warthunder", L"cs2", L"valorant-win64-shipping", L"dota2", L"eldenring",
        L"helldivers2", L"escapefromtarkov", L"r5apex", L"cod", L"overwatch", L"destiny2",
        L"minecraft", L"javaw", L"robloxplayerbeta", L"fortniteclient-win64-shipping"
    };
    return kKnown.find(lowerStem) != kKnown.end();
}

bool IsIgnoredWindowUtilityStem(const std::wstring& lowerStem) {
    static const std::unordered_set<std::wstring> kSkip = {
        L"explorer", L"notepad", L"notepad++", L"taskmgr", L"regedit", L"mmc",
        L"cmd", L"powershell", L"pwsh", L"windowsterminal", L"conhost",
        L"applicationframehost", L"systemsettings", L"control", L"msiexec",
        L"snippingtool", L"screenclippinghost", L"calculatorapp", L"mspaint",
        L"code", L"devenv", L"cursor", L"windsurf", L"fileexplorer"
    };
    return kSkip.find(lowerStem) != kSkip.end();
}

bool IsGameOrMediaInstallPath(const std::wstring& lowerPath) {
    static const wchar_t* kMarkers[] = {
        L"\\steamapps\\common\\",
        L"\\epic games\\",
        L"\\riot games\\",
        L"\\xboxgames\\",
        L"\\gog galaxy\\games\\",
        L"\\ubisoft\\",
        L"\\ea games\\",
        L"\\origin games\\",
        L"\\battle.net\\",
        L"\\war thunder\\",
        L"spotifyab.spotifymusic"
    };
    for (const wchar_t* marker : kMarkers) {
        if (lowerPath.find(marker) != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

std::wstring FriendlyDisplayNameForStem(const std::wstring& stem) {
    const std::wstring lower = ToLower(stem);
    if (lower == L"spotify") return L"Spotify";
    if (lower == L"discord") return L"Discord";
    if (lower == L"chrome") return L"Chrome";
    if (lower == L"brave") return L"Brave";
    if (lower == L"firefox") return L"Firefox";
    if (lower == L"msedge") return L"Edge";
    if (lower == L"obs64" || lower == L"obs32") return L"OBS Studio";
    if (lower == L"vlc") return L"VLC";
    if (lower == L"aces") return L"War Thunder";
    if (lower == L"steam") return L"Steam";
    return stem;
}

struct WindowScanContext {
    std::unordered_map<std::wstring, RunningAppInfo>* byStem;
};

BOOL CALLBACK EnumCandidateWindowsProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<WindowScanContext*>(lParam);
    if (!ctx || !ctx->byStem || !hwnd || !IsWindow(hwnd)) {
        return TRUE;
    }
    if (!IsWindowVisible(hwnd)) {
        return TRUE;
    }

    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((exStyle & WS_EX_TOOLWINDOW) != 0) {
        return TRUE;
    }
    if (GetWindow(hwnd, GW_OWNER) != nullptr) {
        return TRUE;
    }

    // Skip cloaked UWP / background virtual-desktop windows
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return TRUE;
    }

    if (GetWindowTextLengthW(hwnd) <= 0) {
        return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!IsValidUserPid(pid) || pid == GetCurrentProcessId()) {
        return TRUE;
    }

    std::wstring procName = ResolveProcessName(pid);
    if (EqualsIgnoreCase(procName, L"ApplicationFrameHost.exe")) {
        const DWORD childPid = ResolveUwpChildPid(hwnd, pid);
        if (childPid != pid && IsValidUserPid(childPid)) {
            pid = childPid;
            procName = ResolveProcessName(pid);
        }
    }

    if (procName.empty()) {
        return TRUE;
    }

    const std::wstring stem = StripExeExtension(procName);
    const std::wstring lowerStem = ToLower(stem);
    if (lowerStem.empty() ||
        ProcessTracker::IsIgnoredSystemProcess(procName) ||
        IsIgnoredWindowUtilityStem(lowerStem)) {
        return TRUE;
    }

    if (ctx->byStem->find(lowerStem) == ctx->byStem->end()) {
        RunningAppInfo info{};
        info.processName = procName;
        info.displayName = FriendlyDisplayNameForStem(stem);
        info.samplePid = pid;
        ctx->byStem->emplace(lowerStem, std::move(info));
    }

    return TRUE;
}

}  // namespace

bool ProcessTracker::IsIgnoredSystemProcess(const std::wstring& name) {
    const std::wstring trimmed = TrimWhitespace(name);
    if (trimmed.empty()) {
        return true;
    }
    const std::wstring lowerStem = ToLower(StripExeExtension(trimmed));
    if (lowerStem.empty()) {
        return true;
    }

    static const std::unordered_set<std::wstring> kIgnored = {
        L"audiodg",
        L"audiosrv",
        L"earshot",
        L"svchost",
        L"steelseriessonar",
        L"steelseriesgg",
        L"steelseriesggclient",
        L"steelseriesengine",
        L"steelseriesengine3",
        L"sonar",
        L"system",
        L"idle",
        L"registry",
        L"memory compression",
        L"csrss",
        L"smss",
        L"lsass",
        L"wininit",
        L"winlogon",
        L"dwm",
        L"fontdrvhost",
        L"sihost",
        L"ctfmon",
        L"taskhostw",
        L"runtimebroker",
        L"searchhost",
        L"searchapp",
        L"shellexperiencehost",
        L"startmenuexperiencehost",
        L"textinputhost",
        L"lockapp",
        L"widgets",
        L"widgetservice",
        L"gamebar",
        L"gamebarftserver",
        L"dllhost",
        L"backgroundtaskhost",
        L"werfault",
        L"wudfhost",
        L"nvcontainer",
        L"rtkauduservice64",
        L"rthdvcpl",
        L"nahimicservice"
    };

    if (kIgnored.find(lowerStem) != kIgnored.end()) {
        return true;
    }
    // Filter any SteelSeries Sonar virtual routing helper processes
    if (lowerStem.rfind(L"steelseriessonar", 0) == 0) {
        return true;
    }
    return false;
}

ForegroundApp ProcessTracker::GetForegroundApp() {
    ForegroundApp app{};

    HWND hwnd = GetForegroundWindow();
    if (!hwnd || !IsWindow(hwnd)) {
        return app;
    }

    app.hwnd = hwnd;
    app.windowTitle = GetWindowTitleText(hwnd);
    app.isFullscreen = IsWindowCoveringMonitor(hwnd);

    DWORD pid = 0;
    const DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
    if (tid == 0 || !IsValidUserPid(pid)) {
        return app;
    }

    std::wstring processName = ResolveProcessName(pid);

    if (EqualsIgnoreCase(processName, L"ApplicationFrameHost.exe")) {
        const DWORD realPid = ResolveUwpChildPid(hwnd, pid);
        if (realPid != pid && IsValidUserPid(realPid)) {
            pid = realPid;
            processName = ResolveProcessName(pid);
        }
    }

    app.pid = pid;
    app.processName = processName;
    app.displayName = StripExeExtension(processName);
    if (app.displayName.empty() && !app.windowTitle.empty()) {
        app.displayName = app.windowTitle;
    }

    return app;
}

std::vector<SessionInfo> ProcessTracker::MatchSessionsForApp(
    const ForegroundApp& app,
    const std::vector<SessionInfo>& sessions) {
    std::vector<SessionInfo> matches;
    std::unordered_set<std::wstring> seenIds;

    auto addMatch = [&](const SessionInfo& session) {
        if (!session.sessionId.empty()) {
            if (!seenIds.insert(session.sessionId).second) {
                return;
            }
        }
        matches.push_back(session);
    };

    const std::wstring appStem = !app.processName.empty() ? StripExeExtension(app.processName) : std::wstring{};

    // Match BOTH the foreground PID AND all sibling processes sharing the same executable name
    // (critical for multi-process apps like Brave, Chrome, Discord, Steam, Spotify, and game launchers).
    for (const auto& session : sessions) {
        if (session.isSystemSounds || IsIgnoredSystemProcess(session.processName)) {
            continue;
        }
        bool isMatch = false;
        if (IsValidUserPid(app.pid) && session.processId == app.pid) {
            isMatch = true;
        } else if (!app.processName.empty() && !session.processName.empty()) {
            if (EqualsIgnoreCase(session.processName, app.processName) ||
                (!appStem.empty() && EqualsIgnoreCase(StripExeExtension(session.processName), appStem))) {
                isMatch = true;
            }
        }
        if (isMatch) {
            addMatch(session);
        }
    }

    if (!matches.empty()) {
        return matches;
    }

    // Fallback when OpenProcess and Toolhelp could not resolve an executable name
    if (app.processName.empty() && !app.displayName.empty()) {
        const std::wstring trimmedDisplay = TrimWhitespace(app.displayName);
        if (!trimmedDisplay.empty()) {
            for (const auto& session : sessions) {
                if (session.isSystemSounds || IsIgnoredSystemProcess(session.processName)) {
                    continue;
                }
                const std::wstring procStem = StripExeExtension(session.processName);
                if ((!session.displayName.empty() &&
                     EqualsIgnoreCase(session.displayName, trimmedDisplay)) ||
                    (!procStem.empty() && EqualsIgnoreCase(procStem, trimmedDisplay))) {
                    addMatch(session);
                }
            }
        }
    }

    return matches;
}

std::vector<SessionInfo> ProcessTracker::MatchSessionsByName(
    const std::wstring& appName,
    const std::vector<SessionInfo>& sessions) {
    std::vector<SessionInfo> exactMatches;
    std::vector<SessionInfo> partialMatches;

    const std::wstring query = TrimWhitespace(appName);
    if (query.empty()) {
        return exactMatches;
    }

    const std::wstring queryStem = StripExeExtension(query);
    const bool allowPartial = (queryStem.size() >= 3);

    for (const auto& session : sessions) {
        if (session.isSystemSounds || IsIgnoredSystemProcess(session.processName)) {
            continue;
        }

        const std::wstring procStem = StripExeExtension(session.processName);
        const bool isExact =
            EqualsIgnoreCase(session.processName, query) ||
            EqualsIgnoreCase(session.displayName, query) ||
            (!queryStem.empty() &&
             (EqualsIgnoreCase(procStem, queryStem) ||
              EqualsIgnoreCase(session.displayName, queryStem)));

        if (isExact) {
            exactMatches.push_back(session);
            continue;
        }

        if (allowPartial) {
            const bool isPartial =
                ContainsIgnoreCase(session.processName, query) ||
                ContainsIgnoreCase(session.displayName, query) ||
                (!queryStem.empty() &&
                 (ContainsIgnoreCase(procStem, queryStem) ||
                  ContainsIgnoreCase(session.displayName, queryStem)));

            if (isPartial) {
                partialMatches.push_back(session);
            }
        }
    }

    return !exactMatches.empty() ? exactMatches : partialMatches;
}

std::vector<RunningAppInfo> ProcessTracker::ScanRunningAudioCandidateApps(
    const AppConfig& config) {
    std::unordered_map<std::wstring, RunningAppInfo> byStem;

    // Build lookup set of configured SpecificApp targets and remembered scannedApps so they
    // are always detected as RunningNoAudio when open even if paused/minimized to tray.
    std::unordered_set<std::wstring> watchedStems;
    for (const auto& kb : config.keybinds) {
        if (kb.target == HotkeyTarget::SpecificApp && !kb.targetApp.empty()) {
            const std::wstring stem = ToLower(StripExeExtension(TrimWhitespace(kb.targetApp)));
            if (!stem.empty()) {
                watchedStems.insert(stem);
            }
        }
    }
    for (const auto& app : config.scannedApps) {
        const std::wstring stem = ToLower(StripExeExtension(TrimWhitespace(app)));
        if (!stem.empty()) {
            watchedStems.insert(stem);
        }
    }

    // Pass 1: Toolhelp32 process snapshot catches minimized/tray media apps (Spotify, Discord, OBS,
    // browsers, game launchers, Store apps, and running games) even before WASAPI session creation.
    ScopedHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (snapshot.IsValid()) {
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(PROCESSENTRY32W);
        if (Process32FirstW(snapshot.Get(), &entry)) {
            const DWORD selfPid = GetCurrentProcessId();
            do {
                const DWORD pid = entry.th32ProcessID;
                if (!IsValidUserPid(pid) || pid == selfPid) {
                    continue;
                }
                const std::wstring exeName = ExtractFileName(entry.szExeFile);
                const std::wstring stem = StripExeExtension(exeName);
                const std::wstring lowerStem = ToLower(stem);
                if (lowerStem.empty() || IsIgnoredSystemProcess(exeName)) {
                    continue;
                }
                if (byStem.find(lowerStem) != byStem.end()) {
                    continue;
                }

                bool include = IsKnownAudioCandidateStem(lowerStem) ||
                               (watchedStems.find(lowerStem) != watchedStems.end());

                if (!include) {
                    const std::wstring fullPath = QueryProcessImagePath(pid);
                    if (!fullPath.empty() && IsGameOrMediaInstallPath(ToLower(fullPath))) {
                        include = true;
                    }
                }

                if (include) {
                    RunningAppInfo info{};
                    info.processName = exeName;
                    info.displayName = FriendlyDisplayNameForStem(stem);
                    info.samplePid = pid;
                    byStem.emplace(lowerStem, std::move(info));
                }
            } while (Process32NextW(snapshot.Get(), &entry));
        }
    }

    // Pass 2: Visible non-cloaked top-level desktop & UWP/Store windows (catches newly launched games & apps)
    WindowScanContext winCtx{&byStem};
    EnumWindows(&EnumCandidateWindowsProc, reinterpret_cast<LPARAM>(&winCtx));

    std::vector<RunningAppInfo> result;
    result.reserve(byStem.size());
    for (auto& [stemKey, info] : byStem) {
        (void)stemKey;
        result.push_back(std::move(info));
    }
    return result;
}

std::vector<DiscoveredApp> ProcessTracker::BuildDiscoveredAppList(
    const std::vector<SessionInfo>& sessions,
    const AppConfig& config) {
    return BuildDiscoveredAppList(sessions, {}, config);
}

std::vector<DiscoveredApp> ProcessTracker::BuildDiscoveredAppList(
    const std::vector<SessionInfo>& sessions,
    const std::vector<RunningAppInfo>& runningCandidates,
    const AppConfig& config) {
    struct Entry {
        DiscoveredApp app;
        float bestRepPeak = -1.0f;
        bool bestRepActive = false;
    };

    std::vector<Entry> entries;
    std::unordered_map<std::wstring, size_t> stemToIndex;

    // 1. Group live WASAPI audio sessions by normalized process stem (collapses Sonar duplicates)
    for (const auto& session : sessions) {
        if (session.isSystemSounds) {
            continue;
        }

        const std::wstring procName = TrimWhitespace(session.processName);
        if (procName.empty() || IsIgnoredSystemProcess(procName)) {
            continue;
        }

        const std::wstring stem = StripExeExtension(procName);
        const std::wstring key = ToLower(!stem.empty() ? stem : procName);
        const float peak = SanitizePeak(session.peak);
        const bool playing = session.isAudioActive || (peak > 0.001f);
        const std::wstring trimmedDisplay = TrimWhitespace(session.displayName);

        auto it = stemToIndex.find(key);
        if (it == stemToIndex.end()) {
            Entry entry{};
            entry.bestRepPeak = peak;
            entry.bestRepActive = playing;

            entry.app.processName = procName;
            entry.app.displayName = !trimmedDisplay.empty()
                                        ? FriendlyDisplayNameForStem(trimmedDisplay)
                                        : FriendlyDisplayNameForStem(stem);
            if (entry.app.displayName.empty()) {
                entry.app.displayName = procName;
            }
            entry.app.deviceName = session.deviceName;
            entry.app.samplePid = IsValidUserPid(session.processId) ? session.processId : 0;
            entry.app.volume = session.volume;
            entry.app.isMuted = session.isMuted;
            entry.app.peak = peak;
            entry.app.isCurrentlyPlaying = playing;
            entry.app.state = playing ? AppDiscoveryState::Playing : AppDiscoveryState::AudioIdle;

            stemToIndex.emplace(key, entries.size());
            entries.push_back(std::move(entry));
        } else {
            Entry& entry = entries[it->second];
            if (playing) {
                entry.app.isCurrentlyPlaying = true;
                entry.app.state = AppDiscoveryState::Playing;
            }
            if (peak > entry.app.peak) {
                entry.app.peak = peak;
            }

            // Multi-session app is only considered muted if all its sessions are muted.
            entry.app.isMuted = entry.app.isMuted && session.isMuted;

            const bool isBetterRepresentative =
                (playing && !entry.bestRepActive) ||
                (playing == entry.bestRepActive && peak > entry.bestRepPeak);

            if (isBetterRepresentative) {
                entry.bestRepActive = playing;
                entry.bestRepPeak = peak;
                entry.app.volume = session.volume;
                if (!session.deviceName.empty()) {
                    entry.app.deviceName = session.deviceName;
                }
                if (IsValidUserPid(session.processId)) {
                    entry.app.samplePid = session.processId;
                }
            } else {
                if (entry.app.deviceName.empty() && !session.deviceName.empty()) {
                    entry.app.deviceName = session.deviceName;
                }
                if (entry.app.samplePid == 0 && IsValidUserPid(session.processId)) {
                    entry.app.samplePid = session.processId;
                }
            }
        }
    }

    // 2. Merge running pre-audio candidate apps (e.g., Spotify open but paused/not yet playing)
    for (const auto& candidate : runningCandidates) {
        const std::wstring procName = TrimWhitespace(candidate.processName);
        if (procName.empty() || IsIgnoredSystemProcess(procName)) {
            continue;
        }
        const std::wstring stem = StripExeExtension(procName);
        const std::wstring key = ToLower(!stem.empty() ? stem : procName);
        if (stemToIndex.find(key) != stemToIndex.end()) {
            continue;
        }

        Entry entry{};
        entry.app.processName = procName;
        entry.app.displayName = !candidate.displayName.empty()
                                    ? candidate.displayName
                                    : FriendlyDisplayNameForStem(stem);
        entry.app.deviceName = L"Running (awaiting audio)";
        entry.app.samplePid = candidate.samplePid;
        entry.app.volume = 1.0f;
        entry.app.isMuted = false;
        entry.app.peak = 0.0f;
        entry.app.isCurrentlyPlaying = false;
        entry.app.state = AppDiscoveryState::RunningNoAudio;

        stemToIndex.emplace(key, entries.size());
        entries.push_back(std::move(entry));
    }

    // 3. Merge previously remembered scannedApps (offline apps)
    for (const auto& rawScanned : config.scannedApps) {
        const std::wstring trimmed = TrimWhitespace(rawScanned);
        if (trimmed.empty() || IsIgnoredSystemProcess(trimmed)) {
            continue;
        }

        const std::wstring scannedStem = StripExeExtension(trimmed);
        const std::wstring key = ToLower(!scannedStem.empty() ? scannedStem : trimmed);
        if (stemToIndex.find(key) != stemToIndex.end()) {
            continue;
        }

        Entry entry{};
        entry.app.processName = trimmed;
        entry.app.displayName = !scannedStem.empty() ? FriendlyDisplayNameForStem(scannedStem) : trimmed;
        entry.app.samplePid = 0;
        entry.app.volume = 1.0f;
        entry.app.isMuted = false;
        entry.app.peak = 0.0f;
        entry.app.isCurrentlyPlaying = false;
        entry.app.state = AppDiscoveryState::Offline;

        stemToIndex.emplace(key, entries.size());
        entries.push_back(std::move(entry));
    }

    // 4. Mark hasKeybinds for SpecificApp keybinds matching displayName or processName.
    for (auto& entry : entries) {
        for (const auto& kb : config.keybinds) {
            if (KeyBindMatchesApp(kb, entry.app)) {
                entry.app.hasKeybinds = true;
                break;
            }
        }
    }

    // 5. Sort: Playing (highest peak first) -> AudioIdle -> RunningNoAudio -> Offline,
    //    alphabetically within each tier.
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        const int tierA = static_cast<int>(a.app.state);
        const int tierB = static_cast<int>(b.app.state);
        if (tierA != tierB) {
            return tierA < tierB;
        }

        if (a.app.state == AppDiscoveryState::Playing && a.app.peak != b.app.peak) {
            return a.app.peak > b.app.peak;
        }

        const std::wstring nameA = ToLower(a.app.displayName);
        const std::wstring nameB = ToLower(b.app.displayName);
        if (nameA != nameB) {
            return nameA < nameB;
        }

        return ToLower(a.app.processName) < ToLower(b.app.processName);
    });

    std::vector<DiscoveredApp> result;
    result.reserve(entries.size());
    for (auto& entry : entries) {
        result.push_back(std::move(entry.app));
    }
    return result;
}

}  // namespace gt
