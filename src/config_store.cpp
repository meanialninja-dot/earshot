#include "config_store.hpp"
#include "process_tracker.hpp"

#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <iomanip>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace gt {

namespace {

constexpr wchar_t kRunKeyPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"Earshot";
constexpr int kMaxKeybinds = 1000;
constexpr int kMaxScannedApps = 500;

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty() || wide.size() > static_cast<size_t>(INT_MAX)) {
        return {};
    }
    int sizeNeeded = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (sizeNeeded <= 0) {
        return {};
    }
    std::string utf8(static_cast<size_t>(sizeNeeded), '\0');
    int written = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), sizeNeeded, nullptr, nullptr);
    if (written <= 0) {
        return {};
    }
    utf8.resize(static_cast<size_t>(written));
    return utf8;
}

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty() || utf8.size() > static_cast<size_t>(INT_MAX)) {
        return {};
    }
    int sizeNeeded = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (sizeNeeded <= 0) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(sizeNeeded), L'\0');
    int written = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), sizeNeeded);
    if (written <= 0) {
        return {};
    }
    wide.resize(static_cast<size_t>(written));
    return wide;
}

std::string Trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::wstring TrimWide(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(s[start])) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::iswspace(s[end - 1])) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string ToLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool EqualsIgnoreCaseWide(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) {
        return false;
    }
    return CompareStringOrdinal(
               a.data(),
               static_cast<int>(a.size()),
               b.data(),
               static_cast<int>(b.size()),
               TRUE) == CSTR_EQUAL;
}

std::string SanitizeIniValue(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (char c : value) {
        if (c == '\0') {
            continue;
        }
        if (c == '\r' || c == '\n') {
            out.push_back(' ');
        } else {
            out.push_back(c);
        }
    }
    return out;
}

bool ParseNonNegativeIndex(const std::string& raw, int maxExclusive, int& outIndex) {
    if (raw.empty()) {
        return false;
    }
    for (char c : raw) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    errno = 0;
    char* endPtr = nullptr;
    long val = std::strtol(raw.c_str(), &endPtr, 10);
    if (errno == ERANGE || endPtr != raw.c_str() + raw.size() || val < 0 || val >= maxExclusive) {
        return false;
    }
    outIndex = static_cast<int>(val);
    return true;
}

bool ParseBool(const std::string& raw, bool fallback) {
    std::string lower = ToLowerAscii(Trim(raw));
    if (lower == "1" || lower == "true" || lower == "yes" || lower == "on") {
        return true;
    }
    if (lower == "0" || lower == "false" || lower == "no" || lower == "off") {
        return false;
    }
    return fallback;
}

float ParseFloat(const std::string& raw, float fallback) {
    std::string trimmed = Trim(raw);
    if (trimmed.empty()) {
        return fallback;
    }
    std::istringstream iss(trimmed);
    iss.imbue(std::locale::classic());
    float value = 0.0f;
    iss >> value;
    if (iss.fail() || !std::isfinite(value)) {
        return fallback;
    }
    iss >> std::ws;
    if (!iss.eof()) {
        return fallback;
    }
    return value;
}

UINT ParseUInt(const std::string& raw, UINT fallback) {
    std::string trimmed = Trim(raw);
    if (trimmed.empty() || trimmed[0] == '-') {
        return fallback;
    }
    errno = 0;
    char* endPtr = nullptr;
    unsigned long value = std::strtoul(trimmed.c_str(), &endPtr, 0);
    if (errno == ERANGE || endPtr == trimmed.c_str() || *endPtr != '\0' || value > UINT_MAX) {
        return fallback;
    }
    return static_cast<UINT>(value);
}

std::string CloseBehaviorToString(CloseBehavior behavior) {
    switch (behavior) {
        case CloseBehavior::ExitApplication:
            return "ExitApplication";
        case CloseBehavior::MinimizeToTray:
        default:
            return "MinimizeToTray";
    }
}

int ParseInt(const std::string& raw, int fallback) {
    std::string trimmed = Trim(raw);
    if (trimmed.empty()) {
        return fallback;
    }
    errno = 0;
    char* endPtr = nullptr;
    long value = std::strtol(trimmed.c_str(), &endPtr, 10);
    if (errno == ERANGE || endPtr == trimmed.c_str() || *endPtr != '\0' ||
        value < INT_MIN || value > INT_MAX) {
        return fallback;
    }
    return static_cast<int>(value);
}

CloseBehavior ParseCloseBehavior(const std::string& raw, CloseBehavior fallback) {
    std::string lower = ToLowerAscii(Trim(raw));
    if (lower == "minimizetotray" || lower == "minimize" || lower == "0") {
        return CloseBehavior::MinimizeToTray;
    }
    if (lower == "exitapplication" || lower == "exit" || lower == "1") {
        return CloseBehavior::ExitApplication;
    }
    return fallback;
}

std::string OsdPositionToString(OsdPosition pos) {
    switch (pos) {
        case OsdPosition::TopLeft:
            return "TopLeft";
        case OsdPosition::TopCenter:
            return "TopCenter";
        case OsdPosition::TopRight:
            return "TopRight";
        case OsdPosition::BottomLeft:
            return "BottomLeft";
        case OsdPosition::BottomCenter:
            return "BottomCenter";
        case OsdPosition::BottomRight:
            return "BottomRight";
        default:
            return "TopRight";
    }
}

OsdPosition ParseOsdPosition(const std::string& raw, OsdPosition fallback) {
    std::string lower = ToLowerAscii(Trim(raw));
    if (lower == "topleft" || lower == "0") return OsdPosition::TopLeft;
    if (lower == "topcenter" || lower == "1") return OsdPosition::TopCenter;
    if (lower == "topright" || lower == "2") return OsdPosition::TopRight;
    if (lower == "bottomleft" || lower == "3") return OsdPosition::BottomLeft;
    if (lower == "bottomcenter" || lower == "4") return OsdPosition::BottomCenter;
    if (lower == "bottomright" || lower == "5") return OsdPosition::BottomRight;
    return fallback;
}

