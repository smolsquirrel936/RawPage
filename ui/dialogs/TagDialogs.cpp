#include "ui/dialogs/TagDialogs.h"

#include "ui/shell/Catalog.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGuiApplication>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <map>

namespace rawpage::ui {
namespace {

bool aPersonCanAnswer()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

TagTypeDialog::Answer& installedType()
{
    static TagTypeDialog::Answer answer;
    return answer;
}

TagMoveDialog::Answer& installedMove()
{
    static TagMoveDialog::Answer answer;
    return answer;
}

TagLanguageDialog::Answer& installedLanguage()
{
    static TagLanguageDialog::Answer answer;
    return answer;
}

TagExportDialog::Answer& installedExport()
{
    static TagExportDialog::Answer answer;
    return answer;
}

// An element as a list names it: its type, and its title where it has one.
QString elementLabel(const core::TagTree& tree, core::TagElementId id)
{
    const core::TagElement* element = tree.find(id);
    if (element == nullptr) return QString();
    if (element->title.isEmpty()) return element->type;
    return catalog::translate(catalog::key::TagsTypeAndTitle).arg(element->type, element->title.left(60));
}

// How many element kids `parent` will have to place `id` among -- itself not counted where it is one of them.
int placesUnder(const core::TagTree& tree, core::TagElementId parent, core::TagElementId id)
{
    const std::vector<core::TagElementId> kids = tree.elementKids(parent);
    return static_cast<int>(kids.size()) - static_cast<int>(std::count(kids.begin(), kids.end(), id));
}

} // namespace

// ---- The type --------------------------------------------------------------------------------------------------------

std::vector<QString> TagTypeDialog::choices(const core::TagTree& tree)
{
    std::vector<QString> out = core::standardStructureTypes();
    for (const auto& [type, mapped] : tree.roleMap()) {
        if (!core::isStandardStructureType(type) && core::isKnownType(tree, type)) out.push_back(type);
    }
    return out;
}

bool TagTypeDialog::canAsk()
{
    return static_cast<bool>(installedType()) || aPersonCanAnswer();
}

std::optional<QString> TagTypeDialog::ask(QWidget* parent, const core::TagTree& tree, core::TagElementId id)
{
    const core::TagElement* element = tree.find(id);
    if (element == nullptr) return std::nullopt;
    const std::vector<QString> offered = choices(tree);
    if (installedType()) return installedType()(offered, element->type);
    if (!aPersonCanAnswer()) return std::nullopt;
    QStringList names;
    for (const QString& type : offered) names << type;
    const qsizetype current = names.indexOf(element->type);
    bool accepted = false;
    const QString chosen = QInputDialog::getItem(parent, catalog::translate(catalog::key::TagsRetypeTitle),
                                                 catalog::translate(catalog::key::TagsRetypeLabel).arg(elementLabel(tree, id)), names,
                                                 current >= 0 ? static_cast<int>(current) : 0, false, &accepted);
    if (!accepted || chosen.isEmpty()) return std::nullopt;
    return chosen;
}

void TagTypeDialog::setAnswerForTesting(Answer answer)
{
    installedType() = std::move(answer);
}

// ---- The place -------------------------------------------------------------------------------------------------------

std::vector<core::TagElementId> TagMoveDialog::parents(const core::TagTree& tree, core::TagElementId id)
{
    std::vector<core::TagElementId> out{core::kTagRoot};
    for (const core::TagRow& row : tree.preorder()) {
        const core::TagElement* element = tree.find(row.id);
        if (element == nullptr || !element->isEditable() || tree.isWithin(row.id, id)) continue;
        out.push_back(row.id);
    }
    return out;
}

bool TagMoveDialog::canAsk()
{
    return static_cast<bool>(installedMove()) || aPersonCanAnswer();
}

std::optional<TagMoveDialog::Choice> TagMoveDialog::ask(QWidget* parent, const core::TagTree& tree, core::TagElementId id)
{
    if (tree.find(id) == nullptr) return std::nullopt;
    const std::vector<core::TagElementId> offered = parents(tree, id);
    if (installedMove()) return installedMove()(offered);
    if (!aPersonCanAnswer()) return std::nullopt;

    QDialog dialog(parent);
    dialog.setWindowTitle(catalog::translate(catalog::key::TagsMoveTitle));
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(catalog::translate(catalog::key::TagsMoveLabel).arg(elementLabel(tree, id)), &dialog));
    auto* form = new QFormLayout;
    auto* parents = new QComboBox(&dialog);
    // Each parent indented by its depth, as the pane shows it -- the document's row first.
    std::map<core::TagElementId, int> depth;
    for (const core::TagRow& row : tree.preorder()) depth[row.id] = row.depth;
    for (const core::TagElementId candidate : offered) {
        if (candidate == core::kTagRoot) parents->addItem(catalog::translate(catalog::key::TagsDocument));
        else parents->addItem(QString(depth[candidate] * 2, QLatin1Char(' ')) + elementLabel(tree, candidate));
    }
    const std::optional<core::TagElementId> now = tree.parentOf(id);
    const auto at = std::find(offered.begin(), offered.end(), now.value_or(core::kTagRoot));
    parents->setCurrentIndex(at != offered.end() ? static_cast<int>(at - offered.begin()) : 0);
    auto* position = new QSpinBox(&dialog);
    // The place is counted from 1 for a person, from 0 for the command.
    const auto rangeFor = [&tree, position, id](core::TagElementId under) {
        position->setRange(1, placesUnder(tree, under, id) + 1);
        position->setValue(position->maximum());
    };
    rangeFor(offered[static_cast<std::size_t>(parents->currentIndex())]);
    QObject::connect(parents, &QComboBox::currentIndexChanged, &dialog, [&, rangeFor](int index) {
        if (index >= 0) rangeFor(offered[static_cast<std::size_t>(index)]);
    });
    form->addRow(catalog::translate(catalog::key::TagsMoveParent), parents);
    form->addRow(catalog::translate(catalog::key::TagsMovePosition), position);
    layout->addLayout(form);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted || parents->currentIndex() < 0) return std::nullopt;
    return Choice{offered[static_cast<std::size_t>(parents->currentIndex())], position->value() - 1};
}

