// tests/platform/killprobe/KillHarness -- starting a probe, killing it at a random instant OFF the timer tick, and reading
// what it said. Lifted 2026-12-14 out of `tests/platform/tst_recoverykill.cpp` (Stage 3 T9, Stage 4 guide I-30) when Stage 8
// guide A-110 gave it a second user, `tests/composition/tst_workkill.cpp`, whose probe composes the product -- one copy, so
// the off-tick sleep that I-30 cost a stage to find cannot be lost in the other.
//
// `QProcess::kill()` is `TerminateProcess` on Windows: no destructor, no crash handler, no flush on the way out.

#ifndef RAWPAGE_TESTS_PLATFORM_KILLPROBE_KILLHARNESS_H
#define RAWPAGE_TESTS_PLATFORM_KILLPROBE_KILLHARNESS_H

#include <catch2/catch_test_macros.hpp>

#include <QByteArray>
#include <QList>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <windows.h>

#include <memory>

namespace rawpage::tests::killharness {

// Starts `program` and waits for its "ready" line. With `discardStandardError` its standard error is thrown away: a probe
// that composes the product logs there, and a pipe nobody reads fills and stops the probe in the middle of what it was
// asked to do. Kept, it is what a probe that exits before it is ready is reported with.
inline std::unique_ptr<QProcess> startProbe(const QString& program, const QStringList& arguments, bool discardStandardError = false,
                                            int readyMs = 10000)
{
    auto probe = std::make_unique<QProcess>();
    probe->setProcessChannelMode(QProcess::SeparateChannels);
    if (discardStandardError) probe->setStandardErrorFile(QProcess::nullDevice());
    probe->start(program, arguments);
    REQUIRE(probe->waitForStarted(10000));
    QByteArray seen;
    while (!seen.contains("ready ")) {
        const bool more = probe->waitForReadyRead(readyMs);
        seen = probe->peek(1 << 20);
        if (probe->state() != QProcess::Running)
            FAIL("the probe exited before it was ready, code " << probe->exitCode() << ": " << seen.toStdString()
                                                               << probe->readAllStandardError().toStdString());
        REQUIRE(more);
    }
    return probe;
}

// Sleeps `us` microseconds OFF the system timer tick. `QThread::msleep` is `Sleep`, which wakes only on Windows' default
// 15.6 ms tick -- and so do the probes' dwells, so a kill after an msleep was PHASE-LOCKED to the probe: it arrived as a
// dwell ended, and a random delay chose which tick rather than which instant (S4 guide I-30). A high-resolution waitable
// timer (Windows 10 1803+) wakes within about a millisecond of the time asked for, whatever the tick.
inline void sleepOffTheTick(qint64 us)
{
    const HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    REQUIRE(timer != nullptr);
    LARGE_INTEGER due;
    due.QuadPart = -us * 10;                                 // relative, in 100 ns units
    REQUIRE(SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE));
    WaitForSingleObject(timer, INFINITE);
    CloseHandle(timer);
}

// Whether the probe has written `line` whole -- read with `peek`, so `killProbe` still collects every line.
inline bool hasWritten(QProcess& probe, const QByteArray& line)
{
    for (const QByteArray& seen : probe.peek(1 << 20).split('\n'))
        if (seen.trimmed() == line) return true;
    return false;
}

// Kills it and returns every line it managed to write. With an `anchor`, the delay runs from the probe's writing
// that line rather than from `ready`: a floor on how FAR the probe got -- a step number the case must see replayed
// -- is then reached on a runner of any speed, where a delay from `ready` alone reaches it only on a fast one
// (Stage 7 guide I-22: CI's runner replayed at most 4 steps in 400 ms, this machine 10).
//
// A probe works until it is killed, so one that ENDED BY ITSELF -- it failed, it was refused, it crashed -- is a red, said
// with its exit code and every line it wrote. Before Stage 8 guide I-40 (CI run 49315527401) one that ended before the
// kill failed `waitForFinished` with no word of why (Qt answers false for a process it has already seen end), and one
// that ended DURING the sleep, unseen, was graded as killed: a crash in the product read as a kill. `QProcess::kill()`
// ends the process with Qt's own code, 0xf291 (`qprocess_win.cpp`), so any other code is the probe's.
inline constexpr int kKilledExitCode = 0xf291;

inline QList<QByteArray> killProbe(QProcess& probe, qint64 afterUs, const QByteArray& anchor = {}, int anchorMs = 10000)
{
    const auto endedByItself = [&probe](const char* when) {
        FAIL("the probe ended by itself " << when << ", code " << probe.exitCode() << " (0x"
                                          << QString::number(static_cast<uint>(probe.exitCode()), 16).toStdString()
                                          << "), having written:\n" << probe.readAllStandardOutput().toStdString());
    };
    while (!anchor.isEmpty() && !hasWritten(probe, anchor)) {
        const bool more = probe.waitForReadyRead(anchorMs);
        if (probe.state() != QProcess::Running) endedByItself("before its anchor");
        REQUIRE(more);
    }
    if (probe.state() != QProcess::Running) endedByItself("before the kill");
    sleepOffTheTick(afterUs);
    probe.kill();                                            // TerminateProcess
    INFO("the probe's state " << probe.state() << ", error " << probe.error() << ": " << probe.errorString().toStdString());
    const bool finished = probe.waitForFinished(10000);
    if (!finished && probe.state() != QProcess::Running) endedByItself("before the kill");
    REQUIRE(finished);
    if (probe.exitCode() != kKilledExitCode) endedByItself("while the harness slept");
    QByteArray all = probe.readAllStandardOutput();
    QList<QByteArray> lines = all.split('\n');
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty())
        lines.removeLast();
    for (QByteArray& line : lines)
        line = line.trimmed();
    return lines;
}

// The number after `word` on a line that starts with it, else -1: `numberAfter("ack 12 sha=...", "ack")` is 12.
inline int numberAfter(const QByteArray& line, const QByteArray& word)
{
    if (!line.startsWith(word + ' '))
        return -1;
    return line.mid(word.size() + 1).split(' ').first().toInt();
}

} // namespace rawpage::tests::killharness

#endif // RAWPAGE_TESTS_PLATFORM_KILLPROBE_KILLHARNESS_H