std::string OsdMonitorModeToString(OsdMonitorMode mode) {
    switch (mode) {
        case OsdMonitorMode::ActiveWindow:
            return "ActiveWindow";
        case OsdMonitorMode::Primary:
        default:
            return "Primary";
    }
}

OsdMonitorMode ParseOsdMonitorMode(const std::string& raw, OsdMonitorMode fallback) {
    std::string lower = ToLowerAscii(Trim(raw));
    if (lower == "primary" || lower == "0") return OsdMonitorMode::Primary;
    if (lower == "activewindow" || lower == "1") return OsdMonitorMode::ActiveWindow;
    return fallback;
}

std::string MouseTriggerToString(MouseTrigger trigger) {
    switch (trigger) {
        case MouseTrigger::WheelUp:
            return "WheelUp";
        case MouseTrigger::WheelDown:
            return "WheelDown";
        case MouseTrigger::XButton1:
            return "XButton1";
        case MouseTrigger::XButton2:
            return "XButton2";
        case MouseTrigger::MiddleClick:
            return "MiddleClick";
        case MouseTrigger::None:
        default:
            return "None";
    }
}

MouseTrigger ParseMouseTrigger(const std::string& raw, MouseTrigger fallback) {
    std::string lower = ToLowerAscii(Trim(raw));
    if (lower == "none" || lower == "0") return MouseTrigger::None;
    if (lower == "wheelup" || lower == "1") return MouseTrigger::WheelUp;
    if (lower == "wheeldown" || lower == "2") return MouseTrigger::WheelDown;
    if (lower == "xbutton1" || lower == "3") return MouseTrigger::XButton1;
    if (lower == "xbutton2" || lower == "4") return MouseTrigger::XButton2;
    if (lower == "middleclick" || lower == "5") return MouseTrigger::MiddleClick;
    return fallback;
}

std::string HotkeyActionToString(HotkeyAction action) {
    switch (action) {
        case HotkeyAction::VolumeUp:
            return "VolumeUp";
        case HotkeyAction::VolumeDown:
            return "VolumeDown";
        case HotkeyAction::ToggleMute:
            return "ToggleMute";
        case HotkeyAction::ToggleMicMute:
            return "ToggleMicMute";
        case HotkeyAction::CyclePlaybackDevice:
            return "CyclePlaybackDevice";
        case HotkeyAction::ToggleDucking:
            return "ToggleDucking";
        case HotkeyAction::ToggleMainWindow:
            return "ToggleMainWindow";
        case HotkeyAction::CycleMicDevice:
            return "CycleMicDevice";
    }
    return "VolumeUp";
}

HotkeyAction ParseHotkeyAction(const std::string& raw, HotkeyAction fallback) {
    std::string lower = ToLowerAscii(Trim(raw));
    if (lower == "volumeup" || lower == "0") return HotkeyAction::VolumeUp;
    if (lower == "volumedown" || lower == "1") return HotkeyAction::VolumeDown;
    if (lower == "togglemute" || lower == "2") return HotkeyAction::ToggleMute;
    if (lower == "togglemicmute" || lower == "3") return HotkeyAction::ToggleMicMute;
    if (lower == "cycleplaybackdevice" || lower == "4") return HotkeyAction::CyclePlaybackDevice;
    if (lower == "toggleducking" || lower == "5") return HotkeyAction::ToggleDucking;
    if (lower == "togglemainwindow" || lower == "6") return HotkeyAction::ToggleMainWindow;
    if (lower == "cyclemicdevice" || lower == "7") return HotkeyAction::CycleMicDevice;
    return fallback;
}

std::string HotkeyTargetToString(HotkeyTarget target) {
    switch (target) {
        case HotkeyTarget::ActiveGame:
            return "ActiveGame";
        case HotkeyTarget::SpecificApp:
            return "SpecificApp";
        case HotkeyTarget::MasterOutput:
            return "MasterOutput";
        case HotkeyTarget::DefaultMic:
            return "DefaultMic";
        case HotkeyTarget::AllOtherApps:
            return "AllOtherApps";
    }
    return "ActiveGame";
}

HotkeyTarget ParseHotkeyTarget(const std::string& raw, HotkeyTarget fallback) {
    std::string lower = ToLowerAscii(Trim(raw));
    if (lower == "activegame" || lower == "0") return HotkeyTarget::ActiveGame;
    if (lower == "specificapp" || lower == "1") return HotkeyTarget::SpecificApp;
    if (lower == "masteroutput" || lower == "2") return HotkeyTarget::MasterOutput;
    if (lower == "defaultmic" || lower == "3") return HotkeyTarget::DefaultMic;
    if (lower == "allotherapps" || lower == "4") return HotkeyTarget::AllOtherApps;
    return fallback;
}

std::string ModifiersToString(uint8_t mods) {
    if (mods == ModNone) {
        return "None";
    }
    std::string out;
    auto append = [&](const char* token) {
        if (!out.empty()) {
            out += "+";
        }
        out += token;
    };
    if (mods & ModCtrl) append("Ctrl");
    if (mods & ModAlt) append("Alt");
    if (mods & ModShift) append("Shift");
    if (mods & ModWin) append("Win");
    return out;
}

uint8_t ParseModifiers(const std::string& raw, uint8_t fallback) {
    std::string trimmed = Trim(raw);
    if (trimmed.empty()) {
        return fallback;
    }

    // Check numeric format first (e.g. "3" or "0x07"), rejecting negative values
    if (trimmed[0] != '-') {
        errno = 0;
        char* endPtr = nullptr;
        unsigned long num = std::strtoul(trimmed.c_str(), &endPtr, 0);
        if (errno != ERANGE && endPtr != trimmed.c_str() && *endPtr == '\0') {
            return static_cast<uint8_t>(num & (ModAlt | ModCtrl | ModShift | ModWin));
        }
    }

    std::string lower = ToLowerAscii(trimmed);
    if (lower == "none") {
        return ModNone;
    }

    uint8_t flags = ModNone;
    bool matchedAny = false;
    std::string token;
    auto flushToken = [&]() {
        std::string t = Trim(token);
        if (t == "ctrl" || t == "control") {
            flags |= ModCtrl;
            matchedAny = true;
        } else if (t == "alt") {
            flags |= ModAlt;
            matchedAny = true;
        } else if (t == "shift") {
            flags |= ModShift;
            matchedAny = true;
        } else if (t == "win" || t == "windows" || t == "super") {
            flags |= ModWin;
            matchedAny = true;
        }
        token.clear();
    };

    for (char c : lower) {
        if (c == '+' || c == '|' || c == ',') {
            flushToken();
        } else {
            token.push_back(c);
        }
    }
    flushToken();
    return matchedAny ? flags : fallback;
}

