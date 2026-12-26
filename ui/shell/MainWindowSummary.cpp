// ui/shell/MainWindowSummary -- `comment.summarize`: the comments of the document in front as a NEW document in one of four
// layouts, or as a CSV file. Stage 8 T17 (`Stage8-SaveExport-Plan.md` D8-29; guide A-94 ... A-98, M-09). A translation unit
// of `MainWindow` for `MainWindowBookmarks.cpp`'s reason: one feature's registrations and handlers in one place.
//
// A SUMMARY IS NOT A COMMAND (D7-5's rule for every new document): it changes nothing in the document, so nothing is
// journalled and nothing is undone.
//
// THE ORDER:
//   1. WHAT IS IN IT is the Comments pane's query -- its filter and its order, read from the pane, which always shows the
//      document in front (`core::summaryContent`) -- every thread whole; each comment's sequence number is the pane's.
//   2. The dialog (`CommentSummaryDialog`), opened on `commenting/summaryLayout` and `commenting/summaryAllPages` (whether
//      the pages with no comment are placed; Stage 8 guide I-66), which it then writes back; or a case's
//      answer (`setSummaryAnswerForTesting`) -- with nobody to ask and no answer, the action is disabled (convention 16).
//   3. A NEW DOCUMENT: `core::planSummary` lays it out on the paper `documents/defaultPageSize` names, in the CJK forms the
//      view draws in; the document AS IT STANDS (unsaved edits included, as an extract takes it) is the snapshot its pages
//      come from (`IDocumentBackend::assemblySource`); `AssemblySource::report` draws it (`pdf/ops/ReportBuilder`); the bytes
//      open as an untitled tab a Save As keeps (`BytesOrigin::Assembly`, Q1). Every character no face can draw is shown as
//      its code point and counted -- on the summary's first page and on the status bar -- and never refuses it.
//   4. A CSV: `core::summaryCsv`, headings in the person's language, written through `pdf/` (`writeFlowFiles`, which owns
//      every file an export writes: no `layer-lint` waiver) -- a file there already is replaced only when the person says so.
//
// PRINTED AFTER THE DOCUMENT (`commenting/printComments` = `summary`): `MainWindowPrint.cpp` asks `summaryOf` for the plan
// the print dialog offers, and `printSummaryFor` for the document the printer draws the appended pages from.

#include "ui/shell/MainWindow.h"

#include "core/Log.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/Attachments.h"
#include "core/doc/Document.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/doc/PaperSize.h"
#include "core/export/FlowDocument.h"
#include "core/settings/Settings.h"
#include "ui/panes/CommentsPane.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/PageView.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTimeZone>

namespace rawpage::ui {

using core::ActionId;
using core::KeyContext;
using core::LogSubsystem;

namespace {

struct SummaryAnswers {
    std::optional<CommentSummaryDialog::Choice> choice;
    std::optional<bool> replace;
};

SummaryAnswers& summaryAnswers()
{
    static SummaryAnswers held;
    return held;
}

QString documentName(const DocumentWindow& document)
{
    const QString path = !document.path().isEmpty() ? document.path() : document.sourcePath();
    const QString name = QFileInfo(path).fileName();
    return name.isEmpty() ? document.title() : name;
}

QString stemOf(const DocumentWindow& document)
{
    const QString base = QFileInfo(documentName(document)).completeBaseName();
    return base.isEmpty() ? catalog::translate(catalog::key::DocumentUntitled) : base;
}

QString folderOf(const DocumentWindow& document)
{
    const QString path = !document.path().isEmpty() ? document.path() : document.sourcePath();
    return path.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) : QFileInfo(path).absolutePath();
}

bool aPersonCanAsk()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

} // namespace

void MainWindow::setSummaryAnswerForTesting(std::optional<CommentSummaryDialog::Choice> choice, std::optional<bool> replace)
{
    summaryAnswers() = SummaryAnswers{std::move(choice), replace};
}

core::SummaryWords MainWindow::summaryWordsFor(const DocumentWindow& document) const
{
    core::SummaryWords words;
    words.title = catalog::translate(catalog::key::SummaryHeading).arg(documentName(document));
    words.page = catalog::translate(catalog::key::SummaryPage);
    words.pageContinued = catalog::translate(catalog::key::SummaryPageContinued);
    words.counts = catalog::translate(catalog::key::SummaryCounts);
    words.undrawable = catalog::translate(catalog::key::SummaryUndrawable);
    words.item = catalog::translate(catalog::key::SummaryItem);
    words.reply = catalog::translate(catalog::key::SummaryReply);
    words.status = catalog::translate(catalog::key::SummaryStatus);
    words.statusChange = catalog::translate(catalog::key::SummaryStatusChange);
    words.noAuthor = catalog::translate(catalog::key::SummaryNoAuthor);
    words.noDate = catalog::translate(catalog::key::SummaryNoDate);
    words.rowComment = catalog::translate(catalog::key::SummaryRowComment);
    words.rowReply = catalog::translate(catalog::key::SummaryRowReply);
    words.rowStatus = catalog::translate(catalog::key::SummaryRowStatus);
    words.kind = [](const core::Annotation& a) { return CommentsPane::kindWord(a.subtype); };
    words.state = &CommentsPane::stateWord;
    // The pane's form and the host's zone (convention 11): `2026-09-01 10:15`.
    const int offset = QDateTime::currentDateTime().offsetFromUtc();
    words.date = [offset](const core::PdfDate& date) -> QString {
        if (!date.utcSeconds) return {};
        return QDateTime::fromSecsSinceEpoch(*date.utcSeconds + offset, QTimeZone::UTC).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    };
    return words;
}

