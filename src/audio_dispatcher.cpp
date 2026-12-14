#include "audio_dispatcher.hpp"

#include <mmsystem.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <unordered_set>

namespace gt {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr uint32_t kSampleRate = 44100;
constexpr size_t kWavHeaderBytes = 44;

float ClampFinite(float value, float minVal, float maxVal, float fallback) {
    if (!std::isfinite(value)) {
        return fallback;
    }
    return std::clamp(value, minVal, maxVal);
}

int ToPercent(float volume01) {
    const float clamped = ClampFinite(volume01, 0.0f, 1.0f, 0.0f);
    return std::clamp(static_cast<int>(std::lround(clamped * 100.0f)), 0, 100);
}

bool IsBlank(const std::wstring& s) {
    if (s.empty()) {
        return true;
    }
    for (wchar_t ch : s) {
        if (std::iswspace(static_cast<wint_t>(ch)) == 0) {
            return false;
        }
    }
    return true;
}

void AppendLE16(std::vector<uint8_t>& buf, uint16_t val) {
    buf.push_back(static_cast<uint8_t>(val & 0xFFu));
    buf.push_back(static_cast<uint8_t>((val >> 8) & 0xFFu));
}

void AppendLE32(std::vector<uint8_t>& buf, uint32_t val) {
    buf.push_back(static_cast<uint8_t>(val & 0xFFu));
    buf.push_back(static_cast<uint8_t>((val >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((val >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((val >> 24) & 0xFFu));
}

void AppendTag(std::vector<uint8_t>& buf, const char tag[4]) {
    buf.push_back(static_cast<uint8_t>(tag[0]));
    buf.push_back(static_cast<uint8_t>(tag[1]));
    buf.push_back(static_cast<uint8_t>(tag[2]));
    buf.push_back(static_cast<uint8_t>(tag[3]));
}

}  // namespace

AudioDispatcher::AudioDispatcher(AudioEngine& audio)
    : audio_(audio),
      wavMicMuted_(BuildPcmWav({{440.0f, 70}, {0.0f, 20}, {311.13f, 105}}, 0.22f)),
      wavMicUnmuted_(BuildPcmWav({{523.25f, 60}, {0.0f, 18}, {783.99f, 90}}, 0.22f)),
      wavDeviceSwitch_(BuildPcmWav({{587.33f, 55}, {0.0f, 15}, {880.0f, 80}}, 0.18f)),
      wavDuckOn_(BuildPcmWav({{659.25f, 55}, {0.0f, 15}, {440.0f, 85}}, 0.18f)),
      wavDuckOff_(BuildPcmWav({{440.0f, 55}, {0.0f, 15}, {659.25f, 85}}, 0.18f)) {}

AudioDispatcher::~AudioDispatcher() {
    // Synchronously stop any active SND_ASYNC memory playback before member WAV buffers are freed.
    PlaySoundW(nullptr, nullptr, 0);
}

bool AudioDispatcher::IsDuckingActive() const {
    return duckingActive_;
}

bool AudioDispatcher::Execute(
    const KeyBind& bind,
    const AppConfig& config,
    OsdPayload& outOsd,
    bool& outToggleMainWindow) {
    outOsd = OsdPayload{};
    outToggleMainWindow = false;

    if (!bind.enabled) {
        return false;
    }

    switch (bind.action) {
        case HotkeyAction::ToggleMainWindow:
            outToggleMainWindow = true;
            return true;

        case HotkeyAction::ToggleMicMute:
            return ToggleMicMute(config, outOsd);

        case HotkeyAction::CyclePlaybackDevice:
            return CyclePlaybackDevice(config, outOsd);

        case HotkeyAction::CycleMicDevice:
            return CycleMicDevice(config, outOsd);

        case HotkeyAction::ToggleDucking:
            return ToggleDucking(config, outOsd);

        case HotkeyAction::VolumeUp:
        case HotkeyAction::VolumeDown:
        case HotkeyAction::ToggleMute:
            break;

        default:
            return false;
    }

    switch (bind.target) {
        case HotkeyTarget::ActiveGame: {
            const ForegroundApp fg = ProcessTracker::GetForegroundApp();
            std::wstring title = !fg.displayName.empty()
                ? fg.displayName
                : (!fg.processName.empty() ? fg.processName : L"Active Game");

            const std::vector<SessionInfo> sessions = audio_.GetActiveSessions();
            if (sessions.empty()) {
                outOsd.title = title;
                outOsd.subtitle = L"No Active Audio";
                outOsd.volumePercent = -1;
                return false;
            }

            const std::vector<SessionInfo> matched = ProcessTracker::MatchSessionsForApp(fg, sessions);
            if (matched.empty()) {
                outOsd.title = title;
                outOsd.subtitle = L"No Active Audio";
                outOsd.volumePercent = -1;
                return false;
            }

            if (title == L"Active Game" && !matched.front().displayName.empty()) {
                title = matched.front().displayName;
            }
            return ApplyActionToSessions(matched, title, L"Active Game", bind.action, bind.stepPercent, outOsd);
        }

        case HotkeyTarget::SpecificApp: {
            if (IsBlank(bind.targetApp)) {
                outOsd.title = L"Application";
                outOsd.subtitle = L"No Target App Configured";
                outOsd.volumePercent = -1;
                return false;
            }

            const std::vector<SessionInfo> sessions = audio_.GetActiveSessions();
            if (sessions.empty()) {
                outOsd.title = bind.targetApp;
                outOsd.subtitle = L"No Active Audio";
                outOsd.volumePercent = -1;
                return false;
            }

            const std::vector<SessionInfo> matched = ProcessTracker::MatchSessionsByName(bind.targetApp, sessions);
            std::wstring title = bind.targetApp;
            if (matched.empty()) {
                outOsd.title = title;
                outOsd.subtitle = L"App Not Playing";
                outOsd.volumePercent = -1;
                return false;
            }

            if (!matched.front().displayName.empty()) {
                title = matched.front().displayName;
            }
            return ApplyActionToSessions(matched, title, L"App Volume", bind.action, bind.stepPercent, outOsd);
        }

        case HotkeyTarget::AllOtherApps: {
            const std::vector<SessionInfo> sessions = audio_.GetActiveSessions();
            if (sessions.empty()) {
                outOsd.title = L"Other Apps";
                outOsd.subtitle = L"No Background Audio";
                outOsd.volumePercent = -1;
                return false;
            }

            const ForegroundApp fg = ProcessTracker::GetForegroundApp();
            const std::vector<SessionInfo> fgMatched = ProcessTracker::MatchSessionsForApp(fg, sessions);

            std::unordered_set<DWORD> fgPids;
            if (fg.pid != 0) {
                fgPids.insert(fg.pid);
            }
            for (const auto& s : fgMatched) {
                if (s.processId != 0) {
                    fgPids.insert(s.processId);
                }
            }

            std::vector<SessionInfo> others;
            others.reserve(sessions.size());
            for (const auto& s : sessions) {
                if (s.isSystemSounds || s.processId == 0 ||
                    ProcessTracker::IsIgnoredSystemProcess(s.processName)) {
                    continue;
                }
                if (fgPids.find(s.processId) == fgPids.end()) {
                    others.push_back(s);
                }
            }

            if (others.empty()) {
                outOsd.title = L"Other Apps";
                outOsd.subtitle = L"No Background Audio";
                outOsd.volumePercent = -1;
                return false;
            }
            return ApplyActionToSessions(others, L"Other Apps", L"Background Apps", bind.action, bind.stepPercent, outOsd);
        }

        case HotkeyTarget::MasterOutput:
            return ApplyActionToDevice(DeviceFlow::Render, bind.action, bind.stepPercent, false, config, outOsd);

        case HotkeyTarget::DefaultMic:
            if (bind.action == HotkeyAction::ToggleMute) {
                return ToggleMicMute(config, outOsd);
            }
            return ApplyActionToDevice(DeviceFlow::Capture, bind.action, bind.stepPercent, true, config, outOsd);

        default:
            return false;
    }
}

bool AudioDispatcher::ToggleMicMute(const AppConfig& config, OsdPayload& outOsd) {
    outOsd = OsdPayload{};

    DeviceInfo mic;
    if (!audio_.GetDefaultDevice(DeviceFlow::Capture, mic) || mic.id.empty()) {
        outOsd.title = L"Microphone";
        outOsd.subtitle = L"No Input Device";
        outOsd.volumePercent = -1;
        outOsd.isMic = true;
        return false;
    }

    const bool newMuted = !mic.isMuted;
    if (!audio_.SetDeviceMute(mic.id, newMuted)) {
        outOsd.title = mic.name.empty() ? L"Microphone" : mic.name;
        outOsd.subtitle = L"Failed to Update Mic";
        outOsd.volumePercent = -1;
        outOsd.isMic = true;
        return false;
    }

    outOsd.title = mic.name.empty() ? L"Microphone" : mic.name;
    outOsd.subtitle = newMuted ? L"Mic Muted" : L"Mic Live";
    outOsd.volumePercent = ToPercent(mic.volume);
    outOsd.isMuted = newMuted;
    outOsd.isMic = true;

    if (config.playAudioCues) {
        PlayWavCue(newMuted ? wavMicMuted_ : wavMicUnmuted_);
    }

    return true;
}

bool AudioDispatcher::CyclePlaybackDevice(const AppConfig& config, OsdPayload& outOsd) {
    outOsd = OsdPayload{};

    const std::vector<DeviceInfo> devices = audio_.GetDevices(DeviceFlow::Render);
    if (devices.empty()) {
        outOsd.title = L"Playback Device";
        outOsd.subtitle = L"No Output Devices";
        outOsd.volumePercent = -1;
        outOsd.isDeviceSwitch = true;
        return false;
    }

    size_t currentIndex = 0;
    for (size_t i = 0; i < devices.size(); ++i) {
        if (devices[i].isDefault) {
            currentIndex = i;
            break;
        }
    }

    const size_t nextIndex = (devices.size() > 1) ? ((currentIndex + 1) % devices.size()) : currentIndex;
    const DeviceInfo& nextDev = devices[nextIndex];

    if (devices.size() > 1) {
        if (nextDev.id.empty() || !audio_.SetDefaultDevice(nextDev.id)) {
            outOsd.title = nextDev.name.empty() ? L"Playback Device" : nextDev.name;
            outOsd.subtitle = L"Failed to Switch Output";
            outOsd.volumePercent = -1;
            outOsd.isDeviceSwitch = true;
            return false;
        }
    }

    outOsd.title = nextDev.name.empty() ? L"Playback Device" : nextDev.name;
    outOsd.subtitle = (devices.size() > 1) ? L"Playback Device" : L"Only Output Device";
    outOsd.volumePercent = ToPercent(nextDev.volume);
    outOsd.isMuted = nextDev.isMuted;
    outOsd.isDeviceSwitch = true;

    if (config.playAudioCues && devices.size() > 1) {
        PlayWavCue(wavDeviceSwitch_);
    }

    return true;
}

bool AudioDispatcher::CycleMicDevice(const AppConfig& config, OsdPayload& outOsd) {
    outOsd = OsdPayload{};

    const std::vector<DeviceInfo> devices = audio_.GetDevices(DeviceFlow::Capture);
    if (devices.empty()) {
        outOsd.title = L"Input Device";
        outOsd.subtitle = L"No Input Devices";
        outOsd.volumePercent = -1;
        outOsd.isMic = true;
        outOsd.isDeviceSwitch = true;
        return false;
    }

    size_t currentIndex = 0;
    for (size_t i = 0; i < devices.size(); ++i) {
        if (devices[i].isDefault) {
            currentIndex = i;
            break;
        }
    }

    const size_t nextIndex = (devices.size() > 1) ? ((currentIndex + 1) % devices.size()) : currentIndex;
    const DeviceInfo& nextDev = devices[nextIndex];

    if (devices.size() > 1) {
        if (nextDev.id.empty() || !audio_.SetDefaultDevice(nextDev.id)) {
            outOsd.title = nextDev.name.empty() ? L"Input Device" : nextDev.name;
            outOsd.subtitle = L"Failed to Switch Mic";
            outOsd.volumePercent = -1;
            outOsd.isMic = true;
            outOsd.isDeviceSwitch = true;
            return false;
        }
    }

    outOsd.title = nextDev.name.empty() ? L"Input Device" : nextDev.name;
    outOsd.subtitle = (devices.size() > 1) ? L"Input Device" : L"Only Input Device";
    outOsd.volumePercent = ToPercent(nextDev.volume);
    outOsd.isMuted = nextDev.isMuted;
    outOsd.isMic = true;
    outOsd.isDeviceSwitch = true;

    if (config.playAudioCues && devices.size() > 1) {
        PlayWavCue(wavDeviceSwitch_);
    }

    return true;
}

bool AudioDispatcher::ToggleDucking(const AppConfig& config, OsdPayload& outOsd) {
    outOsd = OsdPayload{};

    if (!duckingActive_) {
        const float duckPct = ClampFinite(config.duckPercent, 5.0f, 95.0f, 50.0f);
        const float scale = 1.0f - (duckPct / 100.0f);

        duckedSessions_.clear();
        const std::vector<SessionInfo> sessions = audio_.GetActiveSessions();
        if (!sessions.empty()) {
            const ForegroundApp fg = ProcessTracker::GetForegroundApp();
            const std::vector<SessionInfo> fgMatched = ProcessTracker::MatchSessionsForApp(fg, sessions);

            std::unordered_set<DWORD> fgPids;
            if (fg.pid != 0) {
                fgPids.insert(fg.pid);
            }
            for (const auto& s : fgMatched) {
                if (s.processId != 0) {
                    fgPids.insert(s.processId);
                }
            }

            std::vector<const SessionInfo*> candidates;
            candidates.reserve(sessions.size());
            bool anyActiveBg = false;
            for (const auto& s : sessions) {
                if (s.isSystemSounds || s.processId == 0 ||
                    ProcessTracker::IsIgnoredSystemProcess(s.processName)) {
                    continue;
                }
                if (fgPids.find(s.processId) != fgPids.end()) {
                    continue;
                }
                if (s.isAudioActive) {
                    anyActiveBg = true;
                }
                candidates.push_back(&s);
            }

            std::unordered_set<std::wstring> seenKeys;
            for (const SessionInfo* sp : candidates) {
                if (anyActiveBg && !sp->isAudioActive) {
                    continue;
                }
                const std::wstring dedupeKey = !sp->sessionId.empty()
                    ? (sp->deviceId + L"\x1F" + sp->sessionId)
                    : (sp->deviceId + L"\x1Fpid:" + std::to_wstring(sp->processId));
                if (!seenKeys.insert(dedupeKey).second) {
                    continue;
                }

                const float origVol = ClampFinite(sp->volume, 0.0f, 1.0f, 1.0f);
                const float newVol = ClampFinite(origVol * scale, 0.0f, 1.0f, 0.0f);

                bool applied = false;
                if (!sp->deviceId.empty() && !sp->sessionId.empty()) {
                    applied = audio_.SetDeviceSessionVolumesByIds(sp->deviceId, {sp->sessionId}, newVol);
                }
                if (!applied && !sp->deviceId.empty() && sp->processId != 0) {
                    applied = audio_.SetSessionVolumeOnDevice(sp->deviceId, sp->processId, newVol);
                }
                if (!applied && sp->processId != 0) {
                    audio_.SetSessionVolume(sp->processId, newVol);
                }

                duckedSessions_.push_back(DuckedSession{
                    sp->deviceId,
                    sp->sessionId,
                    sp->processId,
                    origVol
                });
            }
        }

        duckingActive_ = true;
        outOsd.title = L"Ducking Active";
        outOsd.subtitle = L"Reduced " + std::to_wstring(duckedSessions_.size()) +
                          (duckedSessions_.size() == 1 ? L" app by " : L" apps by ") +
                          std::to_wstring(static_cast<int>(std::lround(duckPct))) + L"%";
        outOsd.volumePercent = std::clamp(static_cast<int>(std::lround(100.0f - duckPct)), 0, 100);
        outOsd.isMuted = false;

        if (config.playAudioCues) {
            PlayWavCue(wavDuckOn_);
        }
        return true;
    }

    const size_t restoredCount = duckedSessions_.size();
    for (const DuckedSession& ds : duckedSessions_) {
        const float origVol = ClampFinite(ds.originalVolume, 0.0f, 1.0f, 1.0f);
        bool restored = false;
        if (!ds.deviceId.empty() && !ds.sessionId.empty()) {
            restored = audio_.SetDeviceSessionVolumesByIds(ds.deviceId, {ds.sessionId}, origVol);
        }
        if (!restored && !ds.deviceId.empty() && ds.pid != 0) {
            restored = audio_.SetSessionVolumeOnDevice(ds.deviceId, ds.pid, origVol);
        }
        if (!restored && ds.pid != 0) {
            audio_.SetSessionVolume(ds.pid, origVol);
        }
    }
    duckedSessions_.clear();
    duckingActive_ = false;

    outOsd.title = L"Ducking Off";
    outOsd.subtitle = L"Restored " + std::to_wstring(restoredCount) +
                      (restoredCount == 1 ? L" app" : L" apps");
    outOsd.volumePercent = 100;
    outOsd.isMuted = false;

    if (config.playAudioCues) {
        PlayWavCue(wavDuckOff_);
    }
    return true;
}

bool AudioDispatcher::ApplyActionToSessions(
    const std::vector<SessionInfo>& matched,
    const std::wstring& title,
    const std::wstring& activeSubtitle,
    HotkeyAction action,
    float stepPercent,
    OsdPayload& outOsd) {
    if (matched.empty()) {
        return false;
    }

    if (action != HotkeyAction::VolumeUp &&
        action != HotkeyAction::VolumeDown &&
        action != HotkeyAction::ToggleMute) {
        return false;
    }

    // If any matched session is actively playing, operate on the active subset only.
    bool hasActive = false;
    for (const auto& s : matched) {
        if (s.isAudioActive) {
            hasActive = true;
            break;
        }
    }

    struct DeviceChannelGroup {
        std::wstring deviceId;
        const SessionInfo* rep = nullptr;
        std::unordered_set<std::wstring> seenSessionIds;
        std::vector<std::wstring> sessionIds;
        std::unordered_set<DWORD> seenFallbackPids;
        std::vector<DWORD> fallbackPids;
    };

    std::vector<DeviceChannelGroup> groups;
    const SessionInfo* overallRep = nullptr;
    bool hasAnyControllable = false;

    for (const auto& s : matched) {
        if (hasActive && !s.isAudioActive) {
            continue;
        }

        if (!overallRep) {
            overallRep = &s;
        } else {
            const bool betterDev = (s.isDefaultDevice && !overallRep->isDefaultDevice);
            const bool sameDev = (s.isDefaultDevice == overallRep->isDefaultDevice);
            const bool betterActive = (s.isAudioActive && !overallRep->isAudioActive);
            const bool sameActive = (s.isAudioActive == overallRep->isAudioActive);
            if (betterDev ||
                (sameDev && betterActive) ||
                (sameDev && sameActive && s.peak > overallRep->peak)) {
                overallRep = &s;
            }
        }

        DeviceChannelGroup* group = nullptr;
        for (auto& g : groups) {
            if (g.deviceId == s.deviceId) {
                group = &g;
                break;
            }
        }
        if (!group) {
            groups.push_back(DeviceChannelGroup{});
            group = &groups.back();
            group->deviceId = s.deviceId;
            group->rep = &s;
        } else {
            const bool betterActive = (s.isAudioActive && !group->rep->isAudioActive);
            const bool sameActive = (s.isAudioActive == group->rep->isAudioActive);
            if (betterActive || (sameActive && s.peak > group->rep->peak)) {
                group->rep = &s;
            }
        }

        if (!s.sessionId.empty()) {
            if (group->seenSessionIds.insert(s.sessionId).second) {
                group->sessionIds.push_back(s.sessionId);
                hasAnyControllable = true;
            }
        } else if (s.processId != 0) {
            if (group->seenFallbackPids.insert(s.processId).second) {
                group->fallbackPids.push_back(s.processId);
                hasAnyControllable = true;
            }
        }
    }

    if (!overallRep || !hasAnyControllable) {
        outOsd.title = title;
        outOsd.subtitle = L"No Controllable Audio";
        outOsd.volumePercent = -1;
        return false;
    }

    const float step01 = ClampFinite(stepPercent, 1.0f, 100.0f, 5.0f) / 100.0f;
    float resultVol = ClampFinite(overallRep->volume, 0.0f, 1.0f, 1.0f);
    bool resultMuted = overallRep->isMuted;
    bool anyApplied = false;

    if (action == HotkeyAction::ToggleMute) {
        const bool targetMuted = !overallRep->isMuted;
        resultMuted = targetMuted;
        for (const auto& g : groups) {
            if (!g.sessionIds.empty()) {
                const bool ok = !g.deviceId.empty()
                    ? audio_.SetDeviceSessionMutesByIds(g.deviceId, g.sessionIds, targetMuted)
                    : audio_.SetSessionMutesByIds(g.sessionIds, targetMuted);
                if (ok) {
                    anyApplied = true;
                }
            }
            for (DWORD pid : g.fallbackPids) {
                const bool ok = !g.deviceId.empty()
                    ? audio_.SetSessionMuteOnDevice(g.deviceId, pid, targetMuted)
                    : audio_.SetSessionMute(pid, targetMuted);
                if (ok) {
                    anyApplied = true;
                }
            }
        }
    } else {
        const float delta = (action == HotkeyAction::VolumeUp) ? step01 : -step01;
        for (const auto& g : groups) {
            if (g.sessionIds.empty() && g.fallbackPids.empty()) {
                continue;
            }
            const float chanBaseVol = ClampFinite(g.rep->volume, 0.0f, 1.0f, 1.0f);
            const bool chanBaseMuted = g.rep->isMuted;
            const float chanNewVol = ClampFinite(chanBaseVol + delta, 0.0f, 1.0f, chanBaseVol);
            const bool chanShouldUnmute = (action == HotkeyAction::VolumeUp) && chanBaseMuted && (chanNewVol > 0.0f);

            bool groupApplied = false;
            if (!g.sessionIds.empty()) {
                const bool ok = !g.deviceId.empty()
                    ? audio_.SetDeviceSessionVolumesByIds(g.deviceId, g.sessionIds, chanNewVol)
                    : audio_.SetSessionVolumesByIds(g.sessionIds, chanNewVol);
                if (ok) {
                    groupApplied = true;
                }
                if (chanShouldUnmute) {
                    if (!g.deviceId.empty()) {
                        audio_.SetDeviceSessionMutesByIds(g.deviceId, g.sessionIds, false);
                    } else {
                        audio_.SetSessionMutesByIds(g.sessionIds, false);
                    }
                }
            }
            for (DWORD pid : g.fallbackPids) {
                const bool ok = !g.deviceId.empty()
                    ? audio_.SetSessionVolumeOnDevice(g.deviceId, pid, chanNewVol)
                    : audio_.SetSessionVolume(pid, chanNewVol);
                if (ok) {
                    groupApplied = true;
                }
                if (chanShouldUnmute) {
                    if (!g.deviceId.empty()) {
                        audio_.SetSessionMuteOnDevice(g.deviceId, pid, false);
                    } else {
                        audio_.SetSessionMute(pid, false);
                    }
                }
            }

            if (groupApplied) {
                anyApplied = true;
            }
            if (g.deviceId == overallRep->deviceId) {
                resultVol = chanNewVol;
                resultMuted = chanShouldUnmute ? false : chanBaseMuted;
            }
        }
    }

    if (!anyApplied) {
        return false;
    }

    outOsd.title = title;
    outOsd.subtitle = resultMuted ? L"Muted" : activeSubtitle;
    outOsd.volumePercent = ToPercent(resultVol);
    outOsd.isMuted = resultMuted;
    return true;
}

bool AudioDispatcher::ApplyActionToDevice(
    DeviceFlow flow,
    HotkeyAction action,
    float stepPercent,
    bool isMic,
    const AppConfig& config,
    OsdPayload& outOsd) {
    if (isMic && action == HotkeyAction::ToggleMute) {
        return ToggleMicMute(config, outOsd);
    }

    if (action != HotkeyAction::VolumeUp &&
        action != HotkeyAction::VolumeDown &&
        action != HotkeyAction::ToggleMute) {
        return false;
    }

    DeviceInfo dev;
    if (!audio_.GetDefaultDevice(flow, dev) || dev.id.empty()) {
        outOsd.title = isMic ? L"Microphone" : L"Master Output";
        outOsd.subtitle = L"No Default Device";
        outOsd.volumePercent = -1;
        outOsd.isMic = isMic;
        return false;
    }

    const float baseVol = ClampFinite(dev.volume, 0.0f, 1.0f, 1.0f);
    const float step01 = ClampFinite(stepPercent, 1.0f, 100.0f, 5.0f) / 100.0f;
    float resultVol = baseVol;
    bool resultMuted = dev.isMuted;

    if (action == HotkeyAction::ToggleMute) {
        resultMuted = !dev.isMuted;
        if (!audio_.SetDeviceMute(dev.id, resultMuted)) {
            return false;
        }
    } else {
        const float delta = (action == HotkeyAction::VolumeUp) ? step01 : -step01;
        resultVol = ClampFinite(baseVol + delta, 0.0f, 1.0f, baseVol);
        if (!audio_.SetDeviceVolume(dev.id, resultVol)) {
            return false;
        }
        if (action == HotkeyAction::VolumeUp && dev.isMuted && resultVol > 0.0f) {
            audio_.SetDeviceMute(dev.id, false);
            resultMuted = false;
        }
    }

    outOsd.title = dev.name.empty() ? (isMic ? L"Microphone" : L"Master Output") : dev.name;
    if (isMic) {
        outOsd.subtitle = resultMuted ? L"Mic Muted" : L"Mic Volume";
    } else {
        outOsd.subtitle = resultMuted ? L"Master Muted" : L"Master Volume";
    }
    outOsd.volumePercent = ToPercent(resultVol);
    outOsd.isMuted = resultMuted;
    outOsd.isMic = isMic;
    return true;
}

void AudioDispatcher::PlayWavCue(const std::vector<uint8_t>& wav) const {
    if (wav.size() < kWavHeaderBytes) {
        return;
    }
    // Stop any prior async cue before starting the new persistent WAV buffer.
    PlaySoundW(nullptr, nullptr, 0);
    PlaySoundW(
        reinterpret_cast<LPCWSTR>(wav.data()),
        nullptr,
        SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

std::vector<uint8_t> AudioDispatcher::BuildPcmWav(const std::vector<ToneSegment>& segments, float amplitude) {
    std::vector<int16_t> samples;
    const float clampedAmp = ClampFinite(amplitude, 0.01f, 0.95f, 0.20f);

    for (const auto& seg : segments) {
        if (seg.durationMs <= 0) {
            continue;
        }
        const size_t count = static_cast<size_t>((static_cast<uint64_t>(kSampleRate) * static_cast<uint64_t>(seg.durationMs)) / 1000u);
        if (count == 0) {
            continue;
        }

        if (!std::isfinite(seg.freqHz) || seg.freqHz <= 0.0f) {
            samples.insert(samples.end(), count, 0);
            continue;
        }

        const size_t fadeInSamples = std::min<size_t>(count / 4, static_cast<size_t>(kSampleRate * 0.008));
        const size_t fadeOutSamples = std::min<size_t>(count / 3, static_cast<size_t>(kSampleRate * 0.014));

        for (size_t i = 0; i < count; ++i) {
            double env = 1.0;
            if (fadeInSamples > 0 && i < fadeInSamples) {
                env = 0.5 * (1.0 - std::cos(kPi * static_cast<double>(i) / static_cast<double>(fadeInSamples)));
            } else if (fadeOutSamples > 0 && i >= count - fadeOutSamples) {
                const size_t rem = count - 1 - i;
                env = 0.5 * (1.0 - std::cos(kPi * static_cast<double>(rem) / static_cast<double>(fadeOutSamples)));
            }

            const double t = static_cast<double>(i) / static_cast<double>(kSampleRate);
            const double wave = std::sin(2.0 * kPi * static_cast<double>(seg.freqHz) * t);
            const double sampleVal = wave * env * static_cast<double>(clampedAmp) * 32767.0;
            const int32_t quantized = std::clamp(static_cast<int32_t>(std::lround(sampleVal)), -32767, 32767);
            samples.push_back(static_cast<int16_t>(quantized));
        }
    }

    if (samples.empty()) {
        return {};
    }

    const uint32_t dataBytes = static_cast<uint32_t>(samples.size() * sizeof(int16_t));
    std::vector<uint8_t> wav;
    wav.reserve(kWavHeaderBytes + dataBytes);

    AppendTag(wav, "RIFF");
    AppendLE32(wav, 36u + dataBytes);
    AppendTag(wav, "WAVE");

    AppendTag(wav, "fmt ");
    AppendLE32(wav, 16u);                  // PCM fmt chunk size
    AppendLE16(wav, 1u);                   // WAVE_FORMAT_PCM
    AppendLE16(wav, 1u);                   // Mono
    AppendLE32(wav, kSampleRate);          // Sample rate
    AppendLE32(wav, kSampleRate * 2u);     // Byte rate
    AppendLE16(wav, 2u);                   // Block align
    AppendLE16(wav, 16u);                  // Bits per sample

    AppendTag(wav, "data");
    AppendLE32(wav, dataBytes);

    const size_t headerSize = wav.size();
    wav.resize(headerSize + dataBytes);
    std::memcpy(wav.data() + headerSize, samples.data(), dataBytes);

    return wav;
}

}  // namespace gt
