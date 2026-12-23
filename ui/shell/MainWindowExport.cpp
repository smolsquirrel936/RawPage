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
//
// TEXT, HTML AND RTF (Stage 8 T14, D8-26; guide A-83 ... A-86): the same refusal; `TextExportDialog` (or a case's answer);
// the chosen pages' text, their tagged headings, read on the render thread through `core::PageWorkRunner` -- the links and
// which elements are headings taken on this thread first, from the document's own models; a command run meanwhile refuses
// the export (`error.pages.documentChanged`), because the text read is no longer the document's; then
// `core::CopyRunner::exportFlow` on the window's copy runner, one run at a time with a copy, which builds the flow
// document, writes it, and puts the file -- and HTML's folder beside it -- in place. A name there already wrote nothing:
// the person is asked, and it runs again replacing it.
//
// WORD (Stage 8 T15, D8-27; guide A-87 ... A-89): `export.word` the same way, written by `core/export/DocxWriter`; and Word
// and RTF through Word's OWN conversion when the dialog's engine says so (`convertFrom/officeEngine`, written back) --
// then no page is read here: `CopyRunner::exportFlow` hands the backend a call into `platform::IOfficeBridge`, the
// backend writes a copy into a scratch folder of its own, Word converts the copy, and the backend puts Word's file where
// the person asked. Word not installed disables the choice in the dialog, and refuses it here (`error.office.unavailable`).

#include "ui/shell/MainWindow.h"

#include "core/Log.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/Annotation.h"
#include "core/doc/AnnotationStore.h"
#include "core/doc/CopyRunner.h"
#include "core/doc/Document.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/doc/PageWorkRunner.h"
#include "core/doc/TagTree.h"
#include "core/doc/Permissions.h"
#include "core/export/ExportPlan.h"
#include "core/export/ExportRunner.h"
#include "core/settings/Settings.h"
#include "core/text/PageTextModel.h"
#include "platform/platform.h"
#include "ui/dialogs/ExportDialog.h"
#include "ui/dialogs/TextExportDialog.h"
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

#include <map>
#include <mutex>

