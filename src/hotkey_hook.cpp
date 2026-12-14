#include "hotkey_hook.hpp"

#include <algorithm>

namespace gt {

namespace {
#if !GT_USE_STD_THREADS
class CsLock {
public:
    explicit CsLock(CRITICAL_SECTION& cs) : _cs(cs) { EnterCriticalSection(&_cs); }
    ~CsLock() { LeaveCriticalSection(&_cs); }
    CsLock(const CsLock&) = delete;
    CsLock& operator=(const CsLock&) = delete;

private:
    CRITICAL_SECTION& _cs;
};
#endif
}  // namespace

std::atomic<HotkeyHook*> HotkeyHook::s_instance{nullptr};

HotkeyHook::HotkeyHook() {
#if !GT_USE_STD_THREADS
    InitializeCriticalSection(&_lifecycleCs);
    InitializeCriticalSection(&_bindingsCs);
#endif
}

HotkeyHook::~HotkeyHook() {
    Stop();
#if !GT_USE_STD_THREADS
    DeleteCriticalSection(&_bindingsCs);
    DeleteCriticalSection(&_lifecycleCs);
#endif
}

bool HotkeyHook::Start(HWND targetWindow) {
#if GT_USE_STD_THREADS
    std::lock_guard<std::mutex> lifecycleLock(_lifecycleMutex);
#else
    CsLock lifecycleLock(_lifecycleCs);
#endif

    StopLocked();

    if (!targetWindow || !IsWindow(targetWindow)) {
        return false;
    }

    // Claim singleton hook slot without clobbering another active instance.
    HotkeyHook* expected = nullptr;
    if (!s_instance.compare_exchange_strong(expected, this, std::memory_order_acq_rel)) {
        return false;
    }

    _stopping.store(false, std::memory_order_release);
    _recording.store(false, std::memory_order_release);
    _targetWindow.store(targetWindow, std::memory_order_release);

#if GT_USE_STD_THREADS
    {
        std::lock_guard<std::mutex> lock(_startMutex);
        _startReady = false;
        _startSuccess = false;
    }

    try {
        _thread = std::thread(&HotkeyHook::HookThreadProc, this);
    } catch (...) {
        _stopping.store(true, std::memory_order_release);
        _targetWindow.store(nullptr, std::memory_order_release);
        HotkeyHook* selfPtr = this;
        s_instance.compare_exchange_strong(selfPtr, nullptr, std::memory_order_acq_rel);
        return false;
    }

    {
        std::unique_lock<std::mutex> lock(_startMutex);
        _startCv.wait(lock, [this]() { return _startReady; });
    }

    if (!_startSuccess) {
        if (_thread.joinable()) {
            _thread.join();
        }
        UnhookAll();
        _stopping.store(true, std::memory_order_release);
        _running.store(false, std::memory_order_release);
        _threadId.store(0, std::memory_order_release);
        _targetWindow.store(nullptr, std::memory_order_release);
        HotkeyHook* selfPtr = this;
        s_instance.compare_exchange_strong(selfPtr, nullptr, std::memory_order_acq_rel);
        return false;
    }
#else
    _startSuccess.store(false, std::memory_order_release);
    _startEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!_startEvent) {
        _stopping.store(true, std::memory_order_release);
        _targetWindow.store(nullptr, std::memory_order_release);
        HotkeyHook* selfPtr = this;
        s_instance.compare_exchange_strong(selfPtr, nullptr, std::memory_order_acq_rel);
        return false;
    }

    DWORD tid = 0;
    _threadHandle = CreateThread(nullptr, 0, &HotkeyHook::HookThreadEntry, this, 0, &tid);
    if (!_threadHandle) {
        CloseHandle(_startEvent);
        _startEvent = nullptr;
        _stopping.store(true, std::memory_order_release);
        _targetWindow.store(nullptr, std::memory_order_release);
        HotkeyHook* selfPtr = this;
        s_instance.compare_exchange_strong(selfPtr, nullptr, std::memory_order_acq_rel);
        return false;
    }

    WaitForSingleObject(_startEvent, INFINITE);
    CloseHandle(_startEvent);
    _startEvent = nullptr;

    if (!_startSuccess.load(std::memory_order_acquire)) {
        WaitForSingleObject(_threadHandle, INFINITE);
        CloseHandle(_threadHandle);
        _threadHandle = nullptr;
        UnhookAll();
        _stopping.store(true, std::memory_order_release);
        _running.store(false, std::memory_order_release);
        _threadId.store(0, std::memory_order_release);
        _targetWindow.store(nullptr, std::memory_order_release);
        HotkeyHook* selfPtr = this;
        s_instance.compare_exchange_strong(selfPtr, nullptr, std::memory_order_acq_rel);
        return false;
    }
#endif

