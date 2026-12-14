#include "audio_engine.hpp"
#include "process_tracker.hpp"

#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <endpointvolume.h>
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propsys.h>
#ifdef _MSC_VER
#define CLSID_MMDeviceEnumerator __uuidof(MMDeviceEnumerator)
#define IID_IMMDeviceEnumerator __uuidof(IMMDeviceEnumerator)
#define IID_IMMEndpoint __uuidof(IMMEndpoint)
#define IID_IAudioEndpointVolume __uuidof(IAudioEndpointVolume)
#define IID_IAudioMeterInformation __uuidof(IAudioMeterInformation)
#define IID_IAudioSessionManager2 __uuidof(IAudioSessionManager2)
#define IID_IAudioSessionControl2 __uuidof(IAudioSessionControl2)
#define IID_ISimpleAudioVolume __uuidof(ISimpleAudioVolume)
#endif
#include <psapi.h>
#include <tlhelp32.h>
#include <unordered_set>

#include <algorithm>
#include <cmath>
#include <cwctype>

#ifndef AUDCLNT_E_DEVICE_INVALIDATED
#define AUDCLNT_E_DEVICE_INVALIDATED ((HRESULT)0x88890004L)
#endif

// MinGW-w64 endpointvolume.h forward-declares IAudioMeterInformation without defining it
#ifndef __IAudioMeterInformation_INTERFACE_DEFINED__
#define __IAudioMeterInformation_INTERFACE_DEFINED__
DEFINE_GUID(IID_IAudioMeterInformation,
    0xC02216F6, 0x8C67, 0x4B5B, 0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64);

struct IAudioMeterInformation : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* pfPeak) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMeteringChannelCount(UINT* pnChannelCount) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetChannelsPeakValues(UINT32 u32ChannelCount, float* afPeakValues) = 0;
    virtual HRESULT STDMETHODCALLTYPE QueryHardwareSupport(DWORD* pdwHardwareSupportMask) = 0;
};
#endif

// ============================================================================
// CRITICAL: COM interfaces MUST be declared at global scope (external linkage),
// NEVER inside an anonymous namespace! Under GCC -O2 (-fdevirtualize), internal
// linkage gives the compiler closed-world visibility with zero derived classes,
// causing GCC to delete vtable dispatch and emit an invalid call to 0x100000000.
// ============================================================================
struct DeviceShareMode;

// Exact COM vtable layout for Windows 7/8/10/11 IPolicyConfig (12 methods after IUnknown;
// SetDefaultEndpoint is slot 13 / offset 0x68 on x64).
struct IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, DeviceShareMode*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, DeviceShareMode*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, BOOL, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, BOOL, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR wszDeviceId, ERole eRole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

// Exact COM vtable layout for fallback IPolicyConfigVista (11 methods after IUnknown;
// omits ResetDeviceFormat; SetDefaultEndpoint is slot 12 / offset 0x60 on x64).
struct IPolicyConfigVista : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, DeviceShareMode*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, DeviceShareMode*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR wszDeviceId, ERole eRole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

namespace {

// Undocumented Windows Core Audio Policy Config GUIDs for switching default endpoints
// CLSID_CPolicyConfigClient: {870af99c-171d-4f9e-af0d-e63df40c2bc9}
DEFINE_GUID(CLSID_GT_PolicyConfigClient,
    0x870af99c, 0x171d, 0x4f9e, 0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9);

// IID_IPolicyConfig: {f8679f50-850a-41cf-9c72-430f290290c8}
DEFINE_GUID(IID_GT_IPolicyConfig,
    0xf8679f50, 0x850a, 0x41cf, 0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8);

// CLSID_CPolicyConfigVistaClient: {294935ce-f637-4e7c-a41b-ab255460b862}
DEFINE_GUID(CLSID_GT_PolicyConfigVistaClient,
    0x294935ce, 0xf637, 0x4e7c, 0xa4, 0x1b, 0xab, 0x25, 0x54, 0x60, 0xb8, 0x62);

// IID_IPolicyConfigVista: {568b9108-44bf-40b4-9006-86afe5b5a620}
DEFINE_GUID(IID_GT_IPolicyConfigVista,
    0x568b9108, 0x44bf, 0x40b4, 0x90, 0x06, 0x86, 0xaf, 0xe5, 0xb5, 0xa6, 0x20);

// Non-null GUID_NULL event context avoids null-dereference bugs in some third-party audio drivers
constexpr GUID kNullEventContext = {0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}};

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    explicit ComPtr(T* ptr) : ptr_(ptr) {}
    ~ComPtr() { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) { other.ptr_ = nullptr; }
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            Reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    T* Get() const { return ptr_; }
    T* operator->() const { return ptr_; }
    explicit operator bool() const { return ptr_ != nullptr; }

    T** Put() {
        Reset();
        return &ptr_;
    }

    void** PutVoid() {
        Reset();
        return reinterpret_cast<void**>(&ptr_);
    }

    void Reset(T* ptr = nullptr) {
        if (ptr_ != ptr) {
            T* old = ptr_;
            ptr_ = ptr;
            if (old) {
                old->Release();
            }
        }
    }

private:
    T* ptr_ = nullptr;
};

struct CoTaskMemWStr {
    LPWSTR ptr = nullptr;

    CoTaskMemWStr() = default;
    CoTaskMemWStr(const CoTaskMemWStr&) = delete;
    CoTaskMemWStr& operator=(const CoTaskMemWStr&) = delete;

    ~CoTaskMemWStr() { Reset(); }

    void Reset() {
        if (ptr) {
            CoTaskMemFree(ptr);
            ptr = nullptr;
        }
    }

    LPWSTR* Put() {
        Reset();
        return &ptr;
    }
};

struct PropVariantGuard {
    PROPVARIANT var;
    PropVariantGuard() { PropVariantInit(&var); }
    PropVariantGuard(const PropVariantGuard&) = delete;
    PropVariantGuard& operator=(const PropVariantGuard&) = delete;
    ~PropVariantGuard() { PropVariantClear(&var); }
};

class ScopedComThread {
public:
    ScopedComThread() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(hr)) {
            shouldUninit_ = true;
            ready_ = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            ready_ = true;
        }
    }

    ScopedComThread(const ScopedComThread&) = delete;
    ScopedComThread& operator=(const ScopedComThread&) = delete;

    ~ScopedComThread() {
        if (shouldUninit_) {
            CoUninitialize();
        }
    }

    bool IsReady() const { return ready_; }

private:
    bool shouldUninit_ = false;
    bool ready_ = false;
};

float Clamp01(float value) {
    if (!std::isfinite(value)) {
        return 0.0f;
    }
    return std::clamp(value, 0.0f, 1.0f);
}

