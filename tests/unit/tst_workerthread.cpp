// tst_workerthread -- core/WorkerThread keeps std::thread's contract. Stage 8 guide I-15 (A-122). What it is FOR is
// Windows' alone and is tests/platform/tst_threadstorage's.

#include "core/WorkerThread.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

using rawpage::core::WorkerThread;

TEST_CASE("a WorkerThread runs its body on another thread and join waits for it", "[workerthread][I-15]")
{
    WorkerThread none;
    CHECK_FALSE(none.joinable());

    std::thread::id ranOn;
    int done = 0;
    WorkerThread thread([&] {
        ranOn = std::this_thread::get_id();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        done = 1;
    });
    CHECK(thread.joinable());
    thread.join();
    CHECK(done == 1);
    CHECK(ranOn != std::thread::id{});
    CHECK(ranOn != std::this_thread::get_id());
    CHECK_FALSE(thread.joinable());

    // Started again in place, as a save's check and a merge are.
    thread = WorkerThread([&] { done = 2; });
    thread.join();
    CHECK(done == 2);
}

TEST_CASE("a WorkerThread moves while it runs, as a vector of them does", "[workerthread][I-15]")
{
    std::atomic<int> ran{0};
    std::vector<WorkerThread> threads;   // not reserved: it grows over running threads
    for (int i = 0; i < 9; ++i) threads.emplace_back([&ran] { ++ran; });
    for (WorkerThread& thread : threads) thread.join();
    CHECK(ran == 9);
}

// The body's own captures: a thread that kept them until somebody joined would keep a save's whole update.
TEST_CASE("a WorkerThread lets go of what its body holds when it ends and not when it is joined", "[workerthread][I-15]")
{
    std::promise<std::thread::id> released;
    std::future<std::thread::id>  releasedOn = released.get_future();
    auto held = std::shared_ptr<int>(new int(1), [&](int* value) {
        delete value;
        released.set_value(std::this_thread::get_id());
    });

    std::thread::id ranOn;
    WorkerThread thread([held = std::move(held), &ranOn] { ranOn = std::this_thread::get_id(); });
    CHECK(releasedOn.wait_for(std::chrono::seconds(10)) == std::future_status::ready);   // before the join
    thread.join();
    CHECK(releasedOn.get() == ranOn);
}
