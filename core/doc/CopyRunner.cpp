// core/doc/CopyRunner -- implementation. Stage 8 T4. The header says the order and which thread calls what.

#include "core/doc/CopyRunner.h"

#include "core/Log.h"
#include "core/doc/DocumentId.h"
#include "core/doc/SaveCoordinator.h"

#include <QCoreApplication>
#include <QMetaObject>

#include <utility>

namespace rawpage::core {

CopyRunner::CopyRunner(IDocumentBackend& backend, platform::IDurableFiles* durableFiles)
    : backend_(backend), durableFiles_(durableFiles), cancelled_(std::make_shared<std::atomic<bool>>(false)),
      processId_(QCoreApplication::applicationPid())
{
}

CopyRunner::~CopyRunner()
{
    cancel();
    join();
}

void CopyRunner::join()
{
    if (worker_.joinable()) worker_.join();
}

Status CopyRunner::start(DocumentHandle document, const QString& ownPath, CopyRequest request, Progress progress, Done done)
{
    if (running_) return Error{ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()};
    if (durableFiles_ == nullptr)
        return Error{ErrorCode::Unavailable, QLatin1String("error.save.noDurableFiles"), request.target};
    // D8-2: never over the document's own file, nor over one another tab holds -- each would put the renumbered copy
    // under a session that names objects by their old numbers.
    const QString target = DocumentId::normalizePath(request.target);
    if (request.target.isEmpty()) return Error{ErrorCode::InvalidArgument, QLatin1String("error.rewrite.writeFailed"), QString()};
    if (!ownPath.isEmpty() && DocumentId::normalizePath(ownPath) == target)
        return Error{ErrorCode::InvalidArgument, QLatin1String("error.rewrite.ownFile"), request.target};
    for (const QString& held : request.heldPaths) {
        if (!held.isEmpty() && DocumentId::normalizePath(held) == target)
            return Error{ErrorCode::InvalidArgument, QLatin1String("error.rewrite.targetOpen"), request.target};
    }
    Result<std::unique_ptr<RewriteSource>> snapshot = backend_.rewriteSource(document);
    if (!snapshot) return snapshot.error();

    join();   // a run that has answered may not have returned from its thread yet
    running_ = true;
    cancelled_ = std::make_shared<std::atomic<bool>>(false);
    const QString temporary = SaveCoordinator::temporaryPathFor(request.target, processId_);
    durableFiles_->removeFile(temporary);   // this process's own, from a run that never finished: nobody else's name
    RAWPAGE_LOG_INFO(LogSubsystem::Save) << "copy: started --" << request.target << "packed" << request.options.objectStreams
                                         << "renumbered" << request.options.renumber << "linearized" << request.options.linearize
                                         << "version" << request.options.version;

    QObject* context = &context_;
    std::shared_ptr<std::atomic<bool>> cancelled = cancelled_;
    platform::IDurableFiles* files = durableFiles_;
    std::shared_ptr<RewriteSource> source(std::move(snapshot).value());
    worker_ = WorkerThread([this, context, cancelled, files, source, request = std::move(request), temporary,
                            progress = std::move(progress), done = std::move(done)]() mutable {
        const RewriteProgress step = [context, cancelled, progress](int finished, int total) {
            if (progress)
                QMetaObject::invokeMethod(context, [progress, finished, total] { progress(finished, total); }, Qt::QueuedConnection);
            return !cancelled->load();
        };
        Result<CopiedDocument> answer = [&]() -> Result<CopiedDocument> {
            Result<RewriteReport> written = source->write(request.options, temporary, step);
            if (!written) return written.error();
            auto abandon = [&](Error error) -> Result<CopiedDocument> {
                files->removeFile(temporary);
                return error;
            };
            if (cancelled->load()) return abandon(Error{ErrorCode::Cancelled, QLatin1String("error.rewrite.cancelled"), QString()});
            if (Status flushed = files->syncToDisk(temporary); !flushed) return abandon(flushed.error());
            if (cancelled->load()) return abandon(Error{ErrorCode::Cancelled, QLatin1String("error.rewrite.cancelled"), QString()});
            if (Status replaced = files->replaceFile(request.target, temporary); !replaced) return abandon(replaced.error());
            return CopiedDocument{request.target, std::move(written).value()};
        }();
        auto shared = std::make_shared<Result<CopiedDocument>>(std::move(answer));
        QMetaObject::invokeMethod(
            context,
            [this, shared, done = std::move(done)] {
                running_ = false;
                join();
                if (*shared) {
                    const RewriteReport& report = shared->value().report;
                    RAWPAGE_LOG_INFO(LogSubsystem::Save)
                        << "copy: wrote" << shared->value().path << "--" << report.header << report.pages << "page(s),"
                        << report.objects << "object(s)," << report.packed << "packed in" << report.objectStreams
                        << "stream(s)," << report.bytes << "bytes," << static_cast<int>(report.entries.size()) << "report line(s)";
                } else {
                    RAWPAGE_LOG_INFO(LogSubsystem::Save) << "copy: refused --" << shared->error().messageKey << shared->error().context;
                }
                if (done) done(std::move(*shared));
            },
            Qt::QueuedConnection);
    });
    return Status{};
}

} // namespace rawpage::core
