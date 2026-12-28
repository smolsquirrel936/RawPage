// ui/panes/FieldsPane -- the form's fields, for navigation. Stage 9 T6 (`Stage9-Forms-Plan.md` §6, Features.md §6.4);
// Design mode's selection, editing and tab-order work from this pane are T13's.
//
// A TREE OF THE FULL NAMES: `address.city` is a row `city` under a row `address`, as Acrobat's Fields pane shows a
// hierarchy -- each name's segments in the order the form's `/Fields` gives them. A row that is a field carries its
// type and the page of its first widget; a row that is only a name's prefix carries neither. Activating a field's row
// (a double click, `Enter`) asks the shell to give the field the keyboard on the page and bring its page into view
// (`fieldActivated`): the pane changes nothing in the document, and holds nothing of it but the rows -- a copy of what
// the model said when it was last handed (`setFields`), redrawn whenever the shell hands it again.
//
// THE MODEL'S FIELDS, not the engine's -- the first-party reading every other forms surface uses (D9-2). A form that
// cannot be filled (`FormModel::status`) still lists its fields; activating one then focuses nothing, and the shell says
// why in the message bar it already shows.

#ifndef RAWPAGE_UI_PANES_FIELDSPANE_H
#define RAWPAGE_UI_PANES_FIELDSPANE_H

#include "core/doc/FormField.h"

#include <QString>
#include <QWidget>

#include <functional>
#include <optional>
#include <vector>

class QLabel;
class QTreeWidget;
class QTreeWidgetItem;

namespace rawpage::core {
class FormModel;
}

namespace rawpage::ui {

class FieldsPane : public QWidget {
    Q_OBJECT

public:
    explicit FieldsPane(QWidget* parent = nullptr);

    // The fields of the document in front, or none (null). Read at once: the pane keeps no pointer into the model.
    void setFields(const core::FormModel* forms);
    // The row of `id` made current without telling anyone -- the page's field with the keyboard, followed here.
    void selectField(const core::FieldId& id);

    // For a case: how many rows are fields, every row's text in depth-first order (indented by two spaces a level),
    // and the field a row stands for.
    int fieldCount() const noexcept { return fieldCount_; }
    QStringList rowTexts() const;
    QTreeWidget* tree() const noexcept { return tree_; }
    std::optional<core::FieldId> fieldOf(const QTreeWidgetItem* item) const;

signals:
    void fieldActivated(const core::FieldId& id);

private:
    void activate(QTreeWidgetItem* item);

    QTreeWidget* tree_ = nullptr;
    QLabel* empty_ = nullptr;
    std::vector<core::FieldId> ids_;   // a field row's index into this, in its data
    int fieldCount_ = 0;
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_PANES_FIELDSPANE_H