bool IsRecoverableComFailure(HRESULT hr) {
    return hr == E_NOTIMPL ||
           hr == E_NOINTERFACE ||
           hr == AUDCLNT_E_DEVICE_INVALIDATED ||
           hr == E_UNEXPECTED;
}

EDataFlow ToEDataFlow(gt::DeviceFlow flow) {
    return (flow == gt::DeviceFlow::Capture) ? eCapture : eRender;
}

std::wstring ToLowerW(const std::wstring& s) {
    std::wstring out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return out;
}

std::wstring StripExeExtension(const std::wstring& name) {
    if (name.size() >= 4) {
        std::wstring tail = ToLowerW(name.substr(name.size() - 4));
        if (tail == L".exe") {
            return name.substr(0, name.size() - 4);
        }
    }
    return name;
}

bool ResolveProcessNamesViaToolhelp(DWORD pid, std::wstring& outProcessName, std::wstring& outDisplayName) {
    if (pid == 0 || pid == 4) {
        return false;
    }
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE || !snap) {
        return false;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(PROCESSENTRY32W);
    bool found = false;
    if (Process32FirstW(snap, &entry)) {
        do {
            if (entry.th32ProcessID == pid) {
                std::wstring exeName(entry.szExeFile);
                size_t slashPos = exeName.find_last_of(L"\\/");
                std::wstring fileName = (slashPos != std::wstring::npos) ? exeName.substr(slashPos + 1) : exeName;
                if (!fileName.empty()) {
                    outProcessName = fileName;
                    outDisplayName = StripExeExtension(fileName);
                    found = true;
                }
                break;
            }
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
    return found;
}

bool ResolveProcessNames(DWORD pid, std::wstring& outProcessName, std::wstring& outDisplayName) {
    if (pid == 0 || pid == 4) {
        return false;
    }

    HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (hProcess) {
        wchar_t pathBuf[MAX_PATH * 4] = {};
        DWORD size = static_cast<DWORD>(std::size(pathBuf));
        BOOL ok = QueryFullProcessImageNameW(hProcess, 0, pathBuf, &size);
        CloseHandle(hProcess);

        if (ok && size > 0) {
            std::wstring fullPath(pathBuf, size);
            size_t slashPos = fullPath.find_last_of(L"\\/");
            std::wstring fileName = (slashPos != std::wstring::npos) ? fullPath.substr(slashPos + 1) : fullPath;
            if (!fileName.empty()) {
                outProcessName = fileName;
                outDisplayName = StripExeExtension(fileName);
                return true;
            }
        }
    }

    // Fallback for elevated or anti-cheat protected games (EAC, BattlEye, Vanguard)
    return ResolveProcessNamesViaToolhelp(pid, outProcessName, outDisplayName);
}

bool IsDeviceActive(IMMDevice* device) {
    if (!device) {
        return false;
    }
    DWORD state = 0;
    HRESULT hr = device->GetState(&state);
    if (FAILED(hr)) {
        return false;
    }
    return state == DEVICE_STATE_ACTIVE;
}

std::wstring ReadDeviceId(IMMDevice* device) {
    if (!device) {
        return {};
    }
    CoTaskMemWStr id;
    if (SUCCEEDED(device->GetId(id.Put())) && id.ptr && id.ptr[0] != L'\0') {
        return std::wstring(id.ptr);
    }
    return {};
}

std::wstring ReadDeviceFriendlyName(IMMDevice* device) {
    if (!device) {
        return {};
    }
    ComPtr<IPropertyStore> store;
    if (FAILED(device->OpenPropertyStore(STGM_READ, store.Put())) || !store) {
        return {};
    }
    PropVariantGuard pv;
    if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &pv.var)) &&
        pv.var.vt == VT_LPWSTR && pv.var.pwszVal && pv.var.pwszVal[0] != L'\0') {
        return std::wstring(pv.var.pwszVal);
    }
    return {};
}

bool IsVirtualMicRenderEndpoint(IMMDevice* device, const std::wstring& friendlyName) {
    if (!friendlyName.empty()) {
        const std::wstring lower = ToLowerW(friendlyName);
        if (lower.find(L"sonar") != std::wstring::npos &&
            lower.find(L"microphone") != std::wstring::npos) {
            return true;
        }
    }
    if (!device) {
        return false;
    }
    ComPtr<IPropertyStore> store;
    if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, store.Put())) && store) {
        PropVariantGuard pv;
        if (SUCCEEDED(store->GetValue(PKEY_AudioEndpoint_FormFactor, &pv.var))) {
            if (pv.var.vt == VT_UI4 &&
                pv.var.ulVal == static_cast<ULONG>(EndpointFormFactor::Microphone)) {
                return true;
            }
            if (pv.var.vt == VT_I4 &&
                pv.var.lVal == static_cast<LONG>(EndpointFormFactor::Microphone)) {
                return true;
            }
        }
    }
    return false;
}

bool PopulateDeviceInfo(IMMDevice* device, gt::DeviceFlow flow, const std::wstring& defaultId, gt::DeviceInfo& outInfo) {
    if (!device || !IsDeviceActive(device)) {
        return false;
    }

    gt::DeviceInfo info;
    info.id = ReadDeviceId(device);
    if (info.id.empty()) {
        return false;
    }

    info.name = ReadDeviceFriendlyName(device);
    if (info.name.empty()) {
        info.name = info.id;
    }
    info.flow = flow;
    info.isDefault = (!defaultId.empty() && info.id == defaultId);

    // Query endpoint volume & mute, guarding against E_NOTIMPL / E_NOINTERFACE / AUDCLNT_E_DEVICE_INVALIDATED
    ComPtr<IAudioEndpointVolume> endpointVol;
    HRESULT hrVol = device->Activate(IID_IAudioEndpointVolume, CLSCTX_ALL, nullptr, endpointVol.PutVoid());
    if (SUCCEEDED(hrVol) && endpointVol) {
        float vol = 1.0f;
        HRESULT hrScalar = endpointVol->GetMasterVolumeLevelScalar(&vol);
        if (SUCCEEDED(hrScalar)) {
            info.volume = Clamp01(vol);
        } else if (hrScalar == AUDCLNT_E_DEVICE_INVALIDATED) {
            return false;
        }

        BOOL muted = FALSE;
        HRESULT hrMute = endpointVol->GetMute(&muted);
        if (SUCCEEDED(hrMute)) {
            info.isMuted = (muted != FALSE);
        } else if (hrMute == AUDCLNT_E_DEVICE_INVALIDATED) {
            return false;
        }
    } else if (hrVol == AUDCLNT_E_DEVICE_INVALIDATED) {
        return false;
    }

    // Only activate peak meter on Render endpoints; Capture (mic) endpoints are not metered in the UI
    // and some USB/virtual capture drivers (Sonar, Wave Link) fail or stall on IAudioMeterInformation.
    if (flow == gt::DeviceFlow::Render) {
        ComPtr<IAudioMeterInformation> meter;
        HRESULT hrMeter = device->Activate(IID_IAudioMeterInformation, CLSCTX_ALL, nullptr, meter.PutVoid());
        if (SUCCEEDED(hrMeter) && meter) {
            float peak = 0.0f;
            HRESULT hrPeak = meter->GetPeakValue(&peak);
            if (SUCCEEDED(hrPeak)) {
                info.peak = Clamp01(peak);
            } else if (!IsRecoverableComFailure(hrPeak)) {
                info.peak = 0.0f;
            }
        }
    }

    outInfo = std::move(info);
    return true;
}

