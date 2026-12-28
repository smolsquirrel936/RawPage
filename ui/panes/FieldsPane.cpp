// ui/panes/FieldsPane -- implementation. Stage 9 T6. The header says why the rows are a tree of the full names.

#include "ui/panes/FieldsPane.h"

#include "core/doc/FormModel.h"
#include "ui/dialogs/PlainRows.h"
#include "ui/shell/Catalog.h"

#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <functional>
#include <map>

namespace rawpage::ui {
namespace {

constexpr int kFieldRole = Qt::UserRole + 1;   // the index into `ids_`, on a field's row only

QString typeLabel(core::FieldType type)
{
    switch (type) {
    case core::FieldType::PushButton: return catalog::translate(catalog::key::FieldsTypeButton);
    case core::FieldType::CheckBox: return catalog::translate(catalog::key::FieldsTypeCheckBox);
    case core::FieldType::RadioButton: return catalog::translate(catalog::key::FieldsTypeRadio);
    case core::FieldType::ComboBox: return catalog::translate(catalog::key::FieldsTypeCombo);
    case core::FieldType::ListBox: return catalog::translate(catalog::key::FieldsTypeList);
    case core::FieldType::Text: return catalog::translate(catalog::key::FieldsTypeText);
    case core::FieldType::Signature: return catalog::translate(catalog::key::FieldsTypeSignature);
    case core::FieldType::Unknown: break;
    }
    return catalog::translate(catalog::key::FieldsTypeUnknown);
}

// `Enter` on a row activates it, as a double click does -- a tree's own `activated` is the platform's choice of the two.
class FieldsTree final : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;
    std::function<void(QTreeWidgetItem*)> onEnter;

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && currentItem() != nullptr && onEnter) {
            onEnter(currentItem());
            event->accept();
            return;
        }
        QTreeWidget::keyPressEvent(event);
    }
};

} // namespace

FieldsPane::FieldsPane(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("fieldsPane"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* tree = new FieldsTree(this);
    tree_ = tree;
    tree_->setObjectName(QStringLiteral("fieldsTree"));
    tree_->setColumnCount(3);
    tree_->setHeaderLabels({catalog::translate(catalog::key::FieldsColumnName), catalog::translate(catalog::key::FieldsColumnType),
                            catalog::translate(catalog::key::FieldsColumnPage)});
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    tree_->setSelectionMode(QAbstractItemView::SingleSelection);
    tree_->setUniformRowHeights(true);
    // CONVENTION 27's reason, on a tree: the chosen row a wash, never the style's accent bar over its first letter --
    // a tree paints its row panel before the delegate, as a table does, so it needs both.
    tree_->setItemDelegate(new PlainRowDelegate(tree_));
    auto* style = new PlainRowStyle();
    style->setParent(tree_);
    tree_->setStyle(style);
    tree->onEnter = [this](QTreeWidgetItem* item) { activate(item); };
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) { activate(item); });
    layout->addWidget(tree_);

    empty_ = new QLabel(catalog::translate(catalog::key::FieldsEmpty), this);
    empty_->setObjectName(QStringLiteral("fieldsEmpty"));
    empty_->setWordWrap(true);
    empty_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    empty_->setContentsMargins(8, 8, 8, 8);
    layout->addWidget(empty_);

    setFocusProxy(tree_);
    setFields(nullptr);
}

void FieldsPane::setFields(const core::FormModel* forms)
{
    tree_->clear();
    ids_.clear();
    fieldCount_ = 0;
    if (forms != nullptr) {
        // Each prefix once: `address` is one row whichever of its fields comes first.
        std::map<QString, QTreeWidgetItem*> prefixes;
        for (const core::FormField& field : forms->fields()) {
            const QStringList parts = field.name.isEmpty() ? QStringList{QString()} : field.name.split(QLatin1Char('.'));
            QTreeWidgetItem* parent = nullptr;
            QString path;
            for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
                path += (i == 0 ? QString() : QStringLiteral(".")) + parts[i];
                auto found = prefixes.find(path);
                if (found == prefixes.end()) {
                    auto* row = parent != nullptr ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree_);
                    row->setText(0, parts[i]);
                    found = prefixes.emplace(path, row).first;
                }
                parent = found->second;
            }
            // A field whose full name is also another's prefix is that prefix's row, now a field.
            QTreeWidgetItem* row = nullptr;
            if (const auto same = prefixes.find(field.name); same != prefixes.end() && !same->second->data(0, kFieldRole).isValid())
                row = same->second;
            if (row == nullptr) {
                row = parent != nullptr ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree_);
                row->setText(0, parts.back());
                prefixes.emplace(field.name, row);
            }
            row->setText(1, typeLabel(field.type));
            int page = -1;
            for (const core::FieldWidget& widget : field.widgets) {
                if (widget.page >= 0) {
                    page = widget.page;
                    break;
                }
            }
            row->setText(2, page >= 0 ? QString::number(page + 1) : QString());
            if (!field.tooltip.isEmpty()) row->setToolTip(0, field.tooltip);
            row->setData(0, kFieldRole, static_cast<int>(ids_.size()));
            ids_.push_back(field.id);
            ++fieldCount_;
        }
        tree_->expandAll();
    }
    tree_->setVisible(fieldCount_ > 0);
    empty_->setVisible(fieldCount_ == 0);
}

std::optional<core::FieldId> FieldsPane::fieldOf(const QTreeWidgetItem* item) const
{
    if (item == nullptr) return std::nullopt;
    const QVariant index = item->data(0, kFieldRole);
    if (!index.isValid()) return std::nullopt;
    const int at = index.toInt();
    if (at < 0 || at >= static_cast<int>(ids_.size())) return std::nullopt;
    return ids_[static_cast<std::size_t>(at)];
}

void FieldsPane::activate(QTreeWidgetItem* item)
{
    if (const std::optional<core::FieldId> id = fieldOf(item)) emit fieldActivated(*id);
}

void FieldsPane::selectField(const core::FieldId& id)
{
    for (QTreeWidgetItemIterator it(tree_); *it != nullptr; ++it) {
        if (const std::optional<core::FieldId> row = fieldOf(*it); row && *row == id) {
            const QSignalBlocker quiet(tree_);
            tree_->setCurrentItem(*it);
            tree_->scrollToItem(*it);
            return;
        }
    }
}

QStringList FieldsPane::rowTexts() const
{
    QStringList out;
    for (QTreeWidgetItemIterator it(tree_); *it != nullptr; ++it) {
        int depth = 0;
        for (const QTreeWidgetItem* up = (*it)->parent(); up != nullptr; up = up->parent()) ++depth;
        out << QString(depth * 2, QLatin1Char(' ')) + (*it)->text(0);
    }
    return out;
}

} // namespace rawpage::ui
