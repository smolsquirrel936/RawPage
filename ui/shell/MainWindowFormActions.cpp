// ui/shell/MainWindowFormActions -- a form's actions that are the shell's, *Reset* and *Clear Form on Open*. Stage 9 T9
// (`Stage9-Forms-Plan.md` D9-20, Q3; guide A-63, A-66, A-67).
//
// WHAT EACH STEP THE WINDOW HANDS HERE DOES (`DocumentWindow::formAction`, decided by `core/forms/FormActions`):
//   * GoTo, a named destination, GoToR, URI -- FOLLOWED AS A LINK IS (`followAction`, Stage 7's D7-35(h)): a page gone
//     to; a web address asked about, then handed to the platform; a `file:` address, or any scheme but the four, refused;
//   * Named -- the `ActionId` `core/forms/NamedActions.def` names, dispatched through the registry as a chord would be; a
//     name not there said, not run;
//   * SubmitForm -- NOTHING IS SENT (Q3 (b)). The required fields it would send that are empty are named and it goes no
//     further; else the person is offered to SAVE the data it would send, in the format its flags name (FDF, XFDF, HTML
//     as XFDF -- said), or for a whole-document submit *Save a Copy*. Written through the backend
//     (`IDocumentBackend::writeAnnotationExchange`, D9-21): no layer-lint waiver, no network;
//   * ImportData, Launch, Sound, Movie, Rendition, anything else -- SAID, not run, on the message bar beside a script's
//     report (`javascript/warnBlockedScript`, D9-14's: a refused action is the same news as a refused call).
// What each did is `lastFormActions()`, for a case.
//
// `form.reset` asks which fields (`ResetFormDialog`, every one ticked) where there is a user, and resets every field
// where there is none -- the headless path needs no answer. `form.clearOnOpen` turns `SetFormOpenActionCommand` over; it is
// checked while the document clears its form on open. Both resolve the window in front when they run (convention 14).

#include "ui/shell/MainWindow.h"

#include "app/Services.h"
#include "core/Log.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/FormCommands.h"
#include "core/doc/Document.h"
#include "core/doc/Fdf.h"
#include "core/doc/FormModel.h"
#include "core/forms/FormActions.h"
#include "ui/dialogs/ResetFormDialog.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/StatusBar.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>

