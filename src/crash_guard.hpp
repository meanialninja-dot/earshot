#pragma once

namespace gt {

// Installs the Win32 unhandled SEH exception filter and C++ std::terminate handler,
// reserves emergency stack space, and pre-resolves the %AppData%\Earshot\crash.log path.
void InstallCrashGuard();

// Returns true once a fatal crash is being handled so window timers and callbacks
// do not re-enter audio/UI state while the crash dialog pumps messages.
bool IsCrashInProgress();

// Records an ASCII event tag (e.g., "SwitchMic", "ToggleMicMute", "ScanApps", "RebindKey")
// into a lock-free, zero-heap-allocation ring buffer of the last 16 breadcrumbs.
void LogBreadcrumb(const char* eventTag);

}  // namespace gt