namespace rawpage::ui {

using core::ActionId;
using core::KeyContext;
using core::LogSubsystem;

namespace {

struct ExportAnswers {
    std::optional<ExportDialog::Choice> choice;
    std::optional<bool> replace;
    std::optional<QString> imagesFolder;
    std::optional<TextExportDialog::Choice> flow;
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
    answers() = ExportAnswers{std::move(choice), replace, std::move(imagesFolder), std::nullopt};
}

void MainWindow::setFlowExportAnswerForTesting(std::optional<TextExportDialog::Choice> choice, std::optional<bool> replace)
{
    answers() = ExportAnswers{std::nullopt, replace, std::nullopt, std::move(choice)};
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

bool MainWindow::isExportingFlow() const
{
    return flowReading_ || flowPending_;
}

core::Status MainWindow::exportFlow(DocumentWindow* document, core::FlowFormat format)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "flow export: refused --" << error.messageKey << error.context;
        tellCopyFailed(catalog::translate(catalog::key::ExportsRefused).arg(catalog::translateError(QString(error.messageKey), error.context)), error);
        return core::Status(error);
    };
    if (!document || !document->handle().isValid() || document->pageCount() <= 0 || document->journal() == nullptr)
        return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});
    if (isCopying() || isExportingFlow()) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()});
    if (pageWork_ && pageWork_->isRunning()) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.pages.busy"), QString()});
    // D8-25, before anything is asked.
    if (const core::Permissions* permissions = services_.backend.permissions(document->handle()); permissions != nullptr)
        if (core::Status allowed = permissions->mayExport(); !allowed) return refuse(allowed.error());

    // What to read, and where it goes.
    TextExportDialog::Offer offer;
    offer.format = format;
    offer.pageCount = document->pageCount();
    offer.currentPage = document->view() ? std::clamp(document->view()->controller().currentPage(), 0, offer.pageCount - 1) : 0;
    offer.path = QDir(folderOfDocument(*document)).filePath(stemOfDocument(*document) + TextExportDialog::extensionOf(format));
    offer.layoutPreserving = services_.settings.get(core::keys::convertFrom::textLayoutPreserving);
    offer.engine = services_.settings.get(core::keys::convertFrom::officeEngine);
    platform::IOfficeBridge* bridge = services_.platform.officeBridge.get();
    offer.wordAvailable = bridge != nullptr && bridge->isAvailable(platform::IOfficeBridge::Application::Word);
    offer.sheetPerPage = services_.settings.get(core::keys::convertFrom::excelSheetPerPage);
    QPointer<DocumentWindow> tab(document);
    std::optional<TextExportDialog::Choice> choice = answers().flow;
    if (!choice) {
        if (!TextExportDialog::canAsk()) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.revert.nobodyToAsk"), QString()});
        TextExportDialog dialog(offer, this);
        if (dialog.exec() != QDialog::Accepted || !tab) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.export.cancelled"), QString()};
        choice = dialog.choice();
    }
    if (format == core::FlowFormat::Text) services_.settings.set(core::keys::convertFrom::textLayoutPreserving, choice->layoutPreserving);
    const bool office = format == core::FlowFormat::Docx || format == core::FlowFormat::Rtf;
    if (office) services_.settings.set(core::keys::convertFrom::officeEngine, choice->engine);
    if (format == core::FlowFormat::Xlsx) services_.settings.set(core::keys::convertFrom::excelSheetPerPage, choice->sheetPerPage);
    core::Result<std::vector<int>> pages = TextExportDialog::pagesOf(*choice, offer);
    if (!pages) return refuse(pages.error());
    if (choice->path.isEmpty()) return refuse(core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.export.writeFailed"), QString()});
    if (!QFileInfo(choice->path).absoluteDir().exists())
        return refuse(core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), choice->path});

    core::FlowExportRequest request;
    request.format = format;
    request.textMode = choice->layoutPreserving ? core::TextWriter::Mode::Layout : core::TextWriter::Mode::ReadingOrder;
    request.pictures = choice->picturesBeside ? core::HtmlWriter::Pictures::Beside : core::HtmlWriter::Pictures::Inside;
    request.path = choice->path;
    request.title = stemOfDocument(*document);
    // Stage 8 T16: Excel's sheets and what they are called, in the person's language.
    request.sheets = choice->sheetPerPage ? core::XlsxWriter::Sheets::PerPage : core::XlsxWriter::Sheets::PerTable;
    request.sheetNames.table = catalog::translate(catalog::key::ExportsSheetTable);
    request.sheetNames.page = catalog::translate(catalog::key::ExportsSheetPage);

    // WORD'S OWN CONVERSION (D8-27): the whole document, no page read here -- Word reads the copy it is handed.
    if (office && choice->engine == core::OfficeEngine::OfficeBridge) {
        if (!offer.wordAvailable) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.office.unavailable"), QString()});
        request.office = [bridge](const QString& pdf, const QString& output) {
            return bridge->convertFromPdf(pdf, platform::IOfficeBridge::Application::Word, output);
        };
        return runFlowExport(document, std::move(request));
    }

    // ON THIS THREAD, from the document's own models: each page's box and links, and which elements are its headings
    // (the role map followed, an unsaved retype counted) -- the worker reads copies, never the models.
    const core::Document& model = document->journal()->document();
    auto hints = std::make_shared<std::map<int, std::vector<core::TagHeading>>>();
    for (const int page : pages.value()) {
        core::FlowPage flowPage;
        flowPage.page = page;
        if (const core::Page* each = model.pages().at(page)) {
            flowPage.box = each->cropBox();
            flowPage.quarters = static_cast<int>(each->rotation()) / 90;   // a slide shows it turned (T16)
        }
        for (const std::size_t at : model.annotations().onPage(page)) {
            const core::Annotation& annotation = model.annotations().at(at);
            if (annotation.subtype == core::AnnotationSubtype::Link && annotation.action.kind == core::OutlineAction::Kind::Uri)
                flowPage.links.push_back(core::FlowLink{annotation.rect, annotation.action.uri});
        }
        hints->emplace(page, model.tags().headingsOn(page));
        request.pages.push_back(std::move(flowPage));
    }

    // EVERY PAGE READ ON THE RENDER THREAD (CLAUDE.md: the UI thread never parses): its text and its tagged headings.
    struct Read {
        std::mutex mutex;
        std::map<int, std::shared_ptr<const core::text::PageTextModel>> models;
        std::map<int, std::vector<core::FlowHeadingHint>> headings;
    };
    auto read = std::make_shared<Read>();
    core::IDocumentBackend* backend = &services_.backend;
    const core::DocumentHandle handle = document->handle();
    const core::Revision revision = document->revision();
    if (!pageWork_) pageWork_ = std::make_unique<core::PageWorkRunner>(services_.renderScheduler);
    QPointer<MainWindow> self(this);
    auto held = std::make_shared<core::FlowExportRequest>(std::move(request));
    const core::Status started = pageWork_->start(
        handle, pages.value(),
        [backend, handle, read, hints](int page) {
            std::vector<core::HeadingLine> lines;
            const auto asked = hints->find(page);
            if (asked != hints->end() && !asked->second.empty()) (void)backend->structureHeadings(handle, page, asked->second, lines);
            auto text = std::make_shared<core::text::PageTextModel>(page);
            bool readText = false;
            if (core::ITextExtractor* extractor = backend->textExtractor(handle)) readText = static_cast<bool>(extractor->extractPage(handle, page, *text));
            const std::lock_guard<std::mutex> guard(read->mutex);
            if (readText) read->models[page] = std::move(text);
            for (const core::HeadingLine& line : lines)
                read->headings[page].push_back(core::FlowHeadingHint{line.level, core::PdfPoint{line.left, line.top}});
        },
        [self, tab, read, held, revision](core::Status done) {
            if (!self) return;
            self->flowReading_ = false;
            const auto failed = [&](const core::Error& error) {
                RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "flow export: refused --" << error.messageKey << error.context;
                self->tellCopyFailed(catalog::translate(catalog::key::ExportsRefused).arg(catalog::translateError(QString(error.messageKey), error.context)),
                                     error);
            };
            if (!tab) return;
            if (!done) return failed(done.error());
            // A COMMAND IN BETWEEN: the text read is no longer the document's.
            if (tab->revision() != revision) return failed(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.pages.documentChanged"), QString()});
            {
                const std::lock_guard<std::mutex> guard(read->mutex);
                for (core::FlowPage& page : held->pages) {
                    if (auto text = read->models.find(page.page); text != read->models.end()) page.model = text->second;
                    if (auto headings = read->headings.find(page.page); headings != read->headings.end()) page.headings = headings->second;
                }
            }
            (void)self->runFlowExport(tab, std::move(*held));
        });
    if (!started) return refuse(started.error());
    flowReading_ = true;
    connect(document, &QObject::destroyed, this, [this, handle] {
        if (pageWork_ && pageWork_->isRunning() && pageWork_->runningFor() == handle) {
            pageWork_->cancel();
            flowReading_ = false;
        }
    }, Qt::SingleShotConnection);
    if (status_) status_->setMessage(catalog::translate(catalog::key::ExportsFlowReading).arg(static_cast<int>(pages.value().size())));
    return {};
}