void TagMoveDialog::setAnswerForTesting(Answer answer)
{
    installedMove() = std::move(answer);
}

// ---- A language ------------------------------------------------------------------------------------------------------

bool TagLanguageDialog::canAsk()
{
    return static_cast<bool>(installedLanguage()) || aPersonCanAnswer();
}

std::optional<QString> TagLanguageDialog::ask(QWidget* parent, const core::TagTree& tree, core::TagElementId id)
{
    QString current;
    if (id == core::kTagRoot) {
        current = tree.language();
    } else if (const core::TagElement* element = tree.find(id)) {
        current = element->language;
    } else {
        return std::nullopt;
    }
    if (installedLanguage()) return installedLanguage()(current);
    if (!aPersonCanAnswer()) return std::nullopt;
    QDialog dialog(parent);
    dialog.setWindowTitle(catalog::translate(id == core::kTagRoot ? catalog::key::TagsDocumentLanguageTitle : catalog::key::TagsLanguageTitle));
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout;
    auto* field = new QLineEdit(current, &dialog);
    form->addRow(catalog::translate(catalog::key::TagsLanguageLabel), field);
    layout->addLayout(form);
    auto* hint = new QLabel(catalog::translate(catalog::key::TagsLanguageHint), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    // A language the commands would refuse cannot be accepted.
    const auto check = [field, buttons] {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(core::isWritableLanguage(field->text().trimmed()));
    };
    QObject::connect(field, &QLineEdit::textChanged, &dialog, check);
    check();
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    return field->text().trimmed();
}

void TagLanguageDialog::setAnswerForTesting(Answer answer)
{
    installedLanguage() = std::move(answer);
}

// ---- The export's file -----------------------------------------------------------------------------------------------

bool TagExportDialog::canAsk()
{
    return static_cast<bool>(installedExport()) || aPersonCanAnswer();
}

std::optional<std::pair<QString, core::TagExportFormat>> TagExportDialog::ask(QWidget* parent)
{
    if (installedExport()) return installedExport()();
    if (!aPersonCanAnswer()) return std::nullopt;
    const QString path = QFileDialog::getSaveFileName(parent, catalog::translate(catalog::key::TagsExportTitle), QString(),
                                                      catalog::translate(catalog::key::TagsFileFilter));
    if (path.isEmpty()) return std::nullopt;
    const core::TagExportFormat format =
        path.endsWith(QLatin1String(".xml"), Qt::CaseInsensitive) ? core::TagExportFormat::Xml : core::TagExportFormat::Text;
    return std::make_pair(path, format);
}

void TagExportDialog::setAnswerForTesting(Answer answer)
{
    installedExport() = std::move(answer);
}

} // namespace rawpage::ui
