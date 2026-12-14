#pragma once

#include "types.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

#if defined(_GLIBCXX_HAS_GTHREADS) || defined(_MSC_VER)
#define GT_USE_STD_THREADS 1
#include <condition_variable>
#include <thread>
#else
#define GT_USE_STD_THREADS 0
#endif

namespace gt {

class HotkeyHook {
public:
    HotkeyHook();
    ~HotkeyHook();

    HotkeyHook(const HotkeyHook&) = delete;
    HotkeyHook& operator=(const HotkeyHook&) = delete;

    bool Start(HWND targetWindow);
    void Stop();

    void UpdateBindings(const std::vector<KeyBind>& bindings);
    void SetRecordingMode(bool recording);
    bool IsRecording() const;

private:
    void StopLocked();
    void UnhookAll();
    void ResetDebounceLocked();

    void HookThreadProc();
#if !GT_USE_STD_THREADS
    static DWORD WINAPI HookThreadEntry(LPVOID param);
#endif

    static LRESULT CALLBACK KeyboardProc(int nCode, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK MouseProc(int nCode, WPARAM wParam, LPARAM lParam);

    // Returns true if the event was consumed (recording capture or matched an active binding).
    bool HandleTrigger(uint8_t mods, UINT vkCode, MouseTrigger mouse);

    static uint8_t GetCurrentModifiers();
    static bool IsModifierKey(UINT vkCode);

    static std::atomic<HotkeyHook*> s_instance;

    std::atomic<HWND> _targetWindow{nullptr};
    std::atomic<bool> _recording{false};
    std::atomic<bool> _running{false};
    std::atomic<bool> _stopping{false};
    std::atomic<DWORD> _threadId{0};

    std::atomic<HHOOK> _kbHook{nullptr};
    std::atomic<HHOOK> _mouseHook{nullptr};

    // Accessed exclusively on the low-level hook thread to swallow matching keyup/buttonup events.
    std::array<bool, 256> _swallowedKeys{};
    bool _swallowedXBtn1{false};
    bool _swallowedXBtn2{false};
    bool _swallowedMButton{false};

#if GT_USE_STD_THREADS
    std::mutex _lifecycleMutex;
    std::thread _thread;
    std::mutex _startMutex;
    std::condition_variable _startCv;
    bool _startReady{false};
    bool _startSuccess{false};

    std::mutex _bindingsMutex;
#else
    CRITICAL_SECTION _lifecycleCs{};
    HANDLE _threadHandle{nullptr};
    HANDLE _startEvent{nullptr};
    std::atomic<bool> _startSuccess{false};

    CRITICAL_SECTION _bindingsCs{};
#endif

    std::vector<KeyBind> _bindings;
    std::vector<ULONGLONG> _lastFiredMs;
};

}  // namespace gt
