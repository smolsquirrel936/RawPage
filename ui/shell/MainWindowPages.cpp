// ui/shell/MainWindowPages -- the thumbnails pane's edits: the page actions §8's Page Thumbnails table names, the drag,
// the clipboard and the insert, delete and replace dialogs. Stage 7 T8 (`Stage7-Assembly-Plan.md` §6, D7-13, D7-20); and
// Stage 7 T9's boxes, crop tool, resize, renumber and embedded thumbnails (D7-15, D7-32).
// A translation unit of `MainWindow` for `MainWindowExchange.cpp`'s reason: one feature's registrations and handlers
// in one place, the window's own file already the size it is.
//
// EVERY HANDLER IS A COMMAND HANDED TO A JOURNAL (CLAUDE.md: `ui/`'s whole mutation vocabulary), and every one goes
// through `runPageCommand`, so D7-20's warning and the report of what a command did to references (D7-2) are said in
// one place for every surface -- a key, the ribbon, the tool finder, a drag, a paste.
//
// THE PAGES ARE THE SET (D7-13): `selectedPagesOf` -- the thumbnails' set when the pane shows the document, else the
// view's current page. A handler resolves the window and its document when it runs, never when it was registered
// (convention 14); a command that needs a person is DISABLED where there is none (convention 16).

#include "ui/shell/MainWindow.h"

#include "core/Log.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/Assembly.h"
#include "core/doc/Attachments.h"
#include "core/doc/CopiedPages.h"
#include "core/doc/Document.h"
#include "core/doc/PageMap.h"
#include "core/doc/PageRanges.h"
#include "core/doc/PageReconnect.h"
#include "core/doc/PageTree.h"
#include "core/doc/PageWorkRunner.h"
#include "core/doc/Permissions.h"
#include "core/render/RenderRequest.h"
#include "core/settings/Settings.h"
#include "ui/panes/ThumbnailsPane.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MessageBar.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/PageView.h"
#include "ui/viewer/SelectionDrag.h"
#include "ui/viewer/ViewportController.h"
#include "ui/viewer/tools/StampTool.h"

#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QPointer>
#include <QStringList>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>

namespace rawpage::ui {

using core::ActionId;
using core::KeyContext;
using core::LogSubsystem;

namespace {

// What a page command did to references (D7-2), or nothing: the five commands that report.
const core::PageCommandReport* reportOf(const core::Command* command)
{
    if (const auto* move = dynamic_cast<const core::MovePagesCommand*>(command)) return &move->report();
    if (const auto* deleted = dynamic_cast<const core::DeletePagesCommand*>(command)) return &deleted->report();
    if (const auto* duplicate = dynamic_cast<const core::DuplicatePagesCommand*>(command)) return &duplicate->report();
    if (const auto* insert = dynamic_cast<const core::InsertPagesCommand*>(command)) return &insert->report();
    if (const auto* replace = dynamic_cast<const core::ReplacePagesCommand*>(command)) return &replace->report();
    return nullptr;
}

// THE REPORT IN WORDS: per kind, how many and what was done to them -- *Bookmarks: 1 cleared; Named destinations: 1
// removed*. Each reference, with its name and object, is in the log (`PageCommandReport`'s names are diagnostic).
QString describe(const core::PageCommandReport& report)
{
    std::map<std::pair<int, int>, int> counted;
    for (const core::PageReference& reference : report.references)
        ++counted[{static_cast<int>(reference.kind), static_cast<int>(reference.treatment)}];
    QStringList parts;
    for (const auto& [key, count] : counted) {
        const auto kind = static_cast<core::PageReference::Kind>(key.first);
        const auto treatment = static_cast<core::PageReference::Treatment>(key.second);
        parts << catalog::translate(catalog::key::PagesReportEntry)
                     .arg(catalog::translate(QStringLiteral("pages.reference.") + QLatin1String(core::pageReferenceKindName(kind))),
                          catalog::translate(QStringLiteral("pages.treatment.") + QLatin1String(core::pageReferenceTreatmentName(treatment)))
                              .arg(count));
    }
    return parts.join(QStringLiteral("; "));
}

// The pages a set of `pages` lands on moved one place by `step`: the set's leading edge one further, gathered there.
// Nothing for a move that changes nothing.
std::optional<core::PageMap> steppedMap(int count, const std::vector<int>& pages, int step)
{
    if (pages.empty() || count <= 0) return std::nullopt;
    const int n = static_cast<int>(pages.size());
    const int to = step < 0 ? pages.front() - 1 : pages.back() + 1 - (n - 1);
    std::optional<core::PageMap> map = core::PageMap::move(count, pages, std::clamp(to, 0, count - n));
    if (!map || map->isIdentity()) return std::nullopt;
    return map;
}

int stepTarget(int count, const std::vector<int>& pages, int step)
{
    const int n = static_cast<int>(pages.size());
    const int to = step < 0 ? pages.front() - 1 : pages.back() + 1 - (n - 1);
    return std::clamp(to, 0, count - n);
}

} // namespace

std::vector<int> MainWindow::selectedPagesOf(const DocumentWindow& document) const
{
    if (thumbnails_ != nullptr && thumbnails_->document() == document.handle()) {
        std::vector<int> pages = thumbnails_->commandPages();
        if (!pages.empty()) return pages;
    }
    const int current = document.view() ? document.view()->controller().currentPage() : 0;
    return document.pageCount() > 0 ? std::vector<int>{std::clamp(current, 0, document.pageCount() - 1)} : std::vector<int>{};
}

core::Status MainWindow::runPageCommand(DocumentWindow* document, std::unique_ptr<core::Command> command)
{
    const auto say = [this](const QString& text) {
        if (status_) status_->setMessage(text);
    };
    if (document == nullptr || document->journal() == nullptr || !command) {
        const core::Error error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
        say(catalog::translateError(QString(error.messageKey), error.context));
        return error;
    }

    // D7-20: SAID BEFORE THE FIRST, AND ONCE. The banner is a condition the document keeps, so a tab switch away and back
    // shows it again -- until the person CLOSES it, which drops the condition (`MessageBar::closedByUser`, Stage 7 guide
    // I-29). Whether it was SAID is the document's separate flag, so neither a second command nor one after the close
    // raises it again.
    const int signatures = services_.backend.signatureCount(document->handle());
    const int signedKind = static_cast<int>(MessageBar::Kind::Signed);
    if (signatures > 0 && !document->signedWarned()) {
        const QString text = catalog::translate(catalog::key::PagesSignedWarning).arg(signatures);
        document->markSignedWarned();
        document->setCondition(signedKind, text);
        if (messageBar_ && document == currentDocument()) messageBar_->showMessage({MessageBar::Kind::Signed, text, {}, {}});
        RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "pages: warned that" << signatures << "signature(s) of" << document->title()
                                           << "will read as modified";
    }

    const core::Command* raw = command.get();
    const QString name = catalog::translateText(command->name());
    const core::Status status = document->journal()->run(std::move(command));
    if (!status) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "page command refused --" << status.error().messageKey << status.error().context;
        say(catalog::translate(catalog::key::PagesRefused).arg(name, catalog::translateError(QString(status.error().messageKey),
                                                                                             status.error().context)));
        return status;
    }
    // THE COMMAND LIVES IN THE JOURNAL'S HISTORY NOW, so its report can be read; a refusal above never reaches here.
    const core::PageCommandReport* report = reportOf(raw);
    if (report != nullptr && !report->isEmpty()) {
        for (const core::PageReference& reference : report->references)
            RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "pages: reference" << core::pageReferenceKindName(reference.kind)
                                               << core::pageReferenceTreatmentName(reference.treatment) << reference.name
                                               << "object" << reference.object << "page" << reference.page;
        say(catalog::translate(catalog::key::PagesDoneReported).arg(name, describe(*report)));
    } else {
        say(catalog::translate(catalog::key::PagesDone).arg(name));
    }
    return status;
}