bool ExtractExeFromSessionIdentifier(
    IAudioSessionControl2* control2,
    std::wstring& outProcessName,
    std::wstring& outDisplayName) {
    if (!control2) {
        return false;
    }
    CoTaskMemWStr sessId;
    if (FAILED(control2->GetSessionIdentifier(sessId.Put())) || !sessId.ptr || sessId.ptr[0] == L'\0') {
        return false;
    }
    std::wstring raw(sessId.ptr);
    std::wstring rawLower = ToLowerW(raw);

    // Recognize Microsoft Store MSIX Spotify package directly
    if (rawLower.find(L"spotifyab.spotifymusic") != std::wstring::npos) {
        outProcessName = L"Spotify.exe";
        outDisplayName = L"Spotify";
        return true;
    }

    // Format: "{...}.{deviceGuid}|\Device\HarddiskVolume...\AppName.exe%b{...}"
    size_t pipePos = raw.find(L'|');
    if (pipePos == std::wstring::npos || pipePos + 1 >= raw.size()) {
        return false;
    }
    std::wstring pathPart = raw.substr(pipePos + 1);
    size_t pctPos = pathPart.find(L"%b");
    if (pctPos != std::wstring::npos) {
        pathPart.resize(pctPos);
    }
    if (pathPart.find(L'#') != std::wstring::npos) {
        return false;
    }
    size_t slashPos = pathPart.find_last_of(L"\\/");
    std::wstring fileName = (slashPos != std::wstring::npos) ? pathPart.substr(slashPos + 1) : pathPart;
    if (fileName.empty()) {
        return false;
    }
    std::wstring lowerFile = ToLowerW(fileName);
    if (lowerFile == L"audiosrv.dll" || lowerFile.size() < 5 ||
        lowerFile.substr(lowerFile.size() - 4) != L".exe") {
        return false;
    }
    outProcessName = fileName;
    outDisplayName = StripExeExtension(fileName);
    return !outDisplayName.empty();
}

std::wstring GetSessionIdentifierString(IAudioSessionControl2* control2) {
    if (!control2) {
        return {};
    }
    CoTaskMemWStr instId;
    if (SUCCEEDED(control2->GetSessionInstanceIdentifier(instId.Put())) && instId.ptr && instId.ptr[0] != L'\0') {
        return std::wstring(instId.ptr);
    }
    CoTaskMemWStr sessId;
    if (SUCCEEDED(control2->GetSessionIdentifier(sessId.Put())) && sessId.ptr && sessId.ptr[0] != L'\0') {
        return std::wstring(sessId.ptr);
    }
    return {};
}

bool IsIgnoredSession(IAudioSessionControl2* control2) {
    if (!control2 || control2->IsSystemSoundsSession() == S_OK) {
        return false;
    }
    DWORD pid = 0;
    if (SUCCEEDED(control2->GetProcessId(&pid)) && pid != 0) {
        std::wstring procName;
        std::wstring dispName;
        if (ResolveProcessNames(pid, procName, dispName)) {
            if (gt::ProcessTracker::IsIgnoredSystemProcess(procName) ||
                gt::ProcessTracker::IsIgnoredSystemProcess(dispName)) {
                return true;
            }
        }
    }
    std::wstring idProc;
    std::wstring idDisp;
    if (ExtractExeFromSessionIdentifier(control2, idProc, idDisp)) {
        if (gt::ProcessTracker::IsIgnoredSystemProcess(idProc) ||
            gt::ProcessTracker::IsIgnoredSystemProcess(idDisp)) {
            return true;
        }
    }
    return false;
}

bool SessionMatchesAppName(
    IAudioSessionControl* control,
    IAudioSessionControl2* control2,
    const std::wstring& targetLower,
    const std::wstring& targetStrippedLower) {
    if (!control || !control2 || targetLower.empty()) {
        return false;
    }

    if (control2->IsSystemSoundsSession() == S_OK) {
        return targetLower == L"system sounds" ||
               targetLower == L"system" ||
               targetStrippedLower == L"system sounds";
    }

    if (IsIgnoredSession(control2)) {
        return false;
    }

    DWORD pid = 0;
    if (SUCCEEDED(control2->GetProcessId(&pid)) && pid != 0) {
        std::wstring procName;
        std::wstring dispName;
        if (ResolveProcessNames(pid, procName, dispName)) {
            const std::wstring procLower = ToLowerW(procName);
            const std::wstring dispLower = ToLowerW(dispName);
            if (procLower == targetLower ||
                dispLower == targetLower ||
                dispLower == targetStrippedLower) {
                return true;
            }
        }
    }

    CoTaskMemWStr rawDisplay;
    if (SUCCEEDED(control->GetDisplayName(rawDisplay.Put())) && rawDisplay.ptr &&
        rawDisplay.ptr[0] != L'\0' && rawDisplay.ptr[0] != L'@') {
        const std::wstring rawStr(rawDisplay.ptr);
        const std::wstring rawLower = ToLowerW(rawStr);
        const std::wstring rawStripped = ToLowerW(StripExeExtension(rawStr));
        if (rawLower == targetLower ||
            rawStripped == targetStrippedLower ||
            rawLower == targetStrippedLower) {
            return true;
        }
    }

    return false;
}

