// tests/bench/StallWatch -- WHAT THE ENGINE THREAD WAS DOING while one of its jobs stalled. Stage 8 guide I-14
// (`Stage8-SaveExport-Testing-Guide.md` §8): twice `bench_pipeline --stage8` met an engine job of 180 … 690 ms that takes
// 0.27 ms, with its thread charged 0.0 ms of CPU over it -- not computing, so waiting, or ready and not scheduled -- and
// nothing in the bench, the event log or Process Lasso's log said which. A kernel trace would; it needs an elevated shell.
// This needs none: a process may read its OWN threads' scheduler state from the system's process list and suspend one of
// them to walk its stack.
//
// So, while a job runs: the engine thread calls `begin()` and `end()` around it (a lock no one else holds then, and a cycle
// count), and a watcher thread, every 5 ms off the timer tick, notices a job past 20 ms and takes a BASELINE, then a SAMPLE
// as it passes 50, 100, 200, 400 and 800 ms:
//   * the thread's STATE and WAIT REASON (`NtQuerySystemInformation(SystemProcessInformation)`, read before anything
//     touches the thread) -- Ready is a processor not given, Waiting says on what: a page in (WrPageIn, PageIn), a lock
//     (WrPushLock, WrResource, WrAlertByThreadId), an object (UserRequest, Executive), a call out of the process (WrLpcReply);
//   * its CONTEXT SWITCHES and the process's HARD FAULTS since the baseline, and its CYCLES since the job began
//     (`QueryThreadCycleTime`, which is not tick-granular as `GetThreadTimes` is);
//   * its STACK: suspended, its context unwound through each module's .pdata (`RtlLookupFunctionEntry`,
//     `RtlVirtualUnwind`) into a fixed array -- nothing is allocated while it is suspended, whose heap lock it may hold --
//     and resumed; each address is named as module+offset after, for `addr2line` against the binary that ran.
// A sample costs the engine thread one suspension of tens of microseconds, and only in a job already 50 ms late.
//
// WHAT IT CANNOT SAY: why the system did not run a Ready thread, or what holds a lock a Waiting one waits on -- the
// stack says which lock, the kernel's trace would say who. And a stall shorter than about 25 ms is not sampled.

