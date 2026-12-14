// ui/shell/MainWindowExport -- PICTURES OUT: `export.image`, pictures of pages, and `export.images` (minted), the images the
// document holds. Stage 8 T12 (`Stage8-SaveExport-Plan.md` D8-20, D8-22, D8-23, D8-25; guide A-70 ... A-75, M-08). A
// translation unit of `MainWindow` for `MainWindowPages.cpp`'s reason.
//
// AN EXPORT IS NOT A COMMAND (D8-1): it changes nothing in the document, and writes files the person named into a folder
// they chose. So it is not journalled and has no undo; what it wrote is said, and a cancel says how much it had written.
//
// THE ORDER, pictures of pages:
//   1. COPY NOT ALLOWED refuses it, by key, before anything is asked (D8-25) -- the runner asks again, for a batch run.
//   2. The dialog (`ExportDialog`), opened on the three `convertFrom/` settings, which it then writes back; or a case's
//      answer (`setExportAnswerForTesting`) -- with nobody to ask and no answer the action is disabled (convention 16).
//   3. The names (`core::exporting::plan`) -- a pattern that collides with itself is refused there -- and those the folder
//      holds: the person is asked whether to replace them, and nothing is written when they say no.
//   4. `core::ExportRunner`: in bands on the `Background` lane, past the cache, a non-modal progress window whose Cancel
//      stops it within a band. The document closed takes the run with it.
// The images the document holds: the same refusal, a folder, then `core::CopyRunner::exportImages` on the window's copy
// runner -- one run at a time with a copy -- refused before anything is written when the folder holds one of the names,
// and then asked about and run again replacing them.

#include "ui/shell/MainWindow.h"

#include "core/Log.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/CopyRunner.h"
#include "core/doc/Document.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/doc/Permissions.h"
#include "core/export/ExportPlan.h"
#include "core/export/ExportRunner.h"
#include "core/settings/Settings.h"
#include "ui/dialogs/ExportDialog.h"
#include "ui/panes/ThumbnailsPane.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/PageView.h"
#include "ui/viewer/ViewportController.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QStandardPaths>

