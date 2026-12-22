// core/doc/CopyRunner -- implementation. Stage 8 T4; the optimizer's three, Stage 8 T9. The header says the order and
// which thread calls what.

#include "core/doc/CopyRunner.h"

#include "core/Log.h"
#include "core/doc/DocumentId.h"
#include "core/doc/SaveCoordinator.h"

#include <QCoreApplication>
#include <QMetaObject>

#include <utility>

namespace rawpage::core {
namespace {

Error cancelledError()
{
    return Error{ErrorCode::Cancelled, QLatin1String("error.rewrite.cancelled"), QString()};
}

} // namespace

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

QString CopyRunner::defaultProducer()
{
    return QStringLiteral("RawPage ") + QLatin1String(RAWPAGE_VERSION);
}

CopyStamp CopyRunner::stamp() const
{
    CopyStamp out;
    out.producer = producer_;
    QDateTime now;
    if (clock_) {
        now = clock_();
    } else {
        // To the second, in local time with its offset: what both halves write (`Metadata::pdfDate`, `xmpDate`).
        const QDateTime local = QDateTime::currentDateTime();
        now = local.addMSecs(-local.time().msec());
    }
    if (now.isValid()) out.modified = now;
    return out;
}

void CopyRunner::join()
{
    if (worker_.joinable()) worker_.join();
}

Status CopyRunner::admit(const QString& ownPath, const CopyRequest& request) const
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
    return Status{};
}

template <typename T>
void CopyRunner::launch(std::function<Result<T>(const RewriteProgress&, const std::atomic<bool>&)> work, Progress progress,
                        std::function<void(Result<T>)> done, std::function<void(const Result<T>&)> log)
{
    join();   // a run that has answered may not have returned from its thread yet
    running_ = true;
    cancelled_ = std::make_shared<std::atomic<bool>>(false);
    QObject* context = &context_;
    std::shared_ptr<std::atomic<bool>> cancelled = cancelled_;
    worker_ = WorkerThread([this, context, cancelled, work = std::move(work), progress = std::move(progress),
                            done = std::move(done), log = std::move(log)]() mutable {
        const RewriteProgress step = [context, cancelled, progress](int finished, int total) {
            if (progress)
                QMetaObject::invokeMethod(context, [progress, finished, total] { progress(finished, total); }, Qt::QueuedConnection);
            return !cancelled->load();
        };
        auto shared = std::make_shared<Result<T>>(work(step, *cancelled));
        QMetaObject::invokeMethod(
            context,
            [this, shared, done = std::move(done), log = std::move(log)] {
                running_ = false;
                join();
                if (log) log(*shared);
                if (done) done(std::move(*shared));
            },
            Qt::QueuedConnection);
    });
}

Status CopyRunner::start(DocumentHandle document, const QString& ownPath, CopyRequest request, Progress progress, Done done)
{
    if (Status admitted = admit(ownPath, request); !admitted) return admitted;
    Result<std::unique_ptr<RewriteSource>> snapshot = backend_.rewriteSource(document, stamp());
    if (!snapshot) return snapshot.error();

    const QString temporary = SaveCoordinator::temporaryPathFor(request.target, processId_);
    durableFiles_->removeFile(temporary);   // this process's own, from a run that never finished: nobody else's name
    RAWPAGE_LOG_INFO(LogSubsystem::Save) << "copy: started --" << request.target << "packed" << request.options.objectStreams
                                         << "renumbered" << request.options.renumber << "linearized" << request.options.linearize
                                         << "version" << request.options.version;

    platform::IDurableFiles* files = durableFiles_;
    std::shared_ptr<RewriteSource> source(std::move(snapshot).value());
    launch<CopiedDocument>(
        [files, source, request = std::move(request), temporary](const RewriteProgress& step,
                                                                 const std::atomic<bool>& cancelled) -> Result<CopiedDocument> {
            Result<RewriteReport> written = source->write(request.options, temporary, step);
            if (!written) return written.error();
            auto abandon = [&](Error error) -> Result<CopiedDocument> {
                files->removeFile(temporary);
                return error;
            };
            if (cancelled.load()) return abandon(cancelledError());
            if (Status flushed = files->syncToDisk(temporary); !flushed) return abandon(flushed.error());
            if (cancelled.load()) return abandon(cancelledError());
            if (Status replaced = files->replaceFile(request.target, temporary); !replaced) return abandon(replaced.error());
            return CopiedDocument{request.target, std::move(written).value()};
        },
        std::move(progress), std::move(done), [](const Result<CopiedDocument>& answer) {
            if (answer) {
                const RewriteReport& report = answer.value().report;
                RAWPAGE_LOG_INFO(LogSubsystem::Save)
                    << "copy: wrote" << answer.value().path << "--" << report.header << report.pages << "page(s),"
                    << report.objects << "object(s)," << report.packed << "packed in" << report.objectStreams
                    << "stream(s)," << report.bytes << "bytes," << static_cast<int>(report.entries.size()) << "report line(s)";
            } else {
                RAWPAGE_LOG_INFO(LogSubsystem::Save) << "copy: refused --" << answer.error().messageKey << answer.error().context;
            }
        });
    return Status{};
}