#ifndef RAWPAGE_TESTS_BENCH_STALLWATCH_H
#define RAWPAGE_TESTS_BENCH_STALLWATCH_H

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace rawpage::bench {

class StallWatch {
public:
    static constexpr int kFrames = 32;
    struct Sample {
        double atMs = 0.0;               // into the job
        long state = -1, waitReason = -1;
        long contextSwitches = 0;        // since the baseline
        long hardFaults = 0;             // the process's, since the baseline
        double megacycles = 0.0;         // the thread's, since the job began
        std::vector<std::string> stack;  // module+offset, innermost first
    };
    struct Stall {
        std::string key;
        double ms = 0.0;
        double baselineAtMs = 0.0;
        std::vector<Sample> samples;
    };

    StallWatch() : buffer_(8u << 20), watcher_([this] { watch(); }) {}
    ~StallWatch()
    {
        stopping_ = true;
        watcher_.join();
        for (const auto& [tid, handle] : handles_) CloseHandle(handle);
    }
    StallWatch(const StallWatch&) = delete;
    StallWatch& operator=(const StallWatch&) = delete;

    // On the engine thread, around one job.
    void begin()
    {
        const DWORD tid = GetCurrentThreadId();
        HANDLE handle = handleFor(tid);
        ULONG64 cycles = 0;
        if (handle != nullptr) QueryThreadCycleTime(handle, &cycles);
        const std::lock_guard<std::mutex> lock(mutex_);
        running_ = true;
        ++job_;
        tid_ = tid;
        handle_ = handle;
        started_ = std::chrono::steady_clock::now();
        startCycles_ = cycles;
        current_ = Stall{};
        baseline_ = false;
        nextThreshold_ = 0;
    }
    void end(const std::string& key, double ms)
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        running_ = false;
        if (!current_.samples.empty()) {
            current_.key = key;
            current_.ms = ms;
            stalls_.push_back(std::move(current_));
        }
        current_ = Stall{};
    }

    std::vector<Stall> stalls() const
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        return stalls_;
    }

    static const char* stateName(long state)
    {
        static const char* const names[] = {"Initialized", "Ready", "Running", "Standby", "Terminated", "Waiting", "Transition",
                                            "DeferredReady", "GateWait", "WaitingForProcessInSwap"};
        return state >= 0 && state < 10 ? names[state] : "?";
    }
    static const char* waitReasonName(long reason)
    {
        static const char* const names[] = {
            "Executive", "FreePage", "PageIn", "PoolAllocation", "DelayExecution", "Suspended", "UserRequest", "WrExecutive",
            "WrFreePage", "WrPageIn", "WrPoolAllocation", "WrDelayExecution", "WrSuspended", "WrUserRequest", "WrEventPair",
            "WrQueue", "WrLpcReceive", "WrLpcReply", "WrVirtualMemory", "WrPageOut", "WrRendezvous", "WrKeyedEvent",
            "WrTerminated", "WrProcessInSwap", "WrCpuRateControl", "WrCalloutStack", "WrKernel", "WrResource", "WrPushLock",
            "WrMutex", "WrQuantumEnd", "WrDispatchInt", "WrPreempted", "WrYieldExecution", "WrFastMutex", "WrGuardedMutex",
            "WrRundown", "WrAlertByThreadId", "WrDeferredPreempt", "WrPhysicalFault"};
        return reason >= 0 && reason < static_cast<long>(sizeof(names) / sizeof(names[0])) ? names[reason] : "?";
    }

    // Every stall, its samples and their stacks, indented under a bench column.
    static void print(const std::vector<Stall>& stalls, int most = 4)
    {
        int shown = 0;
        for (const Stall& stall : stalls) {
            if (shown++ >= most) {
                std::printf("        ... %zu more stalled job(s)\n", stalls.size() - static_cast<std::size_t>(most));
                break;
            }
            std::printf("      STALL      engine job %.1f ms (%s), baseline at %.0f ms:\n", stall.ms, stall.key.c_str(), stall.baselineAtMs);
            for (const Sample& sample : stall.samples) {
                std::printf("        at %4.0f ms: %s/%s, %+ld context switch(es), %+ld hard fault(s), %.2f Mcycles since it began; stack:",
                            sample.atMs, stateName(sample.state), sample.state == 5 ? waitReasonName(sample.waitReason) : "-",
                            sample.contextSwitches, sample.hardFaults, sample.megacycles);
                for (const std::string& frame : sample.stack) std::printf(" %s", frame.c_str());
                std::printf("\n");
            }
        }
    }