core::Result<MainWindow::SummaryMade> MainWindow::summaryOf(DocumentWindow* document, core::SummaryLayout layout, bool allPages) const
{
    const core::CommandJournal* journal = document ? document->journal() : nullptr;
    if (journal == nullptr) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
    const core::Document& model = journal->document();
    const core::PageTree& pages = model.pages();
    std::vector<core::SummaryPage> shown;
    std::vector<int> rotations;
    shown.reserve(static_cast<std::size_t>(pages.count()));
    for (int at = 0; at < pages.count(); ++at) {
        const core::Page* page = pages.at(at);
        const int rotate = static_cast<int>(pages.rotation(at));
        shown.push_back(core::SummaryPage{page ? page->cropBox() : core::PdfRect{}, rotate});
        rotations.push_back(rotate);
    }
    // THE PANE'S QUERY: its filter and its order -- the pane always shows the document in front.
    core::AnnotationStore::Filter filter;
    core::AnnotationStore::SortKey sort = core::AnnotationStore::SortKey::Page;
    if (comments_ != nullptr && comments_->store() == &model.annotations()) {
        filter = comments_->filter();
        sort = comments_->sortKey();
    }
    const core::SummaryWords words = summaryWordsFor(*document);
    SummaryMade out;
    out.content = core::summaryContent(model.annotations(), filter, sort, rotations, words);
    core::SummaryOptions options;
    options.layout = layout;
    options.allPages = allPages;
    options.paper = core::paperSizePoints(services_.settings.get(core::keys::documents::defaultPageSize));
    if (const PageView* view = document->view()) options.han = view->hanPreference();
    auto plan = core::planSummary(out.content, shown, options, words);
    if (!plan) return plan.error();
    out.plan = std::move(plan).value();
    return out;
}