std::wstring MakeAppIdSlug(const std::wstring& appDisplayName) {
    std::wstring slug;
    slug.reserve(appDisplayName.size());
    bool lastWasUnderscore = false;
    for (wchar_t ch : appDisplayName) {
        if ((ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9')) {
            slug.push_back(ch);
            lastWasUnderscore = false;
        } else if (ch >= L'A' && ch <= L'Z') {
            slug.push_back(static_cast<wchar_t>(ch - L'A' + L'a'));
            lastWasUnderscore = false;
        } else if (!slug.empty() && !lastWasUnderscore) {
            slug.push_back(L'_');
            lastWasUnderscore = true;
        }
    }
    while (!slug.empty() && slug.back() == L'_') {
        slug.pop_back();
    }
    if (slug.empty()) {
        // Fallback FNV-1a hash for non-ASCII app names so IDs stay unique
        uint32_t hash = 2166136261u;
        for (wchar_t ch : appDisplayName) {
            hash ^= static_cast<uint32_t>(std::towlower(ch));
            hash *= 16777619u;
        }
        wchar_t buf[16]{};
        std::swprintf(buf, std::size(buf), L"%08x", hash);
        slug = buf;
    }
    return slug;
}

std::wstring MakeUniqueKeybindId(const AppConfig& config, const std::wstring& baseId) {
    auto idExists = [&](const std::wstring& candidate) {
        for (const auto& kb : config.keybinds) {
            if (EqualsIgnoreCaseWide(kb.id, candidate)) {
                return true;
            }
        }
        return false;
    };

    if (!idExists(baseId)) {
        return baseId;
    }
    for (int suffix = 2; suffix < 10000; ++suffix) {
        std::wstring candidate = baseId + L"_" + std::to_wstring(suffix);
        if (!idExists(candidate)) {
            return candidate;
        }
    }
    return baseId;
}

bool EnsureDirectoryExists(const std::wstring& dirPath) {
    if (dirPath.empty()) {
        return false;
    }

    DWORD attrs = GetFileAttributesW(dirPath.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        return true;
    }

    // Recursively ensure parent directory exists
    size_t slashPos = dirPath.find_last_of(L"\\/");
    if (slashPos != std::wstring::npos && slashPos > 2) {
        std::wstring parent = dirPath.substr(0, slashPos);
        if (!EnsureDirectoryExists(parent)) {
            return false;
        }
    }

    if (CreateDirectoryW(dirPath.c_str(), nullptr)) {
        return true;
    }
    return GetLastError() == ERROR_ALREADY_EXISTS;
}

bool ReadFileUtf8(const std::wstring& path, std::string& outContent) {
    HANDLE hFile = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }

    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(hFile, &fileSize) || fileSize.QuadPart < 0 || fileSize.QuadPart > 16 * 1024 * 1024) {
        CloseHandle(hFile);
        return false;
    }

    std::string buffer(static_cast<size_t>(fileSize.QuadPart), '\0');
    size_t totalRead = 0;
    while (totalRead < buffer.size()) {
        DWORD bytesRead = 0;
        DWORD toRead = static_cast<DWORD>(std::min<size_t>(buffer.size() - totalRead, 65536));
        if (!ReadFile(hFile, buffer.data() + totalRead, toRead, &bytesRead, nullptr)) {
            CloseHandle(hFile);
            return false;
        }
        if (bytesRead == 0) {
            break;
        }
        totalRead += bytesRead;
    }
    CloseHandle(hFile);
    buffer.resize(totalRead);

    // Handle UTF-16 LE BOM (e.g. if user edited config.ini in Notepad and saved as Unicode)
    if (buffer.size() >= 2 &&
        static_cast<unsigned char>(buffer[0]) == 0xFF &&
        static_cast<unsigned char>(buffer[1]) == 0xFE) {
        size_t wcharCount = (buffer.size() - 2) / 2;
        std::wstring wide(wcharCount, L'\0');
        for (size_t i = 0; i < wcharCount; ++i) {
            unsigned char lo = static_cast<unsigned char>(buffer[2 + i * 2]);
            unsigned char hi = static_cast<unsigned char>(buffer[2 + i * 2 + 1]);
            wide[i] = static_cast<wchar_t>(lo | (static_cast<uint16_t>(hi) << 8));
        }
        buffer = WideToUtf8(wide);
    } else if (buffer.size() >= 3 &&
               static_cast<unsigned char>(buffer[0]) == 0xEF &&
               static_cast<unsigned char>(buffer[1]) == 0xBB &&
               static_cast<unsigned char>(buffer[2]) == 0xBF) {
        // Strip UTF-8 BOM if present
        buffer.erase(0, 3);
    }

    // Strip any embedded NUL bytes so C-string parsers never truncate lines
    buffer.erase(std::remove(buffer.begin(), buffer.end(), '\0'), buffer.end());

    outContent = std::move(buffer);
    return true;
}

std::wstring GetExecutablePath() {
    std::wstring buffer(MAX_PATH, L'\0');
    while (true) {
        DWORD len = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (len == 0) {
            return {};
        }
        if (len < buffer.size() - 1) {
            buffer.resize(len);
            return buffer;
        }
        if (buffer.size() >= 32768) {
            buffer.resize(len);
            return buffer;
        }
        buffer.resize(buffer.size() * 2);
    }
}

