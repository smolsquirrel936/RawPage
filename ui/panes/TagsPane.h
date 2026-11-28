// The Tags pane -- `Features.md` §5.5, Stage 7 T18, decisions D7-10 and D7-48 (`Stage7-Assembly-Plan.md` §3).
//
// ===========================================================================================
// WHAT IT SHOWS
// ===========================================================================================
// One row for the DOCUMENT -- the structure tree's root, with the document's language -- and under it every element in
// logical order (`core::TagTree::preorder`), nested as the tree nests them. Each element's row says its type (and, where
// the role map makes it another, the standard type it maps to), its title, its own language and the page its content is
// on. An element written directly inside its parent is listed and says it cannot be edited. An untagged document has the
// document's row alone, whose language can still be set.
//
// ===========================================================================================
// IT CHANGES NOTHING ITSELF
// ===========================================================================================
// Every row of its menu is one registered action (`actionRequested`): `tag.retype`, `tag.move` and `tag.setLanguage` --
// commands, run by the window -- `tag.orderOverlay`, which is view state, and `tag.export`. Auto-tagging and marking an
// artifact rewrite content and are Stage 10's (Q2): their actions stay unregistered and are not on the menu.
//
// ===========================================================================================
// NO §8 TABLE, SO NO KeyContext
// ===========================================================================================
// `Features.md` §8 binds `Ctrl+Shift+E` to SHOW this pane (Global) and has no Tags table, so the pane declares no
// context -- `LayersPane`'s arrangement and reason.

#ifndef RAWPAGE_UI_PANES_TAGSPANE_H
#define RAWPAGE_UI_PANES_TAGSPANE_H

#include "core/backend.h"
#include "core/cmd/ActionId.h"
#include "core/doc/TagTree.h"

#include <QTreeWidget>

#include <functional>
#include <optional>
#include <vector>

namespace rawpage::ui {

class TagsPane : public QTreeWidget {
    Q_OBJECT

public:
    explicit TagsPane(QWidget* parent = nullptr);
    ~TagsPane() override;

    // `tree` is the tab's -- the model's, or the backend's reading -- and must outlive the next call; null empties the
    // pane. `editable` whether its commands may run (the menu asks the registry either way).
    void setDocument(core::DocumentHandle document, const core::TagTree* tree, bool editable);
    core::DocumentHandle document() const noexcept { return document_; }

    // The element selected -- `core::kTagRoot` for the document's row; nullopt for none.
    std::optional<core::TagElementId> selectedElement() const;
    bool selectElement(core::TagElementId id);

    // The right-click menu's rows: each action's chord as it is now, whether it may run, and -- for a toggle -- its state.
    void setChordText(std::function<QString(core::ActionId)> chord) { chordText_ = std::move(chord); }
    void setCommandEnabled(std::function<bool(core::ActionId)> enabled) { commandEnabled_ = std::move(enabled); }
    void setCommandChecked(std::function<std::optional<bool>(core::ActionId)> checked) { commandChecked_ = std::move(checked); }
    // The menu's rows, in order -- what a case asserts.
    static std::vector<core::ActionId> menuActions();

    // ---- What a case can assert, rather than a screenshot ------------------------------------------------------------
    int elementRowCount() const;                                   // element rows, at every depth
    std::vector<core::TagElementId> rowOrder() const;              // the element rows, top to bottom
    QString typeTextOf(core::TagElementId id) const;               // as the row reads; empty for no row
    QString titleOf(core::TagElementId id) const;
    QString languageOf(core::TagElementId id) const;               // `kTagRoot`: the document's
    QString pageOf(core::TagElementId id) const;                   // one-based, or empty
    int depthOf(core::TagElementId id) const;                      // 1 under the document's row; 0 for no row
    bool editableRow(core::TagElementId id) const;

signals:
    void actionRequested(core::ActionId id);

protected:
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    QTreeWidgetItem* rowOf(core::TagElementId id) const;

    core::DocumentHandle document_;
    const core::TagTree* tree_ = nullptr;
    bool editable_ = false;
    std::function<QString(core::ActionId)> chordText_;
    std::function<bool(core::ActionId)> commandEnabled_;
    std::function<std::optional<bool>(core::ActionId)> commandChecked_;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_PANES_TAGSPANE_H