namespace rawpage::ui {

using core::ActionId;
using core::KeyContext;
using core::LogSubsystem;

namespace {

struct ExportAnswers {
    std::optional<ExportDialog::Choice> choice;
    std::optional<bool> replace;
    std::optional<QString> imagesFolder;
};
ExportAnswers& answers()
{
    static ExportAnswers held;
    return held;
}

bool aPersonCanRead()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

QString stemOfDocument(const DocumentWindow& document)
{
    const QFileInfo source(document.path().isEmpty() ? document.suggestedSavePath() : document.path());
    const QString base = source.completeBaseName();
    return base.isEmpty() ? catalog::translate(catalog::key::DocumentUntitled) : base;
}

QString folderOfDocument(const DocumentWindow& document)
{
    const QFileInfo source(document.path());
    if (!document.path().isEmpty() && source.absoluteDir().exists()) return source.absolutePath();
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

// Asked, or answered: replace the files of these names the folder holds?
bool askReplace(QWidget* parent, const std::vector<QString>& names)
{
    if (answers().replace) return *answers().replace;
    if (!aPersonCanRead() || names.empty()) return false;
    return QMessageBox::question(parent, catalog::translate(catalog::key::ExportsReplaceTitle),
                                 catalog::translate(catalog::key::ExportsReplaceQuestion).arg(static_cast<int>(names.size())).arg(names.front()),
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
           == QMessageBox::Yes;
}

} // namespace

void MainWindow::setExportAnswerForTesting(std::optional<ExportDialog::Choice> choice, std::optional<bool> replace,
                                           std::optional<QString> imagesFolder)
{
    answers() = ExportAnswers{std::move(choice), replace, std::move(imagesFolder)};
}

bool MainWindow::isExporting() const
{
    // Not the runner's word alone: `ExportRunner::finish` lets its run go and then queues `done` through the pump, so for a
    // pump's turn the runner was free and the outcome not yet here -- a caller waiting on this read no outcome, or the
    // last run's, and a second export started then had its progress window closed by the first's `done` (Stage 8 guide
    // I-38, CI run 49275619509; I-36's mechanism).
    return exportOutcomePending_ || (exportRunner_ && exportRunner_->isRunning());
}

void MainWindow::cancelExport()
{
    if (exportRunner_) exportRunner_->cancel();
}

core::Status MainWindow::exportPictures(DocumentWindow* document)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "export: refused --" << error.messageKey << error.context;
        tellCopyFailed(catalog::translate(catalog::key::ExportsRefused).arg(catalog::translateError(QString(error.messageKey), error.context)), error);
        return core::Status(error);
    };
    if (!document || !document->handle().isValid() || document->pageCount() <= 0)
        return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});
    if (isExporting()) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.busy"), QString()});
    // 1. D8-25, before anything is asked.
    if (const core::Permissions* permissions = services_.backend.permissions(document->handle()); permissions != nullptr)
        if (core::Status allowed = permissions->mayExport(); !allowed) return refuse(allowed.error());
    const core::PageTree* model = document->journal() ? &document->journal()->document().pages() : services_.backend.pages(document->handle());
    if (model == nullptr) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});

    // 2. What to draw, and how.
    ExportDialog::Offer offer;
    offer.pageCount = document->pageCount();
    offer.currentPage = document->view() ? std::clamp(document->view()->controller().currentPage(), 0, offer.pageCount - 1) : 0;
    offer.selectedPages = selectedPagesOf(*document);
    std::optional<PageView::ExportRegion> region = document->view() ? document->view()->exportRegion() : std::nullopt;
    if (region) offer.regionPage = region->page;
    offer.encoding.format = services_.settings.get(core::keys::convertFrom::exportFormat);
    offer.encoding.colour = services_.settings.get(core::keys::convertFrom::exportColourSpace);
    offer.encoding.dpi = services_.settings.get(core::keys::convertFrom::exportDpi);
    offer.folder = folderOfDocument(*document);
    offer.namePattern = catalog::translate(catalog::key::ExportsNamePatternDefault);
    QPointer<DocumentWindow> tab(document);
    std::optional<ExportDialog::Choice> choice = answers().choice;
    if (!choice) {
        if (!ExportDialog::canAsk()) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.revert.nobodyToAsk"), QString()});
        ExportDialog dialog(offer, this);
        if (dialog.exec() != QDialog::Accepted || !tab) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.export.cancelled"), QString()};
        choice = dialog.choice();
    }
    services_.settings.set(core::keys::convertFrom::exportFormat, choice->encoding.format);
    services_.settings.set(core::keys::convertFrom::exportColourSpace, choice->encoding.colour);
    services_.settings.set(core::keys::convertFrom::exportDpi, choice->encoding.dpi);

    core::Result<std::vector<int>> pages = ExportDialog::pagesOf(*choice, offer);
    if (!pages) return refuse(pages.error());
    core::PictureRequest request;
    request.pages = std::move(pages).value();
    if (choice->pages == ExportDialog::Pages::Region) {
        if (!region) return refuse(core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.export.emptyRegion"), QString()});
        request.region = region->rect;
    }
    request.encoding = choice->encoding;
    request.antialias = choice->antialias;
    request.multiPage = choice->multiPage;
    request.folder = choice->folder;
    request.pattern = choice->namePattern;
    request.stem = stemOfDocument(*document);

    // 3. The names, and the ones the folder holds.
    std::vector<QString> labels;
    for (int page = 0; page < model->count(); ++page) labels.push_back(model->at(page) ? model->at(page)->label() : QString());
    const core::Result<std::vector<core::PlannedPicture>> planned = core::exporting::plan(request, labels);
    if (!planned) return refuse(planned.error());
    if (!QDir(request.folder).exists()) return refuse(core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), request.folder});
    const QDir folder(request.folder);
    const std::vector<QString> there = core::exporting::existing(planned.value(), [&folder](const QString& name) { return folder.exists(name); });
    if (!there.empty()) {
        if (!askReplace(this, there)) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.export.cancelled"), QString()};
        request.overwrite = true;
    }

    // 4. The run.
    if (!exportRunner_) exportRunner_ = std::make_unique<core::ExportRunner>(services_.backend, services_.renderScheduler);
    QPointer<MainWindow> self(this);
    const QString where = request.folder;
    const core::Status started = exportRunner_->start(
        document->handle(), *model, document->revision(), std::move(request),
        [self](int done, int total) {
            if (!self) return;
            if (auto* window = qobject_cast<QProgressDialog*>(self->exportProgress_.data())) {
                window->setMaximum(total);
                window->setValue(done);
            }
            if (self->status_) self->status_->setMessage(catalog::translate(catalog::key::ExportsWorking).arg(done).arg(total));
        },
        [self, where](core::PictureOutcome outcome) {
            if (!self) return;
            if (self->exportProgress_) self->exportProgress_->close();
            const int written = static_cast<int>(outcome.written.size());
            if (outcome.failed)
                self->tellCopyFailed(catalog::translate(catalog::key::ExportsStopped)
                                         .arg(written)
                                         .arg(catalog::translateError(QString(outcome.failed->messageKey), outcome.failed->context)),
                                     *outcome.failed);
            else if (outcome.cancelled) {
                if (self->status_)
                    self->status_->setMessage(catalog::translate(catalog::key::ExportsCancelled).arg(written).arg(QDir::toNativeSeparators(where)));
            } else
                self->tellCopyDone(catalog::translate(catalog::key::ExportsDone).arg(written).arg(QDir::toNativeSeparators(where)));
            self->lastPictureOutcome_ = std::move(outcome);
            self->exportOutcomePending_ = false;   // after the outcome, as the print's job after its (`isExporting`)
        });
    if (!started) return refuse(started.error());
    exportOutcomePending_ = true;
    // The document closed takes the run with it: its pages would never all be drawn.
    const core::DocumentHandle handle = document->handle();
    connect(document, &QObject::destroyed, this, [this, handle] {
        if (exportRunner_ && exportRunner_->isRunning() && exportRunner_->runningFor() == handle) exportRunner_->cancel();
    }, Qt::SingleShotConnection);
    // Non-modal, as the optimizer's: the person reads on while it runs (M-08), and Cancel stops it within a band.
    auto* window = new QProgressDialog(catalog::translate(catalog::key::ExportsTitle), catalog::translate(catalog::key::OptimizeCancel), 0, 1, this);
    window->setObjectName(QStringLiteral("exportProgress"));
    window->setWindowTitle(catalog::translate(catalog::key::ExportsTitle));
    window->setWindowModality(Qt::NonModal);
    window->setMinimumDuration(0);
    window->setAutoClose(false);
    window->setAutoReset(false);
    window->setAttribute(Qt::WA_DeleteOnClose);
    connect(window, &QProgressDialog::canceled, this, &MainWindow::cancelExport);
    exportProgress_ = window;
    window->setValue(0);
    return {};
}

