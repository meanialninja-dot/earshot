#pragma once

#include "types.hpp"

#include <mutex>
#include <string>
#include <vector>

struct IMMDeviceEnumerator;

namespace gt {

// Recursive Windows CRITICAL_SECTION prevents deadlocks or std::terminate if a nested
// Win32/COM message loop re-enters AudioEngine on the same thread.
class EngineMutex {
public:
    EngineMutex() { InitializeCriticalSection(&cs_); }
    ~EngineMutex() { DeleteCriticalSection(&cs_); }
    EngineMutex(const EngineMutex&) = delete;
    EngineMutex& operator=(const EngineMutex&) = delete;
    void lock() { EnterCriticalSection(&cs_); }
    void unlock() { LeaveCriticalSection(&cs_); }

private:
    CRITICAL_SECTION cs_{};
};

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool Initialize();

    std::vector<DeviceInfo> GetDevices(DeviceFlow flow);
    bool GetDefaultDevice(DeviceFlow flow, DeviceInfo& outDevice);
    bool SetDefaultDevice(const std::wstring& deviceId);
    bool SetDefaultDeviceForFlow(const std::wstring& deviceId, DeviceFlow expectedFlow);

    bool SetDeviceVolume(const std::wstring& deviceId, float volume01);
    bool SetDeviceMute(const std::wstring& deviceId, bool muted);

    std::vector<SessionInfo> GetActiveSessions();
    bool SetSessionVolume(DWORD pid, float volume01);
    bool SetSessionMute(DWORD pid, bool muted);
    bool SetSessionVolumeById(const std::wstring& sessionId, float volume01);
    bool SetSessionMuteById(const std::wstring& sessionId, bool muted);
    bool SetSessionVolumesByIds(const std::vector<std::wstring>& sessionIds, float volume01);
    bool SetSessionMutesByIds(const std::vector<std::wstring>& sessionIds, bool muted);
    bool SetDeviceSessionVolumesByIds(const std::wstring& deviceId, const std::vector<std::wstring>& sessionIds, float volume01);
    bool SetDeviceSessionMutesByIds(const std::wstring& deviceId, const std::vector<std::wstring>& sessionIds, bool muted);
    bool SetSessionVolumeOnDevice(const std::wstring& deviceId, DWORD pid, float volume01);
    bool SetSessionMuteOnDevice(const std::wstring& deviceId, DWORD pid, bool muted);
    bool SetAppVolumeByName(const std::wstring& appName, float volume01);
    bool SetAppMuteByName(const std::wstring& appName, bool muted);

private:
    bool EnsureInitializedLocked();

    EngineMutex mutex_;
    IMMDeviceEnumerator* enumerator_ = nullptr;
    bool comInitialized_ = false;
    DWORD comInitThreadId_ = 0;
    bool initialized_ = false;
};

}  // namespace gt