Status CopyRunner::audit(DocumentHandle document, AuditDone done)
{
    if (running_) return Error{ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()};
    Result<std::unique_ptr<RewriteSource>> snapshot = backend_.rewriteSource(document);
    if (!snapshot) return snapshot.error();
    std::shared_ptr<RewriteSource> source(std::move(snapshot).value());
    launch<RewriteSource::Audits>(
        [source](const RewriteProgress&, const std::atomic<bool>&) { return source->audit(); }, {}, std::move(done),
        [](const Result<RewriteSource::Audits>& answer) {
            if (answer) {
                RAWPAGE_LOG_INFO(LogSubsystem::Save) << "audit:" << answer.value().asSaved.size << "bytes as saved,"
                                                     << answer.value().asCopied.size << "as a plain copy";
            } else {
                RAWPAGE_LOG_INFO(LogSubsystem::Save) << "audit: refused --" << answer.error().messageKey << answer.error().context;
            }
        });
    return Status{};
}

Status CopyRunner::check(DocumentHandle document, CheckDone done)
{
    if (running_) return Error{ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()};
    Result<std::unique_ptr<RewriteSource>> snapshot = backend_.rewriteSource(document);
    if (!snapshot) return snapshot.error();
    std::shared_ptr<RewriteSource> source(std::move(snapshot).value());
    launch<ConformanceReports>(
        [source](const RewriteProgress&, const std::atomic<bool>&) { return source->checkConformance(); }, {}, std::move(done),
        [](const Result<ConformanceReports>& answer) {
            if (!answer) {
                RAWPAGE_LOG_INFO(LogSubsystem::Save) << "conformance: refused --" << answer.error().messageKey << answer.error().context;
                return;
            }
            for (const ConformanceReport& report : answer.value().reports) {
                RAWPAGE_LOG_INFO(LogSubsystem::Save) << "conformance:" << QLatin1String(conformanceTargetName(report.target).data())
                                                     << static_cast<qlonglong>(report.violations.size()) << "violation(s) listed,"
                                                     << static_cast<qlonglong>(report.notChecked.size()) << "requirement(s) not checked";
            }
        });
    return Status{};
}

Status CopyRunner::exportImages(DocumentHandle document, EmbeddedImagesRequest request, Progress progress, ImagesDone done)
{
    if (running_) return Error{ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()};
    Result<std::unique_ptr<RewriteSource>> snapshot = backend_.rewriteSource(document);
    if (!snapshot) return snapshot.error();
    std::shared_ptr<RewriteSource> source(std::move(snapshot).value());
    RAWPAGE_LOG_INFO(LogSubsystem::Save) << "images: started into" << request.folder << (request.overwrite ? "(replacing)" : "");
    launch<EmbeddedImagesReport>(
        [source, request = std::move(request)](const RewriteProgress& step, const std::atomic<bool>&) {
            return source->exportImages(request, step);
        },
        std::move(progress), std::move(done), [](const Result<EmbeddedImagesReport>& answer) {
            if (!answer) {
                RAWPAGE_LOG_INFO(LogSubsystem::Save) << "images: refused --" << answer.error().messageKey << answer.error().context;
                return;
            }
            RAWPAGE_LOG_INFO(LogSubsystem::Save) << "images:" << answer.value().written() << "written of"
                                                 << static_cast<int>(answer.value().images.size())
                                                 << (answer.value().cancelled ? "-- cancelled" : "")
                                                 << (answer.value().complete ? "" : "-- a page not read to its end");
        });
    return Status{};
}

