// tests/platform/killprobe/StuckProcess -- WHAT A PROBE WAS DOING when it outlived its kill. Stage 8 guide I-40
// (`Stage8-SaveExport-Testing-Guide.md` §8): on CI run 49528150160 the print's work probe was alive 10 s after
// `QProcess::kill()` -- its state Running, Qt's error none -- mid-print, with nothing in its log or its standard error to
// say why. `QProcess::kill()` calls `TerminateProcess` and throws its answer away, and `TerminateProcess` only STARTS an
// end: a process whose thread is held in the kernel -- an I/O a driver does not cancel -- ends when that thread comes out.
// So this says, for a process the harness has given up waiting on, in this order:
//   * every thread's scheduler STATE and WAIT REASON, its kernel and user time and its context switches, from the system's
//     process list (`tests/support/NtProcessList.h`), read before anything touches a thread;
//   * every thread's user-mode STACK: suspended, its context walked by dbghelp's `StackWalk64` through the probe's own
//     modules' unwind tables, resumed; each frame as module!export+offset where the module exports a name near it (system
//     DLLs: ntdll's `Nt*` call is the one that entered the kernel) and module+offset otherwise -- our binaries' names are
//     DWARF, which dbghelp cannot read, and CI's binaries are gone by the time anyone reads its log;
//   * `TerminateProcess` called AGAIN, with its answer and `GetLastError` -- ERROR_ACCESS_DENIED is what Windows answers for a
//     process already being ended, success means the first call never took -- and the exit code it then reads.
// dbghelp is loaded lazily, as `app/CrashHandler.cpp` does, so no test target links it.
//
// FIRST READ ON CI, run 49613461329 (2026-12-15): the probe down to ONE thread, Ready -- runnable, not given a processor --
// with 0 ms of CPU, and `TerminateProcess` refused again with ERROR_ACCESS_DENIED: the kill had taken and the end waited on
// a processor, and the probe ended with the kill's code within the 2 s that follow. So each thread now says its PRIORITY
// (base and current) and how long it has been in its state, and the result says whether the process was ALREADY ENDING
// -- which the harness needs to grade a slow end as a kill: a second `TerminateProcess` that SUCCEEDS ends a probe the
// first never reached, with the same exit code, and must not pass for one.
//
// WHAT IT CANNOT SAY: the KERNEL stack -- which driver holds a thread -- needs a kernel debugger or a trace; the user-mode
// stack says what call went in. A thread already gone from user mode may refuse its context; that is said, with its error.

#ifndef RAWPAGE_TESTS_PLATFORM_KILLPROBE_STUCKPROCESS_H
#define RAWPAGE_TESTS_PLATFORM_KILLPROBE_STUCKPROCESS_H

#include "tests/support/NtProcessList.h"

#include <windows.h>
#include <dbghelp.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace rawpage::tests::killharness {

namespace stuck {

struct Dbghelp {
    using Initialize = BOOL(WINAPI*)(HANDLE, PCSTR, BOOL);
    using Cleanup = BOOL(WINAPI*)(HANDLE);
    using SetOptions = DWORD(WINAPI*)(DWORD);
    using Walk = BOOL(WINAPI*)(DWORD, HANDLE, HANDLE, LPSTACKFRAME64, PVOID, PREAD_PROCESS_MEMORY_ROUTINE64,
                               PFUNCTION_TABLE_ACCESS_ROUTINE64, PGET_MODULE_BASE_ROUTINE64, PTRANSLATE_ADDRESS_ROUTINE64);
    using FromAddr = BOOL(WINAPI*)(HANDLE, DWORD64, PDWORD64, PSYMBOL_INFO);
    using ModuleInfo = BOOL(WINAPI*)(HANDLE, DWORD64, PIMAGEHLP_MODULE64);

    Initialize initialize = nullptr;
    Cleanup cleanup = nullptr;
    SetOptions setOptions = nullptr;
    Walk walk = nullptr;
    PFUNCTION_TABLE_ACCESS_ROUTINE64 tableAccess = nullptr;
    PGET_MODULE_BASE_ROUTINE64 moduleBase = nullptr;
    FromAddr fromAddr = nullptr;
    ModuleInfo moduleInfo = nullptr;

