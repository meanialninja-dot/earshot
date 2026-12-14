#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "crash_guard.hpp"

#include <windows.h>
#ifdef _MSC_VER
#include <intrin.h>
#endif

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>

namespace gt {
namespace {

constexpr size_t kBreadcrumbCapacity = 16;
constexpr size_t kBreadcrumbMask = kBreadcrumbCapacity - 1;
constexpr size_t kBreadcrumbTagSize = 64;
constexpr size_t kPathBufSize = 512;
constexpr size_t kReportBufSize = 16384;
constexpr size_t kMsgBufSize = 1024;
constexpr USHORT kMaxStackFrames = 24;

struct BreadcrumbSlot {
    std::atomic<uint64_t> seq{0};
    uint64_t tickMs{0};
    char tag[kBreadcrumbTagSize]{};
};

BreadcrumbSlot g_breadcrumbs[kBreadcrumbCapacity]{};
std::atomic<uint64_t> g_breadcrumbWriteIndex{0};
std::atomic_flag g_crashHandlerActive = ATOMIC_FLAG_INIT;
std::atomic<bool> g_crashInProgress{false};

wchar_t g_crashDirPath[kPathBufSize]{};
wchar_t g_crashLogPath[kPathBufSize]{};
wchar_t g_modulePathBuf[kPathBufSize]{};
wchar_t g_msgBoxBuf[kMsgBufSize]{};
char g_reportBuf[kReportBufSize]{};
void* g_stackFrames[kMaxStackFrames]{};

class FixedAsciiBuffer {
public:
    FixedAsciiBuffer(char* data, size_t capacity) : data_(data), capacity_(capacity), len_(0) {
        if (capacity_ > 0) {
            data_[0] = '\0';
        }
    }

    void AppendChar(char ch) {
        if (len_ + 1 < capacity_) {
            data_[len_++] = ch;
            data_[len_] = '\0';
        }
    }

    void AppendStr(const char* str) {
        if (!str) {
            return;
        }
        while (*str != '\0' && len_ + 1 < capacity_) {
            data_[len_++] = *str++;
        }
        if (capacity_ > 0) {
            data_[len_] = '\0';
        }
    }

    void AppendWideAscii(const wchar_t* wstr) {
        if (!wstr) {
            return;
        }
        while (*wstr != L'\0' && len_ + 1 < capacity_) {
            wchar_t ch = *wstr++;
            if (ch >= 0x20 && ch <= 0x7E) {
                data_[len_++] = static_cast<char>(ch);
            } else {
                data_[len_++] = '?';
            }
        }
        if (capacity_ > 0) {
            data_[len_] = '\0';
        }
    }

    void AppendUInt(uint64_t value, int minWidth = 1) {
        char digits[32];
        int count = 0;
        do {
            digits[count++] = static_cast<char>('0' + (value % 10));
            value /= 10;
        } while (value > 0 && count < 32);

        for (int i = count; i < minWidth; ++i) {
            AppendChar('0');
        }
        for (int i = count - 1; i >= 0; --i) {
            AppendChar(digits[i]);
        }
    }

    void AppendHex(uint64_t value, int width) {
        static constexpr char kHex[] = "0123456789ABCDEF";
        AppendStr("0x");
        char digits[16];
        int count = 0;
        do {
            digits[count++] = kHex[value & 0xFu];
            value >>= 4;
        } while (value > 0 && count < 16);

        for (int i = count; i < width; ++i) {
            AppendChar('0');
        }
        for (int i = count - 1; i >= 0; --i) {
            AppendChar(digits[i]);
        }
    }