core::Status MainWindow::exportImages(DocumentWindow* document)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "images: refused --" << error.messageKey << error.context;
        tellCopyFailed(catalog::translate(catalog::key::ExportsRefused).arg(catalog::translateError(QString(error.messageKey), error.context)), error);
        return core::Status(error);
    };
    if (!document || !document->handle().isValid())
        return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});
    if (isCopying()) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()});
    if (const core::Permissions* permissions = services_.backend.permissions(document->handle()); permissions != nullptr)
        if (core::Status allowed = permissions->mayExport(); !allowed) return refuse(allowed.error());
    std::optional<QString> folder = answers().imagesFolder;
    if (!folder) {
        if (!aPersonCanRead()) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.revert.nobodyToAsk"), QString()});
        const QString chosen = QFileDialog::getExistingDirectory(this, catalog::translate(catalog::key::ExportsImagesTitle), folderOfDocument(*document));
        if (chosen.isEmpty()) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.export.cancelled"), QString()};
        folder = chosen;
    }
    core::EmbeddedImagesRequest request;
    request.folder = *folder;
    request.stem = stemOfDocument(*document);
    return runImagesExport(document, std::move(request));
}

core::Status MainWindow::runImagesExport(DocumentWindow* document, core::EmbeddedImagesRequest request)
{
    QPointer<MainWindow> self(this);
    QPointer<DocumentWindow> tab(document);
    const core::EmbeddedImagesRequest asked = request;
    const core::Status started = copyRunner().exportImages(
        document->handle(), std::move(request),
        [self](int done, int total) {
            if (!self) return;
            if (auto* window = qobject_cast<QProgressDialog*>(self->copyProgress_.data())) {
                window->setMaximum(total);
                window->setValue(done);
            }
            if (self->status_) self->status_->setMessage(catalog::translate(catalog::key::ExportsImagesWorking).arg(done).arg(total));
        },
        [self, tab, asked](core::Result<core::EmbeddedImagesReport> made) {
            if (!self) return;
            if (self->copyProgress_) self->copyProgress_->close();
            if (!made) {
                // A name the folder holds wrote nothing: asked, and run again replacing them.
                if (QLatin1String(made.error().messageKey) == QLatin1String("error.export.exists") && !asked.overwrite && tab
                    && askReplace(self, {made.error().context})) {
                    core::EmbeddedImagesRequest again = asked;
                    again.overwrite = true;
                    (void)self->runImagesExport(tab, std::move(again));
                    return;
                }
                self->tellCopyFailed(catalog::translate(catalog::key::ExportsRefused)
                                         .arg(catalog::translateError(QString(made.error().messageKey), made.error().context)),
                                     made.error());
                return;
            }
            const core::EmbeddedImagesReport& report = made.value();
            const int written = report.written();
            const int left = static_cast<int>(report.images.size()) - written;
            QString text = report.cancelled ? catalog::translate(catalog::key::ExportsImagesCancelled).arg(written).arg(QDir::toNativeSeparators(asked.folder))
                                            : catalog::translate(catalog::key::ExportsImagesDone).arg(written).arg(QDir::toNativeSeparators(asked.folder)).arg(left);
            if (!report.complete) text += QLatin1Char(' ') + catalog::translate(catalog::key::ExportsImagesIncomplete);
            if (report.cancelled) {
                if (self->status_) self->status_->setMessage(text);
            } else {
                self->tellCopyDone(text);
            }
            self->lastImagesReport_ = report;
        });
    if (!started) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "images: refused --" << started.error().messageKey << started.error().context;
        tellCopyFailed(catalog::translate(catalog::key::ExportsRefused)
                           .arg(catalog::translateError(QString(started.error().messageKey), started.error().context)),
                       started.error());
        return started;
    }
    auto* window = new QProgressDialog(catalog::translate(catalog::key::ExportsImagesTitle), catalog::translate(catalog::key::OptimizeCancel), 0, 1, this);
    window->setObjectName(QStringLiteral("imagesProgress"));
    window->setWindowTitle(catalog::translate(catalog::key::ExportsImagesTitle));
    window->setWindowModality(Qt::NonModal);
    window->setMinimumDuration(0);
    window->setAutoClose(false);
    window->setAutoReset(false);
    window->setAttribute(Qt::WA_DeleteOnClose);
    connect(window, &QProgressDialog::canceled, this, &MainWindow::cancelCopy);
    copyProgress_ = window;
    window->setValue(0);
    return {};
}