core::Status MainWindow::deletePages(DocumentWindow* document, const std::vector<int>& pages)
{
    return runPageCommand(document, std::make_unique<core::DeletePagesCommand>(pages));
}

core::Status MainWindow::stepPages(DocumentWindow* document, const std::vector<int>& pages, int step)
{
    if (document == nullptr) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
    if (!steppedMap(document->pageCount(), pages, step)) return {};   // already there: nothing to undo
    return runPageCommand(document, std::make_unique<core::MovePagesCommand>(pages, stepTarget(document->pageCount(), pages, step)));
}

core::Status MainWindow::duplicatePages(DocumentWindow* document, const std::vector<int>& pages)
{
    return runPageCommand(document, std::make_unique<core::DuplicatePagesCommand>(pages));
}

core::Status MainWindow::movePagesTo(DocumentWindow* document, const std::vector<int>& pages, int insertionIndex)
{
    if (document == nullptr || pages.empty())
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
    // BEFORE PAGE n, AS THE PANE COUNTED: the pages that were above the marker leave, so the set lands at the marker less
    // them -- `MovePagesCommand`'s `to` counts the document after the move.
    const int count = document->pageCount();
    const int above = static_cast<int>(std::count_if(pages.begin(), pages.end(), [insertionIndex](int page) { return page < insertionIndex; }));
    const int to = std::clamp(insertionIndex - above, 0, std::max(0, count - static_cast<int>(pages.size())));
    const std::optional<core::PageMap> map = core::PageMap::move(count, pages, to);
    if (!map || map->isIdentity()) return {};   // dropped where they were: nothing changes, nothing to undo
    return runPageCommand(document, std::make_unique<core::MovePagesCommand>(pages, to));
}

core::Status MainWindow::dropPages(DocumentWindow* document, core::DocumentHandle source, const std::vector<int>& pages,
                                   int insertionIndex)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "page drop refused --" << error.messageKey << error.context;
        if (status_) status_->setMessage(catalog::translateError(QString(error.messageKey), error.context));
        return core::Status(error);
    };
    if (document == nullptr) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});
    // THE SOURCE AS IT STANDS AT THE DROP -- its unsaved edits included -- copied once; the source changes in nothing.
    core::Result<std::unique_ptr<core::AssemblySource>> snapshot = services_.backend.assemblySource(source);
    if (!snapshot) return refuse(snapshot.error());
    core::Result<core::CopiedPages> copied = snapshot.value()->copy(pages);
    if (!copied) return refuse(copied.error());
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "pages: dropped" << copied.value().pageCount << "page(s) of handle"
                                       << static_cast<int>(source.id) << "into" << document->title() << "at" << insertionIndex;
    return runPageCommand(document, std::make_unique<core::InsertPagesCommand>(
                                        std::clamp(insertionIndex, 0, document->pageCount()), std::move(copied).value()));
}