    _running.store(true, std::memory_order_release);
    return true;
}

void HotkeyHook::Stop() {
#if GT_USE_STD_THREADS
    std::lock_guard<std::mutex> lifecycleLock(_lifecycleMutex);
#else
    CsLock lifecycleLock(_lifecycleCs);
#endif
    StopLocked();
}

void HotkeyHook::StopLocked() {
    // Disarm callbacks immediately before signaling the hook thread to quit.
    _stopping.store(true, std::memory_order_release);
    _recording.store(false, std::memory_order_release);
    _targetWindow.store(nullptr, std::memory_order_release);

    HotkeyHook* expected = this;
    s_instance.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);

    const DWORD currentTid = GetCurrentThreadId();
    const DWORD tid = _threadId.load(std::memory_order_acquire);

#if GT_USE_STD_THREADS
    if (_thread.joinable()) {
        if (tid != 0) {
            for (int attempt = 0; attempt < 5; ++attempt) {
                if (PostThreadMessageW(tid, WM_QUIT, 0, 0) != FALSE) {
                    break;
                }
                if (GetLastError() != ERROR_INVALID_THREAD_ID) {
                    break;
                }
                Sleep(5);
            }
        }
        if (tid != currentTid && _thread.get_id() != std::this_thread::get_id()) {
            _thread.join();
        } else {
            _thread.detach();
        }
    }
#else
    if (_threadHandle) {
        if (tid != 0) {
            for (int attempt = 0; attempt < 5; ++attempt) {
                if (PostThreadMessageW(tid, WM_QUIT, 0, 0) != FALSE) {
                    break;
                }
                if (GetLastError() != ERROR_INVALID_THREAD_ID) {
                    break;
                }
                Sleep(5);
            }
        }
        if (tid != currentTid) {
            WaitForSingleObject(_threadHandle, INFINITE);
        }
        CloseHandle(_threadHandle);
        _threadHandle = nullptr;
    }
    if (_startEvent) {
        CloseHandle(_startEvent);
        _startEvent = nullptr;
    }
#endif

    // Guarantee both WH_KEYBOARD_LL and WH_MOUSE_LL are unhooked even if called from hook thread.
    UnhookAll();

    _threadId.store(0, std::memory_order_release);
    _running.store(false, std::memory_order_release);

    {
#if GT_USE_STD_THREADS
        std::lock_guard<std::mutex> lock(_bindingsMutex);
#else
        CsLock lock(_bindingsCs);
#endif
        ResetDebounceLocked();
    }
}

void HotkeyHook::UnhookAll() {
    HHOOK kb = _kbHook.exchange(nullptr, std::memory_order_acq_rel);
    if (kb) {
        UnhookWindowsHookEx(kb);
    }
    HHOOK ms = _mouseHook.exchange(nullptr, std::memory_order_acq_rel);
    if (ms) {
        UnhookWindowsHookEx(ms);
    }
}

void HotkeyHook::ResetDebounceLocked() {
    if (_lastFiredMs.size() != _bindings.size()) {
        _lastFiredMs.assign(_bindings.size(), 0ULL);
    } else {
        std::fill(_lastFiredMs.begin(), _lastFiredMs.end(), 0ULL);
    }
}

void HotkeyHook::UpdateBindings(const std::vector<KeyBind>& bindings) {
    // Copy and allocate outside the lock to minimize contention on the LL hook thread.
    std::vector<KeyBind> nextBindings = bindings;
    std::vector<ULONGLONG> nextDebounce(nextBindings.size(), 0ULL);

#if GT_USE_STD_THREADS
    std::lock_guard<std::mutex> lock(_bindingsMutex);
#else
    CsLock lock(_bindingsCs);
#endif
    _bindings.swap(nextBindings);
    _lastFiredMs.swap(nextDebounce);
}

void HotkeyHook::SetRecordingMode(bool recording) {
    if (_stopping.load(std::memory_order_acquire)) {
        _recording.store(false, std::memory_order_release);
        return;
    }
    _recording.store(recording, std::memory_order_release);
}

bool HotkeyHook::IsRecording() const {
    return _recording.load(std::memory_order_acquire);
}

#if !GT_USE_STD_THREADS
DWORD WINAPI HotkeyHook::HookThreadEntry(LPVOID param) {
    auto* self = static_cast<HotkeyHook*>(param);
    if (self) {
        self->HookThreadProc();
    }
    return 0;
}
#endif