    Dbghelp()
    {
        HMODULE dll = LoadLibraryW(L"dbghelp.dll");
        if (dll == nullptr) return;
        const auto get = [dll](const char* name) { return reinterpret_cast<void*>(GetProcAddress(dll, name)); };
        initialize = reinterpret_cast<Initialize>(get("SymInitialize"));
        cleanup = reinterpret_cast<Cleanup>(get("SymCleanup"));
        setOptions = reinterpret_cast<SetOptions>(get("SymSetOptions"));
        walk = reinterpret_cast<Walk>(get("StackWalk64"));
        tableAccess = reinterpret_cast<PFUNCTION_TABLE_ACCESS_ROUTINE64>(get("SymFunctionTableAccess64"));
        moduleBase = reinterpret_cast<PGET_MODULE_BASE_ROUTINE64>(get("SymGetModuleBase64"));
        fromAddr = reinterpret_cast<FromAddr>(get("SymFromAddr"));
        moduleInfo = reinterpret_cast<ModuleInfo>(get("SymGetModuleInfo64"));
    }
    bool usable() const
    {
        return initialize && cleanup && setOptions && walk && tableAccess && moduleBase && fromAddr && moduleInfo;
    }
};

inline std::string format(const char* pattern, ...) __attribute__((format(printf, 1, 2)));
inline std::string format(const char* pattern, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, pattern);
    std::vsnprintf(buffer, sizeof buffer, pattern, args);
    va_end(args);
    return buffer;
}

// One frame, as module!name+0xoff or module+0xoff.
inline std::string frameName(const Dbghelp& dbghelp, HANDLE process, DWORD64 address)
{
    IMAGEHLP_MODULE64 module{};
    module.SizeOfStruct = sizeof module;
    if (!dbghelp.moduleInfo(process, address, &module)) return format("0x%llx", static_cast<unsigned long long>(address));
    alignas(SYMBOL_INFO) char storage[sizeof(SYMBOL_INFO) + 256] = {};
    auto* symbol = reinterpret_cast<SYMBOL_INFO*>(storage);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = 255;
    DWORD64 displacement = 0;
    // An export's name only when the address is a few instructions into it -- an `Nt*` stub's `syscall` is at +0x14: a module
    // with no symbols names the nearest export below ANY address, and `KERNEL32!GetCurrentThreadId+0x9` or
    // `combase!RoCaptureErrorContext+0xcd1` (the control's, 2026-12-16) read as calls into exports when they are private code.
    if (dbghelp.fromAddr(process, address, &displacement, symbol) && displacement <= 0x40)
        return format("%s!%s+0x%llx", module.ModuleName, symbol->Name, static_cast<unsigned long long>(displacement));
    return format("%s+0x%llx", module.ModuleName, static_cast<unsigned long long>(address - module.BaseOfImage));
}

} // namespace stuck

struct StuckProcess {
    std::string text;            // everything said, for a FAIL or a WARN
    bool alreadyEnding = false;  // the second TerminateProcess refused with ERROR_ACCESS_DENIED: the first had taken
};

// The kernel's tick count, read from the page every process shares (KUSER_SHARED_DATA: TickCountQuad at 0x320, its
// multiplier at 0x004) -- the clock `SYSTEM_THREAD_INFORMATION.WaitTime` is stamped in when a thread changes state.
inline double msSinceTick(ULONG stamp)
{
    const auto* shared = reinterpret_cast<const volatile unsigned char*>(0x7FFE0000);
    const ULONG multiplier = *reinterpret_cast<const volatile ULONG*>(shared + 0x004);
    const ULONG now = *reinterpret_cast<const volatile ULONG*>(shared + 0x320);
    return static_cast<double>(static_cast<ULONG>(now - stamp)) * multiplier / (1u << 24);
}