void MainWindow::outgoingPages(DeferredMimeData& offered, core::DocumentHandle handle, const std::vector<int>& pages)
{
    DocumentWindow* document = currentDocument();
    if (document == nullptr || document->handle() != handle || pages.empty()) return;
    core::IDocumentBackend* backend = &services_.backend;

    // THE CLIPBOARD'S FLAVOUR, as `copyPages` makes it: the pages as the screen shows them, unsaved edits included.
    offered.defer(QLatin1String(core::kPagesMimeType), [backend, handle, pages]() -> QByteArray {
        core::Result<std::unique_ptr<core::AssemblySource>> snapshot = backend->assemblySource(handle);
        if (!snapshot) {
            RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "drag: the pages could not be copied --" << snapshot.error().messageKey;
            return {};
        }
        core::Result<core::CopiedPages> copied = snapshot.value()->copy(pages);
        if (!copied) {
            RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "drag: the pages could not be copied --" << copied.error().messageKey;
            return {};
        }
        return core::encodeCopiedPages(copied.value());
    });

    // A FILE, for a target that takes files -- a folder, a mail, a program -- unless dragging out is refused (D8-25).
    if (services_.attachmentRoot.isEmpty()) return;
    if (const core::Permissions* permissions = backend->permissions(handle); permissions != nullptr && !permissions->mayExport()) {
        RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "drag: no file offered -- the document does not permit copying";
        return;
    }
    const QString stem = QFileInfo(!document->path().isEmpty() ? document->path() : document->sourcePath()).completeBaseName();
    const QString name = core::safeFileName(catalog::translate(catalog::key::AssemblySuggestedName)
                                                .arg(stem.isEmpty() ? QFileInfo(document->title()).completeBaseName() : stem))
                         + QLatin1String(".pdf");
    const QString root = services_.attachmentRoot;
    offered.defer(QStringLiteral("text/uri-list"), [backend, handle, pages, name, root]() -> QByteArray {
        // A FOLDER OF ITS OWN PER FILE MADE, as an opened attachment has (D6-17): two drags of one document never meet.
        static int made = 0;
        const QString folder = QDir(root).filePath(QStringLiteral("drag-%1").arg(++made));
        core::Result<std::unique_ptr<core::AssemblySource>> snapshot = backend->assemblySource(handle);
        if (!snapshot) {
            RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "drag: no file made --" << snapshot.error().messageKey;
            return {};
        }
        core::Result<std::vector<core::WrittenDocument>> written = snapshot.value()->write({core::AssemblyOutput{pages, name}}, folder);
        if (!written) {
            RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "drag: no file made --" << written.error().messageKey << written.error().context;
            return {};
        }
        if (written.value().empty()) return {};
        const core::WrittenDocument& file = written.value().front();
        RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "drag: made" << file.path << "--" << file.pageCount << "page(s)," << file.bytes << "bytes";
        return QUrl::fromLocalFile(file.path).toEncoded() + QByteArrayLiteral("\r\n");
    });
}

core::Status MainWindow::copyPages(DocumentWindow* document, const std::vector<int>& pages)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "page copy refused --" << error.messageKey << error.context;
        if (status_) status_->setMessage(catalog::translateError(QString(error.messageKey), error.context));
        return core::Status(error);
    };
    if (document == nullptr || pages.empty())
        return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});
    core::Result<std::unique_ptr<core::AssemblySource>> snapshot = services_.backend.assemblySource(document->handle());
    if (!snapshot) return refuse(snapshot.error());
    core::Result<core::CopiedPages> copied = snapshot.value()->copy(pages);
    if (!copied) return refuse(copied.error());
    const QByteArray payload = core::encodeCopiedPages(copied.value());
    // WHAT NAMED THEM, AND WHAT THEY NAME (Stage 7 guide I-23, D7-37): kept with this document, for a paste back into it.
    if (document->journal() != nullptr)
        document->setCopiedReferences(QCryptographicHash::hash(payload, QCryptographicHash::Sha256),
                                      core::referencesOfPages(document->journal()->document(), pages));
    auto* mime = new QMimeData;
    mime->setData(QLatin1String(core::kPagesMimeType), payload);
    QGuiApplication::clipboard()->setMimeData(mime);
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "pages: copied" << copied.value().pageCount << "page(s) of" << document->title() << "--"
                                       << copied.value().graph.size() << "bytes";
    if (status_) status_->setMessage(catalog::translate(catalog::key::PagesCopied).arg(copied.value().pageCount));
    return {};
}

core::Status MainWindow::cutPages(DocumentWindow* document, const std::vector<int>& pages)
{
    // A CUT IS A COPY AND ONE DELETE (D7-13, D6-22's shape): the delete only once the copy is on the clipboard.
    if (const core::Status copied = copyPages(document, pages); !copied) return copied;
    return deletePages(document, pages);
}

int MainWindow::clipboardPageCount()
{
    const QClipboard* clipboard = QGuiApplication::clipboard();
    const QMimeData* held = clipboard != nullptr ? clipboard->mimeData() : nullptr;
    if (held == nullptr) return 0;
    if (!held->hasFormat(QLatin1String(core::kPagesMimeType))) return held->hasImage() ? 1 : 0;   // S7 T15: an image, one page
    const core::Result<core::CopiedPages> pages = core::decodeCopiedPages(held->data(QLatin1String(core::kPagesMimeType)));
    return pages ? pages.value().pageCount : 0;
}

