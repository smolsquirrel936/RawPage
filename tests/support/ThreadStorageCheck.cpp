#include "tests/support/ThreadStorageCheck.h"

#include <catch2/catch_test_case_info.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include <windows.h>

#include <malloc.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace rawpage::tests {
namespace {

// Set, by Windows' own per-thread slot, on a thread that has given storage back -- which is a thread that is ending.
DWORD g_ending = TLS_OUT_OF_INDEXES;

std::atomic<long> g_freed{0};
std::atomic<long> g_faults{0};
std::atomic<long> g_expected{0};

std::mutex  g_caseMutex;
std::string g_case;       // the case running now
std::string g_firstCase;  // the one running when the first unexpected fault was noticed

// WRITTEN OVER AND KEPT, not freed: the heap would put its own links, or another block, where a destructor is about to
// look, and a small object then corrupted the heap instead of faulting. A few hundred bytes a thread, in a test.
void writeOverAndKeep(void* block)
{
    if (block == nullptr) return;
    std::memset(block, 0xDD, _msize(block));
    g_freed.fetch_add(1);
    TlsSetValue(g_ending, &g_ending);
}

// ANY fault of a thread that is ending, whatever the address: 0xDDDD... reports as ~0, and Qt's own comes of the storage
// libgcc makes AGAIN, empty, for a destructor that asks after it was given back -- a null pointer, followed.
LONG CALLBACK onException(EXCEPTION_POINTERS* exception)
{
    const EXCEPTION_RECORD& record = *exception->ExceptionRecord;
    if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && TlsGetValue(g_ending) != nullptr) g_faults.fetch_add(1);
    return EXCEPTION_CONTINUE_SEARCH;
}

// libgcc_s_seh-1.dll's import of `free`, pointed at ours. False when there is none to point.
bool writeOverWhatIsFreed()
{
    g_ending = TlsAlloc();
    auto* const base = reinterpret_cast<BYTE*>(GetModuleHandleW(L"libgcc_s_seh-1.dll"));
    if (base == nullptr) return false;
    const auto* const headers =
        reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const DWORD table = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    for (auto* from = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + table); from->Name != 0; ++from) {
        const auto* name = reinterpret_cast<IMAGE_THUNK_DATA*>(base + from->OriginalFirstThunk);
        auto*       slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + from->FirstThunk);
        for (; name->u1.AddressOfData != 0; ++name, ++slot) {
            if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal)) continue;
            const auto* const imported = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + name->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(imported->Name), "free") != 0) continue;
            DWORD protection = 0;
            if (!VirtualProtect(&slot->u1.Function, sizeof slot->u1.Function, PAGE_READWRITE, &protection)) return false;
            slot->u1.Function = reinterpret_cast<ULONGLONG>(&writeOverAndKeep);
            VirtualProtect(&slot->u1.Function, sizeof slot->u1.Function, protection, &protection);
            return true;
        }
    }
    return false;
}

// At exit, so that Catch2 has reported and the last case's threads have ended.
void judge()
{
    const long unexpected = g_faults.load() - g_expected.load();
    if (unexpected == 0) return;
    std::fprintf(stderr,
                 "\nTHREAD STORAGE READ AFTER IT WAS FREED: %ld time(s) more than expected, first noticed in or after \"%s\".\n"
                 "A std::thread that used Qt (start it as core::WorkerThread, Stage 8 guide I-15), or a thread_local object "
                 "with a destructor (convention 26).\n",
                 unexpected, g_firstCase.c_str());
    std::fflush(stderr);
    std::fflush(stdout);
    std::_Exit(1);
}

class ThreadStorageListener : public Catch::EventListenerBase {
public:
    using Catch::EventListenerBase::EventListenerBase;

    void testRunStarting(const Catch::TestRunInfo&) override
    {
        if (!writeOverWhatIsFreed()) {
            std::fprintf(stderr, "ThreadStorageCheck: libgcc_s_seh-1.dll imports no free to watch\n");
            std::exit(1);
        }
        AddVectoredExceptionHandler(1, &onException);
        std::atexit(&judge);
    }

    void testCaseStarting(const Catch::TestCaseInfo& info) override
    {
        noteFirst();   // a thread of the case before may have ended after it
        const std::lock_guard<std::mutex> lock(g_caseMutex);
        g_case = info.name;
    }

    void testCaseEnded(const Catch::TestCaseStats&) override { noteFirst(); }

private:
    static void noteFirst()
    {
        const std::lock_guard<std::mutex> lock(g_caseMutex);
        if (g_firstCase.empty() && g_faults.load() != g_expected.load()) g_firstCase = g_case;
    }
};

} // namespace

long threadStorageFreed() { return g_freed.load(); }
long threadStorageFaults() { return g_faults.load(); }
void expectThreadStorageFaults(long count) { g_expected.fetch_add(count); }

} // namespace rawpage::tests

CATCH_REGISTER_LISTENER(rawpage::tests::ThreadStorageListener)
