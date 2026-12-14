#pragma once

#include "types.hpp"
#include "audio_engine.hpp"
#include "process_tracker.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gt {

class AudioDispatcher {
public:
    explicit AudioDispatcher(AudioEngine& audio);
    ~AudioDispatcher();

    AudioDispatcher(const AudioDispatcher&) = delete;
    AudioDispatcher& operator=(const AudioDispatcher&) = delete;
    AudioDispatcher(AudioDispatcher&&) = delete;
    AudioDispatcher& operator=(AudioDispatcher&&) = delete;

    bool Execute(const KeyBind& bind, const AppConfig& config, OsdPayload& outOsd, bool& outToggleMainWindow);
    bool ToggleMicMute(const AppConfig& config, OsdPayload& outOsd);
    bool CyclePlaybackDevice(const AppConfig& config, OsdPayload& outOsd);
    bool CycleMicDevice(const AppConfig& config, OsdPayload& outOsd);
    bool ToggleDucking(const AppConfig& config, OsdPayload& outOsd);
    bool IsDuckingActive() const;

private:
    struct ToneSegment {
        float freqHz = 0.0f;   // 0.0f = silence gap
        int durationMs = 0;
    };

    struct DuckedSession {
        std::wstring deviceId;
        std::wstring sessionId;
        DWORD pid = 0;
        float originalVolume = 1.0f;
    };

    bool ApplyActionToSessions(
        const std::vector<SessionInfo>& matched,
        const std::wstring& title,
        const std::wstring& activeSubtitle,
        HotkeyAction action,
        float stepPercent,
        OsdPayload& outOsd);

    bool ApplyActionToDevice(
        DeviceFlow flow,
        HotkeyAction action,
        float stepPercent,
        bool isMic,
        const AppConfig& config,
        OsdPayload& outOsd);

    void PlayWavCue(const std::vector<uint8_t>& wav) const;
    static std::vector<uint8_t> BuildPcmWav(const std::vector<ToneSegment>& segments, float amplitude);

    AudioEngine& audio_;
    bool duckingActive_ = false;
    std::vector<DuckedSession> duckedSessions_;

    // Persistent pre-synthesized PCM WAV buffers for SND_MEMORY | SND_ASYNC playback.
    // Stopped via PlaySoundW(nullptr, nullptr, 0) in ~AudioDispatcher() before destruction.
    std::vector<uint8_t> wavMicMuted_;
    std::vector<uint8_t> wavMicUnmuted_;
    std::vector<uint8_t> wavDeviceSwitch_;
    std::vector<uint8_t> wavDuckOn_;
    std::vector<uint8_t> wavDuckOff_;
};

}  // namespace gt