    const char* Data() const { return data_; }
    size_t Size() const { return len_; }

private:
    char* data_;
    size_t capacity_;
    size_t len_;
};

void AppendWide(wchar_t* dst, size_t capacity, const wchar_t* src) {
    if (!dst || !src || capacity == 0) {
        return;
    }
    size_t pos = 0;
    while (pos < capacity - 1 && dst[pos] != L'\0') {
        ++pos;
    }
    while (*src != L'\0' && pos < capacity - 1) {
        dst[pos++] = *src++;
    }
    dst[pos] = L'\0';
}

void ResolveCrashLogPaths() {
    g_crashDirPath[0] = L'\0';
    g_crashLogPath[0] = L'\0';

    wchar_t baseDir[kPathBufSize]{};
    DWORD n = GetEnvironmentVariableW(L"APPDATA", baseDir, static_cast<DWORD>(kPathBufSize - 64));
    if (n == 0 || n >= kPathBufSize - 64) {
        n = GetTempPathW(static_cast<DWORD>(kPathBufSize - 64), baseDir);
        if (n == 0 || n >= kPathBufSize - 64) {
            AppendWide(baseDir, kPathBufSize, L".");
        }
    }

    size_t len = 0;
    while (baseDir[len] != L'\0' && len < kPathBufSize - 1) {
        ++len;
    }
    while (len > 0 && (baseDir[len - 1] == L'\\' || baseDir[len - 1] == L'/')) {
        baseDir[--len] = L'\0';
    }

    AppendWide(g_crashDirPath, kPathBufSize, baseDir);
    AppendWide(g_crashDirPath, kPathBufSize, L"\\Earshot");

    AppendWide(g_crashLogPath, kPathBufSize, g_crashDirPath);
    AppendWide(g_crashLogPath, kPathBufSize, L"\\crash.log");

    CreateDirectoryW(g_crashDirPath, nullptr);
}

const char* ExceptionCodeToName(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:         return "EXCEPTION_ACCESS_VIOLATION";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
        case EXCEPTION_BREAKPOINT:               return "EXCEPTION_BREAKPOINT";
        case EXCEPTION_DATATYPE_MISALIGNMENT:    return "EXCEPTION_DATATYPE_MISALIGNMENT";
        case EXCEPTION_FLT_DENORMAL_OPERAND:     return "EXCEPTION_FLT_DENORMAL_OPERAND";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
        case EXCEPTION_FLT_INEXACT_RESULT:       return "EXCEPTION_FLT_INEXACT_RESULT";
        case EXCEPTION_FLT_INVALID_OPERATION:    return "EXCEPTION_FLT_INVALID_OPERATION";
        case EXCEPTION_FLT_OVERFLOW:             return "EXCEPTION_FLT_OVERFLOW";
        case EXCEPTION_FLT_STACK_CHECK:          return "EXCEPTION_FLT_STACK_CHECK";
        case EXCEPTION_FLT_UNDERFLOW:            return "EXCEPTION_FLT_UNDERFLOW";
        case EXCEPTION_ILLEGAL_INSTRUCTION:      return "EXCEPTION_ILLEGAL_INSTRUCTION";
        case EXCEPTION_IN_PAGE_ERROR:            return "EXCEPTION_IN_PAGE_ERROR";
        case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "EXCEPTION_INT_DIVIDE_BY_ZERO";
        case EXCEPTION_INT_OVERFLOW:             return "EXCEPTION_INT_OVERFLOW";
        case EXCEPTION_INVALID_DISPOSITION:      return "EXCEPTION_INVALID_DISPOSITION";
        case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "EXCEPTION_NONCONTINUABLE_EXCEPTION";
        case EXCEPTION_PRIV_INSTRUCTION:         return "EXCEPTION_PRIV_INSTRUCTION";
        case EXCEPTION_SINGLE_STEP:              return "EXCEPTION_SINGLE_STEP";
        case EXCEPTION_STACK_OVERFLOW:           return "EXCEPTION_STACK_OVERFLOW";
        case 0x20474343u:                        return "GCC_CPP_EXCEPTION";
        case 0xE06D7363u:                        return "CPP_TERMINATE";
        default:                                 return "UNKNOWN_EXCEPTION";
    }
}

const wchar_t* BaseFileName(const wchar_t* fullPath) {
    if (!fullPath) {
        return L"<unknown>";
    }
    const wchar_t* lastSep = nullptr;
    for (const wchar_t* p = fullPath; *p != L'\0'; ++p) {
        if (*p == L'\\' || *p == L'/') {
            lastSep = p;
        }
    }
    return lastSep ? (lastSep + 1) : fullPath;
}

void AppendFrameAddress(FixedAsciiBuffer& out, const void* addrPtr) {
    HMODULE hMod = nullptr;
    if (addrPtr &&
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(addrPtr),
                           &hMod) &&
        hMod != nullptr) {
        g_modulePathBuf[0] = L'\0';
        DWORD pathLen = GetModuleFileNameW(hMod, g_modulePathBuf, static_cast<DWORD>(kPathBufSize));
        const uintptr_t baseAddr = reinterpret_cast<uintptr_t>(hMod);
        const uintptr_t addr = reinterpret_cast<uintptr_t>(addrPtr);
        const uintptr_t offset = (addr >= baseAddr) ? (addr - baseAddr) : 0;
        if (pathLen > 0 && pathLen < kPathBufSize) {
            out.AppendWideAscii(BaseFileName(g_modulePathBuf));
        } else {
            out.AppendStr("<unknown>");
        }
        out.AppendStr(" + ");
        out.AppendHex(static_cast<uint64_t>(offset), 8);
        out.AppendStr(" (");
        out.AppendHex(static_cast<uint64_t>(addr), 16);
        out.AppendChar(')');
    } else {
        out.AppendHex(reinterpret_cast<uintptr_t>(addrPtr), 16);
    }
}