void HotkeyHook::HookThreadProc() {
    _threadId.store(GetCurrentThreadId(), std::memory_order_release);
    _swallowedKeys.fill(false);
    _swallowedXBtn1 = false;
    _swallowedXBtn2 = false;
    _swallowedMButton = false;

    // Force creation of the thread message queue before signaling Start().
    MSG msg{};
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    HHOOK kb = SetWindowsHookExW(WH_KEYBOARD_LL, &HotkeyHook::KeyboardProc, hInst, 0);
    _kbHook.store(kb, std::memory_order_release);
    HHOOK ms = SetWindowsHookExW(WH_MOUSE_LL, &HotkeyHook::MouseProc, hInst, 0);
    _mouseHook.store(ms, std::memory_order_release);

    const bool ok = (kb != nullptr && ms != nullptr);
    if (!ok) {
        UnhookAll();
    } else {
        _running.store(true, std::memory_order_release);
    }

#if GT_USE_STD_THREADS
    {
        std::lock_guard<std::mutex> lock(_startMutex);
        _startSuccess = ok;
        _startReady = true;
    }
    _startCv.notify_one();
#else
    _startSuccess.store(ok, std::memory_order_release);
    if (_startEvent) {
        SetEvent(_startEvent);
    }
#endif

    if (!ok) {
        _threadId.store(0, std::memory_order_release);
        return;
    }

    while (!_stopping.load(std::memory_order_acquire)) {
        const BOOL res = GetMessageW(&msg, nullptr, 0, 0);
        if (res <= 0) {
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    UnhookAll();
    _running.store(false, std::memory_order_release);
    _threadId.store(0, std::memory_order_release);
}

uint8_t HotkeyHook::GetCurrentModifiers() {
    uint8_t mods = ModNone;
    if ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) {
        mods |= ModAlt;
    }
    if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) {
        mods |= ModCtrl;
    }
    if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) {
        mods |= ModShift;
    }
    if (((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) ||
        ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0)) {
        mods |= ModWin;
    }
    return mods;
}

bool HotkeyHook::IsModifierKey(UINT vkCode) {
    switch (vkCode) {
        case VK_CONTROL:
        case VK_LCONTROL:
        case VK_RCONTROL:
        case VK_MENU:
        case VK_LMENU:
        case VK_RMENU:
        case VK_SHIFT:
        case VK_LSHIFT:
        case VK_RSHIFT:
        case VK_LWIN:
        case VK_RWIN:
            return true;
        default:
            return false;
    }
}

bool HotkeyHook::HandleTrigger(uint8_t mods, UINT vkCode, MouseTrigger mouse) {
    if (_stopping.load(std::memory_order_acquire)) {
        return false;
    }

    if (mouse == MouseTrigger::None && vkCode == 0) {
        return false;
    }

    HWND target = _targetWindow.load(std::memory_order_acquire);
    if (!target || !IsWindow(target)) {
        return false;
    }

    if (_recording.load(std::memory_order_acquire)) {
        if (mouse == MouseTrigger::None && vkCode == VK_ESCAPE) {
            if (_recording.exchange(false, std::memory_order_acq_rel)) {
                PostMessageW(target, WM_GT_KEY_CAPTURED, 0, 0);
            }
            return true;
        }

        if (_recording.exchange(false, std::memory_order_acq_rel)) {
            const WPARAM packed = static_cast<WPARAM>(mods) |
                                  (static_cast<WPARAM>(static_cast<uint8_t>(mouse)) << 8);
            PostMessageW(target, WM_GT_KEY_CAPTURED, packed, static_cast<LPARAM>(vkCode));
        }
        return true;
    }

    bool anyBindingMatched = false;
    std::vector<size_t> firedIndices;
    {
#if GT_USE_STD_THREADS
        std::lock_guard<std::mutex> lock(_bindingsMutex);
#else
        CsLock lock(_bindingsCs);
#endif
        if (_lastFiredMs.size() != _bindings.size()) {
            _lastFiredMs.assign(_bindings.size(), 0ULL);
        }

        const ULONGLONG now = GetTickCount64();

        for (size_t i = 0; i < _bindings.size(); ++i) {
            const KeyBind& bind = _bindings[i];
            if (!bind.enabled) {
                continue;
            }
            if (bind.modifiers != mods) {
                continue;
            }

            bool matched = false;
            if (mouse != MouseTrigger::None) {
                matched = (bind.mouse == mouse);
            } else {
                matched = (bind.mouse == MouseTrigger::None &&
                           bind.vkCode != 0 &&
                           bind.vkCode == vkCode);
            }

            if (!matched) {
                continue;
            }

            // Swallow even when debounced so Windows never processes media keys (VK_VOLUME_UP/DOWN/MUTE)
            // as Master Volume while the user is holding or spinning a bound key/wheel.
            anyBindingMatched = true;

            const ULONGLONG debounceMs =
                (bind.action == HotkeyAction::VolumeUp ||
                 bind.action == HotkeyAction::VolumeDown)
                    ? 35ULL
                    : 220ULL;

            const ULONGLONG last = _lastFiredMs[i];
            if (last == 0ULL || (now >= last && (now - last) >= debounceMs)) {
                _lastFiredMs[i] = now;
                firedIndices.push_back(i);
            }
        }
    }

    if (_stopping.load(std::memory_order_acquire)) {
        return false;
    }

    for (size_t idx : firedIndices) {
        PostMessageW(target, WM_GT_HOTKEY_FIRED, static_cast<WPARAM>(idx), 0);
    }
    return anyBindingMatched;
}

