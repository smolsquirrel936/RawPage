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
#include <QElapsedTimer>
#include <QFile>
#include <QList>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QVariant>

#include "tests/platform/killprobe/StuckProcess.h"

#include <windows.h>

#include <algorithm>
#include <iostream>
#include <memory>
#include <string>

namespace rawpage::tests::killharness {

// The property naming the file a probe's standard error goes to, read by `killProbe` when the probe ends by itself.
inline constexpr char kStandardErrorFileProperty[] = "rawpage.killharness.stderrFile";

// The last `lines` lines of the probe's standard-error file, if it has one -- what the product logged before it ended.
inline std::string standardErrorTail(const QProcess& probe, int lines = 40)
{
    const QString path = probe.property(kStandardErrorFileProperty).toString();
    if (path.isEmpty()) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return "(its log " + path.toStdString() + " could not be read)\n";
    QList<QByteArray> all = file.readAll().split('\n');
    while (!all.isEmpty() && all.last().trimmed().isEmpty()) all.removeLast();
    std::string tail = "the last " + std::to_string(std::min<qsizetype>(lines, all.size())) + " line(s) of its log:\n";
    for (qsizetype i = std::max<qsizetype>(0, all.size() - lines); i < all.size(); ++i) tail += all[i].trimmed().toStdString() + "\n";
    return tail;
}

// Starts `program` and waits for its "ready" line. With a `standardErrorFile` its standard error goes to that file: a probe
// that composes the product logs there, and a pipe nobody reads fills and stops the probe in the middle of what it was
// asked to do. Until Stage 8 guide I-40 it was thrown away, and a probe that ended by itself took the product's own word
// of why with it; that file's tail is now part of the report. With none, the pipe is kept, and is what a probe that exits
// before it is ready is reported with.
inline std::unique_ptr<QProcess> startProbe(const QString& program, const QStringList& arguments, const QString& standardErrorFile = {},
                                            int readyMs = 10000)
{
    auto probe = std::make_unique<QProcess>();
    probe->setProcessChannelMode(QProcess::SeparateChannels);
    if (!standardErrorFile.isEmpty()) {
        probe->setStandardErrorFile(standardErrorFile);
        probe->setProperty(kStandardErrorFileProperty, standardErrorFile);
    }
    probe->start(program, arguments);
    REQUIRE(probe->waitForStarted(10000));
    QByteArray seen;
    while (!seen.contains("ready ")) {
        const bool more = probe->waitForReadyRead(readyMs);
        seen = probe->peek(1 << 20);
        if (probe->state() != QProcess::Running)
            FAIL("the probe exited before it was ready, code " << probe->exitCode() << ": " << seen.toStdString()
                                                               << probe->readAllStandardError().toStdString() << standardErrorTail(*probe));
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

// Raises a KILLED probe's priority class to above normal, so its end does not wait on a busy machine. Stage 8 guide I-40,
// found 2026-12-27: a killed process ends when its LAST thread has run the process's teardown in the kernel, at that
// thread's own priority -- and a probe that has printed holds a thread of `jscript9Legacy.dll` at BELOW NORMAL (relative
// -1), started by the default printer's driver, which `QPrinter`'s constructor opens (*Microsoft Print to PDF*:
// `PrintConfig.dll` evaluates its constraints in JScript). On a machine whose every processor is busy at normal priority
// that thread runs only when Windows' balance-set manager lifts a thread starved for about 4 s: the print case's kills,
// with 40 spinners on 32 processors, ended 0.7 ... 11.6 s after the kill against 50 ... 68 ms idle, and one read as CI's
// did -- one thread left, Ready, priority 7, base 7, ended by 11.6 s with the kill's code. CI's priority 5 is that thread in
// a process of the below-normal class. Above normal, it outranks every thread of the normal class and the below-normal.
// Called AFTER `TerminateProcess`, so nothing the probe does before the kill runs at the raised priority. Returns
// GetLastError when the call fails, 0 when it took.
inline DWORD hurryTheEnd(qint64 pid)
{
    const HANDLE process = OpenProcess(PROCESS_SET_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (process == nullptr) return GetLastError();
    const DWORD error = SetPriorityClass(process, ABOVE_NORMAL_PRIORITY_CLASS) ? 0 : GetLastError();
    CloseHandle(process);
    return error;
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
// A killed probe is waited on this long before it is described, and graded killed only if it has ended by the second
// (Stage 8 guide I-40: CI's runner once took between 10 and 12 s to end a probe whose kill had taken).
inline constexpr int kKillEndsWithinMs = 10000;
inline constexpr qint64 kKillEndsByMs = 60000;

inline QList<QByteArray> killProbe(QProcess& probe, qint64 afterUs, const QByteArray& anchor = {}, int anchorMs = 10000)
{
    const auto endedByItself = [&probe](const char* when) {
        FAIL("the probe ended by itself " << when << ", code " << probe.exitCode() << " (0x"
                                          << QString::number(static_cast<uint>(probe.exitCode()), 16).toStdString()
                                          << "), having written:\n" << probe.readAllStandardOutput().toStdString()
                                          << standardErrorTail(probe));
    };
    while (!anchor.isEmpty() && !hasWritten(probe, anchor)) {
        const bool more = probe.waitForReadyRead(anchorMs);
        if (probe.state() != QProcess::Running) endedByItself("before its anchor");
        REQUIRE(more);
    }
    if (probe.state() != QProcess::Running) endedByItself("before the kill");
    sleepOffTheTick(afterUs);
    QElapsedTimer sinceKill;
    sinceKill.start();
    const qint64 pid = probe.processId();
    probe.kill();                                            // TerminateProcess
    const DWORD hurried = hurryTheEnd(pid);                  // I-40: its teardown outranks a busy machine
    INFO("the probe's state " << probe.state() << ", error " << probe.error() << ": " << probe.errorString().toStdString());
    const bool finished = probe.waitForFinished(kKillEndsWithinMs);
    if (!finished && probe.state() != QProcess::Running) endedByItself("before the kill");
    INFO(standardErrorTail(probe));
    // ALIVE 10 s after its kill (Stage 8 guide I-40): what its threads were doing, `TerminateProcess` asked again, and whether
    // it ends by 60 s after the kill -- `StuckProcess.h` says why each. CI run 49613461329 read it: the kill HAD taken, one
    // thread left, Ready and never given a processor on a loaded runner, the probe ending with the kill's code within 12 s --
    // the print driver's below-normal JScript thread, reproduced 2026-12-27 and since met by `hurryTheEnd` above.
    // So a slow end is graded killed when it is ONE: the second `TerminateProcess` refused because the process was already
    // ending (a second that succeeds ends a probe the first never reached, with the same code), the kill's exit code, and an
    // end by 60 s. Anything else is a red with the whole report. A slow end that passes is said on lines starting
    // `kill-harness slow end |`, which `ci.yml`'s step after the suite prints out of `LastTest.log` -- ctest shows a PASSING
    // case's output nowhere else.
    if (!finished) {
        const StuckProcess stuck = describeStuckProcess(static_cast<DWORD>(probe.processId()));
        const qint64 left = std::max<qint64>(0, kKillEndsByMs - sinceKill.elapsed());
        const bool endedLater = probe.state() != QProcess::Running || probe.waitForFinished(static_cast<int>(left));
        const qint64 endedBy = sinceKill.elapsed();   // an upper bound: seen after the report, whose own wait may have seen it
        const std::string then = std::string("  then: ") + (endedLater ? "ended by " : "still running ") + std::to_string(endedBy)
                                 + " ms after the kill"
                                 + (endedLater ? ", code 0x" + QString::number(static_cast<uint>(probe.exitCode()), 16).toStdString()
                                               : std::string())
                                 + (hurried == 0 ? std::string("\n  its class was raised to above normal after the kill")
                                                 : "\n  its class could not be raised after the kill, error " + std::to_string(hurried));
        if (!endedLater || !stuck.alreadyEnding || probe.exitCode() != kKilledExitCode)
            FAIL(stuck.text << then
                            << (stuck.alreadyEnding ? "" : "\n  the second TerminateProcess was not refused: the kill had not taken"));
        std::string said = stuck.text + then + "\n";
        for (std::size_t at = 0; at < said.size();) {
            const std::size_t end = said.find('\n', at);
            std::cout << "kill-harness slow end | " << said.substr(at, end - at) << "\n";
            at = end + 1;
        }
        std::cout << std::flush;
        WARN("the probe ended " << endedBy << " ms after its kill at most, graded killed (Stage 8 guide I-40)");
    }
    if (probe.exitCode() != kKilledExitCode) endedByItself("while the harness slept");
    QByteArray all = probe.readAllStandardOutput();
    QList<QByteArray> lines = all.split('\n');
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty())
        lines.removeLast();
    for (QByteArray& line : lines)
        line = line.trimmed();
    // A probe that SAID it failed -- a run refused or stopped, a crash, an abort -- failed, however it ended: a crash that
    // Windows' error reporting holds open, or an abort's message box, keeps the process ALIVE until the kill, which then
    // ends it with the kill's own code (Stage 8 guide I-40's second controls: a crash and an abort in print run 1 each read
    // twelve kills "while a run was going" until this check).
    for (const QByteArray& line : lines)
        if (line.startsWith("failed"))
            FAIL("the probe said it failed before the kill: " << line.toStdString() << "\nhaving written:\n"
                                                              << all.toStdString() << standardErrorTail(probe));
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