core::Status MainWindow::runFlowExport(DocumentWindow* document, core::FlowExportRequest request)
{
    QPointer<MainWindow> self(this);
    QPointer<DocumentWindow> tab(document);
    auto asked = std::make_shared<const core::FlowExportRequest>(request);
    const core::Status started = copyRunner().exportFlow(document->handle(), std::move(request), [self, tab, asked](core::Result<core::FlowExportReport> made) {
        if (!self) return;
        self->flowPending_ = false;
        if (!made) {
            // A name there already wrote nothing: asked, and run again replacing it -- and the person's own no said on the
            // status bar, never painted red (Stage 8 guide I-37).
            if (QLatin1String(made.error().messageKey) == QLatin1String("error.export.exists") && !asked->overwrite && tab) {
                const bool someoneAsked = aPersonCanRead() || answers().replace.has_value();
                if (askReplace(self, {made.error().context})) {
                    core::FlowExportRequest again = *asked;
                    again.overwrite = true;
                    (void)self->runFlowExport(tab, std::move(again));
                    return;
                }
                if (someoneAsked) {
                    if (self->status_) self->status_->setMessage(catalog::translateError(QStringLiteral("error.export.cancelled"), QString()));
                    return;
                }
            }
            self->tellCopyFailed(catalog::translate(catalog::key::ExportsRefused)
                                     .arg(catalog::translateError(QString(made.error().messageKey), made.error().context)),
                                 made.error());
            return;
        }
        const core::FlowExportReport& report = made.value();
        QString text = catalog::translate(report.engine == core::OfficeEngine::OfficeBridge ? catalog::key::ExportsFlowDoneWord
                                                                                            : catalog::key::ExportsFlowDone)
                           .arg(QDir::toNativeSeparators(report.path))
                           .arg(report.pages);
        if (!report.picturesRefused.isEmpty())
            text += QLatin1Char(' ') + catalog::translate(catalog::key::ExportsFlowPicturesRefused).arg(catalog::translateError(report.picturesRefused, QString()));
        if (report.picturesLeft > 0) text += QLatin1Char(' ') + catalog::translate(catalog::key::ExportsFlowPicturesLeft).arg(report.picturesLeft);
        if (report.unmapped > 0) text += QLatin1Char(' ') + catalog::translate(catalog::key::ExportsFlowUnmapped).arg(report.unmapped);
        if (!report.tablesFound) text += QLatin1Char(' ') + catalog::translate(catalog::key::ExportsFlowNoTables);
        self->tellCopyDone(text);
        self->lastFlowReport_ = report;
    });
    if (!started) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "flow export: refused --" << started.error().messageKey << started.error().context;
        tellCopyFailed(catalog::translate(catalog::key::ExportsRefused).arg(catalog::translateError(QString(started.error().messageKey), started.error().context)),
                       started.error());
        return started;
    }
    flowPending_ = true;
    if (status_) status_->setMessage(catalog::translate(asked->office ? catalog::key::ExportsFlowWorkingWord : catalog::key::ExportsFlowWorking));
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
    // S8 T14: text, HTML and RTF -- one handler, its format; Word at T15, Excel and PowerPoint at T16.
    const std::pair<ActionId, core::FlowFormat> flows[] = {{ActionId::ExportText, core::FlowFormat::Text},
                                                           {ActionId::ExportHtml, core::FlowFormat::Html},
                                                           {ActionId::ExportRtf, core::FlowFormat::Rtf},
                                                           {ActionId::ExportWord, core::FlowFormat::Docx},
                                                           {ActionId::ExportExcel, core::FlowFormat::Xlsx},
                                                           {ActionId::ExportPowerPoint, core::FlowFormat::Pptx}};
    for (const auto& [id, format] : flows) {
        core::ActionRegistry::Registration flow;
        flow.handler = [current, format = format](KeyContext) {
            if (DocumentWindow* document = current()) (void)activeShell()->exportFlow(document, format);
        };
        flow.enable = [current] {
            const MainWindow* window = activeShell();
            const DocumentWindow* document = current();
            return document != nullptr && document->pageCount() > 0 && (TextExportDialog::canAsk() || answers().flow.has_value())
                   && !(window && (window->isCopying() || window->isExportingFlow()));
        };
        flow.unavailableKey = "shell.tooltip.needsDocument";
        if (const core::Result<void> r = services_.actions.register_(id, std::move(flow)); !r) {
            RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "flow export registration refused --" << r.error().messageKey;
        }
    }
}

} // namespace rawpage::ui