core::Status MainWindow::pastePages(DocumentWindow* document, int at)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "page paste refused --" << error.messageKey << error.context;
        if (status_) status_->setMessage(catalog::translateError(QString(error.messageKey), error.context));
        return core::Status(error);
    };
    const QClipboard* clipboard = QGuiApplication::clipboard();
    const QMimeData* held = clipboard != nullptr ? clipboard->mimeData() : nullptr;
    // AN IMAGE ON THE CLIPBOARD, and no RawPage pages (Stage 7 T15, Q5(d), D7-31(j)): one page of the image's own size,
    // the image drawn over it -- decoded here, in `ui/` (convention 3), and made a page by the backend, the payload an
    // insert carries like any other.
    if (document != nullptr && held != nullptr && !held->hasFormat(QLatin1String(core::kPagesMimeType)) && held->hasImage()) {
        core::Result<core::StampImage> image = stampImageOf(qvariant_cast<QImage>(held->imageData()));
        if (!image) return refuse(image.error());
        core::Result<core::CopiedPages> page = services_.backend.imagePage(image.value());
        if (!page) return refuse(page.error());
        RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "pages: an image pasted as a page --" << image.value().width << "x" << image.value().height
                                           << "pixels";
        return runPageCommand(document, std::make_unique<core::InsertPagesCommand>(std::clamp(at, 0, document->pageCount()),
                                                                                   std::move(page).value()));
    }
    if (document == nullptr || held == nullptr || !held->hasFormat(QLatin1String(core::kPagesMimeType)))
        return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.clipboard.noPages"), QString()});
    // SOMEONE ELSE'S BYTES, maybe another process's: bounded and checked before a command exists (`decodeCopiedPages`).
    const QByteArray payload = held->data(QLatin1String(core::kPagesMimeType));
    core::Result<core::CopiedPages> pages = core::decodeCopiedPages(payload);
    if (!pages) return refuse(pages.error());
    const int where = std::clamp(at, 0, document->pageCount());
    // PASTED BACK INTO THE DOCUMENT IT CAME FROM (Stage 7 guide I-23, D7-37): what named the pages, and what they named,
    // that still goes nowhere is named again -- the record this document kept when the same payload was copied out.
    core::PageReconnection reconnection;
    if (document->journal() != nullptr) {
        if (const core::CopiedPageReferences* references =
                document->copiedReferencesFor(QCryptographicHash::hash(payload, QCryptographicHash::Sha256))) {
            reconnection = core::reconnectionFor(document->journal()->document(), *references, where, pages.value().pageCount);
            RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "pages: pasted back into" << document->title() << "--"
                                               << static_cast<int>(reconnection.incoming.size()) << "reference(s) to them and"
                                               << static_cast<int>(reconnection.outgoing.size()) << "of their link(s) named again";
        }
    }
    return runPageCommand(document, std::make_unique<core::InsertPagesCommand>(where, std::move(pages).value(), QString(),
                                                                               std::move(reconnection)));
}

core::Status MainWindow::insertPages(DocumentWindow* document, const InsertPagesDialog::Choice& choice)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "insert refused --" << error.messageKey << error.context;
        if (status_) status_->setMessage(catalog::translateError(QString(error.messageKey), error.context));
        return core::Status(error);
    };
    if (document == nullptr) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});
    core::Result<core::CopiedPages> copied = core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.pages.noFile"), QString()};
    switch (choice.source) {
    case InsertPagesDialog::Source::File: {
        // THE FILE IS COUNTED FIRST, so a range typed against it -- `3-`, or none for every page -- means its pages.
        const core::Result<int> count = services_.backend.filePageCount(choice.path);
        if (!count) return refuse(count.error());
        std::vector<int> pages;
        if (choice.range.isEmpty()) {
            for (int page = 0; page < count.value(); ++page) pages.push_back(page);
        } else {
            core::Result<std::vector<int>> parsed = core::parsePageRanges(choice.range, count.value());
            if (!parsed) return refuse(parsed.error());
            pages = std::move(parsed).value();
        }
        copied = services_.backend.copyPages(choice.path, pages);
        break;
    }
    case InsertPagesDialog::Source::Blank:
        copied = services_.backend.blankPages(choice.blankSize, choice.blankCount);
        break;
    case InsertPagesDialog::Source::Clipboard:
        return pastePages(document, choice.at);
    }
    if (!copied) return refuse(copied.error());
    return runPageCommand(document, std::make_unique<core::InsertPagesCommand>(std::clamp(choice.at, 0, document->pageCount()),
                                                                               std::move(copied).value()));
}

core::Status MainWindow::replacePages(DocumentWindow* document, const ReplacePagesDialog::Choice& choice)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "replace refused --" << error.messageKey << error.context;
        if (status_) status_->setMessage(catalog::translateError(QString(error.messageKey), error.context));
        return core::Status(error);
    };
    if (document == nullptr || choice.pages.empty())
        return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});
    const core::Result<int> count = services_.backend.filePageCount(choice.path);
    if (!count) return refuse(count.error());
    // AS MANY AS ARE REPLACED, from the first page asked: a file too short to give them is refused by the command's own key.
    const int n = static_cast<int>(choice.pages.size());
    if (choice.sourceFirst < 0 || choice.sourceFirst + n > count.value())
        return refuse(core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.edit.replaceCount"),
                                  QString::number(count.value())});
    std::vector<int> source;
    for (int page = choice.sourceFirst; page < choice.sourceFirst + n; ++page) source.push_back(page);
    core::Result<core::CopiedPages> copied = services_.backend.copyPages(choice.path, source);
    if (!copied) return refuse(copied.error());
    return runPageCommand(document, std::make_unique<core::ReplacePagesCommand>(choice.pages, std::move(copied).value()));
}

void MainWindow::updatePageBadges()
{
    if (thumbnails_ == nullptr) return;
    const DocumentWindow* document = currentDocument();
    const core::CommandJournal* journal = document != nullptr ? document->journal() : nullptr;
    const core::AnnotationStore* store = journal != nullptr ? &journal->document().annotations()
                                         : (document != nullptr ? services_.backend.annotations(document->handle()) : nullptr);
    std::vector<core::AnnotationStore::PageCarries> badges;
    if (store != nullptr && store->status()) {
        badges.reserve(static_cast<std::size_t>(std::max(0, store->pageCount())));
        for (int page = 0; page < store->pageCount(); ++page) badges.push_back(store->carries(page));
    }
    thumbnails_->setBadges(std::move(badges));
}

// ==========================================================================================
// Boxes, crop, resize, renumber, thumbnails -- Stage 7 T9 (D7-15, D7-32)
// ==========================================================================================

