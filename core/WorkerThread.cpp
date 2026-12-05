// core/WorkerThread -- what its QThread is given before it starts. The header says what the class is for.

#include "core/WorkerThread.h"

#ifdef Q_OS_WIN
#include <QAbstractEventDispatcher>
#endif

namespace rawpage::core {
namespace {

#ifdef Q_OS_WIN
// A DISPATCHER THAT DISPATCHES NOTHING. A QThread without one is given Qt's for Windows, which makes a hidden window: 0.8 ms
// before the body runs and 0.5 after it, against 0.04 and 0.02 with this, which is what a std::thread takes (measured
// 2026-12-05, medians of 2,000). A save's check starts a thread for every command, and the first screen of a scheduler waited
// for its worker. None of these threads runs an event loop; one that did would find no timer, no socket and no posted event.
class NoDispatcher final : public QAbstractEventDispatcherV2 {
public:
    bool processEvents(QEventLoop::ProcessEventsFlags) override { return false; }
    void registerSocketNotifier(QSocketNotifier*) override {}
    void unregisterSocketNotifier(QSocketNotifier*) override {}
    void registerTimer(Qt::TimerId, Duration, Qt::TimerType, QObject*) override {}
    bool unregisterTimer(Qt::TimerId) override { return false; }
    bool unregisterTimers(QObject*) override { return false; }
    QList<TimerInfoV2> timersForObject(QObject*) const override { return {}; }
    Duration remainingTime(Qt::TimerId) const override { return Duration(-1); }
    void wakeUp() override {}
    void interrupt() override {}
};
#endif

} // namespace

void WorkerThread::start()
{
    // On Windows only, where the cost is and where the Qt is the one this project pins: the class is Qt 6.8's, and the
    // portable jobs build against the distribution's 6.4 (convention 24).
#ifdef Q_OS_WIN
    thread_->setEventDispatcher(new NoDispatcher);   // the thread's from here
#endif
    thread_->start();
    // QThread answers a thread the system would not start with a warning and nothing else, and whoever waits for this one's
    // work would wait for ever. std::thread throws, and so does this.
    if (!thread_->isRunning() && !thread_->isFinished())
        throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
}

} // namespace rawpage::core
