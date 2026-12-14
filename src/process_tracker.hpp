#pragma once

#include "types.hpp"

#include <string>
#include <vector>

namespace gt {

struct ForegroundApp {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    std::wstring processName;
    std::wstring displayName;
    std::wstring windowTitle;
    bool isFullscreen = false;
};

struct RunningAppInfo {
    std::wstring processName;
    std::wstring displayName;
    DWORD samplePid = 0;
};

class ProcessTracker {
public:
    static bool IsIgnoredSystemProcess(const std::wstring& name);

    static ForegroundApp GetForegroundApp();

    static std::vector<SessionInfo> MatchSessionsForApp(
        const ForegroundApp& app,
        const std::vector<SessionInfo>& sessions);

    static std::vector<SessionInfo> MatchSessionsByName(
        const std::wstring& appName,
        const std::vector<SessionInfo>& sessions);

    static std::vector<RunningAppInfo> ScanRunningAudioCandidateApps(
        const AppConfig& config);

    static std::vector<DiscoveredApp> BuildDiscoveredAppList(
        const std::vector<SessionInfo>& sessions,
        const std::vector<RunningAppInfo>& runningCandidates,
        const AppConfig& config);

    static std::vector<DiscoveredApp> BuildDiscoveredAppList(
        const std::vector<SessionInfo>& sessions,
        const AppConfig& config);
};

}  // namespace gt
