// tst_threadstorage -- what a thread leaves behind as it ends. Stage 8 guide I-15 (A-122), convention 26.
//
// HERE and not in tests/unit because the subject is Windows' order of ending a thread; what core/WorkerThread does on every
// system is tests/unit/tst_workerthread's. Each kind of fault is made on purpose first, or a count of none would say nothing.

#include "core/WorkerThread.h"
#include "tests/support/ThreadStorageCheck.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QRegularExpression>
#include <QString>
#include <QThread>

#include <windows.h>

#include <thread>

using rawpage::core::WorkerThread;
using rawpage::tests::expectThreadStorageFaults;
using rawpage::tests::threadStorageFaults;
using rawpage::tests::threadStorageFreed;

namespace {

constexpr int kThreads = 25;

void askQtOfItsThread() { (void)QThread::currentThread(); }

void matchExpression()
{
    const QRegularExpression expression(QStringLiteral("^(a|b)+c$"));
    for (int i = 0; i < 200; ++i) (void)expression.match(QStringLiteral("ababababc"));   // enough that Qt compiles it
}

// What a kept QByteArray or a shared pointer is: a destructor that first looks where a pointer points.
struct Held {
    int* number = new int(7);
    ~Held()
    {
        if (*static_cast<volatile int*>(number) != 0) delete number;
    }
};

void holdOneOfOurOwn()
{
    static thread_local Held held;
    *held.number += 1;
}

struct Ended {
    long freed;
    long faults;
};

template <typename Thread>
Ended endThreads(void (*body)())
{
    const long freed = threadStorageFreed();
    const long faults = threadStorageFaults();
    for (int i = 0; i < kThreads; ++i) {
        Thread thread(body);
        thread.join();
    }
    // QThread may say it has finished a moment before Windows has ended it, and the storage goes last.
    Sleep(50);
    return {threadStorageFreed() - freed, threadStorageFaults() - faults};
}

} // namespace

TEST_CASE("a WorkerThread ends without Qt reading its freed storage and a std::thread does not", "[threadstorage][I-15]")
{
    void (*const body)() = GENERATE(&askQtOfItsThread, &matchExpression);

    // THE CONTROL: the fault is real here, and the check sees it.
    const Ended plain = endThreads<std::thread>(body);
    expectThreadStorageFaults(plain.faults);
    CHECK(plain.freed >= kThreads);
    CHECK(plain.faults == kThreads);

    const Ended ours = endThreads<WorkerThread>(body);
    CHECK(ours.freed >= kThreads);
    CHECK(ours.faults == 0);
}

// Convention 26: what WorkerThread does NOT cure, and the only case that would have caught I-11's first form.
TEST_CASE("a thread_local of our own with a destructor is caught on either kind of thread", "[threadstorage][I-15]")
{
    const Ended plain = endThreads<std::thread>(&holdOneOfOurOwn);
    expectThreadStorageFaults(plain.faults);
    CHECK(plain.faults == kThreads);

    const Ended ours = endThreads<WorkerThread>(&holdOneOfOurOwn);
    expectThreadStorageFaults(ours.faults);
    CHECK(ours.faults == kThreads);
}