bool TryGetDefaultEndpoint(IMMDeviceEnumerator* enumerator, EDataFlow flow, ComPtr<IMMDevice>& outDevice) {
    if (!enumerator) {
        return false;
    }
    ComPtr<IMMDevice> consoleDev;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eConsole, consoleDev.Put())) && consoleDev) {
        if (flow == eRender &&
            IsVirtualMicRenderEndpoint(consoleDev.Get(), ReadDeviceFriendlyName(consoleDev.Get()))) {
            ComPtr<IMMDevice> multiDev;
            if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eMultimedia, multiDev.Put())) && multiDev &&
                !IsVirtualMicRenderEndpoint(multiDev.Get(), ReadDeviceFriendlyName(multiDev.Get()))) {
                outDevice = std::move(multiDev);
                return true;
            }
        }
        outDevice = std::move(consoleDev);
        return true;
    }
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eMultimedia, outDevice.Put())) && outDevice) {
        return true;
    }
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eCommunications, outDevice.Put())) && outDevice) {
        return true;
    }
    return false;
}

template <typename Callback>
void VisitDeviceSessions(IMMDevice* device, Callback&& callback) {
    if (!device || !IsDeviceActive(device)) {
        return;
    }

    std::wstring deviceId = ReadDeviceId(device);
    std::wstring deviceName = ReadDeviceFriendlyName(device);
    if (deviceName.empty()) {
        deviceName = deviceId;
    }

    ComPtr<IAudioSessionManager2> manager;
    HRESULT hrMgr = device->Activate(IID_IAudioSessionManager2, CLSCTX_ALL, nullptr, manager.PutVoid());
    if (FAILED(hrMgr) || !manager) {
        return;
    }

    ComPtr<IAudioSessionEnumerator> sessionEnum;
    HRESULT hrEnum = manager->GetSessionEnumerator(sessionEnum.Put());
    if (FAILED(hrEnum) || !sessionEnum) {
        return;
    }

    int count = 0;
    if (FAILED(sessionEnum->GetCount(&count)) || count <= 0) {
        return;
    }

    for (int i = 0; i < count; ++i) {
        ComPtr<IAudioSessionControl> control;
        if (FAILED(sessionEnum->GetSession(i, control.Put())) || !control) {
            continue;
        }

        AudioSessionState state = AudioSessionStateExpired;
        HRESULT hrState = control->GetState(&state);
        if (FAILED(hrState) || state == AudioSessionStateExpired) {
            continue;
        }

        ComPtr<IAudioSessionControl2> control2;
        if (FAILED(control->QueryInterface(IID_IAudioSessionControl2, control2.PutVoid())) || !control2) {
            continue;
        }

        callback(deviceId, deviceName, control.Get(), control2.Get(), state);
    }
}

template <typename Callback>
void VisitSingleDeviceSessions(IMMDeviceEnumerator* enumerator, const std::wstring& deviceId, Callback&& callback) {
    if (!enumerator || deviceId.empty()) {
        return;
    }
    ComPtr<IMMDevice> device;
    if (FAILED(enumerator->GetDevice(deviceId.c_str(), device.Put())) || !device) {
        return;
    }
    VisitDeviceSessions(device.Get(), std::forward<Callback>(callback));
}

template <typename Callback>
void ForEachRenderSession(IMMDeviceEnumerator* enumerator, Callback&& callback) {
    if (!enumerator) {
        return;
    }

    ComPtr<IMMDeviceCollection> collection;
    HRESULT hrCol = enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, collection.Put());
    if (SUCCEEDED(hrCol) && collection) {
        UINT count = 0;
        if (SUCCEEDED(collection->GetCount(&count)) && count > 0) {
            for (UINT i = 0; i < count; ++i) {
                ComPtr<IMMDevice> device;
                if (FAILED(collection->Item(i, device.Put())) || !device) {
                    continue;
                }
                if (IsVirtualMicRenderEndpoint(device.Get(), ReadDeviceFriendlyName(device.Get()))) {
                    continue;
                }
                VisitDeviceSessions(device.Get(), callback);
            }
            return;
        }
    }

    // Fallback to default render device if endpoint enumeration returned nothing or failed
    ComPtr<IMMDevice> defDevice;
    if (TryGetDefaultEndpoint(enumerator, eRender, defDevice) && defDevice &&
        !IsVirtualMicRenderEndpoint(defDevice.Get(), ReadDeviceFriendlyName(defDevice.Get()))) {
        VisitDeviceSessions(defDevice.Get(), callback);
    }
}

template <typename PolicyInterface>
bool ApplyDefaultEndpointRoles(PolicyInterface* policyConfig, const std::wstring& deviceId) {
    if (!policyConfig || deviceId.empty()) {
        return false;
    }
    const PCWSTR idStr = deviceId.c_str();
    HRESULT hrConsole = policyConfig->SetDefaultEndpoint(idStr, eConsole);
    HRESULT hrMultimedia = policyConfig->SetDefaultEndpoint(idStr, eMultimedia);
    HRESULT hrComm = policyConfig->SetDefaultEndpoint(idStr, eCommunications);
    return SUCCEEDED(hrConsole) || SUCCEEDED(hrMultimedia) || SUCCEEDED(hrComm);
}

bool ApplyPolicyConfigDefaultDevice(const std::wstring& deviceId) {
    // Primary: IPolicyConfig ({f8679f50-850a-41cf-9c72-430f290290c8})
    ComPtr<IPolicyConfig> policyConfig;
    HRESULT hr = CoCreateInstance(
        CLSID_GT_PolicyConfigClient,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_GT_IPolicyConfig,
        policyConfig.PutVoid());
    if (SUCCEEDED(hr) && policyConfig) {
        if (ApplyDefaultEndpointRoles(policyConfig.Get(), deviceId)) {
            return true;
        }
    }

    // Fallback 1: IPolicyConfigVista ({568b9108-44bf-40b4-9006-86afe5b5a620}) on Vista CLSID
    ComPtr<IPolicyConfigVista> policyConfigVista;
    hr = CoCreateInstance(
        CLSID_GT_PolicyConfigVistaClient,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_GT_IPolicyConfigVista,
        policyConfigVista.PutVoid());
    if (SUCCEEDED(hr) && policyConfigVista) {
        if (ApplyDefaultEndpointRoles(policyConfigVista.Get(), deviceId)) {
            return true;
        }
    }

    // Fallback 2: IPolicyConfigVista interface on primary PolicyConfigClient CLSID
    policyConfigVista.Reset();
    hr = CoCreateInstance(
        CLSID_GT_PolicyConfigClient,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_GT_IPolicyConfigVista,
        policyConfigVista.PutVoid());
    if (SUCCEEDED(hr) && policyConfigVista) {
        return ApplyDefaultEndpointRoles(policyConfigVista.Get(), deviceId);
    }

    return false;
}

}  // namespace