void AppendModuleInfo(FixedAsciiBuffer& out, const void* faultAddress) {
    HMODULE hMod = nullptr;
    if (faultAddress &&
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(faultAddress),
                           &hMod) &&
        hMod != nullptr) {
        g_modulePathBuf[0] = L'\0';
        DWORD pathLen = GetModuleFileNameW(hMod, g_modulePathBuf, static_cast<DWORD>(kPathBufSize));
        const uintptr_t baseAddr = reinterpret_cast<uintptr_t>(hMod);
        const uintptr_t addr = reinterpret_cast<uintptr_t>(faultAddress);
        const uintptr_t offset = (addr >= baseAddr) ? (addr - baseAddr) : 0;

        out.AppendStr("Module         : ");
        if (pathLen > 0 && pathLen < kPathBufSize) {
            out.AppendWideAscii(BaseFileName(g_modulePathBuf));
        } else {
            out.AppendStr("<unknown>");
        }
        out.AppendStr(" + ");
        out.AppendHex(static_cast<uint64_t>(offset), 8);
        out.AppendStr("\r\n");

        if (pathLen > 0 && pathLen < kPathBufSize) {
            out.AppendStr("Module Path    : ");
            out.AppendWideAscii(g_modulePathBuf);
            out.AppendStr("\r\n");
        }
        out.AppendStr("Module Base    : ");
        out.AppendHex(static_cast<uint64_t>(baseAddr), 16);
        out.AppendStr("\r\n");
    } else {
        out.AppendStr("Module         : <unresolved>\r\n");
    }
}

void AppendStackTrace(FixedAsciiBuffer& out) {
    out.AppendStr("Stack Trace:\r\n");
    const USHORT captured = RtlCaptureStackBackTrace(0, kMaxStackFrames, g_stackFrames, nullptr);
    if (captured == 0) {
        out.AppendStr("  (unavailable)\r\n");
        return;
    }
    for (USHORT i = 0; i < captured; ++i) {
        out.AppendStr("  #");
        out.AppendUInt(i, 2);
        out.AppendStr(" ");
        AppendFrameAddress(out, g_stackFrames[i]);
        out.AppendStr("\r\n");
    }
}

void AppendBreadcrumbs(FixedAsciiBuffer& out) {
    out.AppendStr("Breadcrumbs (last 16, oldest to newest):\r\n");

    const uint64_t totalWritten = g_breadcrumbWriteIndex.load(std::memory_order_acquire);
    if (totalWritten == 0) {
        out.AppendStr("  (none)\r\n");
        return;
    }

    const uint64_t count = totalWritten < kBreadcrumbCapacity ? totalWritten : kBreadcrumbCapacity;
    const uint64_t startIdx = totalWritten - count;

    for (uint64_t i = startIdx; i < totalWritten; ++i) {
        const BreadcrumbSlot& slot = g_breadcrumbs[i & kBreadcrumbMask];
        const uint64_t seq = slot.seq.load(std::memory_order_acquire);

        out.AppendStr("  [");
        out.AppendUInt(i + 1, 2);
        out.AppendStr("] +");
        out.AppendUInt(slot.tickMs, 1);
        out.AppendStr("ms : ");

        if (seq == 0) {
            out.AppendStr("<writing>");
        } else {
            for (size_t c = 0; c < kBreadcrumbTagSize - 1; ++c) {
                char ch = slot.tag[c];
                if (ch == '\0') {
                    break;
                }
                out.AppendChar((ch >= 0x20 && ch <= 0x7E) ? ch : '?');
            }
        }
        out.AppendStr("\r\n");
    }
}