Status CopyRunner::exportFlow(DocumentHandle document, FlowExportRequest request, FlowDone done)
{
    if (running_) return Error{ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()};
    if (request.office) {
        // Stage 8 T15 (D8-27): Word's own conversion of the WHOLE document, from a copy written as a save would write it
        // -- so a document no snapshot is taken of (an encrypted one) is refused here, where the first-party writers would
        // export its text without pictures.
        Result<std::unique_ptr<RewriteSource>> snapshot = backend_.rewriteSource(document);
        if (!snapshot) return snapshot.error();
        std::shared_ptr<RewriteSource> source(std::move(snapshot).value());
        RAWPAGE_LOG_INFO(LogSubsystem::Save) << "flow export: started through Word --" << static_cast<int>(request.format) << "into"
                                             << request.path << (request.overwrite ? "(replacing)" : "");
        IDocumentBackend* backend = &backend_;
        launch<FlowExportReport>(
            [source, backend, request = std::move(request)](const RewriteProgress&, const std::atomic<bool>&) -> Result<FlowExportReport> {
                Result<qint64> written = backend->convertThroughOffice(*source, request.office, request.path, request.overwrite);
                if (!written) return written.error();
                FlowExportReport report;
                report.path = request.path;
                report.bytes = written.value();
                report.pages = source->pageCount();
                report.engine = OfficeEngine::OfficeBridge;
                return report;
            },
            {}, std::move(done), [](const Result<FlowExportReport>& answer) {
                if (!answer) {
                    RAWPAGE_LOG_INFO(LogSubsystem::Save) << "flow export: through Word, refused --" << answer.error().messageKey
                                                         << answer.error().context;
                    return;
                }
                RAWPAGE_LOG_INFO(LogSubsystem::Save) << "flow export: through Word," << answer.value().bytes << "bytes of"
                                                     << answer.value().pages << "page(s)";
            });
        return Status{};
    }
    std::shared_ptr<RewriteSource> source;
    QString refusal;
    if (request.format != FlowFormat::Text) {
        Result<std::unique_ptr<RewriteSource>> snapshot = backend_.rewriteSource(document);
        if (snapshot) source = std::shared_ptr<RewriteSource>(std::move(snapshot).value());
        else refusal = QString(snapshot.error().messageKey);
    }
    RAWPAGE_LOG_INFO(LogSubsystem::Save) << "flow export: started --" << static_cast<int>(request.format) << "of"
                                         << static_cast<int>(request.pages.size()) << "page(s) into" << request.path
                                         << (request.overwrite ? "(replacing)" : "") << (refusal.isEmpty() ? "" : "-- no pictures:") << refusal;
    IDocumentBackend* backend = &backend_;
    launch<FlowExportReport>(
        [source, refusal, backend, request = std::move(request)](const RewriteProgress&, const std::atomic<bool>&) mutable {
            return FlowExport::run(std::move(request), source.get(), refusal,
                                   [backend](const FlowFiles& files, const QString& path, bool overwrite) {
                                       return backend->writeFlowFiles(files, path, overwrite);
                                   });
        },
        {}, std::move(done), [](const Result<FlowExportReport>& answer) {
            if (!answer) {
                RAWPAGE_LOG_INFO(LogSubsystem::Save) << "flow export: refused --" << answer.error().messageKey << answer.error().context;
                return;
            }
            const FlowExportReport& report = answer.value();
            RAWPAGE_LOG_INFO(LogSubsystem::Save) << "flow export:" << report.bytes << "bytes," << report.blocks << "block(s),"
                                                 << report.pictures << "picture(s)," << report.picturesLeft << "left,"
                                                 << report.unmapped << "placeholder(s)," << report.furnitureLeftOut
                                                 << "furniture block(s) left out";
        });
    return Status{};
}