core::Status MainWindow::summarizeComments(DocumentWindow* document, const CommentSummaryDialog::Choice& choice)
{
    const auto refuse = [this](const core::Error& error) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "summary: refused --" << error.messageKey << error.context;
        tellCopyFailed(catalog::translate(catalog::key::SummaryRefused).arg(catalog::translateError(QString(error.messageKey), error.context)), error);
        return core::Status(error);
    };
    if (document == nullptr || !document->handle().isValid())
        return refuse(core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()});
    services_.settings.set(core::keys::commenting::summaryLayout, choice.layout);
    if (!choice.csv) services_.settings.set(core::keys::commenting::summaryAllPages, choice.allPages);   // a CSV did not ask it
    core::Result<SummaryMade> made = summaryOf(document, choice.layout, choice.allPages);
    if (!made) return refuse(made.error());
    const core::SummaryContent& content = made.value().content;

    if (choice.csv) {
        // THE CSV: every thread's every line, any script -- through `pdf/`, which writes every export's file.
        const QStringList headings{catalog::translate(catalog::key::SummaryCsvNumber), catalog::translate(catalog::key::SummaryCsvPage),
                                   catalog::translate(catalog::key::SummaryCsvRow),    catalog::translate(catalog::key::SummaryCsvType),
                                   catalog::translate(catalog::key::SummaryCsvAuthor), catalog::translate(catalog::key::SummaryCsvDate),
                                   catalog::translate(catalog::key::SummaryCsvStatus), catalog::translate(catalog::key::SummaryCsvText)};
        const QByteArray csv = core::summaryCsv(content, headings);
        core::FlowFiles files;
        files.main = std::string(csv.constData(), static_cast<std::size_t>(csv.size()));
        const QString path = QFileInfo(choice.path).absoluteFilePath();
        core::Result<qint64> written = services_.backend.writeFlowFiles(files, path, false);
        if (!written && QLatin1String(written.error().messageKey) == QLatin1String("error.export.exists")) {
            // A file there: replaced only when the person -- or a case's answer -- says so.
            bool replace = false;
            if (summaryAnswers().replace) replace = *summaryAnswers().replace;
            else if (aPersonCanAsk())
                replace = QMessageBox::question(this, catalog::translate(catalog::key::SummaryTitle),
                                                catalog::translate(catalog::key::SummaryReplace).arg(QDir::toNativeSeparators(path)))
                          == QMessageBox::Yes;
            if (!replace) {
                if (status_) status_->setMessage(catalog::translateError(QStringLiteral("error.export.cancelled"), QString()));
                return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.export.cancelled"), QString()};
            }
            written = services_.backend.writeFlowFiles(files, path, true);
        }
        if (!written) return refuse(written.error());
        lastSummary_ = SummaryOutcome{static_cast<int>(content.items.size()), 0, 0, path};
        tellCopyDone(catalog::translate(catalog::key::SummaryCsvDone).arg(static_cast<int>(content.items.size())).arg(QDir::toNativeSeparators(path)));
        RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "summary:" << static_cast<int>(content.items.size()) << "comment(s) as CSV," << written.value() << "bytes to" << path;
        return {};
    }

    // A NEW DOCUMENT, from the document as it stands.
    core::Result<std::unique_ptr<core::AssemblySource>> source = services_.backend.assemblySource(document->handle());
    if (!source) return refuse(source.error());
    core::Result<core::ReportDocument> report = source.value()->report(made.value().plan.report);
    if (!report) return refuse(report.error());
    const QString suggested = QDir(folderOf(*document))
                                  .filePath(core::safeFileName(catalog::translate(catalog::key::SummarySuggestedName).arg(stemOf(*document)))
                                            + QLatin1String(".pdf"));
    core::Result<core::DocumentHandle> opened = services_.backend.openBytes(report.value().bytes, catalog::translate(catalog::key::DocumentUntitled),
                                                                            core::PasswordCallback{}, core::BytesOrigin::Assembly);
    if (!opened) return refuse(opened.error());
    adoptDocument(new DocumentWindow(services_, opened.value(), DocumentWindow::Assembled{suggested}));
    updateDocumentChrome();
    const int undrawable = made.value().plan.undrawable;
    lastSummary_ = SummaryOutcome{static_cast<int>(content.items.size()), report.value().pageCount, undrawable, QString()};
    QString told = catalog::translate(catalog::key::SummaryDone).arg(static_cast<int>(content.items.size())).arg(report.value().pageCount);
    if (undrawable > 0) told += QLatin1Char(' ') + catalog::translate(catalog::key::SummaryUndrawnTold).arg(undrawable);
    if (status_) status_->setMessage(told);
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "summary:" << QString::fromUtf8(core::summaryLayoutName(choice.layout).data())
                                       << (choice.allPages ? "every page," : "pages with comments,")
                                       << static_cast<int>(content.items.size()) << "comment(s) on" << content.pages << "page(s)," << report.value().pageCount
                                       << "sheet(s)," << report.value().appearancesDrawn << "appearance(s) drawn,"
                                       << report.value().appearancesMissing << "with none," << undrawable
                                       << "character(s) as code points; opened untitled as handle" << static_cast<int>(opened.value().id);
    return {};
}

void MainWindow::registerSummaryActions()
{
    if (services_.actions.isRegistered(ActionId::CommentSummarize)) return;
    const auto current = []() -> DocumentWindow* {
        MainWindow* window = activeShell();
        return window ? window->currentDocument() : nullptr;
    };
    core::ActionRegistry::Registration summarize;
    summarize.handler = [current](KeyContext) {
        MainWindow* window = activeShell();
        DocumentWindow* document = current();
        if (window == nullptr || document == nullptr) return;
        std::optional<CommentSummaryDialog::Choice> choice = summaryAnswers().choice;
        if (!choice) {
            const core::CommandJournal* journal = document->journal();
            int listed = 0;
            if (journal != nullptr && window->comments_ != nullptr && window->comments_->store() == &journal->document().annotations())
                listed = static_cast<int>(journal->document().annotations().query(window->comments_->filter(), window->comments_->sortKey()).size());
            const QString proposed = QDir(folderOf(*document))
                                         .filePath(core::safeFileName(catalog::translate(catalog::key::SummarySuggestedName).arg(stemOf(*document)))
                                                   + QLatin1String(".csv"));
            CommentSummaryDialog dialog(listed, window->services_.settings.get(core::keys::commenting::summaryLayout),
                                        window->services_.settings.get(core::keys::commenting::summaryAllPages), proposed, window);
            if (dialog.exec() != QDialog::Accepted) return;
            auto chosen = dialog.choice();
            if (!chosen) return;
            choice = std::move(chosen).value();
        }
        (void)window->summarizeComments(document, *choice);
    };
    // A document with a model whose comments the pane can list, and somebody to ask (convention 16). Read-only documents
    // too: a summary changes nothing.
    summarize.enable = [current] {
        const DocumentWindow* document = current();
        return document != nullptr && document->journal() != nullptr && document->pageCount() > 0
               && document->journal()->document().annotations().status()
               && (CommentSummaryDialog::canAsk() || summaryAnswers().choice.has_value());
    };
    summarize.unavailableKey = "shell.tooltip.needsDocument";
    if (const core::Result<void> r = services_.actions.register_(ActionId::CommentSummarize, std::move(summarize)); !r) {
        RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "comment.summarize registration refused --" << r.error().messageKey;
    }
}

} // namespace rawpage::ui
