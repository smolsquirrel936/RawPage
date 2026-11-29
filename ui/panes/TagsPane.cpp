#include "ui/panes/TagsPane.h"

#include "ui/shell/ActionFactory.h"
#include "ui/shell/Catalog.h"

#include <QBrush>
#include <QContextMenuEvent>
#include <QHeaderView>
#include <QMenu>
#include <QPalette>
#include <QVariant>

#include <vector>

namespace rawpage::ui {
namespace {

constexpr int kIdRole = Qt::UserRole + 1;

std::optional<core::TagElementId> idOf(const QTreeWidgetItem* item)
{
    if (item == nullptr) return std::nullopt;
    const QVariant id = item->data(0, kIdRole);
    if (!id.isValid()) return std::nullopt;
    bool ok = false;
    const qlonglong value = id.toLongLong(&ok);
    if (!ok) return std::nullopt;
    return static_cast<core::TagElementId>(value);
}

} // namespace

TagsPane::TagsPane(QWidget* parent) : QTreeWidget(parent)
{
    setObjectName(QStringLiteral("tagsPane"));
    // NO `ShortcutBinder::declareContext` -- see the header.
    setColumnCount(4);
    setHeaderLabels({catalog::translate(catalog::key::TagsColumnType), catalog::translate(catalog::key::TagsColumnTitle),
                     catalog::translate(catalog::key::TagsColumnLanguage), catalog::translate(catalog::key::TagsColumnPage)});
    header()->setStretchLastSection(false);
    header()->setSectionResizeMode(0, QHeaderView::Stretch);
    header()->setSectionResizeMode(1, QHeaderView::Interactive);
    header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    setUniformRowHeights(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setFocusPolicy(Qt::StrongFocus);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
}

TagsPane::~TagsPane() = default;

void TagsPane::setDocument(core::DocumentHandle document, const core::TagTree* tree, bool editable)
{
    const std::optional<core::TagElementId> selected = document == document_ ? selectedElement() : std::nullopt;
    document_ = document;
    tree_ = tree;
    editable_ = editable;
    clear();
    if (tree == nullptr) return;

    // THE DOCUMENT'S ROW: the root, with the document's language; why it is read-only, where it is.
    auto* root = new QTreeWidgetItem(this);
    root->setText(0, catalog::translate(catalog::key::TagsDocument));
    root->setText(2, tree->language());
    root->setData(0, kIdRole, static_cast<qlonglong>(core::kTagRoot));
    root->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    if (!tree->status()) {
        root->setToolTip(0, catalog::translate(catalog::key::TagsReadOnly)
                                .arg(catalog::translateError(QString(tree->status().error().messageKey), tree->status().error().context)));
    }
    if (!tree->tagged()) {
        auto* none = new QTreeWidgetItem(root);
        none->setText(0, catalog::translate(catalog::key::TagsUntagged));
        none->setFlags(Qt::ItemIsEnabled);
    }

    // EVERY ELEMENT, in logical order: each row under the last row one level up.
    std::vector<QTreeWidgetItem*> open{root};
    for (const core::TagRow& row : tree->preorder()) {
        const core::TagElement* element = tree->find(row.id);
        if (element == nullptr) continue;
        while (static_cast<int>(open.size()) > row.depth) open.pop_back();
        auto* item = new QTreeWidgetItem(open.back());
        const QString standard = tree->standardType(element->type);
        item->setText(0, standard != element->type ? catalog::translate(catalog::key::TagsMapped).arg(element->type, standard)
                                                   : element->type);
        item->setText(1, element->title);
        item->setText(2, element->language);
        const int page = tree->effectivePage(row.id);
        if (page >= 0) item->setText(3, QString::number(page + 1));
        item->setData(0, kIdRole, static_cast<qlonglong>(row.id));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        // The language in force, where the row has none of its own.
        if (element->language.isEmpty()) {
            const QString inherited = tree->effectiveLanguage(row.id);
            if (!inherited.isEmpty()) item->setToolTip(2, catalog::translate(catalog::key::TagsInheritedLanguage).arg(inherited));
        }
        if (!element->isEditable()) {
            item->setToolTip(0, catalog::translate(catalog::key::TagsNotEditable));
            item->setForeground(0, palette().brush(QPalette::Disabled, QPalette::Text));
        }
        open.push_back(item);
    }
    expandAll();
    if (selected) selectElement(*selected);
}

QTreeWidgetItem* TagsPane::rowOf(core::TagElementId id) const
{
    QTreeWidgetItemIterator it(const_cast<TagsPane*>(this));
    for (; *it != nullptr; ++it) {
        const std::optional<core::TagElementId> found = idOf(*it);
        if (found && *found == id) return *it;
    }
    return nullptr;
}

std::optional<core::TagElementId> TagsPane::selectedElement() const
{
    return idOf(currentItem());
}

bool TagsPane::selectElement(core::TagElementId id)
{
    QTreeWidgetItem* row = rowOf(id);
    if (row == nullptr) return false;
    setCurrentItem(row);
    return true;
}

std::vector<core::ActionId> TagsPane::menuActions()
{
    using core::ActionId;
    return {ActionId::TagRetype, ActionId::TagMove, ActionId::TagSetLanguage, ActionId::TagOrderOverlay, ActionId::TagExport};
}

void TagsPane::contextMenuEvent(QContextMenuEvent* event)
{
    // WHICH ROW (Stage 7 guide I-38), as the Layers pane's: the mouse's point is in the VIEWPORT's coordinates and used
    // as given -- mapped again from the tree's it moved up by the header's height and the menu acted on the row above
    // the one clicked -- and the menu key keeps the current row and opens the menu at it.
    QPoint at = event->globalPos();
    if (event->reason() == QContextMenuEvent::Keyboard) {
        if (const QTreeWidgetItem* row = currentItem()) at = viewport()->mapToGlobal(visualItemRect(row).center());
    } else if (QTreeWidgetItem* row = itemAt(event->pos()); row != nullptr && idOf(row)) {
        setCurrentItem(row);
    }
    QMenu menu(this);
    for (const core::ActionId id : menuActions()) {
        // Each row through `ActionFactory` (D1-7), as the Layers pane's are.
        QAction* item = ActionFactory::addNonCommandMenuItem(&menu, catalog::translateAction(id));
        if (chordText_) {
            const QString chord = chordText_(id);
            if (!chord.isEmpty()) item->setText(item->text() + QLatin1Char('\t') + chord);
        }
        item->setEnabled(commandEnabled_ ? commandEnabled_(id) : true);
        if (commandChecked_) {
            if (const std::optional<bool> checked = commandChecked_(id)) {
                item->setCheckable(true);
                item->setChecked(*checked);
            }
        }
        connect(item, &QAction::triggered, this, [this, id] { emit actionRequested(id); });
        if (id == core::ActionId::TagSetLanguage) ActionFactory::addMenuSeparator(&menu);
    }
    menu.exec(at);
}

int TagsPane::elementRowCount() const
{
    int count = 0;
    QTreeWidgetItemIterator it(const_cast<TagsPane*>(this));
    for (; *it != nullptr; ++it) {
        const std::optional<core::TagElementId> id = idOf(*it);
        if (id && *id != core::kTagRoot) ++count;
    }
    return count;
}

std::vector<core::TagElementId> TagsPane::rowOrder() const
{
    std::vector<core::TagElementId> out;
    QTreeWidgetItemIterator it(const_cast<TagsPane*>(this));
    for (; *it != nullptr; ++it) {
        const std::optional<core::TagElementId> id = idOf(*it);
        if (id && *id != core::kTagRoot) out.push_back(*id);
    }
    return out;
}

QString TagsPane::typeTextOf(core::TagElementId id) const
{
    const QTreeWidgetItem* row = rowOf(id);
    return row != nullptr ? row->text(0) : QString();
}

QString TagsPane::titleOf(core::TagElementId id) const
{
    const QTreeWidgetItem* row = rowOf(id);
    return row != nullptr ? row->text(1) : QString();
}

QString TagsPane::languageOf(core::TagElementId id) const
{
    const QTreeWidgetItem* row = rowOf(id);
    return row != nullptr ? row->text(2) : QString();
}

QString TagsPane::pageOf(core::TagElementId id) const
{
    const QTreeWidgetItem* row = rowOf(id);
    return row != nullptr ? row->text(3) : QString();
}

int TagsPane::depthOf(core::TagElementId id) const
{
    const QTreeWidgetItem* row = rowOf(id);
    if (row == nullptr) return 0;
    int depth = 0;
    for (const QTreeWidgetItem* up = row->parent(); up != nullptr; up = up->parent()) ++depth;
    return depth;
}

bool TagsPane::editableRow(core::TagElementId id) const
{
    if (!editable_ || tree_ == nullptr) return false;
    if (id == core::kTagRoot) return true;
    const core::TagElement* element = tree_->find(id);
    return element != nullptr && element->isEditable();
}

} // namespace rawpage::ui