// Everything above, for the process `pid`.
inline StuckProcess describeStuckProcess(DWORD pid, int mostFrames = 24)
{
    using stuck::format;
    StuckProcess result;
    std::string& out = result.text;
    out = format("the probe, pid %lu, outlived its kill:\n", static_cast<unsigned long>(pid));

    // 1. The threads as the scheduler sees them, before anything touches them.
    std::vector<DWORD> tids;
    {
        const nt::QuerySystemInformation query = nt::querySystemInformation();
        std::vector<unsigned char> buffer(1 << 20);
        ULONG needed = 0;
        LONG status = query ? query(nt::kSystemProcessInformation, buffer.data(), static_cast<ULONG>(buffer.size()), &needed) : -1;
        if (status == nt::kInfoLengthMismatch) {
            buffer.resize(static_cast<std::size_t>(needed) * 2);
            status = query(nt::kSystemProcessInformation, buffer.data(), static_cast<ULONG>(buffer.size()), &needed);
        }
        bool found = false;
        for (std::size_t at = 0; status >= 0;) {
            const auto* process = reinterpret_cast<const nt::ProcessInfo*>(buffer.data() + at);
            if (reinterpret_cast<std::uintptr_t>(process->uniqueProcessId) == pid) {
                found = true;
                out += format("  %lu thread(s), %.0f ms kernel and %.0f ms user in all\n", process->numberOfThreads,
                              process->kernelTime.QuadPart / 1e4, process->userTime.QuadPart / 1e4);
                const auto* threads = reinterpret_cast<const nt::ThreadInfo*>(buffer.data() + at + sizeof(nt::ProcessInfo));
                for (ULONG i = 0; i < process->numberOfThreads; ++i) {
                    const nt::ThreadInfo& thread = threads[i];
                    const auto tid = static_cast<DWORD>(reinterpret_cast<std::uintptr_t>(thread.uniqueThread));
                    tids.push_back(tid);
                    out += format("  thread %lu: %s/%s for %.0f ms, priority %ld (base %ld), %.0f ms kernel, %.0f ms user, "
                                  "%lu context switch(es)\n",
                                  static_cast<unsigned long>(tid), nt::stateName(static_cast<long>(thread.threadState)),
                                  thread.threadState == 5 ? nt::waitReasonName(static_cast<long>(thread.waitReason)) : "-",
                                  msSinceTick(thread.waitTime), static_cast<long>(thread.priority),
                                  static_cast<long>(thread.basePriority), thread.kernelTime.QuadPart / 1e4,
                                  thread.userTime.QuadPart / 1e4, thread.contextSwitches);
                }
                break;
            }
            if (process->nextEntryOffset == 0) break;
            at += process->nextEntryOffset;
        }
        if (!found) out += format("  not in the system's process list (status 0x%08lx)\n", static_cast<unsigned long>(status));
    }

    // 2. Each thread's user-mode stack.
    HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
    if (process == nullptr) {
        out += format("  OpenProcess failed, error %lu\n", GetLastError());
        return result;
    }
    static const stuck::Dbghelp dbghelp;
    if (!dbghelp.usable()) {
        out += "  dbghelp not usable: no stacks\n";
    } else {
        dbghelp.setOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        if (!dbghelp.initialize(process, nullptr, TRUE)) {
            out += format("  SymInitialize failed, error %lu: no stacks\n", GetLastError());
        } else {
            for (DWORD tid : tids) {
                out += format("  stack of %lu:", static_cast<unsigned long>(tid));
                HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
                if (thread == nullptr) {
                    out += format(" OpenThread failed, error %lu\n", GetLastError());
                    continue;
                }
                const bool suspended = SuspendThread(thread) != static_cast<DWORD>(-1);
                if (!suspended) out += format(" (SuspendThread failed, error %lu)", GetLastError());
                CONTEXT context{};
                context.ContextFlags = CONTEXT_FULL;
                if (!GetThreadContext(thread, &context)) {
                    out += format(" GetThreadContext failed, error %lu", GetLastError());
                } else {
                    STACKFRAME64 frame{};
                    frame.AddrPC.Offset = context.Rip;
                    frame.AddrPC.Mode = AddrModeFlat;
                    frame.AddrFrame.Offset = context.Rbp;
                    frame.AddrFrame.Mode = AddrModeFlat;
                    frame.AddrStack.Offset = context.Rsp;
                    frame.AddrStack.Mode = AddrModeFlat;
                    for (int depth = 0; depth < mostFrames; ++depth) {
                        if (!dbghelp.walk(IMAGE_FILE_MACHINE_AMD64, process, thread, &frame, &context, nullptr,
                                          dbghelp.tableAccess, dbghelp.moduleBase, nullptr)
                            || frame.AddrPC.Offset == 0)
                            break;
                        out += " " + stuck::frameName(dbghelp, process, frame.AddrPC.Offset);
                    }
                }
                if (suspended) ResumeThread(thread);
                CloseHandle(thread);
                out += "\n";
            }
            dbghelp.cleanup(process);
        }
    }

    // 3. TerminateProcess again, and what it says.
    const BOOL terminated = TerminateProcess(process, 0xf291);
    const DWORD terminateError = terminated ? 0 : GetLastError();
    result.alreadyEnding = !terminated && terminateError == ERROR_ACCESS_DENIED;
    const DWORD waited = WaitForSingleObject(process, 2000);
    DWORD code = 0;
    GetExitCodeProcess(process, &code);
    out += format("  TerminateProcess again: %s (error %lu); 2 s on it is %s, exit code 0x%lx\n",
                  terminated ? "succeeded" : "failed", static_cast<unsigned long>(terminateError),
                  waited == WAIT_OBJECT_0 ? "ended" : "still alive", static_cast<unsigned long>(code));
    CloseHandle(process);
    return result;
}

} // namespace rawpage::tests::killharness

#endif // RAWPAGE_TESTS_PLATFORM_KILLPROBE_STUCKPROCESS_H