Status CopyRunner::estimate(DocumentHandle document, RewriteOptions options, Progress progress, EstimateDone done)
{
    if (running_) return Error{ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()};
    Result<std::unique_ptr<RewriteSource>> snapshot = backend_.rewriteSource(document, stamp());
    if (!snapshot) return snapshot.error();
    std::shared_ptr<RewriteSource> source(std::move(snapshot).value());
    RAWPAGE_LOG_INFO(LogSubsystem::Save) << "estimate: started -- images" << options.optimize.images.enabled << "fonts"
                                         << options.optimize.fonts.subset << "discard" << static_cast<int>(options.optimize.discard) << "packed"
                                         << options.objectStreams << "linearized" << options.linearize << "version" << options.version;
    launch<CopyEstimate>(
        [source, options](const RewriteProgress& step, const std::atomic<bool>&) -> Result<CopyEstimate> {
            Result<BuiltCopy> built = source->build(options, step);
            if (!built) return built.error();
            return CopyEstimate{options, source, std::make_shared<const BuiltCopy>(std::move(built).value())};
        },
        std::move(progress), std::move(done), [](const Result<CopyEstimate>& answer) {
            if (answer) {
                RAWPAGE_LOG_INFO(LogSubsystem::Save) << "estimate:" << answer.value().copy->report.bytes << "bytes,"
                                                     << static_cast<int>(answer.value().copy->report.entries.size()) << "report line(s)";
            } else {
                RAWPAGE_LOG_INFO(LogSubsystem::Save) << "estimate: refused --" << answer.error().messageKey << answer.error().context;
            }
        });
    return Status{};
}

Status CopyRunner::commit(const QString& ownPath, CopyRequest request, CopyEstimate estimate, Progress progress, Done done)
{
    if (Status admitted = admit(ownPath, request); !admitted) return admitted;
    if (!estimate.source || !estimate.copy || !(estimate.options == request.options))
        return Error{ErrorCode::InvalidArgument, QLatin1String("error.rewrite.staleEstimate"), request.target};

    const QString temporary = SaveCoordinator::temporaryPathFor(request.target, processId_);
    durableFiles_->removeFile(temporary);   // this process's own, from a run that never finished
    RAWPAGE_LOG_INFO(LogSubsystem::Save) << "copy: the estimate of" << estimate.copy->report.bytes << "bytes to" << request.target;
    platform::IDurableFiles* files = durableFiles_;
    launch<CopiedDocument>(
        [files, estimate = std::move(estimate), target = request.target, temporary](
            const RewriteProgress& step, const std::atomic<bool>& cancelled) -> Result<CopiedDocument> {
            // The pipeline's file and verify steps, of bytes already made: 2 and 3 of its four.
            if (!step(2, 4)) return cancelledError();
            Result<RewriteReport> put = estimate.source->put(*estimate.copy, temporary);
            if (!put) return put.error();
            auto abandon = [&](Error error) -> Result<CopiedDocument> {
                files->removeFile(temporary);
                return error;
            };
            if (!step(3, 4) || cancelled.load()) return abandon(cancelledError());
            if (Status flushed = files->syncToDisk(temporary); !flushed) return abandon(flushed.error());
            if (cancelled.load()) return abandon(cancelledError());
            if (Status replaced = files->replaceFile(target, temporary); !replaced) return abandon(replaced.error());
            return CopiedDocument{target, std::move(put).value()};
        },
        std::move(progress), std::move(done), [](const Result<CopiedDocument>& answer) {
            if (answer) {
                RAWPAGE_LOG_INFO(LogSubsystem::Save) << "copy: wrote the estimate to" << answer.value().path << "--"
                                                     << answer.value().report.bytes << "bytes";
            } else {
                RAWPAGE_LOG_INFO(LogSubsystem::Save) << "copy: refused --" << answer.error().messageKey << answer.error().context;
            }
        });
    return Status{};
}

} // namespace rawpage::core
