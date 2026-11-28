// ui/shell/MainWindowTags -- the Tags pane's commands, its order overlay and the tree's export. Stage 7 T18
// (`Stage7-Assembly-Plan.md` §6, D7-10, D7-48). A translation unit of `MainWindow` for `MainWindowLayers.cpp`'s reason.
//
// THREE KINDS OF THING, KEPT APART. The COMMANDS -- `tag.retype`, `tag.move` and `tag.setLanguage` (an element's, or the
// document's on the document's row) -- each collect their parameters in a question (`ui/dialogs/TagDialogs`) and go to
// the tab's journal through `runTagCommand`. The ORDER OVERLAY (`tag.orderOverlay`) is VIEW STATE on the tab
// (`DocumentWindow::setOrderOverlay`): no command, nothing dirtied. The EXPORT (`tag.export`, minted) writes the tree as
// it stands to a file through the backend, so no layer-lint waiver (D7-25). `tag.autoTag` and `tag.markArtifact` stay
// unregistered: both rewrite content, which is Stage 10's (Q2). A handler resolves the window and its document when it
// runs, never when it was registered (convention 14), and an action that needs a person is disabled with nobody to ask
// (convention 16).

#include "ui/shell/MainWindow.h"

#include "app/Services.h"
#include "core/Log.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/StructureCommands.h"
#include "core/doc/Document.h"
#include "core/doc/TagTree.h"
#include "ui/dialogs/TagDialogs.h"
#include "ui/panes/TagsPane.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/SidebarDock.h"
#include "ui/shell/StatusBar.h"

namespace rawpage::ui {

using core::ActionId;
using core::KeyContext;
using core::LogSubsystem;

namespace {

core::Error notSaid(const char* key, QString context = {})
{
    return core::Error{core::ErrorCode::Unavailable, QLatin1String(key), std::move(context)};
}

} // namespace

void MainWindow::updateTagsPane(DocumentWindow* document)
{
    if (!tags_) return;
    if (document == nullptr) {
        tags_->setDocument({}, nullptr, false);
        return;
    }
    const core::TagTree* tree = document->tagTree();
    const bool editable = document->isEditable() && document->journal() != nullptr && tree != nullptr && static_cast<bool>(tree->status());
    tags_->setDocument(document->handle(), tree, editable);
}

core::Status MainWindow::runTagCommand(DocumentWindow* document, std::unique_ptr<core::Command> command)
{
    const auto say = [this](const QString& text) {
        if (status_) status_->setMessage(text);
    };
    if (document == nullptr || document->journal() == nullptr || !command) {
        const core::Error error = notSaid("error.command.noSink");
        say(catalog::translateError(QString(error.messageKey), error.context));
        return error;
    }
    const QString name = catalog::translateText(command->name());
    const core::Status status = document->journal()->run(std::move(command));
    if (!status) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "tag command refused --" << status.error().messageKey << status.error().context;
        say(catalog::translate(catalog::key::TagsRefused)
                .arg(name, catalog::translateError(QString(status.error().messageKey), status.error().context)));
        return status;
    }
    say(catalog::translate(catalog::key::TagsDone).arg(name));
    if (document == currentDocument()) updateTagsPane(document);
    return status;
}

core::Status MainWindow::exportTags(DocumentWindow* document, const QString& path, core::TagExportFormat format)
{
    if (document == nullptr) return notSaid("error.command.noSink");
    const core::TagTree* tree = document->tagTree();
    if (tree == nullptr) return notSaid("error.tag.none");
    const core::Status written = services_.backend.writeTagExport(*tree, format, path, true);
    if (status_) {
        status_->setMessage(written ? catalog::translate(catalog::key::TagsExported).arg(static_cast<int>(tree->size())).arg(path)
                                    : catalog::translateError(QString(written.error().messageKey), written.error().context));
    }
    return written;
}

