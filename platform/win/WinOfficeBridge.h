// platform/win/WinOfficeBridge -- the installed Word's own conversion of a PDF, by COM automation. Stage 8 T15
// (`Stage8-SaveExport-Plan.md` D8-27; guide A-88). The eighth of the eighteen interfaces built: `convertFromPdf` for Word;
// `convertToPdf` and Excel, PowerPoint and Visio are later stages' (Stage 12's import direction), refused by key here.
//
// HOW, and why each step:
//   * LATE-BOUND `IDispatch` by name -- `Word.Application` from its ProgID, every method and argument by name -- so no
//     type library of a particular Office version is compiled in, and an Office of another version answers the same.
//   * ITS OWN APARTMENT on a `core::WorkerThread`: the call blocks for as long as Word takes, and the caller's thread waits
//     on a DEADLINE beside it. Word hidden, `DisplayAlerts` off, `AutomationSecurity` forcing macros off, the PDF opened
//     read-only with no conversion prompt and no repair, saved as `.docx` (12) or `.rtf` (6) by the target's extension,
//     closed unsaved, and Word told to quit.
//   * A PERSON'S CANCEL ENDS WORD (Stage 8 guide I-59): the wait asks `stopped` every quarter of a second, and a yes ends
//     Word as the deadline does and answers `error.office.cancelled`. Word itself has no way to be asked to stop a
//     conversion, so ending its process is the only stop there is.
//   * THE DEADLINE ENDS WORD: an automated Word can stop behind a dialog nobody sees (the plan's risk table). Every
//     `WINWORD.EXE` that APPEARED since the run began is ended -- found by listing the processes before and after, so a Word
//     stuck before COM even handed back its object is found too -- and the call answers `error.office.timedOut`. Its COM
//     call then fails, and the thread is joined. A Word a person started in the same seconds would look the same; nothing
//     tells two new Words apart, and that is said here rather than guessed at.
//   * NO WORD LEFT: after success or failure, the Word this run started is given a few seconds to quit and is then ended.
//   * NO CONVERTER LEFT (Stage 8 guide I-64, `Deferred-Work.md` DW-6): Word opens a PDF through `PDFREFLOW.EXE -Embedding`,
//     a COM server the SYSTEM starts at Word's asking -- not Word's child, so ending Word leaves it running, holding the
//     scratch copy open for hours (measured 2026-12-24: one from 05:31 still running at 09:20). It is listed by name before
//     and after like Word: on a Cancel or the deadline every converter that APPEARED since the run began is ended with
//     Word, and after any run one still there a few seconds after Word is gone is ended. A converter a person's own Word
//     asked for in the same seconds would look the same, as a new Word would.
//
// IT WRITES NO FILE ITSELF: it hands Word two paths -- a copy of the document in a scratch folder and where to save --
// and Word writes. The copy, the scratch folder and putting the result where the person asked are `pdf/ops/`'s
// (`IDocumentBackend::convertThroughOffice`), so no `layer-lint` waiver is added here, and the person's own file is never
// what Word opens.
//
// WHAT THE TESTS CANNOT REACH (`tests/platform/tst_officebridge.cpp` says so at its case): a machine with no Word, except
// as `isAvailable` false; a Word that asks something on its first run (P-1 is that it has been past it); a Word of another
// version than this machine's.

#ifndef RAWPAGE_PLATFORM_WIN_WINOFFICEBRIDGE_H
#define RAWPAGE_PLATFORM_WIN_WINOFFICEBRIDGE_H

#include "platform/platform.h"

#include <chrono>

namespace rawpage::platform::win {

class WinOfficeBridge final : public IOfficeBridge {
public:
    // A BACKSTOP, NOT A VERDICT (Stage 8 guide I-59): ten minutes. §3.2's rule 1 -- 60 s, and an engine past it scores 0
    // on that file -- is the MEASUREMENT's: the scorer reads no time, so `[A-88-word]` constructs the bridge with 60 s
    // itself. It was the product's deadline too until M-06, where Word took longer than a minute over a 119-picture, 55 MB deck and the person had no
    // way to give it longer. The person now stops it with Cancel (`stopped`); this only ends a Word nobody stops and
    // nothing answers. A case plants a shorter one.
    static constexpr std::chrono::milliseconds kDeadline{600000};

    explicit WinOfficeBridge(std::chrono::milliseconds deadline = kDeadline) : deadline_(deadline) {}

    bool isAvailable(Application application) const override;
    Result<QString> convertToPdf(const QString& sourcePath, Application application) override;
    // Refused by key: not Word, or Word not installed (`error.office.unavailable`); a target that is neither `.docx`
    // nor `.rtf` (`error.office.unsupportedFormat`); past the deadline (`error.office.timedOut`); `stopped` answering true
    // (`error.office.cancelled`); Word refusing or failing
    // (`error.office.failed`, Word's own description as its context); Word answering and writing nothing
    // (`error.office.notWritten`). Answers the target.
    Result<QString> convertFromPdf(const QString& pdfPath, Application application, const QString& targetPath,
                                   const Stopped& stopped) override;

    std::chrono::milliseconds deadlineForTesting() const { return deadline_; }

private:
    std::chrono::milliseconds deadline_;
};

} // namespace rawpage::platform::win

#endif // RAWPAGE_PLATFORM_WIN_WINOFFICEBRIDGE_H