namespace {

// Where `box` sits inside `media`: its inset from each edge -- left, bottom, right, top -- in points.
std::array<double, 4> marginsOf(core::PdfRect box, core::PdfRect media)
{
    return {box.left() - media.left(), box.bottom() - media.bottom(), media.right() - box.right(), media.top() - box.top()};
}

// `media` inset by the four margins.
core::PdfRect inset(core::PdfRect media, double left, double bottom, double right, double top)
{
    const double x0 = media.left() + left;
    const double y0 = media.bottom() + bottom;
    return core::PdfRect{core::PdfPoint{x0, y0}, core::PdfSize{media.right() - right - x0, media.top() - top - y0}};
}

void assign(core::PageBoxes& boxes, core::PageBoxKind kind, std::optional<core::PdfRect> box)
{
    switch (kind) {
    case core::PageBoxKind::Media: if (box) boxes.media = *box; break;
    case core::PageBoxKind::Crop: boxes.crop = box; break;
    case core::PageBoxKind::Bleed: boxes.bleed = box; break;
    case core::PageBoxKind::Trim: boxes.trim = box; break;
    case core::PageBoxKind::Art: boxes.art = box; break;
    }
}

core::Error pagesChanged()
{
    return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.pages.documentChanged"), QString()};
}

} // namespace

bool MainWindow::isMeasuringPages() const
{
    return pageWork_ && pageWork_->isRunning();
}

core::Status MainWindow::cropPages(DocumentWindow* document, const CropPagesDialog::Choice& choice)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "crop refused --" << error.messageKey << error.context;
        if (status_) status_->setMessage(catalog::translateError(QString(error.messageKey), error.context));
        return core::Status(error);
    };
    if (document == nullptr || document->journal() == nullptr || choice.pages.empty())
        return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});
    const core::PageTree& model = document->journal()->document().pages();
    const std::vector<int> pages = choice.sameSize ? core::pagesOfSameSize(model, choice.pages.front()) : choice.pages;
    if (pages.empty()) return refuse(core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.pages.noneMatch"), QString()});

    if (choice.how != CropPagesDialog::How::WhiteMargins) {
        // EACH PAGE FROM ITS OWN MEDIABOX: a range of pages of different sizes keeps each one's margins.
        std::vector<core::PageBoxes> boxes;
        for (const int page : pages) {
            core::PageBoxes made = core::boxesOf(*model.at(page));
            if (choice.how == CropPagesDialog::How::Remove) assign(made, choice.box, std::nullopt);
            else assign(made, choice.box, inset(made.media, choice.left, choice.bottom, choice.right, choice.top));
            boxes.push_back(made);
        }
        return runPageCommand(document, std::make_unique<core::CropPagesCommand>(pages, std::move(boxes)));
    }

    // REMOVE WHITE MARGINS: each page's CONTENT box, which the engine measures, page by page, on the render thread.
    if (!pageWork_) pageWork_ = std::make_unique<core::PageWorkRunner>(services_.renderScheduler);
    if (pageWork_->isRunning()) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.pages.busy"), QString()});
    struct Found {
        std::mutex mutex;
        std::map<int, std::optional<core::PdfRect>> content;
    };
    auto found = std::make_shared<Found>();
    core::IDocumentBackend* backend = &services_.backend;
    const core::DocumentHandle handle = document->handle();
    const core::Revision revision = document->journal()->revision();
    const QPointer<MainWindow> self(this);
    const QPointer<DocumentWindow> target(document);
    const double padding = choice.padding;
    const auto began = std::chrono::steady_clock::now();
    const core::Status started = pageWork_->start(
        handle, pages,
        [backend, handle, found](int page) {
            // A page with nothing on it, or one the engine will not read, keeps the box it has.
            const core::Result<core::PdfRect> box = backend->contentBox(handle, page);
            const std::lock_guard<std::mutex> guard(found->mutex);
            found->content[page] = box ? std::optional<core::PdfRect>(box.value()) : std::nullopt;
        },
        [self, target, pages, found, padding, revision, began](core::Status done) {
            if (!self || !target) return;
            const auto refused = [&](const core::Error& error) {
                if (self->status_) self->status_->setMessage(catalog::translateError(QString(error.messageKey), error.context));
            };
            if (!done) return refused(done.error());
            // A COMMAND IN BETWEEN made these the boxes of other pages: nothing is cropped.
            if (target->journal() == nullptr || target->journal()->revision() != revision) return refused(pagesChanged());
            const core::PageTree& now = target->journal()->document().pages();
            std::vector<core::PageBoxes> boxes;
            int measured = 0;
            {
                const std::lock_guard<std::mutex> guard(found->mutex);
                for (const int page : pages) {
                    core::PageBoxes made = core::boxesOf(*now.at(page));
                    const auto content = found->content.find(page);
                    if (content != found->content.end() && content->second) {
                        made.crop = core::whiteMarginBox(*content->second, padding, now.at(page)->cropBox());
                        ++measured;
                    }
                    boxes.push_back(made);
                }
            }
            RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "pages: white margins of" << static_cast<int>(pages.size()) << "page(s) measured in"
                                               << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count()
                                               << "ms;" << measured << "with content";
            (void)self->runPageCommand(target, std::make_unique<core::CropPagesCommand>(pages, std::move(boxes)));
        });
    if (!started) return refuse(started.error());
    connect(document, &QObject::destroyed, this, [this, handle] {
        if (pageWork_ && pageWork_->isRunning() && pageWork_->runningFor() == handle) pageWork_->cancel();
    }, Qt::SingleShotConnection);
    if (pageWork_->isRunning() && status_)
        status_->setMessage(catalog::translate(catalog::key::PagesMeasuringMargins).arg(static_cast<int>(pages.size())));
    return {};
}

core::Status MainWindow::cropToBox(DocumentWindow* document, int page, core::PdfRect box)
{
    if (document == nullptr || document->journal() == nullptr || page < 0 || page >= document->pageCount())
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
    const core::Page& shown = *document->journal()->document().pages().at(page);
    const std::array<double, 4> margins = marginsOf(box, shown.mediaBox());
    if (CropPagesDialog::canAsk()) {
        const std::optional<CropPagesDialog::Choice> choice = CropPagesDialog::ask(
            this, document->pageCount(), {page}, margins, services_.settings.get(core::keys::documents::cropRemoveWhiteMargins));
        return choice ? cropPages(document, *choice) : core::Status{};
    }
    // NOBODY TO ASK (convention 16): the box dragged is the crop, of the page it was dragged on.
    core::PageBoxes boxes = core::boxesOf(shown);
    boxes.crop = box;
    return runPageCommand(document, std::make_unique<core::CropPagesCommand>(std::vector<int>{page}, std::vector<core::PageBoxes>{boxes}));
}

