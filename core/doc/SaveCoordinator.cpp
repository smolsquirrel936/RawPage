// core/doc/SaveCoordinator -- implementation. Stage 3 T8. The header states the order and why.

#include "core/doc/SaveCoordinator.h"

#include "core/Log.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/DocumentId.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>

#include <mutex>

namespace rawpage::core {
namespace {

std::mutex& observerMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::function<void(SaveCoordinator::Phase, const QString&)>& phaseObserver()
{
    static std::function<void(SaveCoordinator::Phase, const QString&)> instance;
    return instance;
}

void notePhase(SaveCoordinator::Phase phase, const QString& temporary)
{
    std::function<void(SaveCoordinator::Phase, const QString&)> copy;
    {
        std::lock_guard<std::mutex> lock(observerMutex());
        copy = phaseObserver();
    }
    if (copy)
        copy(phase, temporary);
}

SaveOutcome saveAsRequired(const char* reasonKey)
{
    SaveOutcome outcome;
    outcome.kind = SaveOutcome::Kind::SaveAsRequired;
    outcome.reasonKey = QLatin1String(reasonKey);
    return outcome;
}

// D3-16's second half (the header argues the line): would ANOTHER path be a real answer to this
// failure? A refusal by the file system is about this place; `Corrupted` is about the bytes we
// composed, and every path would refuse them the same way.
bool anotherPlaceMightWork(const Error& error)
{
    switch (error.code) {
    case ErrorCode::IoFailure:          // the temporary could not be written in this directory
    case ErrorCode::PermissionDenied:   // read-only, or denied by the OS
    case ErrorCode::Unavailable:        // another process holds the target
    case ErrorCode::NotFound:           // the directory, or the replacement, is gone
        return true;
    default:
        return false;
    }
}

// D3-16: is the file at `path` still the one the document's identity describes? Read and hashed here,
// once per save -- a real cost on a large file, which `rawpage_bench_save` measures (A-61).
bool stillTheOpenedFile(const DocumentId& opened, const QString& path)
{
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile())
        return false;
    // The cheap facts first: a different size or time is already an answer, with no read.
    if (info.size() != opened.size || info.lastModified().toMSecsSinceEpoch() != opened.modifiedMsecs)
        return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    return DocumentId::of(path, info.lastModified().toMSecsSinceEpoch(), file.readAll()) == opened;
}

} // namespace

SaveCoordinator::SaveCoordinator(IDocumentBackend& backend, platform::IDurableFiles* durableFiles)
    : backend_(backend), durableFiles_(durableFiles), processId_(QCoreApplication::applicationPid())
{
}

QString SaveCoordinator::temporaryPathFor(const QString& target, qint64 processId)
{
    const QFileInfo info(target);
    return info.dir().filePath(QStringLiteral(".%1.rawpage-%2.tmp").arg(info.fileName()).arg(processId));
}

Result<SaveForm> SaveCoordinator::formFor(CommandJournal& journal, bool rewrite, const SaveOptions& options)
{
    if (!rewrite) return SaveForm::Append;
    const DocumentHandle handle = journal.document().handle();
    if (backend_.mutationSink(handle) == nullptr) return SaveForm::Append;   // no update: a copy (A-126)
    const int signatures = backend_.signatureCount(handle);
    if (signatures == 0) return SaveForm::Rewrite;
    if (!options.askSigned) {
        // Convention 16: nobody to ask, so nothing a person did not choose -- the signatures are kept.
        RAWPAGE_LOG_INFO(LogSubsystem::Save) << "save: kept" << signatures
                                             << "signature(s) -- appended rather than rewritten, with nobody to ask";
        return SaveForm::Append;
    }
    switch (options.askSigned(signatures)) {
    case SignedRewriteAnswer::KeepSignatures: return SaveForm::Append;
    case SignedRewriteAnswer::Rewrite: return SaveForm::Rewrite;
    case SignedRewriteAnswer::Cancel: break;
    }
    return Error{ErrorCode::Cancelled, QLatin1String("error.save.cancelled"), journal.document().id().path};
}

Result<SaveOutcome> SaveCoordinator::save(CommandJournal& journal, const QString& path, const SaveOptions& options)
{
    // S7 T4: the last edit's verify first -- a save writes the composition that VERIFIED, and an edit refused after
    // it returned is taken back, and told to whoever listens for refusals, before anything is written.
    journal.settle();
    if (durableFiles_ == nullptr)
        return Error{ErrorCode::Unavailable, QLatin1String("error.save.noDurableFiles"), path};
    if (!journal.isDirty())
        return Error{ErrorCode::Unavailable, QLatin1String("error.save.nothingToSave"), path};

    const Document& document = journal.document();
    if (document.repairReport().requiresSaveAs())
        return saveAsRequired("error.save.repairedDocument");
    if (!stillTheOpenedFile(document.id(), path))
        return saveAsRequired("error.save.fileChanged");

    auto form = formFor(journal, options.rewriteOnSave, options);
    if (!form) return form.error();
    return writeThrough(journal, path, form.value(), Afterwards::Adopt);
}

Result<SaveOutcome> SaveCoordinator::saveAs(CommandJournal& journal, const QString& target, const SaveOptions& options)
{
    journal.settle();   // S7 T4: as `save`
    if (durableFiles_ == nullptr)
        return Error{ErrorCode::Unavailable, QLatin1String("error.save.noDurableFiles"), target};
    // The document's own file goes through every check a Save makes -- or a repaired document could
    // be "saved as" itself and skip D3-6.
    if (DocumentId::normalizePath(target) == journal.document().id().path)
        return save(journal, target, options);
    auto form = formFor(journal, true, options);   // S7 T6: Save As rewrites (D7-25)
    if (!form) return form.error();
    return writeThrough(journal, target, form.value(), Afterwards::Adopt);
}