namespace gt {

AudioEngine::AudioEngine() = default;

AudioEngine::~AudioEngine() {
    std::lock_guard<EngineMutex> lock(mutex_);
    if (enumerator_) {
        enumerator_->Release();
        enumerator_ = nullptr;
    }
    if (comInitialized_ && GetCurrentThreadId() == comInitThreadId_) {
        CoUninitialize();
        comInitialized_ = false;
        comInitThreadId_ = 0;
    }
    initialized_ = false;
}

bool AudioEngine::Initialize() {
    std::lock_guard<EngineMutex> lock(mutex_);
    return EnsureInitializedLocked();
}

bool AudioEngine::EnsureInitializedLocked() {
    if (initialized_ && enumerator_) {
        return true;
    }

    if (!comInitialized_) {
        HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(hrCom)) {
            comInitialized_ = true;
            comInitThreadId_ = GetCurrentThreadId();
        } else if (hrCom != RPC_E_CHANGED_MODE) {
            return false;
        }
    }

    if (!enumerator_) {
        IMMDeviceEnumerator* rawEnum = nullptr;
        HRESULT hr = CoCreateInstance(
            CLSID_MMDeviceEnumerator,
            nullptr,
            CLSCTX_ALL,
            IID_IMMDeviceEnumerator,
            reinterpret_cast<void**>(&rawEnum));
        if (FAILED(hr) || !rawEnum) {
            return false;
        }
        enumerator_ = rawEnum;
    }

    initialized_ = true;
    return true;
}

std::vector<DeviceInfo> AudioEngine::GetDevices(DeviceFlow flow) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    std::vector<DeviceInfo> result;
    if (!comGuard.IsReady() || !EnsureInitializedLocked()) {
        return result;
    }

    const EDataFlow eFlow = ToEDataFlow(flow);

    std::wstring defaultId;
    {
        ComPtr<IMMDevice> defDevice;
        if (TryGetDefaultEndpoint(enumerator_, eFlow, defDevice) && defDevice) {
            defaultId = ReadDeviceId(defDevice.Get());
        }
    }

    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator_->EnumAudioEndpoints(eFlow, DEVICE_STATE_ACTIVE, collection.Put())) || !collection) {
        return result;
    }

    UINT count = 0;
    if (FAILED(collection->GetCount(&count))) {
        return result;
    }

    std::vector<DeviceInfo> skipped;
    result.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        if (FAILED(collection->Item(i, device.Put())) || !device) {
            continue;
        }
        DeviceInfo info;
        if (PopulateDeviceInfo(device.Get(), flow, defaultId, info)) {
            if (flow == DeviceFlow::Render &&
                IsVirtualMicRenderEndpoint(device.Get(), info.name)) {
                skipped.push_back(std::move(info));
                continue;
            }
            result.push_back(std::move(info));
        }
    }

    if (result.empty() && !skipped.empty()) {
        return skipped;
    }

    return result;
}

bool AudioEngine::GetDefaultDevice(DeviceFlow flow, DeviceInfo& outDevice) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (!comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    const EDataFlow eFlow = ToEDataFlow(flow);
    ComPtr<IMMDevice> defDevice;
    if (!TryGetDefaultEndpoint(enumerator_, eFlow, defDevice) || !defDevice) {
        return false;
    }

    std::wstring defaultId = ReadDeviceId(defDevice.Get());
    return PopulateDeviceInfo(defDevice.Get(), flow, defaultId, outDevice);
}

bool AudioEngine::SetDefaultDevice(const std::wstring& deviceId) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (deviceId.empty() || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    // Validate the endpoint exists and is still active before calling IPolicyConfig
    {
        ComPtr<IMMDevice> targetDevice;
        HRESULT hrDev = enumerator_->GetDevice(deviceId.c_str(), targetDevice.Put());
        if (FAILED(hrDev) || !targetDevice || !IsDeviceActive(targetDevice.Get())) {
            return false;
        }
        ComPtr<IMMEndpoint> endpoint;
        EDataFlow actualFlow = eAll;
        if (SUCCEEDED(targetDevice->QueryInterface(IID_IMMEndpoint, endpoint.PutVoid())) &&
            endpoint && SUCCEEDED(endpoint->GetDataFlow(&actualFlow)) &&
            actualFlow == eRender &&
            IsVirtualMicRenderEndpoint(targetDevice.Get(), ReadDeviceFriendlyName(targetDevice.Get()))) {
            return false;
        }
    }

    return ApplyPolicyConfigDefaultDevice(deviceId);
}

bool AudioEngine::SetDefaultDeviceForFlow(const std::wstring& deviceId, DeviceFlow expectedFlow) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (deviceId.empty() || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    {
        ComPtr<IMMDevice> targetDevice;
        HRESULT hrDev = enumerator_->GetDevice(deviceId.c_str(), targetDevice.Put());
        if (FAILED(hrDev) || !targetDevice || !IsDeviceActive(targetDevice.Get())) {
            return false;
        }
        ComPtr<IMMEndpoint> endpoint;
        EDataFlow actualFlow = eAll;
        if (FAILED(targetDevice->QueryInterface(IID_IMMEndpoint, endpoint.PutVoid())) ||
            !endpoint || FAILED(endpoint->GetDataFlow(&actualFlow)) ||
            actualFlow != ToEDataFlow(expectedFlow)) {
            return false;
        }
        if (expectedFlow == DeviceFlow::Render &&
            IsVirtualMicRenderEndpoint(targetDevice.Get(), ReadDeviceFriendlyName(targetDevice.Get()))) {
            return false;
        }
    }

    return ApplyPolicyConfigDefaultDevice(deviceId);
}

bool AudioEngine::SetDeviceVolume(const std::wstring& deviceId, float volume01) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (deviceId.empty() || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    const float clamped = Clamp01(volume01);

    for (int attempt = 0; attempt < 2; ++attempt) {
        ComPtr<IMMDevice> device;
        HRESULT hrDev = enumerator_->GetDevice(deviceId.c_str(), device.Put());
        if (FAILED(hrDev) || !device || !IsDeviceActive(device.Get())) {
            return false;
        }

        ComPtr<IAudioEndpointVolume> endpointVol;
        HRESULT hrAct = device->Activate(IID_IAudioEndpointVolume, CLSCTX_ALL, nullptr, endpointVol.PutVoid());
        if (hrAct == AUDCLNT_E_DEVICE_INVALIDATED && attempt == 0) {
            continue;
        }
        if (FAILED(hrAct) || !endpointVol) {
            return false;
        }

        HRESULT hrSet = endpointVol->SetMasterVolumeLevelScalar(clamped, &kNullEventContext);
        if (hrSet == AUDCLNT_E_DEVICE_INVALIDATED && attempt == 0) {
            continue;
        }
        return SUCCEEDED(hrSet);
    }

    return false;
}