std::wstring FormatVirtualKey(UINT vkCode) {
    if (vkCode == 0) {
        return {};
    }

    // Letters A-Z
    if (vkCode >= 'A' && vkCode <= 'Z') {
        return std::wstring(1, static_cast<wchar_t>(vkCode));
    }
    // Digits 0-9
    if (vkCode >= '0' && vkCode <= '9') {
        return std::wstring(1, static_cast<wchar_t>(vkCode));
    }
    // Function keys F1-F24
    if (vkCode >= VK_F1 && vkCode <= VK_F24) {
        return L"F" + std::to_wstring(vkCode - VK_F1 + 1);
    }
    // Numpad digits
    if (vkCode >= VK_NUMPAD0 && vkCode <= VK_NUMPAD9) {
        return L"Num " + std::to_wstring(vkCode - VK_NUMPAD0);
    }

    switch (vkCode) {
        case VK_UP: return L"Up";
        case VK_DOWN: return L"Down";
        case VK_LEFT: return L"Left";
        case VK_RIGHT: return L"Right";
        case VK_SPACE: return L"Space";
        case VK_RETURN: return L"Enter";
        case VK_TAB: return L"Tab";
        case VK_BACK: return L"Backspace";
        case VK_ESCAPE: return L"Esc";
        case VK_DELETE: return L"Delete";
        case VK_INSERT: return L"Insert";
        case VK_HOME: return L"Home";
        case VK_END: return L"End";
        case VK_PRIOR: return L"Page Up";
        case VK_NEXT: return L"Page Down";
        case VK_PAUSE: return L"Pause";
        case VK_SNAPSHOT: return L"Print Screen";
        case VK_SCROLL: return L"Scroll Lock";
        case VK_CAPITAL: return L"Caps Lock";
        case VK_NUMLOCK: return L"Num Lock";
        case VK_ADD: return L"Num +";
        case VK_SUBTRACT: return L"Num -";
        case VK_MULTIPLY: return L"Num *";
        case VK_DIVIDE: return L"Num /";
        case VK_DECIMAL: return L"Num .";
        case VK_OEM_PLUS: return L"+";
        case VK_OEM_MINUS: return L"-";
        case VK_OEM_COMMA: return L",";
        case VK_OEM_PERIOD: return L".";
        case VK_OEM_1: return L";";
        case VK_OEM_2: return L"/";
        case VK_OEM_3: return L"`";
        case VK_OEM_4: return L"[";
        case VK_OEM_5: return L"\\";
        case VK_OEM_6: return L"]";
        case VK_OEM_7: return L"'";
        case VK_VOLUME_UP: return L"Volume Up";
        case VK_VOLUME_DOWN: return L"Volume Down";
        case VK_VOLUME_MUTE: return L"Volume Mute";
        case VK_MEDIA_PLAY_PAUSE: return L"Play/Pause";
        case VK_MEDIA_NEXT_TRACK: return L"Next Track";
        case VK_MEDIA_PREV_TRACK: return L"Prev Track";
        case VK_MEDIA_STOP: return L"Stop";
        default:
            break;
    }

    UINT scanCode = MapVirtualKeyW(vkCode, MAPVK_VK_TO_VSC);
    if (scanCode != 0) {
        LONG lParam = static_cast<LONG>(scanCode << 16);
        wchar_t keyName[64]{};
        if (GetKeyNameTextW(lParam, keyName, static_cast<int>(std::size(keyName))) > 0) {
            return std::wstring(keyName);
        }
    }

    wchar_t fallbackBuf[32]{};
    std::swprintf(fallbackBuf, std::size(fallbackBuf), L"VK_0x%02X", vkCode);
    return std::wstring(fallbackBuf);
}

std::wstring FormatMouseTrigger(MouseTrigger mouse) {
    switch (mouse) {
        case MouseTrigger::WheelUp: return L"Wheel Up";
        case MouseTrigger::WheelDown: return L"Wheel Down";
        case MouseTrigger::XButton1: return L"Mouse 4";
        case MouseTrigger::XButton2: return L"Mouse 5";
        case MouseTrigger::MiddleClick: return L"Middle Click";
        case MouseTrigger::None:
        default:
            return {};
    }
}

}  // namespace

std::wstring ConfigStore::GetConfigDirectory() {
    std::wstring appData;

    DWORD required = GetEnvironmentVariableW(L"APPDATA", nullptr, 0);
    if (required > 1) {
        appData.resize(required - 1);
        DWORD written = GetEnvironmentVariableW(L"APPDATA", appData.data(), required);
        if (written > 0 && written < required) {
            appData.resize(written);
        } else {
            appData.clear();
        }
    }

    if (appData.empty()) {
        wchar_t pathBuf[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, pathBuf))) {
            appData = pathBuf;
        }
    }

    if (appData.empty()) {
        // Last-resort fallback next to executable
        std::wstring exePath = GetExecutablePath();
        size_t pos = exePath.find_last_of(L"\\/");
        appData = (pos != std::wstring::npos) ? exePath.substr(0, pos) : L".";
    }

    while (!appData.empty() && (appData.back() == L'\\' || appData.back() == L'/')) {
        appData.pop_back();
    }

    std::wstring dirPath = appData + L"\\Earshot";
    EnsureDirectoryExists(dirPath);
    return dirPath;
}

std::wstring ConfigStore::GetConfigFilePath() {
    return GetConfigDirectory() + L"\\config.ini";
}