core::Status MainWindow::resizePages(DocumentWindow* document, const ResizePagesDialog::Choice& choice)
{
    return runPageCommand(document, std::make_unique<core::ResizePagesCommand>(choice.pages, choice.size, choice.scale, choice.anchor));
}

core::Status MainWindow::renumberPages(DocumentWindow* document, const RenumberPagesDialog::Choice& choice)
{
    return runPageCommand(document,
                          std::make_unique<core::RenumberPagesCommand>(choice.pages, choice.style, choice.prefix, choice.start));
}

core::Status MainWindow::removeThumbnails(DocumentWindow* document)
{
    if (document == nullptr) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
    std::vector<int> pages;
    for (int page = 0; page < document->pageCount(); ++page) pages.push_back(page);
    return runPageCommand(document, std::make_unique<core::SetEmbeddedThumbnailsCommand>(pages, std::vector<core::PageThumbnail>{}));
}

core::Status MainWindow::embedThumbnails(DocumentWindow* document)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "thumbnails refused --" << error.messageKey << error.context;
        if (status_) status_->setMessage(catalog::translateError(QString(error.messageKey), error.context));
        return core::Status(error);
    };
    if (document == nullptr || document->journal() == nullptr || document->pageCount() <= 0)
        return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});
    if (!pageWork_) pageWork_ = std::make_unique<core::PageWorkRunner>(services_.renderScheduler);
    if (pageWork_->isRunning()) return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.pages.busy"), QString()});
    core::IDocumentBackend* backend = &services_.backend;
    const core::DocumentHandle handle = document->handle();
    const core::PageTree& model = document->journal()->document().pages();
    const core::PageTree* engine = backend->pages(handle);
    if (engine == nullptr || backend->rasterizer(handle) == nullptr)
        return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});

    // EACH PAGE'S REQUEST IS MADE HERE, on the UI thread, from the model as the screen shows it -- an unsaved rotation as
    // the delta the screen asks for (D3-15) -- and only the raster happens on the render thread.
    std::vector<int> pages;
    auto requests = std::make_shared<std::map<int, core::render::RenderRequest>>();
    for (int page = 0; page < model.count(); ++page) {
        const core::PdfSize shown = model.displaySize(page);
        const double longest = std::max(shown.width, shown.height);
        if (longest <= 0.0) continue;
        core::render::RenderRequest request;
        request.document = handle;
        request.pageIndex = page;
        request.deviceScale = static_cast<double>(core::kThumbnailEdge) / longest;
        request.revision = core::Revision::initial();
        request.flags = core::render::RenderFlags::Annotations;
        const int delta = (((static_cast<int>(model.rotation(page)) - static_cast<int>(engine->rotation(page))) % 360) + 360) % 360;
        request.pageRotationDelta = core::rotateBy(core::PageRotation::None, delta / 90);
        request.tile = core::render::TileRect{0, 0, std::max(1, static_cast<int>(std::ceil(shown.width * request.deviceScale))),
                                              std::max(1, static_cast<int>(std::ceil(shown.height * request.deviceScale)))};
        requests->emplace(page, request);
        pages.push_back(page);
    }
    struct Drawn {
        std::mutex mutex;
        std::map<int, core::PageThumbnail> images;
    };
    auto drawn = std::make_shared<Drawn>();
    const core::Revision revision = document->journal()->revision();
    const QPointer<MainWindow> self(this);
    const QPointer<DocumentWindow> target(document);
    const core::Status started = pageWork_->start(
        handle, pages,
        [backend, handle, requests, drawn](int page) {
            core::IPageRasterizer* rasterizer = backend->rasterizer(handle);
            if (rasterizer == nullptr) return;
            const core::Result<core::RasterImage> image = rasterizer->raster(requests->at(page));
            if (!image) return;
            // FOUR BYTES A PIXEL TO THREE, IN /Thumb's ORDER: red, green, blue (BGRx from the engine).
            core::PageThumbnail thumbnail{image.value().width, image.value().height, QByteArray()};
            thumbnail.rgb.reserve(static_cast<qsizetype>(thumbnail.width) * thumbnail.height * 3);
            for (int y = 0; y < image.value().height; ++y) {
                const auto* row = reinterpret_cast<const unsigned char*>(image.value().pixels.constData()) + static_cast<std::ptrdiff_t>(y) * image.value().bytesPerLine;
                for (int x = 0; x < image.value().width; ++x) {
                    thumbnail.rgb.append(static_cast<char>(row[x * 4 + 2]));
                    thumbnail.rgb.append(static_cast<char>(row[x * 4 + 1]));
                    thumbnail.rgb.append(static_cast<char>(row[x * 4 + 0]));
                }
            }
            const std::lock_guard<std::mutex> guard(drawn->mutex);
            drawn->images[page] = std::move(thumbnail);
        },
        [self, target, pages, drawn, revision](core::Status done) {
            if (!self || !target) return;
            const auto refused = [&](const core::Error& error) {
                if (self->status_) self->status_->setMessage(catalog::translateError(QString(error.messageKey), error.context));
            };
            if (!done) return refused(done.error());
            if (target->journal() == nullptr || target->journal()->revision() != revision) return refused(pagesChanged());
            std::vector<core::PageThumbnail> images;
            {
                const std::lock_guard<std::mutex> guard(drawn->mutex);
                for (const int page : pages) {
                    const auto image = drawn->images.find(page);
                    if (image == drawn->images.end())
                        return refused(core::Error{core::ErrorCode::IoFailure, QLatin1String("error.pages.unreadable"), QString::number(page + 1)});
                    images.push_back(std::move(image->second));
                }
            }
            (void)self->runPageCommand(target, std::make_unique<core::SetEmbeddedThumbnailsCommand>(pages, std::move(images)));
        });
    if (!started) return refuse(started.error());
    connect(document, &QObject::destroyed, this, [this, handle] {
        if (pageWork_ && pageWork_->isRunning() && pageWork_->runningFor() == handle) pageWork_->cancel();
    }, Qt::SingleShotConnection);
    if (pageWork_->isRunning() && status_)
        status_->setMessage(catalog::translate(catalog::key::PagesDrawingThumbnails).arg(static_cast<int>(pages.size())));
    return {};
}