LRESULT CALLBACK HotkeyHook::KeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION) {
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    HotkeyHook* self = s_instance.load(std::memory_order_acquire);
    if (!self || self->_stopping.load(std::memory_order_acquire)) {
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    const HHOOK nextHook = self->_kbHook.load(std::memory_order_acquire);
    const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
    if (kb != nullptr) {
        const UINT vkCode = static_cast<UINT>(kb->vkCode);
        const bool isKeyUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP || (kb->flags & LLKHF_UP) != 0);

        if (isKeyUp) {
            // Swallow matching keyup so Windows media/mute keys (VK_VOLUME_MUTE) never fire on release.
            if (vkCode < self->_swallowedKeys.size() && self->_swallowedKeys[vkCode]) {
                self->_swallowedKeys[vkCode] = false;
                return 1;
            }
        } else if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
            if (vkCode != 0 && !IsModifierKey(vkCode)) {
                const uint8_t mods = GetCurrentModifiers();
                if (self->HandleTrigger(mods, vkCode, MouseTrigger::None)) {
                    if (vkCode < self->_swallowedKeys.size()) {
                        self->_swallowedKeys[vkCode] = true;
                    }
                    return 1;
                }
            }
        }
    }

    return CallNextHookEx(nextHook, nCode, wParam, lParam);
}

LRESULT CALLBACK HotkeyHook::MouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION) {
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    HotkeyHook* self = s_instance.load(std::memory_order_acquire);
    if (!self || self->_stopping.load(std::memory_order_acquire)) {
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    const HHOOK nextHook = self->_mouseHook.load(std::memory_order_acquire);

    const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
    if (ms != nullptr) {
        if (wParam == WM_XBUTTONUP) {
            const WORD xbtn = GET_XBUTTON_WPARAM(ms->mouseData);
            if (xbtn == XBUTTON1 && self->_swallowedXBtn1) {
                self->_swallowedXBtn1 = false;
                return 1;
            }
            if (xbtn == XBUTTON2 && self->_swallowedXBtn2) {
                self->_swallowedXBtn2 = false;
                return 1;
            }
        } else if (wParam == WM_MBUTTONUP) {
            if (self->_swallowedMButton) {
                self->_swallowedMButton = false;
                return 1;
            }
        }

        MouseTrigger trigger = MouseTrigger::None;
        bool requiresModifiers = false;

        if (wParam == WM_MOUSEWHEEL) {
            const short delta = GET_WHEEL_DELTA_WPARAM(ms->mouseData);
            if (delta > 0) {
                trigger = MouseTrigger::WheelUp;
                requiresModifiers = true;
            } else if (delta < 0) {
                trigger = MouseTrigger::WheelDown;
                requiresModifiers = true;
            }
        } else if (wParam == WM_XBUTTONDOWN) {
            const WORD xbtn = GET_XBUTTON_WPARAM(ms->mouseData);
            if (xbtn == XBUTTON1) {
                trigger = MouseTrigger::XButton1;
            } else if (xbtn == XBUTTON2) {
                trigger = MouseTrigger::XButton2;
            }
        } else if (wParam == WM_MBUTTONDOWN) {
            trigger = MouseTrigger::MiddleClick;
            requiresModifiers = true;
        }

        if (trigger != MouseTrigger::None) {
            const uint8_t mods = GetCurrentModifiers();
            if (!requiresModifiers || mods != ModNone) {
                if (self->HandleTrigger(mods, 0, trigger)) {
                    if (trigger == MouseTrigger::XButton1) {
                        self->_swallowedXBtn1 = true;
                    } else if (trigger == MouseTrigger::XButton2) {
                        self->_swallowedXBtn2 = true;
                    } else if (trigger == MouseTrigger::MiddleClick) {
                        self->_swallowedMButton = true;
                    }
                    return 1;
                }
            }
        }
    }

    return CallNextHookEx(nextHook, nCode, wParam, lParam);
}

}  // namespace gt