AppConfig ConfigStore::CreateDefaultConfig() {
    AppConfig cfg;
    cfg.closeBehavior = CloseBehavior::MinimizeToTray;
    cfg.startWithWindows = false;
    cfg.playAudioCues = true;
    cfg.osdEnabled = true;
    cfg.showTrayTip = true;
    cfg.duckPercent = 50.0f;
    cfg.osdPosition = OsdPosition::TopRight;
    cfg.osdMonitorMode = OsdMonitorMode::Primary;
    cfg.osdOpacity = 0.95f;
    cfg.osdContrast = 0.50f;
    cfg.osdDurationMs = 1800;
    cfg.osdCompact = false;
    cfg.osdEdgeMarginDip = 24;
    cfg.defaultVolumeStepPercent = 5.0f;

    const uint8_t ctrlAlt = static_cast<uint8_t>(ModCtrl | ModAlt);
    const uint8_t ctrlAltShift = static_cast<uint8_t>(ModCtrl | ModAlt | ModShift);

    cfg.keybinds = {
        KeyBind{
            L"active_game_vol_up",
            L"Active Game Volume +5%",
            ctrlAlt,
            VK_UP,
            MouseTrigger::None,
            HotkeyAction::VolumeUp,
            HotkeyTarget::ActiveGame,
            L"",
            5.0f,
            true
        },
        KeyBind{
            L"active_game_vol_down",
            L"Active Game Volume -5%",
            ctrlAlt,
            VK_DOWN,
            MouseTrigger::None,
            HotkeyAction::VolumeDown,
            HotkeyTarget::ActiveGame,
            L"",
            5.0f,
            true
        },
        KeyBind{
            L"active_game_wheel_up",
            L"Active Game Wheel Up",
            ctrlAlt,
            0,
            MouseTrigger::WheelUp,
            HotkeyAction::VolumeUp,
            HotkeyTarget::ActiveGame,
            L"",
            5.0f,
            true
        },
        KeyBind{
            L"active_game_wheel_down",
            L"Active Game Wheel Down",
            ctrlAlt,
            0,
            MouseTrigger::WheelDown,
            HotkeyAction::VolumeDown,
            HotkeyTarget::ActiveGame,
            L"",
            5.0f,
            true
        },
        KeyBind{
            L"active_game_mute",
            L"Mute Active Game",
            ctrlAlt,
            'M',
            MouseTrigger::None,
            HotkeyAction::ToggleMute,
            HotkeyTarget::ActiveGame,
            L"",
            5.0f,
            true
        },
        KeyBind{
            L"discord_vol_up",
            L"Discord Volume +5%",
            ctrlAltShift,
            VK_UP,
            MouseTrigger::None,
            HotkeyAction::VolumeUp,
            HotkeyTarget::SpecificApp,
            L"Discord",
            5.0f,
            true
        },
        KeyBind{
            L"discord_vol_down",
            L"Discord Volume -5%",
            ctrlAltShift,
            VK_DOWN,
            MouseTrigger::None,
            HotkeyAction::VolumeDown,
            HotkeyTarget::SpecificApp,
            L"Discord",
            5.0f,
            true
        },
        KeyBind{
            L"discord_mute",
            L"Mute Discord",
            ctrlAltShift,
            'M',
            MouseTrigger::None,
            HotkeyAction::ToggleMute,
            HotkeyTarget::SpecificApp,
            L"Discord",
            5.0f,
            true
        },
        KeyBind{
            L"mic_mute",
            L"Mute Microphone",
            ctrlAlt,
            VK_F9,
            MouseTrigger::None,
            HotkeyAction::ToggleMicMute,
            HotkeyTarget::DefaultMic,
            L"",
            5.0f,
            true
        },
        KeyBind{
            L"cycle_audio_device",
            L"Cycle Audio Device",
            ctrlAlt,
            VK_F10,
            MouseTrigger::None,
            HotkeyAction::CyclePlaybackDevice,
            HotkeyTarget::MasterOutput,
            L"",
            5.0f,
            true
        },
        KeyBind{
            L"duck_background_apps",
            L"Duck Background Apps",
            ctrlAlt,
            'D',
            MouseTrigger::None,
            HotkeyAction::ToggleDucking,
            HotkeyTarget::AllOtherApps,
            L"",
            5.0f,
            true
        },
        KeyBind{
            L"toggle_main_window",
            L"Show / Hide Earshot",
            ctrlAlt,
            'O',
            MouseTrigger::None,
            HotkeyAction::ToggleMainWindow,
            HotkeyTarget::MasterOutput,
            L"",
            5.0f,
            true
        }
    };

    return cfg;
}