void WriteCrashReportToDisk(const char* data, size_t size) {
    if (g_crashLogPath[0] == L'\0') {
        ResolveCrashLogPaths();
    } else if (g_crashDirPath[0] != L'\0') {
        CreateDirectoryW(g_crashDirPath, nullptr);
    }

    HANDLE hFile = CreateFileW(g_crashLogPath,
                               FILE_APPEND_DATA,
                               FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr,
                               OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL,
                               nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return;
    }

    DWORD written = 0;
    WriteFile(hFile, data, static_cast<DWORD>(size), &written, nullptr);
    FlushFileBuffers(hFile);
    CloseHandle(hFile);
}

void ShowCrashDialog() {
    g_msgBoxBuf[0] = L'\0';
    AppendWide(g_msgBoxBuf, kMsgBufSize,
               L"Earshot encountered an unexpected error and needs to close.\n\n"
               L"A crash diagnostic report has been saved to:\n");
    if (g_crashLogPath[0] != L'\0') {
        AppendWide(g_msgBoxBuf, kMsgBufSize, g_crashLogPath);
    } else {
        AppendWide(g_msgBoxBuf, kMsgBufSize, L"%AppData%\\Earshot\\crash.log");
    }

    MessageBoxW(nullptr,
                g_msgBoxBuf,
                L"Earshot - Crash Report",
                MB_OK | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
}

void HandleFatalCrash(const char* kind,
                      DWORD exceptionCode,
                      const void* faultAddress,
                      const EXCEPTION_POINTERS* exInfo,
                      const char* extraDetail) {
    g_crashInProgress.store(true, std::memory_order_release);
    if (g_crashHandlerActive.test_and_set(std::memory_order_acq_rel)) {
        return;
    }

    SYSTEMTIME st{};
    GetLocalTime(&st);

    FixedAsciiBuffer out(g_reportBuf, kReportBufSize);
    out.AppendStr("============================================================\r\n");
    out.AppendStr("Earshot v1.0 Crash Report\r\n");
    out.AppendStr("Timestamp      : ");
    out.AppendUInt(st.wYear, 4);
    out.AppendChar('-');
    out.AppendUInt(st.wMonth, 2);
    out.AppendChar('-');
    out.AppendUInt(st.wDay, 2);
    out.AppendChar(' ');
    out.AppendUInt(st.wHour, 2);
    out.AppendChar(':');
    out.AppendUInt(st.wMinute, 2);
    out.AppendChar(':');
    out.AppendUInt(st.wSecond, 2);
    out.AppendChar('.');
    out.AppendUInt(st.wMilliseconds, 3);
    out.AppendStr("\r\n");

    out.AppendStr("Kind           : ");
    out.AppendStr(kind ? kind : "Unknown");
    out.AppendStr("\r\n");

    out.AppendStr("Process / Tid  : PID=");
    out.AppendUInt(GetCurrentProcessId(), 1);
    out.AppendStr(" TID=");
    out.AppendUInt(GetCurrentThreadId(), 1);
    out.AppendStr("\r\n");

    out.AppendStr("Exception Code : ");
    out.AppendHex(static_cast<uint64_t>(exceptionCode), 8);
    if (exceptionCode != 0) {
        out.AppendStr(" (");
        out.AppendStr(ExceptionCodeToName(exceptionCode));
        out.AppendChar(')');
    }
    out.AppendStr("\r\n");

    if (extraDetail && extraDetail[0] != '\0') {
        out.AppendStr("Detail         : ");
        out.AppendStr(extraDetail);
        out.AppendStr("\r\n");
    }

    out.AppendStr("Fault Address  : ");
    out.AppendHex(reinterpret_cast<uintptr_t>(faultAddress), 16);
    out.AppendStr("\r\n");

    if (exInfo && exInfo->ExceptionRecord &&
        (exceptionCode == EXCEPTION_ACCESS_VIOLATION || exceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
        exInfo->ExceptionRecord->NumberParameters >= 2) {
        const ULONG_PTR op = exInfo->ExceptionRecord->ExceptionInformation[0];
        const ULONG_PTR target = exInfo->ExceptionRecord->ExceptionInformation[1];
        out.AppendStr("Access Info    : ");
        if (op == 0) {
            out.AppendStr("READ");
        } else if (op == 1) {
            out.AppendStr("WRITE");
        } else if (op == 8) {
            out.AppendStr("DEP_EXEC");
        } else {
            out.AppendUInt(static_cast<uint64_t>(op), 1);
        }
        out.AppendStr(" at ");
        out.AppendHex(static_cast<uint64_t>(target), 16);
        out.AppendStr("\r\n");
    }

    AppendModuleInfo(out, faultAddress);

#if defined(_M_X64) || defined(__x86_64__)
    if (exInfo && exInfo->ContextRecord) {
        out.AppendStr("Registers      : RIP=");
        out.AppendHex(exInfo->ContextRecord->Rip, 16);
        out.AppendStr(" RSP=");
        out.AppendHex(exInfo->ContextRecord->Rsp, 16);
        out.AppendStr(" RBP=");
        out.AppendHex(exInfo->ContextRecord->Rbp, 16);
        out.AppendStr("\r\n");
    }
#endif

    AppendStackTrace(out);
    AppendBreadcrumbs(out);
    out.AppendStr("============================================================\r\n\r\n");

    WriteCrashReportToDisk(out.Data(), out.Size());
    ShowCrashDialog();
}

LONG WINAPI UnhandledExceptionFilterProc(EXCEPTION_POINTERS* exInfo) {
    DWORD code = 0;
    const void* faultAddr = nullptr;
    if (exInfo && exInfo->ExceptionRecord) {
        code = exInfo->ExceptionRecord->ExceptionCode;
        faultAddr = exInfo->ExceptionRecord->ExceptionAddress;
    }

    HandleFatalCrash("Unhandled SEH Exception", code, faultAddr, exInfo, nullptr);
    TerminateProcess(GetCurrentProcess(), code != 0 ? code : 1u);
    return EXCEPTION_EXECUTE_HANDLER;
}

[[noreturn]] void TerminateHandlerProc() {
    const char* detail = nullptr;
    if (auto exPtr = std::current_exception()) {
        try {
            std::rethrow_exception(exPtr);
        } catch (const std::exception& ex) {
            detail = ex.what();
        } catch (...) {
            detail = "Unknown non-std C++ exception";
        }
    } else {
        detail = "std::terminate called without an active exception";
    }

    #ifdef _MSC_VER
    const void* callerAddr = _ReturnAddress();
#else
    const void* callerAddr = __builtin_return_address(0);
#endif
    HandleFatalCrash("C++ std::terminate", 0xE06D7363u, callerAddr, nullptr, detail);
    TerminateProcess(GetCurrentProcess(), 0xE06D7363u);
    #ifdef _MSC_VER
    __assume(0);
#else
    __builtin_unreachable();
#endif
}

}  // namespace

void InstallCrashGuard() {
    ULONG stackReserve = 32768;
    SetThreadStackGuarantee(&stackReserve);
    ResolveCrashLogPaths();
    SetUnhandledExceptionFilter(UnhandledExceptionFilterProc);
    std::set_terminate(TerminateHandlerProc);
}

bool IsCrashInProgress() {
    return g_crashInProgress.load(std::memory_order_acquire);
}

void LogBreadcrumb(const char* eventTag) {
    if (!eventTag) {
        eventTag = "<null>";
    }

    const uint64_t idx = g_breadcrumbWriteIndex.fetch_add(1, std::memory_order_acq_rel);
    BreadcrumbSlot& slot = g_breadcrumbs[idx & kBreadcrumbMask];

    // Mark slot in-progress so a concurrent crash reader sees a consistent state.
    slot.seq.store(0, std::memory_order_release);
    slot.tickMs = GetTickCount64();

    size_t i = 0;
    for (; i < kBreadcrumbTagSize - 1 && eventTag[i] != '\0'; ++i) {
        slot.tag[i] = eventTag[i];
    }
    slot.tag[i] = '\0';

    slot.seq.store(idx + 1, std::memory_order_release);
}

}  // namespace gt