void MainWindow::registerPageActions()
{
    const auto registerOne = [this](ActionId id, core::ActionRegistry::Handler handler, core::ActionRegistry::Enable enable,
                                    const char* unavailable) {
        if (services_.actions.isRegistered(id)) return;
        core::ActionRegistry::Registration registration;
        registration.handler = std::move(handler);
        registration.enable = std::move(enable);
        if (unavailable != nullptr) registration.unavailableKey = unavailable;
        const core::Result<void> registered = services_.actions.register_(id, std::move(registration));
        if (!registered) {
            const std::string_view name = core::actionStringId(id);
            RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "page action registration refused for"
                                                << QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())) << "--"
                                                << registered.error().messageKey;
        }
    };
    // The document in front and the pages a command means -- resolved when the handler runs (convention 14).
    const auto front = []() -> DocumentWindow* {
        MainWindow* window = activeShell();
        return window ? window->currentDocument() : nullptr;
    };
    const auto editable = [front] {
        const DocumentWindow* document = front();
        return document != nullptr && document->isEditable() && document->pageCount() > 0;
    };
    const auto pagesInFront = [front]() -> std::vector<int> {
        MainWindow* window = activeShell();
        const DocumentWindow* document = front();
        return window != nullptr && document != nullptr ? window->selectedPagesOf(*document) : std::vector<int>{};
    };
    const auto withDocument = [](auto act) {
        return [act](KeyContext context) {
            MainWindow* window = activeShell();
            DocumentWindow* document = window ? window->currentDocument() : nullptr;
            if (window != nullptr && document != nullptr) act(*window, document, context);
        };
    };

    // --- page.selectAll (`Ctrl+A`) -----------------------------------------------------------------------------
    registerOne(ActionId::PageSelectAll,
                [](KeyContext) {
                    MainWindow* window = activeShell();
                    if (window != nullptr && window->thumbnails_ != nullptr) window->thumbnails_->selectAll();
                },
                [] {
                    const MainWindow* window = activeShell();
                    const DocumentWindow* document = window ? window->currentDocument() : nullptr;
                    return document != nullptr && window->thumbnails_ != nullptr && window->thumbnails_->document() == document->handle()
                           && document->pageCount() > 0;
                },
                "shell.tooltip.needsDocument");

    // --- page.delete (`Delete`) --------------------------------------------------------------------------------
    // IN THE PANE, THE SET, NO QUESTION (§8: *Delete the selected pages*). From anywhere else -- the ribbon, the tool
    // finder -- the dialog, starting at the set; with nobody to ask, the set.
    registerOne(ActionId::PageDelete,
                withDocument([](MainWindow& window, DocumentWindow* document, KeyContext context) {
                    std::vector<int> pages = window.selectedPagesOf(*document);
                    if (context != KeyContext::PageThumbnails && DeletePagesDialog::canAsk()) {
                        const std::optional<DeletePagesDialog::Choice> choice = DeletePagesDialog::ask(&window, document->pageCount(), pages);
                        if (!choice) return;
                        pages = choice->pages;
                    }
                    (void)window.deletePages(document, pages);
                }),
                [front, editable] { return editable() && front()->pageCount() > 1; }, "shell.tooltip.needsDocument");

    // --- page.cut / page.copy / page.paste (`Ctrl+X` / `Ctrl+C` / `Ctrl+V`) ------------------------------------------
    registerOne(ActionId::PageCut,
                withDocument([](MainWindow& window, DocumentWindow* document, KeyContext) {
                    (void)window.cutPages(document, window.selectedPagesOf(*document));
                }),
                [front, editable, pagesInFront] {
                    return editable() && static_cast<int>(pagesInFront().size()) < front()->pageCount();
                },
                "shell.tooltip.needsDocument");
    registerOne(ActionId::PageCopy,
                withDocument([](MainWindow& window, DocumentWindow* document, KeyContext) {
                    (void)window.copyPages(document, window.selectedPagesOf(*document));
                }),
                [front] {
                    const DocumentWindow* document = front();
                    return document != nullptr && document->handle().isValid() && document->pageCount() > 0;
                },
                "shell.tooltip.needsDocument");
    registerOne(ActionId::PagePaste,
                withDocument([](MainWindow& window, DocumentWindow* document, KeyContext) {
                    // AFTER THE SET'S LAST PAGE, as a file manager pastes after what is selected.
                    const std::vector<int> pages = window.selectedPagesOf(*document);
                    (void)window.pastePages(document, pages.empty() ? document->pageCount() : pages.back() + 1);
                }),
                [editable] {
                    const QClipboard* clipboard = QGuiApplication::clipboard();
                    const QMimeData* held = clipboard != nullptr ? clipboard->mimeData() : nullptr;
                    return editable() && held != nullptr && (held->hasFormat(QLatin1String(core::kPagesMimeType)) || held->hasImage());
                },
                "pages.tooltip.needsClipboardPages");

    // --- page.moveEarlier / page.moveLater (`Alt+Up` / `Alt+Down`) ---------------------------------------------------
    for (const int step : {-1, 1}) {
        registerOne(step < 0 ? ActionId::PageMoveEarlier : ActionId::PageMoveLater,
                    withDocument([step](MainWindow& window, DocumentWindow* document, KeyContext) {
                        (void)window.stepPages(document, window.selectedPagesOf(*document), step);
                    }),
                    [front, editable, pagesInFront, step] {
                        return editable() && steppedMap(front()->pageCount(), pagesInFront(), step).has_value();
                    },
                    "shell.tooltip.needsDocument");
    }

    // --- page.duplicate (`Ctrl+Shift+D`) -----------------------------------------------------------------------------
    registerOne(ActionId::PageDuplicate,
                withDocument([](MainWindow& window, DocumentWindow* document, KeyContext) {
                    (void)window.duplicatePages(document, window.selectedPagesOf(*document));
                }),
                editable, "shell.tooltip.needsDocument");

    // --- page.insert / page.replace -- dialogs, disabled with nobody to ask (convention 16) ----------------------------
    registerOne(ActionId::PageInsert,
                withDocument([](MainWindow& window, DocumentWindow* document, KeyContext) {
                    const std::vector<int> pages = window.selectedPagesOf(*document);
                    const std::optional<InsertPagesDialog::Choice> choice = InsertPagesDialog::ask(
                        &window, document->pageCount(), pages.empty() ? 0 : pages.back(),
                        window.services_.settings.get(core::keys::documents::defaultPageSize), clipboardPageCount());
                    if (choice) (void)window.insertPages(document, *choice);
                }),
                [editable] { return editable() && InsertPagesDialog::canAsk(); }, "shell.tooltip.needsDocument");
    registerOne(ActionId::PageReplace,
                withDocument([](MainWindow& window, DocumentWindow* document, KeyContext) {
                    const std::optional<ReplacePagesDialog::Choice> choice =
                        ReplacePagesDialog::ask(&window, document->pageCount(), window.selectedPagesOf(*document));
                    if (choice) (void)window.replacePages(document, *choice);
                }),
                [editable] { return editable() && ReplacePagesDialog::canAsk(); }, "shell.tooltip.needsDocument");

    // --- Stage 7 T9 (D7-15, D7-32): boxes, crop, resize, renumber, thumbnails --------------------------------------
    // `page.crop` ARMS THE CROP TOOL, as `S` arms the snapshot -- a box dragged on a page; `page.setBoxes` (minted) is
    // the dialog the dragged box fills in, reached on its own for numbers, white margins, removal and the other boxes.
    if (!services_.actions.isRegistered(ActionId::PageCrop)) {
        core::ActionRegistry::Registration crop;
        crop.handler = [](KeyContext) {
            MainWindow* window = activeShell();
            PageView* view = window ? window->currentView() : nullptr;
            if (view == nullptr) return;
            view->setTool(ToolKind::Crop);
            window->updateViewChrome();
        };
        crop.enable = [editable] {
            MainWindow* window = activeShell();
            return editable() && window->currentView() != nullptr;
        };
        crop.checked = [] {
            MainWindow* window = activeShell();
            const PageView* view = window ? window->currentView() : nullptr;
            return view != nullptr && view->tool() == ToolKind::Crop;
        };
        crop.unavailableKey = "shell.tooltip.needsDocument";
        (void)services_.actions.register_(ActionId::PageCrop, std::move(crop));
    }
    registerOne(ActionId::PageSetBoxes,
                withDocument([](MainWindow& window, DocumentWindow* document, KeyContext) {
                    const std::vector<int> pages = window.selectedPagesOf(*document);
                    const core::Page& first = *document->journal()->document().pages().at(pages.empty() ? 0 : pages.front());
                    const std::optional<CropPagesDialog::Choice> choice = CropPagesDialog::ask(
                        &window, document->pageCount(), pages, marginsOf(first.cropBox(), first.mediaBox()),
                        window.services_.settings.get(core::keys::documents::cropRemoveWhiteMargins));
                    if (choice) (void)window.cropPages(document, *choice);
                }),
                [editable] { return editable() && CropPagesDialog::canAsk(); }, "shell.tooltip.needsDocument");
    registerOne(ActionId::PageResize,
                withDocument([](MainWindow& window, DocumentWindow* document, KeyContext) {
                    const std::optional<ResizePagesDialog::Choice> choice =
                        ResizePagesDialog::ask(&window, document->pageCount(), window.selectedPagesOf(*document),
                                               window.services_.settings.get(core::keys::documents::defaultPageSize));
                    if (choice) (void)window.resizePages(document, *choice);
                }),
                [editable] { return editable() && ResizePagesDialog::canAsk(); }, "shell.tooltip.needsDocument");
    registerOne(ActionId::PageRenumber,
                withDocument([](MainWindow& window, DocumentWindow* document, KeyContext) {
                    const std::optional<RenumberPagesDialog::Choice> choice =
                        RenumberPagesDialog::ask(&window, document->pageCount(), window.selectedPagesOf(*document));
                    if (choice) (void)window.renumberPages(document, *choice);
                }),
                [editable] { return editable() && RenumberPagesDialog::canAsk(); }, "shell.tooltip.needsDocument");
    // EVERY PAGE, with no question (`Features.md` §5.2: *embed page thumbnails into the file, or remove embedded
    // thumbnails*) -- the embedding drawn on the render thread first, and refused while another such run reads pages.
    registerOne(ActionId::PageEmbedThumbnails,
                withDocument([](MainWindow& window, DocumentWindow* document, KeyContext) { (void)window.embedThumbnails(document); }),
                [editable] {
                    const MainWindow* window = activeShell();
                    return editable() && !window->isMeasuringPages();
                },
                "shell.tooltip.needsDocument");
    registerOne(ActionId::PageRemoveThumbnails,
                withDocument([](MainWindow& window, DocumentWindow* document, KeyContext) { (void)window.removeThumbnails(document); }),
                editable, "shell.tooltip.needsDocument");
}

} // namespace rawpage::ui
