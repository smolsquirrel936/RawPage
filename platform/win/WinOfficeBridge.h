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
//   * THE DEADLINE ENDS WORD: an automated Word can stop behind a dialog nobody sees (the plan's risk table). Every
//     `WINWORD.EXE` that APPEARED since the run began is ended -- found by listing the processes before and after, so a Word
//     stuck before COM even handed back its object is found too -- and the call answers `error.office.timedOut`. Its COM
//     call then fails, and the thread is joined. A Word a person started in the same seconds would look the same; nothing
//     tells two new Words apart, and that is said here rather than guessed at.
//   * NO WORD LEFT: after success or failure, the Word this run started is given a few seconds to quit and is then ended.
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
    // §3.2's rule 1: an engine that cannot finish inside 60 s scores 0 on that file. A case plants a shorter one.
    static constexpr std::chrono::milliseconds kDeadline{60000};

    explicit WinOfficeBridge(std::chrono::milliseconds deadline = kDeadline) : deadline_(deadline) {}

    bool isAvailable(Application application) const override;
    Result<QString> convertToPdf(const QString& sourcePath, Application application) override;
    // Refused by key: not Word, or Word not installed (`error.office.unavailable`); a target that is neither `.docx`
    // nor `.rtf` (`error.office.unsupportedFormat`); past the deadline (`error.office.timedOut`); Word refusing or failing
    // (`error.office.failed`, Word's own description as its context); Word answering and writing nothing
    // (`error.office.notWritten`). Answers the target.
    Result<QString> convertFromPdf(const QString& pdfPath, Application application, const QString& targetPath) override;

private:
    std::chrono::milliseconds deadline_;
};

} // namespace rawpage::platform::win

#endif // RAWPAGE_PLATFORM_WIN_WINOFFICEBRIDGE_H
