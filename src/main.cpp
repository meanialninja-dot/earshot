#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <cwctype>
#include <string>

#include "audio_dispatcher.hpp"
#include "audio_engine.hpp"
#include "config_store.hpp"
#include "crash_guard.hpp"
#include "hotkey_hook.hpp"
#include "main_window.hpp"
#include "osd_window.hpp"
#include "resource.h"
#include "tray_manager.hpp"
#include "types.hpp"

namespace {

void EnablePerMonitorDpiAwareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) {
        user32 = LoadLibraryW(L"user32.dll");
    }
    if (!user32) {
        return;
    }

    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(HANDLE);
    auto setDpiContext = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
        GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
    if (setDpiContext) {
        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == ((DPI_AWARENESS_CONTEXT)-4)
        const HANDLE kPerMonitorAwareV2 = reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4));
        if (setDpiContext(kPerMonitorAwareV2)) {
            return;
        }
    }

    using SetProcessDpiAwareFn = BOOL(WINAPI*)();
    auto setDpiAware = reinterpret_cast<SetProcessDpiAwareFn>(
        GetProcAddress(user32, "SetProcessDPIAware"));
    if (setDpiAware) {
        setDpiAware();
    }
}

std::wstring ToLowerCopy(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return value;
}

bool ParseStartMinimized(PWSTR lpCmdLine) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        bool minimized = false;
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = ToLowerCopy(argv[i]);
            if (arg == L"--minimized" || arg == L"-m" || arg == L"--tray" || arg == L"/minimized") {
                minimized = true;
                break;
            }
        }
        LocalFree(argv);
        return minimized;
    }

    if (lpCmdLine && lpCmdLine[0] != L'\0') {
        std::wstring cmd = ToLowerCopy(lpCmdLine);
        if (cmd.find(L"--minimized") != std::wstring::npos ||
            cmd.find(L"--tray") != std::wstring::npos ||
            cmd == L"-m" ||
            cmd.find(L" -m ") != std::wstring::npos ||
            cmd.rfind(L" -m") == cmd.size() - 3) {
            return true;
        }
    }

    return false;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int) {
    gt::InstallCrashGuard();
    gt::LogBreadcrumb("AppStart");

    EnablePerMonitorDpiAwareness();

    const UINT showMsg = RegisterWindowMessageW(L"Earshot_BringToFront_Msg");
    HANDLE singleInstanceMutex = CreateMutexW(nullptr, TRUE, L"Earshot_SingleInstance_v1_Mutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (showMsg != 0) {
            PostMessageW(HWND_BROADCAST, showMsg, 0, 0);
        }
        if (singleInstanceMutex) {
            CloseHandle(singleInstanceMutex);
        }
        return 0;
    }

    const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES;
    InitCommonControlsEx(&icc);

    const bool startMinimized = ParseStartMinimized(lpCmdLine);
    HICON appIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON));

    int exitCode = 0;
    {
        gt::AppConfig config = gt::ConfigStore::Load();
        config.startWithWindows = gt::ConfigStore::IsStartWithWindowsEnabled();

        gt::AudioEngine audioEngine;
        audioEngine.Initialize();

        gt::AudioDispatcher dispatcher(audioEngine);
        gt::HotkeyHook hotkeyHook;
        gt::OsdWindow osdWindow;
        gt::TrayManager trayManager;
        gt::MainWindow mainWindow(audioEngine, dispatcher, hotkeyHook, osdWindow, trayManager, config);

        osdWindow.Create(hInstance);

        if (!mainWindow.Create(hInstance, appIcon, showMsg, startMinimized)) {
            trayManager.Destroy();
            osdWindow.Destroy();
            exitCode = 1;
        } else {
            // Start global hotkey hook strictly after MainWindow::Create succeeds with a valid HWND
            // so WM_GT_HOTKEY_FIRED and WM_GT_KEY_CAPTURED always have a live message target.
            const HWND mainHwnd = mainWindow.GetHwnd();
            hotkeyHook.UpdateBindings(config.keybinds);
            if (mainHwnd != nullptr && IsWindow(mainHwnd)) {
                if (!hotkeyHook.Start(mainHwnd)) {
                    gt::LogBreadcrumb("HotkeyHookStartFailed");
                }
            } else {
                gt::LogBreadcrumb("MainWindowHwndInvalid");
            }

            MSG msg{};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }

            gt::LogBreadcrumb("AppShutdown");
            hotkeyHook.Stop();
            trayManager.Destroy();
            osdWindow.Destroy();
            exitCode = static_cast<int>(msg.wParam);
        }
    }

    if (SUCCEEDED(hrCom)) {
        CoUninitialize();
    }

    if (singleInstanceMutex) {
        ReleaseMutex(singleInstanceMutex);
        CloseHandle(singleInstanceMutex);
    }

    return exitCode;
}
