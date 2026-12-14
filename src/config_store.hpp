#pragma once

#include "types.hpp"

#include <string>

namespace gt {

class ConfigStore {
public:
    static std::wstring GetConfigDirectory();
    static std::wstring GetConfigFilePath();

    static AppConfig CreateDefaultConfig();
    static AppConfig Load();
    static bool Save(const AppConfig& config);

    static bool IsStartWithWindowsEnabled();
    static bool SetStartWithWindows(bool enabled);

    static bool AddAppKeybindBundle(AppConfig& config, const std::wstring& appDisplayName);
    static bool RemoveKeybindById(AppConfig& config, const std::wstring& id);
    static bool RememberScannedApp(AppConfig& config, const std::wstring& appDisplayName);

    static std::wstring FormatShortcut(uint8_t mods, UINT vkCode, MouseTrigger mouse);
};

}  // namespace gt