bool AudioEngine::SetDeviceMute(const std::wstring& deviceId, bool muted) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (deviceId.empty() || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    for (int attempt = 0; attempt < 2; ++attempt) {
        ComPtr<IMMDevice> device;
        HRESULT hrDev = enumerator_->GetDevice(deviceId.c_str(), device.Put());
        if (FAILED(hrDev) || !device || !IsDeviceActive(device.Get())) {
            return false;
        }

        ComPtr<IAudioEndpointVolume> endpointVol;
        HRESULT hrAct = device->Activate(IID_IAudioEndpointVolume, CLSCTX_ALL, nullptr, endpointVol.PutVoid());
        if (hrAct == AUDCLNT_E_DEVICE_INVALIDATED && attempt == 0) {
            continue;
        }
        if (FAILED(hrAct) || !endpointVol) {
            return false;
        }

        HRESULT hrMute = endpointVol->SetMute(muted ? TRUE : FALSE, &kNullEventContext);
        if (hrMute == AUDCLNT_E_DEVICE_INVALIDATED && attempt == 0) {
            continue;
        }
        return SUCCEEDED(hrMute);
    }

    return false;
}

std::vector<SessionInfo> AudioEngine::GetActiveSessions() {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    std::vector<SessionInfo> sessions;
    if (!comGuard.IsReady() || !EnsureInitializedLocked()) {
        return sessions;
    }

    std::wstring defaultRenderId;
    {
        ComPtr<IMMDevice> defDevice;
        if (TryGetDefaultEndpoint(enumerator_, eRender, defDevice) && defDevice) {
            defaultRenderId = ReadDeviceId(defDevice.Get());
        }
    }

    ForEachRenderSession(enumerator_, [&](const std::wstring& deviceId,
                                          const std::wstring& deviceName,
                                          IAudioSessionControl* control,
                                          IAudioSessionControl2* control2,
                                          AudioSessionState state) {
        const bool isDefaultDev = (!defaultRenderId.empty() && deviceId == defaultRenderId);
        const bool isSysSounds = (control2->IsSystemSoundsSession() == S_OK);

        // Only show System Sounds for the active default playback device
        if (isSysSounds && !isDefaultDev) {
            return;
        }

        SessionInfo info;
        info.sessionId = GetSessionIdentifierString(control2);
        info.deviceId = deviceId;
        info.deviceName = deviceName;
        info.isDefaultDevice = isDefaultDev;

        DWORD pid = 0;
        if (SUCCEEDED(control2->GetProcessId(&pid))) {
            info.processId = pid;
        }

        if (isSysSounds) {
            info.isSystemSounds = true;
            info.processName = L"System Sounds";
            info.displayName = L"System Sounds";
        } else {
            if (!ResolveProcessNames(info.processId, info.processName, info.displayName) &&
                !ExtractExeFromSessionIdentifier(control2, info.processName, info.displayName)) {
                CoTaskMemWStr rawDisplay;
                if (SUCCEEDED(control->GetDisplayName(rawDisplay.Put())) && rawDisplay.ptr &&
                    rawDisplay.ptr[0] != L'\0' && rawDisplay.ptr[0] != L'@') {
                    info.displayName = rawDisplay.ptr;
                    info.processName = rawDisplay.ptr;
                } else if (info.processId != 0) {
                    info.processName = L"PID " + std::to_wstring(info.processId);
                    info.displayName = info.processName;
                } else {
                    return;
                }
            }

            // Exclude Windows audio graph host (audiodg.exe / SteelSeries Sonar APO) and system daemons
            if (ProcessTracker::IsIgnoredSystemProcess(info.processName) ||
                ProcessTracker::IsIgnoredSystemProcess(info.displayName)) {
                return;
            }
        }

        ComPtr<ISimpleAudioVolume> simpleVol;
        if (SUCCEEDED(control->QueryInterface(IID_ISimpleAudioVolume, simpleVol.PutVoid())) && simpleVol) {
            float vol = 1.0f;
            if (SUCCEEDED(simpleVol->GetMasterVolume(&vol))) {
                info.volume = Clamp01(vol);
            }
            BOOL muted = FALSE;
            if (SUCCEEDED(simpleVol->GetMute(&muted))) {
                info.isMuted = (muted != FALSE);
            }
        }

        ComPtr<IAudioMeterInformation> meter;
        if (SUCCEEDED(control->QueryInterface(IID_IAudioMeterInformation, meter.PutVoid())) && meter) {
            float peak = 0.0f;
            HRESULT hrPeak = meter->GetPeakValue(&peak);
            if (SUCCEEDED(hrPeak)) {
                info.peak = Clamp01(peak);
            } else if (!IsRecoverableComFailure(hrPeak)) {
                info.peak = 0.0f;
            }
        }

        info.state = (state == AudioSessionStateActive) ? SessionState::Active : SessionState::Inactive;
        info.isAudioActive = (info.state == SessionState::Active) || (info.peak > 0.001f);
        sessions.push_back(std::move(info));
    });

    // 4-stage ghost session filter:
    // Stage 1: AudioSessionStateExpired is already dropped in VisitDeviceSessions.
    // Stage 2: Snapshot live PIDs once; drop non-system inactive sessions whose PID is no longer live.
    std::unordered_set<DWORD> livePids;
    {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE && snap != nullptr) {
            PROCESSENTRY32W entry{};
            entry.dwSize = sizeof(PROCESSENTRY32W);
            if (Process32FirstW(snap, &entry)) {
                do {
                    livePids.insert(entry.th32ProcessID);
                } while (Process32NextW(snap, &entry));
            }
            CloseHandle(snap);
        }
    }

    if (!livePids.empty()) {
        sessions.erase(
            std::remove_if(sessions.begin(), sessions.end(), [&](const SessionInfo& s) {
                if (s.isSystemSounds || s.isAudioActive || s.processId == 0) {
                    return false;
                }
                return livePids.find(s.processId) == livePids.end();
            }),
            sessions.end());
    }

    // Stage 3: Build activeAppKeys (lowercased stem without .exe) for non-system active sessions;
    // drop inactive sessions of apps that have at least one active session on any channel.
    auto computeProcessKey = [](const SessionInfo& s) -> std::wstring {
        const std::wstring& base = !s.processName.empty() ? s.processName : s.displayName;
        return ToLowerW(StripExeExtension(base));
    };

    std::unordered_set<std::wstring> activeAppKeys;
    for (const auto& s : sessions) {
        if (!s.isSystemSounds && s.isAudioActive) {
            const std::wstring key = computeProcessKey(s);
            if (!key.empty()) {
                activeAppKeys.insert(key);
            }
        }
    }

    // Stage 3 & Stage 4 combined pass:
    // - Drop inactive sessions whose processKey is in activeAppKeys.
    // - For processKeys NOT in activeAppKeys (all sessions inactive): keep on default render device,
    //   and on non-default devices keep ONLY if explicitly muted or attenuated (volume < 0.995f).
    sessions.erase(
        std::remove_if(sessions.begin(), sessions.end(), [&](const SessionInfo& s) {
            if (s.isSystemSounds) {
                return false;
            }
            const std::wstring key = computeProcessKey(s);
            if (!key.empty() && activeAppKeys.find(key) != activeAppKeys.end()) {
                return !s.isAudioActive;
            }
            if (s.isDefaultDevice) {
                return false;
            }
            return !(s.isMuted || s.volume < 0.995f);
        }),
        sessions.end());

    return sessions;
}