Result<SaveOutcome> SaveCoordinator::saveACopy(CommandJournal& journal, const QString& target, const SaveOptions& options)
{
    journal.settle();
    if (durableFiles_ == nullptr)
        return Error{ErrorCode::Unavailable, QLatin1String("error.save.noDurableFiles"), target};
    if (DocumentId::normalizePath(target) == journal.document().id().path)
        return save(journal, target, options);   // a copy over its own file is a Save
    auto form = formFor(journal, true, options);
    if (!form) return form.error();
    return writeThrough(journal, target, form.value(), Afterwards::LeaveAlone);
}

void SaveCoordinator::removeStrayTemporaries(const QString& target)
{
    const QFileInfo info(target);
    const QString prefix = QStringLiteral(".%1.rawpage-").arg(info.fileName());
    const QStringList candidates = info.dir().entryList(
        QStringList{prefix + QStringLiteral("*.tmp")}, QDir::Files | QDir::Hidden | QDir::System);
    for (const QString& name : candidates) {
        bool numeric = false;
        const qint64 owner = name.mid(prefix.size(), name.size() - prefix.size() - 4).toLongLong(&numeric);
        if (!numeric || durableFiles_->processExists(owner))
            continue;   // not ours to judge, or its writer may still be between write and replace
        const QString stray = info.dir().filePath(name);
        const Status removed = durableFiles_->removeFile(stray);
        RAWPAGE_LOG_INFO(LogSubsystem::Save)
            << "save: removed a temporary file left by process" << owner << "--" << stray
            << (removed ? "" : "(failed)");
    }
}

Result<SaveOutcome> SaveCoordinator::writeThrough(CommandJournal& journal, const QString& target, SaveForm form,
                                                  Afterwards afterwards)
{
    const DocumentHandle handle = journal.document().handle();
    removeStrayTemporaries(target);
    const QString temporary = temporaryPathFor(target, processId_);

    // Steps 5 and 6. Every failure here leaves the target as it was and the temporary file gone.
    auto abandon = [&](const Error& error) -> Result<SaveOutcome> {
        durableFiles_->removeFile(temporary);
        const bool elsewhere = anotherPlaceMightWork(error);
        RAWPAGE_LOG_WARNING(LogSubsystem::Save)
            << "save: failed before replacing" << target << "--" << QLatin1String(error.messageKey) << error.context
            << (elsewhere ? "-- Save As required" : "-- refused");
        if (!elsewhere)
            return error;
        // The error is not swallowed: it becomes the reason the caller shows BEFORE it asks where to
        // put the file (D3-16). A caller with nobody to ask refuses by `error.save.cancelled` and
        // writes nothing -- flow K reaches this line and never blocks on a dialog.
        SaveOutcome outcome;
        outcome.kind = SaveOutcome::Kind::SaveAsRequired;
        outcome.reasonKey = error.messageKey;
        outcome.reasonContext = error.context;
        return outcome;
    };
    notePhase(Phase::Writing, temporary);
    // S8 T5 (D8-9): the clock read once per save; the backend writes it beside a change and never instead of one.
    const QDateTime when = now();
    if (const Status written = backend_.writeRevision(handle, temporary, form,
                                                      when.isValid() ? std::optional<QDateTime>(when) : std::nullopt);
        !written)
        return abandon(written.error());
    notePhase(Phase::Written, temporary);
    if (const Status flushed = durableFiles_->syncToDisk(temporary); !flushed)
        return abandon(flushed.error());
    notePhase(Phase::Replacing, temporary);
    if (const Status replaced = durableFiles_->replaceFile(target, temporary); !replaced)
        return abandon(replaced.error());
    notePhase(Phase::Replaced, temporary);
    if (afterwards == Afterwards::LeaveAlone) {
        // Save a Copy (S7 T6): the copy is on disk, and the document is still the one it was -- nothing adopted.
        RAWPAGE_LOG_INFO(LogSubsystem::Save) << "save: wrote a copy to" << target
                                             << (form == SaveForm::Rewrite ? "(rewritten)" : "(appended)");
        SaveOutcome outcome;
        outcome.path = target;
        outcome.form = form;
        return outcome;
    }

    // Step 7, after the replace: see the header for why a failure here asks for Save-As next time.
    if (const Status adopted = backend_.adoptRevision(handle, target); !adopted) {
        RAWPAGE_LOG_ERROR(LogSubsystem::Save)
            << "save: wrote" << target << "but the backend could not adopt it --"
            << QLatin1String(adopted.error().messageKey) << adopted.error().context;
        return adopted.error();
    }
    if (const Status marked = journal.adoptSavedFile(backend_, target); !marked)
        return marked.error();

    RAWPAGE_LOG_INFO(LogSubsystem::Save) << "save: saved" << target
                                         << (form == SaveForm::Rewrite ? "(rewritten)" : "(appended)");
    SaveOutcome outcome;
    outcome.path = target;
    outcome.form = form;
    return outcome;
}

QDateTime SaveCoordinator::now() const
{
    if (clock_) return clock_();
    // To the second, in local time with its offset: what both halves write (`Metadata::pdfDate`, `xmpDate`).
    const QDateTime local = QDateTime::currentDateTime();
    return local.addMSecs(-local.time().msec());
}

void SaveCoordinator::setPhaseObserverForTesting(std::function<void(Phase, const QString&)> observer)
{
    std::lock_guard<std::mutex> lock(observerMutex());
    phaseObserver() = std::move(observer);
}

} // namespace rawpage::core