void MainWindow::registerExportActions()
{
    if (services_.actions.isRegistered(ActionId::ExportImage)) return;
    const auto current = []() -> DocumentWindow* {
        MainWindow* window = activeShell();
        return window ? window->currentDocument() : nullptr;
    };
    {
        core::ActionRegistry::Registration pictures;
        pictures.handler = [current](KeyContext) {
            if (DocumentWindow* document = current()) (void)activeShell()->exportPictures(document);
        };
        pictures.enable = [current] {
            const MainWindow* window = activeShell();
            const DocumentWindow* document = current();
            return document != nullptr && document->pageCount() > 0 && (ExportDialog::canAsk() || answers().choice.has_value())
                   && !(window && window->isExporting());
        };
        pictures.unavailableKey = "shell.tooltip.needsDocument";
        if (const core::Result<void> r = services_.actions.register_(ActionId::ExportImage, std::move(pictures)); !r) {
            RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "export.image registration refused --" << r.error().messageKey;
        }
    }
    core::ActionRegistry::Registration images;
    images.handler = [current](KeyContext) {
        if (DocumentWindow* document = current()) (void)activeShell()->exportImages(document);
    };
    images.enable = [current] {
        const MainWindow* window = activeShell();
        return current() != nullptr && (aPersonCanRead() || answers().imagesFolder.has_value()) && !(window && window->isCopying());
    };
    images.unavailableKey = "shell.tooltip.needsDocument";
    if (const core::Result<void> r = services_.actions.register_(ActionId::ExportImages, std::move(images)); !r) {
        RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "export.images registration refused --" << r.error().messageKey;
    }
}

} // namespace rawpage::ui