bool AudioEngine::SetSessionVolume(DWORD pid, float volume01) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (pid == 0 || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    const float clamped = Clamp01(volume01);
    bool updatedAny = false;

    ForEachRenderSession(enumerator_, [&](const std::wstring&,
                                          const std::wstring&,
                                          IAudioSessionControl* control,
                                          IAudioSessionControl2* control2,
                                          AudioSessionState) {
        if (control2->IsSystemSoundsSession() == S_OK || IsIgnoredSession(control2)) {
            return;
        }
        DWORD sessionPid = 0;
        if (FAILED(control2->GetProcessId(&sessionPid)) || sessionPid != pid) {
            return;
        }

        ComPtr<ISimpleAudioVolume> simpleVol;
        if (SUCCEEDED(control->QueryInterface(IID_ISimpleAudioVolume, simpleVol.PutVoid())) && simpleVol) {
            if (SUCCEEDED(simpleVol->SetMasterVolume(clamped, &kNullEventContext))) {
                updatedAny = true;
            }
        }
    });

    return updatedAny;
}

bool AudioEngine::SetSessionMute(DWORD pid, bool muted) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (pid == 0 || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    bool updatedAny = false;

    ForEachRenderSession(enumerator_, [&](const std::wstring&,
                                          const std::wstring&,
                                          IAudioSessionControl* control,
                                          IAudioSessionControl2* control2,
                                          AudioSessionState) {
        if (control2->IsSystemSoundsSession() == S_OK || IsIgnoredSession(control2)) {
            return;
        }
        DWORD sessionPid = 0;
        if (FAILED(control2->GetProcessId(&sessionPid)) || sessionPid != pid) {
            return;
        }

        ComPtr<ISimpleAudioVolume> simpleVol;
        if (SUCCEEDED(control->QueryInterface(IID_ISimpleAudioVolume, simpleVol.PutVoid())) && simpleVol) {
            if (SUCCEEDED(simpleVol->SetMute(muted ? TRUE : FALSE, &kNullEventContext))) {
                updatedAny = true;
            }
        }
    });

    return updatedAny;
}

bool AudioEngine::SetSessionVolumeById(const std::wstring& sessionId, float volume01) {
    if (sessionId.empty()) {
        return false;
    }
    return SetSessionVolumesByIds({sessionId}, volume01);
}

bool AudioEngine::SetSessionMuteById(const std::wstring& sessionId, bool muted) {
    if (sessionId.empty()) {
        return false;
    }
    return SetSessionMutesByIds({sessionId}, muted);
}

bool AudioEngine::SetSessionVolumesByIds(const std::vector<std::wstring>& sessionIds, float volume01) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (sessionIds.empty() || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    std::unordered_set<std::wstring> targetSet;
    targetSet.reserve(sessionIds.size());
    for (const auto& sid : sessionIds) {
        if (!sid.empty()) {
            targetSet.insert(sid);
        }
    }
    if (targetSet.empty()) {
        return false;
    }

    const float clamped = Clamp01(volume01);
    bool updatedAny = false;

    ForEachRenderSession(enumerator_, [&](const std::wstring&,
                                          const std::wstring&,
                                          IAudioSessionControl* control,
                                          IAudioSessionControl2* control2,
                                          AudioSessionState) {
        if (IsIgnoredSession(control2)) {
            return;
        }
        const std::wstring id = GetSessionIdentifierString(control2);
        if (id.empty() || targetSet.find(id) == targetSet.end()) {
            return;
        }

        ComPtr<ISimpleAudioVolume> simpleVol;
        if (SUCCEEDED(control->QueryInterface(IID_ISimpleAudioVolume, simpleVol.PutVoid())) && simpleVol) {
            if (SUCCEEDED(simpleVol->SetMasterVolume(clamped, &kNullEventContext))) {
                updatedAny = true;
            }
        }
    });

    return updatedAny;
}

bool AudioEngine::SetSessionMutesByIds(const std::vector<std::wstring>& sessionIds, bool muted) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (sessionIds.empty() || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    std::unordered_set<std::wstring> targetSet;
    targetSet.reserve(sessionIds.size());
    for (const auto& sid : sessionIds) {
        if (!sid.empty()) {
            targetSet.insert(sid);
        }
    }
    if (targetSet.empty()) {
        return false;
    }

    bool updatedAny = false;

    ForEachRenderSession(enumerator_, [&](const std::wstring&,
                                          const std::wstring&,
                                          IAudioSessionControl* control,
                                          IAudioSessionControl2* control2,
                                          AudioSessionState) {
        if (IsIgnoredSession(control2)) {
            return;
        }
        const std::wstring id = GetSessionIdentifierString(control2);
        if (id.empty() || targetSet.find(id) == targetSet.end()) {
            return;
        }

        ComPtr<ISimpleAudioVolume> simpleVol;
        if (SUCCEEDED(control->QueryInterface(IID_ISimpleAudioVolume, simpleVol.PutVoid())) && simpleVol) {
            if (SUCCEEDED(simpleVol->SetMute(muted ? TRUE : FALSE, &kNullEventContext))) {
                updatedAny = true;
            }
        }
    });

    return updatedAny;
}

bool AudioEngine::SetDeviceSessionVolumesByIds(
    const std::wstring& deviceId,
    const std::vector<std::wstring>& sessionIds,
    float volume01) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (deviceId.empty() || sessionIds.empty() || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    std::unordered_set<std::wstring> targetSet;
    targetSet.reserve(sessionIds.size());
    for (const auto& sid : sessionIds) {
        if (!sid.empty()) {
            targetSet.insert(sid);
        }
    }
    if (targetSet.empty()) {
        return false;
    }

    const float clamped = Clamp01(volume01);
    bool updatedAny = false;

    VisitSingleDeviceSessions(enumerator_, deviceId, [&](const std::wstring&,
                                                         const std::wstring&,
                                                         IAudioSessionControl* control,
                                                         IAudioSessionControl2* control2,
                                                         AudioSessionState) {
        if (IsIgnoredSession(control2)) {
            return;
        }
        const std::wstring id = GetSessionIdentifierString(control2);
        if (id.empty() || targetSet.find(id) == targetSet.end()) {
            return;
        }

        ComPtr<ISimpleAudioVolume> simpleVol;
        if (SUCCEEDED(control->QueryInterface(IID_ISimpleAudioVolume, simpleVol.PutVoid())) && simpleVol) {
            if (SUCCEEDED(simpleVol->SetMasterVolume(clamped, &kNullEventContext))) {
                updatedAny = true;
            }
        }
    });

    return updatedAny;
}