AppConfig ConfigStore::Load() {
    AppConfig config = CreateDefaultConfig();
    std::wstring path = GetConfigFilePath();

    std::string content;
    if (!ReadFileUtf8(path, content) || content.empty()) {
        config.startWithWindows = IsStartWithWindowsEnabled();
        return config;
    }

    std::istringstream stream(content);
    std::string line;
    std::string currentSection;
    int currentKeybindIndex = -1;
    bool hasKeybindCount = false;
    int declaredKeybindCount = -1;
    std::map<int, KeyBind> parsedKeybinds;
    std::map<int, std::wstring> parsedIndexedScannedApps;
    std::vector<std::wstring> parsedCsvScannedApps;

    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#') {
            continue;
        }

        if (trimmed.size() >= 2 && trimmed.front() == '[' && trimmed.back() == ']') {
            currentSection = Trim(trimmed.substr(1, trimmed.size() - 2));
            currentKeybindIndex = -1;

            std::string lowerSec = ToLowerAscii(currentSection);
            constexpr const char kPrefix[] = "keybind.";
            if (lowerSec.rfind(kPrefix, 0) == 0) {
                std::string idxStr = lowerSec.substr(sizeof(kPrefix) - 1);
                int idx = -1;
                if (ParseNonNegativeIndex(idxStr, kMaxKeybinds, idx)) {
                    currentKeybindIndex = idx;
                    if (parsedKeybinds.find(currentKeybindIndex) == parsedKeybinds.end()) {
                        KeyBind kb;
                        kb.id = L"keybind_" + std::to_wstring(currentKeybindIndex);
                        parsedKeybinds[currentKeybindIndex] = std::move(kb);
                    }
                }
            }
            continue;
        }

        size_t eqPos = trimmed.find('=');
        if (eqPos == std::string::npos) {
            continue;
        }

        std::string key = ToLowerAscii(Trim(trimmed.substr(0, eqPos)));
        if (key.empty()) {
            continue;
        }
        std::string value = Trim(trimmed.substr(eqPos + 1));
        std::string lowerSection = ToLowerAscii(currentSection);

        if (lowerSection == "general") {
            if (key == "closebehavior") {
                config.closeBehavior = ParseCloseBehavior(value, config.closeBehavior);
            } else if (key == "startwithwindows") {
                config.startWithWindows = ParseBool(value, config.startWithWindows);
            } else if (key == "playaudiocues") {
                config.playAudioCues = ParseBool(value, config.playAudioCues);
            } else if (key == "osdenabled") {
                config.osdEnabled = ParseBool(value, config.osdEnabled);
            } else if (key == "showtraytip") {
                config.showTrayTip = ParseBool(value, config.showTrayTip);
            } else if (key == "duckpercent") {
                float duck = ParseFloat(value, config.duckPercent);
                config.duckPercent = std::clamp(duck, 5.0f, 95.0f);
            } else if (key == "defaultvolumesteppercent") {
                float step = ParseFloat(value, config.defaultVolumeStepPercent);
                config.defaultVolumeStepPercent = std::clamp(step, 1.0f, 25.0f);
            } else if (key == "compactmixermode") {
                config.compactMixerMode = ParseBool(value, config.compactMixerMode);
            } else if (key == "compactalwaysontop") {
                config.compactAlwaysOnTop = ParseBool(value, config.compactAlwaysOnTop);
            } else if (key == "keybindcount") {
                int count = -1;
                if (ParseNonNegativeIndex(value, kMaxKeybinds + 1, count)) {
                    hasKeybindCount = true;
                    declaredKeybindCount = count;
                }
            }
        } else if (lowerSection == "osd") {
            if (key == "position") {
                config.osdPosition = ParseOsdPosition(value, config.osdPosition);
            } else if (key == "monitormode") {
                config.osdMonitorMode = ParseOsdMonitorMode(value, config.osdMonitorMode);
            } else if (key == "opacity") {
                float opacity = ParseFloat(value, config.osdOpacity);
                config.osdOpacity = std::clamp(opacity, 0.25f, 1.0f);
            } else if (key == "contrast") {
                float contrast = ParseFloat(value, config.osdContrast);
                config.osdContrast = std::clamp(contrast, 0.0f, 1.0f);
            } else if (key == "durationms") {
                int duration = ParseInt(value, config.osdDurationMs);
                config.osdDurationMs = std::clamp(duration, 600, 4000);
            } else if (key == "compact") {
                config.osdCompact = ParseBool(value, config.osdCompact);
            } else if (key == "edgemargindip") {
                int margin = ParseInt(value, config.osdEdgeMarginDip);
                config.osdEdgeMarginDip = std::clamp(margin, 8, 96);
            }
        } else if (lowerSection == "scannedapps") {
            constexpr const char kAppPrefix[] = "app.";
            if (key.rfind(kAppPrefix, 0) == 0) {
                int appIdx = -1;
                if (ParseNonNegativeIndex(key.substr(sizeof(kAppPrefix) - 1), kMaxScannedApps, appIdx)) {
                    std::wstring appName = TrimWide(Utf8ToWide(value));
                    if (!appName.empty()) {
                        parsedIndexedScannedApps[appIdx] = std::move(appName);
                    }
                }
            } else if (key == "apps" && !value.empty()) {
                std::istringstream csv(value);
                std::string item;
                while (std::getline(csv, item, ',')) {
                    std::wstring appName = TrimWide(Utf8ToWide(Trim(item)));
                    if (!appName.empty()) {
                        parsedCsvScannedApps.push_back(std::move(appName));
                    }
                }
            }
        } else if (currentKeybindIndex >= 0) {
            KeyBind& kb = parsedKeybinds[currentKeybindIndex];
            if (key == "id") {
                kb.id = TrimWide(Utf8ToWide(value));
            } else if (key == "name") {
                kb.name = Utf8ToWide(value);
            } else if (key == "modifiers") {
                kb.modifiers = ParseModifiers(value, kb.modifiers);
            } else if (key == "vkcode") {
                kb.vkCode = ParseUInt(value, kb.vkCode);
            } else if (key == "mouse") {
                kb.mouse = ParseMouseTrigger(value, kb.mouse);
            } else if (key == "action") {
                kb.action = ParseHotkeyAction(value, kb.action);
            } else if (key == "target") {
                kb.target = ParseHotkeyTarget(value, kb.target);
            } else if (key == "targetapp") {
                kb.targetApp = TrimWide(Utf8ToWide(value));
            } else if (key == "steppercent") {
                float step = ParseFloat(value, kb.stepPercent);
                kb.stepPercent = std::clamp(step, 0.5f, 100.0f);
            } else if (key == "enabled") {
                kb.enabled = ParseBool(value, kb.enabled);
            }
        }
    }

    if (!parsedKeybinds.empty()) {
        config.keybinds.clear();
        config.keybinds.reserve(parsedKeybinds.size());
        for (auto& [idx, kb] : parsedKeybinds) {
            if (kb.id.empty()) {
                kb.id = L"keybind_" + std::to_wstring(idx);
            }
            config.keybinds.push_back(std::move(kb));
        }
    } else if (hasKeybindCount && declaredKeybindCount == 0) {
        config.keybinds.clear();
    }

    config.scannedApps.clear();
    for (const auto& [idx, appName] : parsedIndexedScannedApps) {
        (void)idx;
        RememberScannedApp(config, appName);
    }
    for (const auto& appName : parsedCsvScannedApps) {
        RememberScannedApp(config, appName);
    }

    return config;
}