private:
    // The system's process list, x64 layout (ntdll's SYSTEM_PROCESS_INFORMATION and SYSTEM_THREAD_INFORMATION).
    struct ThreadInfo {
        LARGE_INTEGER kernelTime, userTime, createTime;
        ULONG waitTime;
        PVOID startAddress;
        HANDLE uniqueProcess, uniqueThread;
        LONG priority, basePriority;
        ULONG contextSwitches, threadState, waitReason;
    };
    struct ProcessInfo {
        ULONG nextEntryOffset, numberOfThreads;
        LARGE_INTEGER workingSetPrivateSize;
        ULONG hardFaultCount, numberOfThreadsHighWatermark;
        ULONGLONG cycleTime;
        LARGE_INTEGER createTime, userTime, kernelTime;
        USHORT nameLength, nameMaximumLength;
        PWSTR nameBuffer;
        LONG basePriority;
        HANDLE uniqueProcessId;
        BYTE rest[0x100 - 0x58];   // to the threads, at 0x100
    };
    static_assert(sizeof(ThreadInfo) == 0x50, "SYSTEM_THREAD_INFORMATION is 0x50 bytes on x64");
    static_assert(sizeof(ProcessInfo) == 0x100, "the threads follow SYSTEM_PROCESS_INFORMATION at 0x100 on x64");

    struct Snapshot {
        bool found = false;
        long state = -1, waitReason = -1, contextSwitches = 0, hardFaults = 0;
    };

    Snapshot snapshot(DWORD tid)
    {
        using Query = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
        static const auto query = reinterpret_cast<Query>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
        Snapshot out;
        if (query == nullptr) return out;
        ULONG needed = 0;
        LONG status = query(5, buffer_.data(), static_cast<ULONG>(buffer_.size()), &needed);
        if (status == static_cast<LONG>(0xC0000004)) {   // STATUS_INFO_LENGTH_MISMATCH
            buffer_.resize(static_cast<std::size_t>(needed) * 2);
            status = query(5, buffer_.data(), static_cast<ULONG>(buffer_.size()), &needed);
        }
        if (status < 0) return out;
        const auto self = static_cast<std::uintptr_t>(GetCurrentProcessId());
        std::size_t at = 0;
        for (;;) {
            const auto* process = reinterpret_cast<const ProcessInfo*>(buffer_.data() + at);
            if (reinterpret_cast<std::uintptr_t>(process->uniqueProcessId) == self) {
                out.hardFaults = static_cast<long>(process->hardFaultCount);
                const auto* threads = reinterpret_cast<const ThreadInfo*>(buffer_.data() + at + sizeof(ProcessInfo));
                for (ULONG i = 0; i < process->numberOfThreads; ++i) {
                    if (reinterpret_cast<std::uintptr_t>(threads[i].uniqueThread) != tid) continue;
                    out.found = true;
                    out.state = static_cast<long>(threads[i].threadState);
                    out.waitReason = static_cast<long>(threads[i].waitReason);
                    out.contextSwitches = static_cast<long>(threads[i].contextSwitches);
                }
                return out;
            }
            if (process->nextEntryOffset == 0) return out;
            at += process->nextEntryOffset;
        }
    }

    HANDLE handleFor(DWORD tid)
    {
        const std::lock_guard<std::mutex> lock(handlesMutex_);
        for (const auto& [known, handle] : handles_)
            if (known == tid) return handle;
        HANDLE handle = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
        handles_.emplace_back(tid, handle);
        return handle;
    }

    // Suspended, unwound into `frames`, resumed. Nothing allocated in between.
    static int walk(HANDLE thread, std::array<std::uintptr_t, kFrames>& frames)
    {
        if (SuspendThread(thread) == static_cast<DWORD>(-1)) return 0;
        int n = 0;
        CONTEXT context{};
        context.ContextFlags = CONTEXT_FULL;
        if (GetThreadContext(thread, &context)) {
            while (n < kFrames && context.Rip != 0) {
                frames[static_cast<std::size_t>(n++)] = static_cast<std::uintptr_t>(context.Rip);
                DWORD64 imageBase = 0;
                PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);
                if (function == nullptr) {   // a leaf: its return address is where the stack points
                    if (context.Rsp == 0) break;
                    context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
                    context.Rsp += 8;
                } else {
                    PVOID handlerData = nullptr;
                    DWORD64 establisher = 0;
                    RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, function, &context, &handlerData, &establisher, nullptr);
                }
            }
        }
        ResumeThread(thread);
        return n;
    }

    static std::string nameOf(std::uintptr_t address)
    {
        HMODULE module = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                reinterpret_cast<LPCWSTR>(address), &module))
            return "?+0x" + hex(address);
        wchar_t path[MAX_PATH] = L"";
        const DWORD length = GetModuleFileNameW(module, path, MAX_PATH);
        const wchar_t* base = path;
        for (DWORD i = 0; i < length; ++i)
            if (path[i] == L'\\' || path[i] == L'/') base = path + i + 1;
        char name[MAX_PATH] = "";
        WideCharToMultiByte(CP_UTF8, 0, base, -1, name, sizeof name, nullptr, nullptr);
        return std::string(name) + "+0x" + hex(address - reinterpret_cast<std::uintptr_t>(module));
    }
    static std::string hex(std::uintptr_t value)
    {
        char text[24];
        std::snprintf(text, sizeof text, "%llx", static_cast<unsigned long long>(value));
        return text;
    }

    void watch()
    {
        static constexpr double kThresholds[] = {50.0, 100.0, 200.0, 400.0, 800.0};
        const HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        std::array<std::uintptr_t, kFrames> frames{};
        while (!stopping_) {
            if (timer != nullptr) {
                LARGE_INTEGER due;
                due.QuadPart = -5 * 10000;   // 5 ms
                SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
                WaitForSingleObject(timer, INFINITE);
            } else {
                Sleep(5);
            }
            DWORD tid = 0;
            std::uint64_t job = 0;
            HANDLE handle = nullptr;
            double ms = 0.0;
            ULONG64 startCycles = 0;
            bool takeBaseline = false;
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                if (!running_ || handle_ == nullptr) continue;
                ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started_).count();
                if (!baseline_) {
                    if (ms < 20.0) continue;
                    takeBaseline = true;
                } else if (nextThreshold_ >= 5 || ms < kThresholds[nextThreshold_]) {
                    continue;
                }
                tid = tid_;
                job = job_;
                handle = handle_;
                startCycles = startCycles_;
            }
            const Snapshot now = snapshot(tid);
            if (takeBaseline) {
                const std::lock_guard<std::mutex> lock(mutex_);
                if (!running_ || job_ != job) continue;
                baseline_ = true;
                baselineSwitches_ = now.contextSwitches;
                baselineFaults_ = now.hardFaults;
                current_.baselineAtMs = ms;
                continue;
            }
            ULONG64 cycles = 0;
            QueryThreadCycleTime(handle, &cycles);
            const int n = walk(handle, frames);
            Sample sample;
            sample.atMs = ms;
            sample.state = now.state;
            sample.waitReason = now.waitReason;
            sample.megacycles = static_cast<double>(cycles - startCycles) / 1e6;
            for (int i = 0; i < n; ++i) sample.stack.push_back(nameOf(frames[static_cast<std::size_t>(i)]));
            const std::lock_guard<std::mutex> lock(mutex_);
            if (!running_ || job_ != job) continue;   // the job ended while it was sampled: the sample is of the next
            sample.contextSwitches = now.contextSwitches - baselineSwitches_;
            sample.hardFaults = now.hardFaults - baselineFaults_;
            current_.samples.push_back(std::move(sample));
            while (nextThreshold_ < 5 && ms >= kThresholds[nextThreshold_]) ++nextThreshold_;
        }
        if (timer != nullptr) CloseHandle(timer);
    }

    std::vector<unsigned char> buffer_;
    mutable std::mutex mutex_;
    bool running_ = false;
    DWORD tid_ = 0;
    std::uint64_t job_ = 0;
    HANDLE handle_ = nullptr;
    std::chrono::steady_clock::time_point started_;
    ULONG64 startCycles_ = 0;
    bool baseline_ = false;
    long baselineSwitches_ = 0, baselineFaults_ = 0;
    int nextThreshold_ = 0;
    Stall current_;
    std::vector<Stall> stalls_;
    std::mutex handlesMutex_;
    std::vector<std::pair<DWORD, HANDLE>> handles_;
    std::atomic<bool> stopping_{false};
    std::thread watcher_;   // LAST: started once everything it reads is built
};

} // namespace rawpage::bench

#endif // RAWPAGE_TESTS_BENCH_STALLWATCH_H
