// core/WorkerThread.h -- the one kind of thread the product starts for itself. Stage 8 guide I-15.
//
// WHY NOT std::thread. With this toolchain (GCC 13.1.0, MinGW) it is a winpthreads thread, and winpthreads gives back the
// thread's `thread_local` storage -- everybody's: libgcc keeps one list for the whole process -- BEFORE Windows tells any
// DLL that the thread is ending. `Qt6Core.dll` destroys its own `thread_local` objects when it is told, and by then they are
// gone: what it kept of the thread comes back as new, empty storage whose null pointer it follows, and a regular
// expression's stack is read where it was freed. On a thread Windows itself started, which is what a QThread is, the DLLs
// are told first and the storage goes last: libwinpthread-1.dll was loaded before Qt6Core.dll, so it is told after it.
// Measured 2026-12-05 (tests/platform/tst_threadstorage): every std::thread that had asked Qt for its thread faulted as it
// ended, 300 of 300 with nothing done to the heap, and none of these.
//
// NOBODY SAW IT because Windows calls those destructors inside its own exception guard, and the fault ends there with
// whatever the DLL had left to destroy; `gdb` stops on it because a debugger is told of an exception first.
//
// WHAT IT IS NOT: a cure for a `thread_local` object of OUR OWN with a destructor (convention 26, Implementation-Plan.md
// §1.5). The program is told after every DLL, so its storage is gone first on any thread.
//
// The interface is std::thread's, and so are its rules: a thread is joined before this is destroyed or assigned to, or the
// program ends. `layer-lint` (`bare-std-thread`) refuses a std::thread in every layer.

#ifndef RAWPAGE_CORE_WORKERTHREAD_H
#define RAWPAGE_CORE_WORKERTHREAD_H

#include <QThread>

#include <exception>
#include <memory>
#include <system_error>
#include <type_traits>
#include <utility>

namespace rawpage::core {

class WorkerThread {
public:
    WorkerThread() noexcept = default;

    template <typename Body>
        requires(!std::is_same_v<std::remove_cvref_t<Body>, WorkerThread>)
    explicit WorkerThread(Body&& body) : thread_(std::make_unique<Running<std::decay_t<Body>>>(std::forward<Body>(body)))
    {
        start();
    }

    WorkerThread(WorkerThread&&) noexcept = default;
    WorkerThread& operator=(WorkerThread&& other) noexcept
    {
        if (joinable()) std::terminate();
        thread_ = std::move(other.thread_);
        return *this;
    }
    WorkerThread(const WorkerThread&) = delete;
    WorkerThread& operator=(const WorkerThread&) = delete;

    ~WorkerThread()
    {
        if (joinable()) std::terminate();
    }

    bool joinable() const noexcept { return thread_ != nullptr; }

    // Everything the body did happens before this returns.
    void join()
    {
        thread_->wait();
        thread_.reset();
    }

private:
    void start();   // or std::system_error, as std::thread's constructor

    template <typename Body>
    class Running final : public QThread {
    public:
        template <typename From>
        explicit Running(From&& body) : body_(std::forward<From>(body)) {}

    private:
        // MOVED OUT, so that what the body holds is let go of on its own thread and when it ends, as std::thread does --
        // not whenever somebody joins: a save's check holds the whole update it read.
        void run() override
        {
            Body body(std::move(body_));
            body();
        }

        Body body_;
    };

    std::unique_ptr<QThread> thread_;
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_WORKERTHREAD_H