namespace rawpage::ui {

using core::ActionId;
using core::KeyContext;
using core::LogSubsystem;
using core::forms::ActionKind;
using core::forms::SubmitPlan;

namespace {

bool canAskAnyone()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

std::function<std::optional<QString>(const QString&)>& installedSubmitAnswer()
{
    static std::function<std::optional<QString>(const QString&)> answer;
    return answer;
}

QString followWords(core::LinkFollow::Step step)
{
    switch (step) {
    case core::LinkFollow::Step::Navigate: return QStringLiteral("navigate");
    case core::LinkFollow::Step::OpenUri: return QStringLiteral("openUri");
    case core::LinkFollow::Step::LaunchFile: return QStringLiteral("launchFile");
    case core::LinkFollow::Step::OpenRemote: return QStringLiteral("openRemote");
    case core::LinkFollow::Step::Refused: return QStringLiteral("refused");
    case core::LinkFollow::Step::NotRun: return QStringLiteral("notRun");
    case core::LinkFollow::Step::Nowhere: return QStringLiteral("nowhere");
    }
    return QStringLiteral("nowhere");
}

} // namespace

void MainWindow::setSubmitAnswerForTesting(std::function<std::optional<QString>(const QString& proposed)> answer)
{
    installedSubmitAnswer() = std::move(answer);
}

void MainWindow::takeFormAction(DocumentWindow* document, const core::FieldAction& action, const QString& where)
{
    if (document == nullptr) return;
    const auto record = [this, &action](const QString& outcome) { lastFormActions_.push_back(FormActionTaken{action.type, outcome}); };
    switch (core::forms::kindOf(action)) {
    case ActionKind::Follow: {
        lastLinkFollow_.reset();
        (void)followAction(document, action.target);
        record(QStringLiteral("follow:") + (lastLinkFollow_ ? followWords(lastLinkFollow_->step) : QStringLiteral("nowhere")));
        return;
    }
    case ActionKind::Named: {
        const std::optional<ActionId> id = core::forms::namedAction(action.target.name);
        if (!id) {
            document->noteFormReport({catalog::translate(catalog::key::FormsActionNamedUnmapped).arg(document->title(), where, action.target.name)});
            record(QStringLiteral("reported"));
            return;
        }
        const std::string_view name = core::actionStringId(*id);
        const QString idText = QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
        const core::Result<void> ran = services_.actions.dispatch(*id, KeyContext::Viewer);
        if (!ran) {
            if (status_) status_->setMessage(catalog::translateError(QString(ran.error().messageKey), ran.error().context));
            record(QStringLiteral("refused:") + ran.error().messageKey);
            return;
        }
        record(QStringLiteral("ran:") + idText);
        return;
    }
    case ActionKind::Submit:
        (void)submitForm(document, action);
        return;
    case ActionKind::Script:
    case ActionKind::Reset:
    case ActionKind::Hide:
        return;   // the window's own; never handed here
    case ActionKind::Reported:
        break;
    }
    // ImportData, Launch, Sound, Movie, Rendition and anything else: said, never run (Q3 (b), (d)).
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "form action" << action.type << "of" << where << "in" << document->title() << "not run";
    document->noteFormReport({catalog::translate(catalog::key::FormsActionNotRun).arg(document->title(), action.type, where)});
    record(QStringLiteral("reported"));
}

core::Status MainWindow::submitForm(DocumentWindow* document, const core::FieldAction& action)
{
    const auto record = [this, &action](const QString& outcome) { lastFormActions_.push_back(FormActionTaken{action.type, outcome}); };
    const auto say = [this](const QString& text) {
        if (status_) status_->setMessage(text);
    };
    if (document == nullptr || document->journal() == nullptr)
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
    const core::FormModel& forms = document->journal()->document().forms();
    SubmitPlan plan = core::forms::submitPlan(forms, action);

    // A REQUIRED FIELD EMPTY: named, and the submit goes no further.
    if (!plan.missing.empty()) {
        QStringList names;
        for (const std::size_t index : plan.missing) names << forms.fields()[index].name;
        const QString text = catalog::translate(catalog::key::FormsSubmitMissing).arg(names.join(QLatin1Char('\n')));
        say(text);
        if (canAskAnyone()) {
            auto* box = new QMessageBox(QMessageBox::Warning, catalog::translate(catalog::key::FormsSubmitTitle), text,
                                        QMessageBox::Ok, this);
            box->setObjectName(QStringLiteral("submitMissing"));
            box->setTextFormat(Qt::PlainText);
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->open();
        }
        record(QStringLiteral("missing:") + QString::number(plan.missing.size()));
        return core::Status{};
    }
    const QString address = plan.url.isEmpty() ? catalog::translate(catalog::key::FormsSubmitNoAddress) : plan.url;

    // THE WHOLE DOCUMENT: *Save a Copy*, offered.
    if (plan.format == SubmitPlan::Format::Pdf) {
        if (installedSubmitAnswer()) {
            record(QStringLiteral("offered:saveCopy"));
            return core::Status{};
        }
        if (!canAskAnyone()) {
            say(catalog::translate(catalog::key::FormsSubmitNotOffered));
            record(QStringLiteral("declined"));
            return core::Status{};
        }
        QMessageBox box(QMessageBox::Question, catalog::translate(catalog::key::FormsSubmitTitle),
                        catalog::translate(catalog::key::FormsSubmitOfferPdf).arg(address), QMessageBox::Cancel, this);
        box.setTextFormat(Qt::PlainText);
        QPushButton* copy = box.addButton(catalog::translate(catalog::key::FormsSubmitSaveCopy), QMessageBox::AcceptRole);
        box.exec();
        if (box.clickedButton() != copy) {
            record(QStringLiteral("declined"));
            return core::Status{};
        }
        const core::Result<void> ran = services_.actions.dispatch(ActionId::FileSaveACopy, KeyContext::Global);
        record(ran ? QStringLiteral("ran:file.saveACopy") : QStringLiteral("refused:") + ran.error().messageKey);
        return core::Status{};
    }

    // THE DATA IT WOULD SEND: offered to save, in the format its flags name.
    const core::ExchangeFormat format = plan.format == SubmitPlan::Format::Fdf ? core::ExchangeFormat::Fdf : core::ExchangeFormat::Xfdf;
    const QString extension = format == core::ExchangeFormat::Fdf ? QStringLiteral(".fdf") : QStringLiteral(".xfdf");
    const QString source = !document->path().isEmpty() ? document->path() : document->sourcePath();
    const QString folder = source.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                                            : QFileInfo(source).absolutePath();
    const QString base = source.isEmpty() ? QStringLiteral("form") : QFileInfo(source).completeBaseName();
    const QString proposed = QDir(folder).filePath(base + extension);
    std::optional<QString> target;
    if (installedSubmitAnswer()) {
        target = installedSubmitAnswer()(proposed);
    } else if (canAskAnyone()) {
        QString text = catalog::translate(catalog::key::FormsSubmitOffer).arg(address, extension.mid(1).toUpper());
        if (plan.format == SubmitPlan::Format::Html) text += QLatin1Char('\n') + catalog::translate(catalog::key::FormsSubmitHtml);
        QMessageBox box(QMessageBox::Question, catalog::translate(catalog::key::FormsSubmitTitle), text, QMessageBox::Cancel, this);
        box.setTextFormat(Qt::PlainText);
        QPushButton* save = box.addButton(catalog::translate(catalog::key::FormsSubmitSave), QMessageBox::AcceptRole);
        box.exec();
        if (box.clickedButton() == save) {
            const QString chosen = QFileDialog::getSaveFileName(this, catalog::translate(catalog::key::FormsSubmitTitle), proposed,
                                                                catalog::translate(catalog::key::FormsSubmitFilter));
            if (!chosen.isEmpty()) target = core::exchangeFormatOfPath(chosen) ? chosen : chosen + extension;
        }
    } else {
        say(catalog::translate(catalog::key::FormsSubmitNotOffered));
    }
    if (!target) {
        record(QStringLiteral("declined"));
        return core::Status{};
    }
    // The format the file is named as, where the person named one; else the form's.
    const core::ExchangeFormat written = core::exchangeFormatOfPath(*target).value_or(format);
    plan.data.file = QFileInfo(source).fileName();
    if (const core::Status status = services_.backend.writeAnnotationExchange(document->handle(), plan.data, written, *target, true);
        !status) {
        say(catalog::translateError(QString(status.error().messageKey), status.error().context));
        record(QStringLiteral("refused:") + status.error().messageKey);
        return status;
    }
    say(catalog::translate(catalog::key::FormsSubmitSaved).arg(plan.data.fields.size()).arg(QDir::toNativeSeparators(*target)));
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "submit:" << static_cast<int>(plan.data.fields.size()) << "field(s) saved to" << *target
                                       << "-- nothing sent";
    record(QStringLiteral("saved:") + *target);
    return core::Status{};
}

core::Status MainWindow::resetFormFields(DocumentWindow* document)
{
    if (document == nullptr || document->journal() == nullptr)
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
    const core::FormModel& forms = document->journal()->document().forms();
    QStringList names;
    if (canAskAnyone()) {
        ResetFormDialog dialog(forms, this);
        if (dialog.exec() != QDialog::Accepted) return core::Status{};
        if (!dialog.allChosen()) {
            names = dialog.chosen();
            if (names.isEmpty()) return core::Status{};
        }
    }
    const std::size_t count = core::forms::resetChanges(forms, names, false).changes.size();
    const core::Status status = document->resetForm(names, false);
    if (status && status_) status_->setMessage(catalog::translate(catalog::key::FormsResetDone).arg(count));
    return status;
}

void MainWindow::registerFormActionCommands()
{
    const auto registerOne = [this](ActionId id, std::function<void(KeyContext)> handler, std::function<bool()> enable,
                                    std::function<bool()> checked = {}) {
        if (services_.actions.isRegistered(id)) return;
        core::ActionRegistry::Registration registration;
        registration.handler = std::move(handler);
        registration.enable = std::move(enable);
        registration.checked = std::move(checked);
        const core::Result<void> registered = services_.actions.register_(id, std::move(registration));
        if (!registered) {
            const std::string_view name = core::actionStringId(id);
            RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "form action registration refused for"
                                                << QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())) << "--"
                                                << registered.error().messageKey;
        }
    };
    // The form in front -- resolved at dispatch, never captured (convention 14).
    const auto formInFront = []() -> const core::FormModel* {
        MainWindow* window = activeShell();
        DocumentWindow* document = window != nullptr ? window->currentDocument() : nullptr;
        const core::CommandJournal* journal = document != nullptr ? document->journal() : nullptr;
        return journal != nullptr ? &journal->document().forms() : nullptr;
    };

    // --- form.reset (D9-20: all, or the fields ticked) ---------------------------------------------------------------
    registerOne(ActionId::FormReset,
                [](KeyContext) {
                    if (MainWindow* window = activeShell()) (void)window->resetFormFields(window->currentDocument());
                },
                [formInFront] {
                    const core::FormModel* forms = formInFront();
                    return forms != nullptr && !forms->fields().empty() && static_cast<bool>(forms->status());
                });

    // --- form.clearOnOpen (D9-20: SetFormOpenActionCommand, checked while the form clears on open) --------------------
    registerOne(ActionId::FormClearOnOpen,
                [formInFront](KeyContext) {
                    MainWindow* window = activeShell();
                    DocumentWindow* document = window != nullptr ? window->currentDocument() : nullptr;
                    const core::FormModel* forms = formInFront();
                    if (document == nullptr || document->journal() == nullptr || forms == nullptr) return;
                    const core::Status status =
                        document->journal()->run(std::make_unique<core::SetFormOpenActionCommand>(!forms->clearsOnOpen()));
                    if (!status && window->status_)
                        window->status_->setMessage(catalog::translate(catalog::key::FormsStatusRefused)
                                                        .arg(catalog::translateError(QString(status.error().messageKey),
                                                                                     status.error().context)));
                },
                [formInFront] {
                    const core::FormModel* forms = formInFront();
                    return forms != nullptr && forms->hasForm() && static_cast<bool>(forms->status());
                },
                [formInFront] {
                    const core::FormModel* forms = formInFront();
                    return forms != nullptr && forms->clearsOnOpen();
                });
}

} // namespace rawpage::ui
