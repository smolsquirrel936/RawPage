// tests/support/NtProcessList -- the system's process list as ntdll lays it out on x64, and the names of a thread's state
// and wait reason. One copy for the two readers of a thread's scheduler state: `tests/bench/StallWatch.h` (Stage 8 guide
// I-14, the engine thread of the bench's own process) and `tests/platform/killprobe/StuckProcess.h` (I-40, a killed probe's
// every thread). `NtQuerySystemInformation(SystemProcessInformation)` is undocumented beyond its first fields, so the
// layouts are asserted by size: a Windows that moved them fails the build, not the reading.

#ifndef RAWPAGE_TESTS_SUPPORT_NTPROCESSLIST_H
#define RAWPAGE_TESTS_SUPPORT_NTPROCESSLIST_H

#include <windows.h>

namespace rawpage::tests::nt {

inline constexpr ULONG kSystemProcessInformation = 5;
inline constexpr LONG kInfoLengthMismatch = static_cast<LONG>(0xC0000004);   // STATUS_INFO_LENGTH_MISMATCH

// SYSTEM_THREAD_INFORMATION and SYSTEM_PROCESS_INFORMATION, x64.
struct ThreadInfo {
    LARGE_INTEGER kernelTime, userTime, createTime;   // 100 ns units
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

using QuerySystemInformation = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);

inline QuerySystemInformation querySystemInformation()
{
    static const auto query = reinterpret_cast<QuerySystemInformation>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
    return query;
}

inline const char* stateName(long state)
{
    static const char* const names[] = {"Initialized", "Ready", "Running", "Standby", "Terminated", "Waiting", "Transition",
                                        "DeferredReady", "GateWait", "WaitingForProcessInSwap"};
    return state >= 0 && state < 10 ? names[state] : "?";
}

inline const char* waitReasonName(long reason)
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

} // namespace rawpage::tests::nt

#endif // RAWPAGE_TESTS_SUPPORT_NTPROCESSLIST_H