bool ConfigStore::Save(const AppConfig& config) {
    std::wstring finalPath = GetConfigFilePath();
    std::wstring tempPath = finalPath + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";

    const float safeDuckPercent = std::isfinite(config.duckPercent)
                                      ? std::clamp(config.duckPercent, 5.0f, 95.0f)
                                      : 50.0f;
    const float safeDefaultVolumeStep = std::isfinite(config.defaultVolumeStepPercent)
                                            ? std::clamp(config.defaultVolumeStepPercent, 1.0f, 25.0f)
                                            : 5.0f;
    const float safeOsdOpacity = std::isfinite(config.osdOpacity)
                                     ? std::clamp(config.osdOpacity, 0.25f, 1.0f)
                                     : 0.95f;
    const float safeOsdContrast = std::isfinite(config.osdContrast)
                                      ? std::clamp(config.osdContrast, 0.0f, 1.0f)
                                      : 0.50f;
    const int safeOsdDurationMs = std::clamp(config.osdDurationMs, 600, 4000);
    const int safeOsdEdgeMarginDip = std::clamp(config.osdEdgeMarginDip, 8, 96);

    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(1);

    out << "; Earshot v1.0 Configuration (UTF-8)\r\n";
    out << "[General]\r\n";
    out << "CloseBehavior=" << CloseBehaviorToString(config.closeBehavior) << "\r\n";
    out << "StartWithWindows=" << (config.startWithWindows ? "true" : "false") << "\r\n";
    out << "PlayAudioCues=" << (config.playAudioCues ? "true" : "false") << "\r\n";
    out << "OsdEnabled=" << (config.osdEnabled ? "true" : "false") << "\r\n";
    out << "ShowTrayTip=" << (config.showTrayTip ? "true" : "false") << "\r\n";
    out << "DuckPercent=" << safeDuckPercent << "\r\n";
    out << "DefaultVolumeStepPercent=" << safeDefaultVolumeStep << "\r\n";
    out << "CompactMixerMode=" << (config.compactMixerMode ? "true" : "false") << "\r\n";
    out << "CompactAlwaysOnTop=" << (config.compactAlwaysOnTop ? "true" : "false") << "\r\n";
    out << "KeybindCount=" << config.keybinds.size() << "\r\n";

    out << "\r\n[OSD]\r\n";
    out << "Position=" << OsdPositionToString(config.osdPosition) << "\r\n";
    out << "MonitorMode=" << OsdMonitorModeToString(config.osdMonitorMode) << "\r\n";
    out << std::setprecision(2);
    out << "Opacity=" << safeOsdOpacity << "\r\n";
    out << "Contrast=" << safeOsdContrast << "\r\n";
    out << std::setprecision(1);
    out << "DurationMs=" << safeOsdDurationMs << "\r\n";
    out << "Compact=" << (config.osdCompact ? "true" : "false") << "\r\n";
    out << "EdgeMarginDip=" << safeOsdEdgeMarginDip << "\r\n";

    for (size_t i = 0; i < config.keybinds.size(); ++i) {
        const KeyBind& kb = config.keybinds[i];
        const float safeStepPercent = std::isfinite(kb.stepPercent)
                                          ? std::clamp(kb.stepPercent, 0.5f, 100.0f)
                                          : 5.0f;
        out << "\r\n[Keybind." << i << "]\r\n";
        out << "Id=" << SanitizeIniValue(WideToUtf8(kb.id)) << "\r\n";
        out << "Name=" << SanitizeIniValue(WideToUtf8(kb.name)) << "\r\n";
        out << "Modifiers=" << ModifiersToString(kb.modifiers) << "\r\n";
        out << "VkCode=" << kb.vkCode << "\r\n";
        out << "Mouse=" << MouseTriggerToString(kb.mouse) << "\r\n";
        out << "Action=" << HotkeyActionToString(kb.action) << "\r\n";
        out << "Target=" << HotkeyTargetToString(kb.target) << "\r\n";
        out << "TargetApp=" << SanitizeIniValue(WideToUtf8(kb.targetApp)) << "\r\n";
        out << "StepPercent=" << safeStepPercent << "\r\n";
        out << "Enabled=" << (kb.enabled ? "true" : "false") << "\r\n";
    }

    if (!config.scannedApps.empty()) {
        std::vector<std::wstring> dedupedApps;
        dedupedApps.reserve(config.scannedApps.size());
        for (const auto& rawApp : config.scannedApps) {
            std::wstring clean = TrimWide(rawApp);
            if (clean.empty()) {
                continue;
            }
            bool exists = false;
            for (const auto& existing : dedupedApps) {
                if (EqualsIgnoreCaseWide(existing, clean)) {
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                dedupedApps.push_back(std::move(clean));
                if (static_cast<int>(dedupedApps.size()) >= kMaxScannedApps) {
                    break;
                }
            }
        }

        if (!dedupedApps.empty()) {
            out << "\r\n[ScannedApps]\r\n";
            out << "Count=" << dedupedApps.size() << "\r\n";
            for (size_t i = 0; i < dedupedApps.size(); ++i) {
                out << "App." << i << "=" << SanitizeIniValue(WideToUtf8(dedupedApps[i])) << "\r\n";
            }
        }
    }

    std::string payload = out.str();

    HANDLE hFile = CreateFileW(
        tempPath.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }

    size_t totalWritten = 0;
    while (totalWritten < payload.size()) {
        DWORD written = 0;
        DWORD toWrite = static_cast<DWORD>(std::min<size_t>(payload.size() - totalWritten, 65536));
        if (!WriteFile(hFile, payload.data() + totalWritten, toWrite, &written, nullptr) || written == 0) {
            CloseHandle(hFile);
            DeleteFileW(tempPath.c_str());
            return false;
        }
        totalWritten += written;
    }

    FlushFileBuffers(hFile);
    CloseHandle(hFile);

    if (!MoveFileExW(tempPath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tempPath.c_str());
        return false;
    }

    return true;
}

bool ConfigStore::IsStartWithWindowsEnabled() {
    HKEY hKey = nullptr;
    LONG status = RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_QUERY_VALUE, &hKey);
    if (status != ERROR_SUCCESS) {
        return false;
    }

    DWORD type = 0;
    DWORD byteSize = 0;
    status = RegQueryValueExW(hKey, kRunValueName, nullptr, &type, nullptr, &byteSize);
    RegCloseKey(hKey);

    if (status != ERROR_SUCCESS) {
        return false;
    }
    if (type != REG_SZ && type != REG_EXPAND_SZ) {
        return false;
    }
    return byteSize > sizeof(wchar_t);
}