bool AudioEngine::SetDeviceSessionMutesByIds(
    const std::wstring& deviceId,
    const std::vector<std::wstring>& sessionIds,
    bool muted) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (deviceId.empty() || sessionIds.empty() || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    std::unordered_set<std::wstring> targetSet;
    targetSet.reserve(sessionIds.size());
    for (const auto& sid : sessionIds) {
        if (!sid.empty()) {
            targetSet.insert(sid);
        }
    }
    if (targetSet.empty()) {
        return false;
    }

    bool updatedAny = false;

    VisitSingleDeviceSessions(enumerator_, deviceId, [&](const std::wstring&,
                                                         const std::wstring&,
                                                         IAudioSessionControl* control,
                                                         IAudioSessionControl2* control2,
                                                         AudioSessionState) {
        if (IsIgnoredSession(control2)) {
            return;
        }
        const std::wstring id = GetSessionIdentifierString(control2);
        if (id.empty() || targetSet.find(id) == targetSet.end()) {
            return;
        }

        ComPtr<ISimpleAudioVolume> simpleVol;
        if (SUCCEEDED(control->QueryInterface(IID_ISimpleAudioVolume, simpleVol.PutVoid())) && simpleVol) {
            if (SUCCEEDED(simpleVol->SetMute(muted ? TRUE : FALSE, &kNullEventContext))) {
                updatedAny = true;
            }
        }
    });

    return updatedAny;
}

bool AudioEngine::SetSessionVolumeOnDevice(const std::wstring& deviceId, DWORD pid, float volume01) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (deviceId.empty() || pid == 0 || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    const float clamped = Clamp01(volume01);
    bool updatedAny = false;

    VisitSingleDeviceSessions(enumerator_, deviceId, [&](const std::wstring&,
                                                         const std::wstring&,
                                                         IAudioSessionControl* control,
                                                         IAudioSessionControl2* control2,
                                                         AudioSessionState) {
        if (control2->IsSystemSoundsSession() == S_OK || IsIgnoredSession(control2)) {
            return;
        }
        DWORD sessionPid = 0;
        if (FAILED(control2->GetProcessId(&sessionPid)) || sessionPid != pid) {
            return;
        }

        ComPtr<ISimpleAudioVolume> simpleVol;
        if (SUCCEEDED(control->QueryInterface(IID_ISimpleAudioVolume, simpleVol.PutVoid())) && simpleVol) {
            if (SUCCEEDED(simpleVol->SetMasterVolume(clamped, &kNullEventContext))) {
                updatedAny = true;
            }
        }
    });

    return updatedAny;
}

bool AudioEngine::SetSessionMuteOnDevice(const std::wstring& deviceId, DWORD pid, bool muted) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (deviceId.empty() || pid == 0 || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    bool updatedAny = false;

    VisitSingleDeviceSessions(enumerator_, deviceId, [&](const std::wstring&,
                                                         const std::wstring&,
                                                         IAudioSessionControl* control,
                                                         IAudioSessionControl2* control2,
                                                         AudioSessionState) {
        if (control2->IsSystemSoundsSession() == S_OK || IsIgnoredSession(control2)) {
            return;
        }
        DWORD sessionPid = 0;
        if (FAILED(control2->GetProcessId(&sessionPid)) || sessionPid != pid) {
            return;
        }

        ComPtr<ISimpleAudioVolume> simpleVol;
        if (SUCCEEDED(control->QueryInterface(IID_ISimpleAudioVolume, simpleVol.PutVoid())) && simpleVol) {
            if (SUCCEEDED(simpleVol->SetMute(muted ? TRUE : FALSE, &kNullEventContext))) {
                updatedAny = true;
            }
        }
    });

    return updatedAny;
}

bool AudioEngine::SetAppVolumeByName(const std::wstring& appName, float volume01) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (appName.empty() || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    const std::wstring targetLower = ToLowerW(appName);
    const std::wstring targetStrippedLower = ToLowerW(StripExeExtension(appName));
    const float clamped = Clamp01(volume01);
    bool updatedAny = false;

    ForEachRenderSession(enumerator_, [&](const std::wstring&,
                                          const std::wstring&,
                                          IAudioSessionControl* control,
                                          IAudioSessionControl2* control2,
                                          AudioSessionState) {
        if (!SessionMatchesAppName(control, control2, targetLower, targetStrippedLower)) {
            return;
        }

        ComPtr<ISimpleAudioVolume> simpleVol;
        if (SUCCEEDED(control->QueryInterface(IID_ISimpleAudioVolume, simpleVol.PutVoid())) && simpleVol) {
            if (SUCCEEDED(simpleVol->SetMasterVolume(clamped, &kNullEventContext))) {
                updatedAny = true;
            }
        }
    });

    return updatedAny;
}

bool AudioEngine::SetAppMuteByName(const std::wstring& appName, bool muted) {
    std::lock_guard<EngineMutex> lock(mutex_);
    ScopedComThread comGuard;
    if (appName.empty() || !comGuard.IsReady() || !EnsureInitializedLocked()) {
        return false;
    }

    const std::wstring targetLower = ToLowerW(appName);
    const std::wstring targetStrippedLower = ToLowerW(StripExeExtension(appName));
    bool updatedAny = false;

    ForEachRenderSession(enumerator_, [&](const std::wstring&,
                                          const std::wstring&,
                                          IAudioSessionControl* control,
                                          IAudioSessionControl2* control2,
                                          AudioSessionState) {
        if (!SessionMatchesAppName(control, control2, targetLower, targetStrippedLower)) {
            return;
        }

        ComPtr<ISimpleAudioVolume> simpleVol;
        if (SUCCEEDED(control->QueryInterface(IID_ISimpleAudioVolume, simpleVol.PutVoid())) && simpleVol) {
            if (SUCCEEDED(simpleVol->SetMute(muted ? TRUE : FALSE, &kNullEventContext))) {
                updatedAny = true;
            }
        }
    });

    return updatedAny;
}

}  // namespace gt
