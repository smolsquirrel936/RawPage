// ui/shell/MainWindowMetadata.cpp -- Document Properties' command and Revert. Stage 8 T5, decisions D8-8 and D8-10
// (`Stage8-SaveExport-Plan.md` §3.3).
//
// THE COMMAND. `DocumentPropertiesDialog` constructs one `EditMetadataCommand` for one *OK* (none when nothing changed);
// this runs it on the tab's journal and says on the status bar what it did, or why not.
//
// REVERT (D8-10) IS NOT A COMMAND (D8-1): it discards the session rather than adding to it. In order --
//   1. A document with no file of its own -- untitled, an attachment's copy, an unsaved assembly, a companion window --
//      has nothing to revert to, and the action is disabled for it (`canRevert`, convention 16).
//   2. The file GONE: said, on the status bar and the window's bar, and nothing is asked.
//   3. The file CHANGED on disk since it was opened (its identity, D3-16): said in the question's own text, BEFORE the
//      question -- reverting then loads what is there now.
//   4. Asked. No, or nobody to ask: nothing changes (`error.revert.cancelled`, `error.revert.nobodyToAsk`).
//   5. The file opened again through the backend -- a refusal leaves the tab exactly as it was -- the old tab's
//      recovery files discarded, and a new `DocumentWindow` put in its place, at its index, with the page and the zoom
//      the old one showed where the page still exists. The journal, its recovery files and the undo history end with
//      the old tab.

#include "ui/shell/MainWindow.h"

#include "app/Services.h"
#include "core/Log.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/DocumentId.h"
#include "ui/dialogs/PasswordDialog.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MessageBar.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/PageView.h"
#include "ui/viewer/ViewportController.h"

#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QStackedWidget>

#include <algorithm>

namespace rawpage::ui {

using core::LogSubsystem;

namespace {

core::Error refusal(const char* key, QString context = {})
{
    return core::Error{core::ErrorCode::Unavailable, QLatin1String(key), std::move(context)};
}

} // namespace

core::Status MainWindow::runMetadataCommand(DocumentWindow* document, std::unique_ptr<core::Command> command)
{
    const auto say = [this](const QString& text) {
        if (status_) status_->setMessage(text);
    };
    if (document == nullptr || document->journal() == nullptr || !command) {
        const core::Error error = refusal("error.command.noSink");
        say(catalog::translate(catalog::key::PropertiesRefused).arg(catalog::translateError(QString(error.messageKey), error.context)));
        return error;
    }
    const core::Status status = document->journal()->run(std::move(command));
    if (!status) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "metadata command refused --" << status.error().messageKey << status.error().context;
        say(catalog::translate(catalog::key::PropertiesRefused)
                .arg(catalog::translateError(QString(status.error().messageKey), status.error().context)));
        return status;
    }
    say(catalog::translate(catalog::key::PropertiesDone));
    return status;
}

bool MainWindow::canRevert(const DocumentWindow* document)
{
    return document != nullptr && !document->isCompanion() && document->journal() != nullptr && !document->path().isEmpty()
           && !document->isUntitled() && !document->isAttachmentCopy() && !document->isAssembly();
}

core::Status MainWindow::revertDocument(DocumentWindow* document, const RevertAsk& ask)
{
    const auto say = [this](const QString& text) {
        if (status_) status_->setMessage(text);
    };
    const int index = documents_ ? documents_->indexOf(document) : -1;
    if (index < 0 || !canRevert(document)) return refusal("error.revert.untitled");
    const QString path = document->path();

    // 2. Gone: said, and nothing asked.
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile()) {
        const QString text = catalog::translate(catalog::key::RevertGone).arg(QFileInfo(path).fileName());
        say(text);
        if (messageBar_) {
            MessageBar::Message gone;
            gone.kind = MessageBar::Kind::OpenFailed;
            gone.text = text;
            messageBar_->showMessage(std::move(gone));
        }
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "revert: the file is gone --" << path;
        return refusal("error.revert.gone", path);
    }

    // 3. Changed on disk since it was opened (or last saved): said BEFORE the question, in its own text.
    QString text;
    if (const core::DocumentId* opened = services_.backend.documentId(document->handle())) {
        QFile file(path);
        const bool same = file.open(QIODevice::ReadOnly)
                          && core::DocumentId::of(path, info.lastModified().toMSecsSinceEpoch(), file.readAll()) == *opened;
        if (!same) text = catalog::translate(catalog::key::RevertChanged) + QStringLiteral("\n\n");
    }
    text += catalog::translate(catalog::key::RevertQuestion).arg(document->title());

    // 4. Asked.
    std::optional<bool> answer;
    if (ask) {
        answer = ask(text);
    } else if (DocumentPropertiesDialog::canAsk()) {
        activateDocument(index);
        answer = QMessageBox::question(this, catalog::translate(catalog::key::RevertTitle), text,
                                       QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                 == QMessageBox::Yes;
    }
    if (!answer) {
        RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "revert: nobody to ask -- refused for" << path;
        return refusal("error.revert.nobodyToAsk", path);
    }
    if (!*answer) return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.revert.cancelled"), path};

    // 5. Opened again -- a refusal leaves the tab as it was -- then put in the old tab's place.
    int page = 0;
    std::optional<core::render::Zoom> zoom;
    if (PageView* view = document->view()) {
        page = view->controller().currentPage();
        zoom = view->controller().zoom();
    }
    const bool wasProtected = document->isProtected();
    const core::Result<core::DocumentHandle> opened =
        services_.backend.open(path, PasswordDialog::callbackFor(QFileInfo(path).fileName(), this));
    if (!opened) {
        const QString why = catalog::translateError(QString(opened.error().messageKey), opened.error().context);
        say(catalog::translate(catalog::key::RevertRefused).arg(why));
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "revert: the backend refused" << path << "--" << opened.error().messageKey;
        return opened.error();
    }
    document->discardRecovery();
    if (DocumentWindow* released = releaseDocument(index)) released->deleteLater();
    auto* reverted = new DocumentWindow(services_, path, opened.value());
    if (wasProtected) reverted->setProtected(true);
    adoptDocument(reverted, index);
    activateDocument(documents_->indexOf(reverted));
    if (PageView* view = reverted->view()) {
        if (zoom) view->setZoom(*zoom);
        if (view->pageCount() > 0) view->goToPage(std::clamp(page, 0, view->pageCount() - 1));
    }
    updateDocumentChrome();
    say(catalog::translate(catalog::key::RevertDone).arg(reverted->title()));
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "revert:" << path << "loaded again as handle" << static_cast<int>(opened.value().id);
    return core::Status{};
}

} // namespace rawpage::ui