bool ConfigStore::SetStartWithWindows(bool enabled) {
    if (enabled) {
        std::wstring exePath = GetExecutablePath();
        if (exePath.empty()) {
            return false;
        }

        HKEY hKey = nullptr;
        LONG status = RegCreateKeyExW(
            HKEY_CURRENT_USER,
            kRunKeyPath,
            0,
            nullptr,
            REG_OPTION_NON_VOLATILE,
            KEY_SET_VALUE,
            nullptr,
            &hKey,
            nullptr);
        if (status != ERROR_SUCCESS) {
            return false;
        }

        std::wstring command = L"\"" + exePath + L"\" --minimized";
        DWORD byteSize = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
        status = RegSetValueExW(
            hKey,
            kRunValueName,
            0,
            REG_SZ,
            reinterpret_cast<const BYTE*>(command.c_str()),
            byteSize);
        RegCloseKey(hKey);
        return status == ERROR_SUCCESS;
    }

    HKEY hKey = nullptr;
    LONG status = RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_SET_VALUE, &hKey);
    if (status == ERROR_FILE_NOT_FOUND) {
        return true;
    }
    if (status != ERROR_SUCCESS) {
        return false;
    }

    status = RegDeleteValueW(hKey, kRunValueName);
    RegCloseKey(hKey);
    return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;
}

bool ConfigStore::RememberScannedApp(AppConfig& config, const std::wstring& appDisplayName) {
    std::wstring clean = TrimWide(appDisplayName);
    if (clean.empty() || ProcessTracker::IsIgnoredSystemProcess(clean)) {
        return false;
    }
    if (clean.size() >= 4) {
        std::wstring tail = clean.substr(clean.size() - 4);
        if (EqualsIgnoreCaseWide(tail, L".exe")) {
            clean.resize(clean.size() - 4);
            clean = TrimWide(clean);
            if (clean.empty() || ProcessTracker::IsIgnoredSystemProcess(clean)) {
                return false;
            }
        }
    }
    for (const auto& existing : config.scannedApps) {
        if (EqualsIgnoreCaseWide(existing, clean)) {
            return false;
        }
    }
    if (static_cast<int>(config.scannedApps.size()) >= kMaxScannedApps) {
        return false;
    }
    config.scannedApps.push_back(std::move(clean));
    return true;
}

bool ConfigStore::AddAppKeybindBundle(AppConfig& config, const std::wstring& appDisplayName) {
    std::wstring clean = TrimWide(appDisplayName);
    if (clean.empty()) {
        return false;
    }

    RememberScannedApp(config, clean);

    auto hasBinding = [&](HotkeyAction action) {
        for (const auto& kb : config.keybinds) {
            if (kb.target == HotkeyTarget::SpecificApp &&
                kb.action == action &&
                EqualsIgnoreCaseWide(TrimWide(kb.targetApp), clean)) {
                return true;
            }
        }
        return false;
    };

    const std::wstring slug = MakeAppIdSlug(clean);
    const float defaultStep = std::isfinite(config.defaultVolumeStepPercent)
                                  ? std::clamp(config.defaultVolumeStepPercent, 1.0f, 25.0f)
                                  : 5.0f;
    wchar_t stepBuf[16]{};
    const float roundedStep = std::round(defaultStep);
    if (std::fabs(defaultStep - roundedStep) < 0.05f) {
        std::swprintf(stepBuf, std::size(stepBuf), L"%d", static_cast<int>(roundedStep));
    } else {
        std::swprintf(stepBuf, std::size(stepBuf), L"%.1f", defaultStep);
    }
    const std::wstring stepText(stepBuf);
    bool addedAny = false;

    auto addEntry = [&](const std::wstring& suffix, const std::wstring& label, HotkeyAction action) {
        if (hasBinding(action)) {
            return;
        }
        if (static_cast<int>(config.keybinds.size()) >= kMaxKeybinds) {
            return;
        }
        KeyBind kb;
        kb.id = MakeUniqueKeybindId(config, L"app_" + slug + L"_" + suffix);
        kb.name = label;
        kb.modifiers = ModNone;
        kb.vkCode = 0;
        kb.mouse = MouseTrigger::None;
        kb.action = action;
        kb.target = HotkeyTarget::SpecificApp;
        kb.targetApp = clean;
        kb.stepPercent = defaultStep;
        kb.enabled = true;
        config.keybinds.push_back(std::move(kb));
        addedAny = true;
    };

    addEntry(L"vol_up", clean + L" Volume +" + stepText + L"%", HotkeyAction::VolumeUp);
    addEntry(L"vol_down", clean + L" Volume -" + stepText + L"%", HotkeyAction::VolumeDown);
    addEntry(L"mute", L"Mute " + clean, HotkeyAction::ToggleMute);

    return addedAny;
}

bool ConfigStore::RemoveKeybindById(AppConfig& config, const std::wstring& id) {
    std::wstring clean = TrimWide(id);
    if (clean.empty()) {
        return false;
    }
    const size_t before = config.keybinds.size();
    config.keybinds.erase(
        std::remove_if(
            config.keybinds.begin(),
            config.keybinds.end(),
            [&](const KeyBind& kb) { return EqualsIgnoreCaseWide(kb.id, clean); }),
        config.keybinds.end());
    return config.keybinds.size() != before;
}

std::wstring ConfigStore::FormatShortcut(uint8_t mods, UINT vkCode, MouseTrigger mouse) {
    std::vector<std::wstring> parts;
    parts.reserve(5);

    if (mods & ModCtrl) parts.emplace_back(L"Ctrl");
    if (mods & ModAlt) parts.emplace_back(L"Alt");
    if (mods & ModShift) parts.emplace_back(L"Shift");
    if (mods & ModWin) parts.emplace_back(L"Win");

    if (mouse != MouseTrigger::None) {
        std::wstring mouseText = FormatMouseTrigger(mouse);
        if (!mouseText.empty()) {
            parts.push_back(std::move(mouseText));
        }
    } else if (vkCode != 0) {
        std::wstring keyText = FormatVirtualKey(vkCode);
        if (!keyText.empty()) {
            parts.push_back(std::move(keyText));
        }
    }

    if (parts.empty()) {
        return L"Unbound";
    }

    std::wstring result;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            result += L" + ";
        }
        result += parts[i];
    }
    return result;
}

}  // namespace gt