void MainWindow::registerTagActions()
{
    const auto registerOne = [this](ActionId id, std::function<void(KeyContext)> handler, std::function<bool()> enable,
                                    const char* unavailable, std::function<bool()> checked = {}) {
        if (services_.actions.isRegistered(id)) return;
        core::ActionRegistry::Registration registration;
        registration.handler = std::move(handler);
        registration.enable = std::move(enable);
        registration.checked = std::move(checked);
        if (unavailable != nullptr) registration.unavailableKey = unavailable;
        const core::Result<void> registered = services_.actions.register_(id, std::move(registration));
        if (!registered) {
            const std::string_view name = core::actionStringId(id);
            RAWPAGE_LOG_ERROR(LogSubsystem::Ui) << "tag action registration refused for"
                                                << QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())) << "--"
                                                << registered.error().messageKey;
        }
    };
    const auto front = []() -> DocumentWindow* {
        MainWindow* window = activeShell();
        return window ? window->currentDocument() : nullptr;
    };
    // The tags of the document in front may be edited: a journal, and a tree read whole.
    const auto editable = [front] {
        const DocumentWindow* document = front();
        return document != nullptr && document->isEditable() && document->journal() != nullptr
               && static_cast<bool>(document->journal()->document().tags().status());
    };
    // The row the pane has selected, in the document in front: an element (or the document's row, `kTagRoot`).
    struct Chosen {
        DocumentWindow* document = nullptr;
        core::TagElementId id = core::kTagRoot;
    };
    const auto chosen = [front]() -> std::optional<Chosen> {
        MainWindow* window = activeShell();
        DocumentWindow* document = front();
        if (window == nullptr || document == nullptr || window->tags_ == nullptr || window->tags_->document() != document->handle())
            return std::nullopt;
        const std::optional<core::TagElementId> id = window->tags_->selectedElement();
        const core::TagTree* tree = document->tagTree();
        if (!id || tree == nullptr) return std::nullopt;
        if (*id != core::kTagRoot && tree->find(*id) == nullptr) return std::nullopt;
        return Chosen{document, *id};
    };
    // An element row that may be edited -- not the document's, not one written directly inside its parent.
    const auto element = [chosen]() -> std::optional<Chosen> {
        const auto c = chosen();
        if (!c || c->id == core::kTagRoot) return std::nullopt;
        const core::TagElement* found = c->document->tagTree()->find(c->id);
        if (found == nullptr || !found->isEditable()) return std::nullopt;
        return c;
    };

    // --- pane.tags -- `Ctrl+Shift+E` (Features.md §8, Global) -------------------------------------------------------
    registerOne(ActionId::PaneTags,
                [](KeyContext) {
                    MainWindow* window = activeShell();
                    if (!window || !window->sidebar()) return;
                    window->sidebar()->setAutoHidden(false);
                    window->sidebar()->show();
                    window->sidebar()->showPane(ActionId::PaneTags);
                    if (QWidget* pane = window->sidebar()->paneWidget(ActionId::PaneTags)) pane->setFocus(Qt::OtherFocusReason);
                },
                {}, nullptr);

    // --- tag.retype -------------------------------------------------------------------------------------------------
    registerOne(ActionId::TagRetype,
                [element](KeyContext) {
                    MainWindow* window = activeShell();
                    const auto c = element();
                    if (window == nullptr || !c) return;
                    const core::TagTree& tree = *c->document->tagTree();
                    const std::optional<QString> type = TagTypeDialog::ask(window, tree, c->id);
                    if (!type || *type == tree.find(c->id)->type) return;
                    if (window->runTagCommand(c->document, std::make_unique<core::RetagElementCommand>(c->id, *type)) && window->tags_)
                        window->tags_->selectElement(c->id);
                },
                [editable, element] { return editable() && element().has_value() && TagTypeDialog::canAsk(); },
                "tags.tooltip.needsElement");

    // --- tag.move -----------------------------------------------------------------------------------------------------
    registerOne(ActionId::TagMove,
                [element](KeyContext) {
                    MainWindow* window = activeShell();
                    const auto c = element();
                    if (window == nullptr || !c) return;
                    const std::optional<TagMoveDialog::Choice> place = TagMoveDialog::ask(window, *c->document->tagTree(), c->id);
                    if (!place) return;
                    if (window->runTagCommand(c->document,
                                              std::make_unique<core::MoveStructureElementCommand>(c->id, place->parent, place->position))
                        && window->tags_)
                        window->tags_->selectElement(c->id);
                },
                [editable, element] { return editable() && element().has_value() && TagMoveDialog::canAsk(); },
                "tags.tooltip.needsElement");

    // --- tag.setLanguage -- an element's, or on the document's row the document's ------------------------------------
    registerOne(ActionId::TagSetLanguage,
                [chosen](KeyContext) {
                    MainWindow* window = activeShell();
                    const auto c = chosen();
                    if (window == nullptr || !c) return;
                    const core::TagTree& tree = *c->document->tagTree();
                    const std::optional<QString> language = TagLanguageDialog::ask(window, tree, c->id);
                    if (!language) return;
                    const QString current = c->id == core::kTagRoot ? tree.language() : tree.find(c->id)->language;
                    if (*language == current) return;
                    if (window->runTagCommand(c->document, std::make_unique<core::SetStructureLanguageCommand>(c->id, *language))
                        && window->tags_)
                        window->tags_->selectElement(c->id);
                },
                [editable, chosen] {
                    const auto c = chosen();
                    if (!editable() || !c || !TagLanguageDialog::canAsk()) return false;
                    if (c->id == core::kTagRoot) return true;
                    const core::TagElement* found = c->document->tagTree()->find(c->id);
                    return found != nullptr && found->isEditable();
                },
                "tags.tooltip.needsElement");

    // --- tag.orderOverlay -- VIEW STATE: no command (D7-48) ----------------------------------------------------------
    registerOne(ActionId::TagOrderOverlay,
                [front](KeyContext) {
                    MainWindow* window = activeShell();
                    DocumentWindow* document = front();
                    if (window == nullptr || document == nullptr) return;
                    document->setOrderOverlay(!document->orderOverlay());
                    if (window->status_)
                        window->status_->setMessage(catalog::translate(document->orderOverlay() ? catalog::key::TagsOverlayShown
                                                                                               : catalog::key::TagsOverlayHidden));
                },
                [front] {
                    const DocumentWindow* document = front();
                    if (document == nullptr) return false;
                    const core::TagTree* tree = document->tagTree();
                    return tree != nullptr && !tree->isEmpty();
                },
                "tags.tooltip.needsTags",
                [front] {
                    const DocumentWindow* document = front();
                    return document != nullptr && document->orderOverlay();
                });

    // --- tag.export -- minted (D7-25): the tree as it stands, to a file ---------------------------------------------
    registerOne(ActionId::TagExport,
                [front](KeyContext) {
                    MainWindow* window = activeShell();
                    DocumentWindow* document = front();
                    if (window == nullptr || document == nullptr) return;
                    if (const auto chosenFile = TagExportDialog::ask(window))
                        (void)window->exportTags(document, chosenFile->first, chosenFile->second);
                },
                [front] {
                    const DocumentWindow* document = front();
                    if (document == nullptr || !TagExportDialog::canAsk()) return false;
                    const core::TagTree* tree = document->tagTree();
                    return tree != nullptr && !tree->isEmpty();
                },
                "tags.tooltip.needsTags");
}

} // namespace rawpage::ui
