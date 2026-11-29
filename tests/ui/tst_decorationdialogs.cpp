// tst_decorationdialogs -- Stage 7 T14 (`Stage7-Assembly-Plan.md` §6, D7-14, D7-22, D7-44): the header/footer dialog, its
// preview and profiles, the Bates dialog, and the five actions T14 registers, through the window over the fake backend
// (`Stage7-Assembly-Testing-Guide.md` §5.16 -- the surface halves of A-92, A-93, A-96 and A-97).
//
// WHAT IT DOES NOT COVER (convention 19): the PAGES. The fake sink records the decorations it is told, so what is drawn,
// where, and what a reader extracts are `tests/render/tst_decorationengine`'s and the golden suite's; and the preview is
// graded on the lines it is handed (the layout's), not on its pixels -- M-07 compares it with the result by eye.

#include <catch2/catch_test_macros.hpp>

#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/Document.h"
#include "core/doc/HeaderFooter.h"
#include "core/doc/PageTree.h"
#include "core/settings/ProfileStore.h"
#include "core/settings/Settings.h"
#include "tests/ui/ShellFixture.h"
#include "ui/dialogs/HeaderFooterDialog.h"
#include "ui/dialogs/ProfilePicker.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QProxyStyle>
#include <QPushButton>
#include <QSpinBox>
#include <QStyleOption>
#include <QStyledItemDelegate>
#include <QTemporaryDir>

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>

using namespace rawpage;
using core::ActionId;

namespace {

core::PageTree pagesOf(int count)
{
    std::vector<core::Page> pages;
    for (int i = 0; i < count; ++i) {
        core::Page page(i, core::PdfRect{core::PdfPoint{0, 0}, core::PdfSize{612, 792}});
        if (i == 1) page.setRotation(90);
        pages.push_back(page);
    }
    return core::PageTree(std::move(pages));
}

core::FieldValues values()
{
    return core::FieldValues{QDate(2026, 11, 23), QTime(10, 0), QStringLiteral("brief.pdf"), QStringLiteral("C:\\matter\\brief.pdf")};
}

QString textOf(const core::DecorationLine& line)
{
    QString out;
    for (const core::TypedRun& run : line.runs) out += run.text;
    return out;
}

void driveLayout(QWidget* root)
{
    root->show();
    for (QWidget* widget : root->findChildren<QWidget*>())
        if (QLayout* layout = widget->layout()) layout->activate();
    if (QLayout* layout = root->layout()) layout->activate();
    QCoreApplication::processEvents();
}

struct Answers {
    ~Answers()
    {
        ui::HeaderFooterDialog::setAnswerForTesting({});
        ui::BatesDialog::setAnswerForTesting({});
    }
};

QString fakePdf(const QTemporaryDir& directory, const QString& name)
{
    const QString path = QFileInfo(QDir(directory.path()).filePath(name)).absoluteFilePath();
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("%PDF-1.7\n% a fake page\n");
    return path;
}

} // namespace

TEST_CASE("decorate the header/footer dialog reads every field into a spec and previews each line where the layout puts it", "[decorate][A-92]")
{
    const core::PageTree pages = pagesOf(3);
    core::HeaderFooterSpec initial;
    initial.areas[4] = QStringLiteral("Page <<page>> of <<count>>");
    ui::HeaderFooterDialog dialog(ui::HeaderFooterDialog::Mode::Add, pages, values(), initial, nullptr, QString());
    driveLayout(&dialog);
    CHECK(dialog.areaField(core::HeaderFooterArea::FooterCentre)->text() == initial.areas[4]);
    CHECK_FALSE(dialog.profileBox()->isEnabled());   // no store, no profiles

    dialog.areaField(core::HeaderFooterArea::HeaderLeft)->setText(QStringLiteral("Draft"));
    // `Insert` types a field into the area that last had the focus -- an EMPTY one clicked into included, which moves no
    // cursor (the dialog first followed the cursor, and typed into the wrong area: found by this case).
    dialog.activateWindow();
    dialog.areaField(core::HeaderFooterArea::HeaderLeft)->setFocus();
    QCoreApplication::processEvents();
    dialog.areaField(core::HeaderFooterArea::HeaderRight)->setFocus();
    QCoreApplication::processEvents();
    dialog.fieldBox()->setCurrentIndex(dialog.fieldBox()->findData(QStringLiteral("<<date>>")));
    dialog.insertButton()->click();
    CHECK(dialog.areaField(core::HeaderFooterArea::HeaderRight)->text() == QStringLiteral("<<date>>"));
    dialog.sizeField()->setValue(14);
    dialog.setColour(QColor(255, 0, 0));
    dialog.underlineBox()->setChecked(true);
    dialog.marginField(0)->setValue(20);
    dialog.marginField(3)->setValue(30);
    dialog.shrinkBox()->setChecked(true);
    dialog.parityBox()->setCurrentIndex(dialog.parityBox()->findData(static_cast<int>(core::PageParity::Odd)));

    const auto chosen = dialog.choice();
    REQUIRE(chosen);
    const core::HeaderFooterSpec& spec = chosen.value().spec;
    CHECK(spec.areas[0] == QStringLiteral("Draft"));
    CHECK(spec.areas[2] == QStringLiteral("<<date>>"));
    CHECK(spec.size == 14);
    CHECK(spec.colour == std::array<double, 3>{1, 0, 0});
    CHECK(spec.underline);
    CHECK(spec.top == 20);
    CHECK(spec.right == 30);
    CHECK(spec.shrink);
    CHECK(spec.parity == core::PageParity::Odd);

    // THE PREVIEW: page 1 carries the three lines, expanded for it; page 2 (even) is not reached and is drawn bare.
    dialog.previewPageField()->setValue(1);
    REQUIRE(dialog.preview()->decoration());
    std::vector<QString> texts;
    for (const core::DecorationLine& line : dialog.preview()->decoration()->lines) texts.push_back(textOf(line));
    CHECK(texts == std::vector<QString>{QStringLiteral("Draft"), QStringLiteral("2026-11-23"), QStringLiteral("Page 1 of 3")});
    CHECK(dialog.preview()->decoration()->wrap->matrix[0] < 1.0);   // shrunk
    dialog.previewPageField()->setValue(2);
    CHECK_FALSE(dialog.preview()->decoration());
    dialog.previewPageField()->setValue(3);
    REQUIRE(dialog.preview()->decoration());
    CHECK(textOf(dialog.preview()->decoration()->lines.back()) == QStringLiteral("Page 3 of 3"));
}

TEST_CASE("decoration.characters the dialog refuses a Cyrillic letter by name before any command exists", "[decorate][A-96]")
{
    const core::PageTree pages = pagesOf(2);
    ui::HeaderFooterDialog dialog(ui::HeaderFooterDialog::Mode::Add, pages, values(), core::HeaderFooterSpec{}, nullptr, QString());
    driveLayout(&dialog);
    dialog.areaField(core::HeaderFooterArea::HeaderCentre)->setText(QStringLiteral("Резюме"));
    const auto refused = dialog.choice();
    REQUIRE_FALSE(refused);
    CHECK(refused.error().messageKey == QLatin1String("error.decorate.characterRefused"));
    CHECK(refused.error().context.contains(QStringLiteral("U+0420")));
    dialog.accept();
    CHECK(dialog.result() != QDialog::Accepted);   // still open
    CHECK(dialog.refusalLabel()->isVisible());
    // A FIELD that expands to one is refused here too: the file's name.
    core::FieldValues cyrillic = values();
    cyrillic.fileName = QStringLiteral("Резюме.pdf");
    ui::HeaderFooterDialog named(ui::HeaderFooterDialog::Mode::Add, pages, cyrillic, core::HeaderFooterSpec{}, nullptr, QString());
    named.areaField(core::HeaderFooterArea::HeaderCentre)->setText(QStringLiteral("<<file>>"));
    CHECK(named.choice().error().messageKey == QLatin1String("error.decorate.characterRefused"));
}

TEST_CASE("decorate profiles saved from the dialog, chosen to fill it, and deleted", "[decorate][A-97]")
{
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    core::ProfileStore store(QDir(scratch.path()).filePath(QStringLiteral("stamps")));
    store.load();
    const core::PageTree pages = pagesOf(2);
    ui::HeaderFooterDialog dialog(ui::HeaderFooterDialog::Mode::Add, pages, values(), core::HeaderFooterSpec{}, &store, QString());
    driveLayout(&dialog);
    dialog.areaField(core::HeaderFooterArea::FooterRight)->setText(QStringLiteral("<<page>>"));
    dialog.sizeField()->setValue(9);
    // Saved in the manager the picker's one button opens (S7 guide I-36, D7-49).
    ui::ProfilePicker::setManagerForTesting([](ui::ProfileManagerDialog& manager) {
        manager.nameField()->setText(QStringLiteral("Court"));
        manager.saveButton()->click();
    });
    dialog.profilePicker()->manageButton()->click();
    ui::ProfilePicker::setManagerForTesting({});
    CHECK(store.profileNames(core::ProfileKind::HeaderFooter) == QStringList{QStringLiteral("Court")});
    CHECK(dialog.profileBox()->currentData().toString() == QStringLiteral("Court"));
    CHECK(dialog.choice().value().profile == QStringLiteral("Court"));

    // Fields changed, then the profile chosen again: what was saved comes back.
    dialog.areaField(core::HeaderFooterArea::FooterRight)->setText(QStringLiteral("changed"));
    dialog.sizeField()->setValue(30);
    const int at = dialog.profileBox()->findData(QStringLiteral("Court"));
    REQUIRE(at > 0);
    dialog.profileBox()->setCurrentIndex(at);
    emit dialog.profileBox()->activated(at);
    CHECK(dialog.areaField(core::HeaderFooterArea::FooterRight)->text() == QStringLiteral("<<page>>"));
    CHECK(dialog.sizeField()->value() == 9);

    ui::ProfileManagerDialog::setConfirmForTesting([](const QString&) { return true; });
    ui::ProfilePicker::setManagerForTesting([](ui::ProfileManagerDialog& manager) { manager.deleteButton()->click(); });
    dialog.profilePicker()->manageButton()->click();
    ui::ProfilePicker::setManagerForTesting({});
    ui::ProfileManagerDialog::setConfirmForTesting({});
    CHECK(store.profileNames(core::ProfileKind::HeaderFooter).isEmpty());
    CHECK(dialog.profileBox()->count() == 1);   // (none)
}

namespace {

// The picker's manager opened by its button, `act` done in it, and closed.
void inManager(ui::ProfilePicker& picker, const std::function<void(ui::ProfileManagerDialog&)>& act)
{
    ui::ProfilePicker::setManagerForTesting(act);
    picker.manageButton()->click();
    ui::ProfilePicker::setManagerForTesting({});
}

QString centreOf(core::ProfileStore& store, const QString& name)
{
    auto json = store.profile(core::ProfileKind::HeaderFooter, name);
    if (!json) return QStringLiteral("<no profile>");
    auto spec = core::specFromJson(json.value());
    return spec ? spec.value().areas[static_cast<std::size_t>(core::HeaderFooterArea::FooterCentre)] : QStringLiteral("<bad spec>");
}

} // namespace

// S7 guide I-36 (D7-49), the user's request after M-07: ONE picker and ONE *Manage Profiles…* button; the manager saves
// the fields under a name -- asking before it replaces one --, renames the profile chosen in its list (a taken name
// refused) and deletes it after asking; the picker then shows what was done to ITS profile, never the row last clicked.
// The same `ProfilePicker` serves the watermark and imposition dialogs, whose own `Current` refusals are their A-97 cases.
// NOT covered (convention 19): the question box itself -- answered through the seam here; a person answers it in M-07.
TEST_CASE("decorate the profile manager saves renames and deletes and the picker follows its own profile", "[decorate][A-97][I-36]")
{
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    core::ProfileStore store(QDir(scratch.path()).filePath(QStringLiteral("stamps")));
    store.load();
    const core::PageTree pages = pagesOf(2);

    // NO STORE: the picker and its button disabled, and the button opens nothing.
    {
        ui::HeaderFooterDialog bare(ui::HeaderFooterDialog::Mode::Add, pages, values(), core::HeaderFooterSpec{}, nullptr, QString());
        CHECK_FALSE(bare.profilePicker()->box()->isEnabled());
        CHECK_FALSE(bare.profilePicker()->manageButton()->isEnabled());
        bool opened = false;
        ui::ProfilePicker::setManagerForTesting([&opened](ui::ProfileManagerDialog&) { opened = true; });
        bare.profilePicker()->manage();
        ui::ProfilePicker::setManagerForTesting({});
        CHECK_FALSE(opened);
    }

    ui::HeaderFooterDialog dialog(ui::HeaderFooterDialog::Mode::Add, pages, values(), core::HeaderFooterSpec{}, &store, QString());
    driveLayout(&dialog);
    ui::ProfilePicker& picker = *dialog.profilePicker();
    QLineEdit* centre = dialog.areaField(core::HeaderFooterArea::FooterCentre);
    const auto saveAs = [](const QString& name) {
        return [name](ui::ProfileManagerDialog& m) {
            m.nameField()->setText(name);
            m.saveButton()->click();
        };
    };

    // SAVE: two profiles; the picker shows the last one saved, because the fields ARE that profile.
    centre->setText(QStringLiteral("first"));
    inManager(picker, saveAs(QStringLiteral("A")));
    centre->setText(QStringLiteral("second"));
    inManager(picker, saveAs(QStringLiteral("B")));
    CHECK(store.profileNames(core::ProfileKind::HeaderFooter) == QStringList{QStringLiteral("A"), QStringLiteral("B")});
    CHECK(picker.selected() == QStringLiteral("B"));

    // REPLACE asks first, naming the profile. Answered NO: A keeps what it had, and the picker still shows B.
    std::vector<QString> asked;
    bool answer = false;
    ui::ProfileManagerDialog::setConfirmForTesting([&](const QString& question) {
        asked.push_back(question);
        return answer;
    });
    centre->setText(QStringLiteral("third"));
    inManager(picker, saveAs(QStringLiteral("A")));
    REQUIRE(asked.size() == 1u);
    CHECK(asked.front().contains(QStringLiteral("A")));
    CHECK(centreOf(store, QStringLiteral("A")) == QStringLiteral("first"));
    CHECK(picker.selected() == QStringLiteral("B"));
    // Answered YES: replaced, and the picker shows A.
    answer = true;
    inManager(picker, saveAs(QStringLiteral("A")));
    CHECK(asked.size() == 2u);
    CHECK(centreOf(store, QStringLiteral("A")) == QStringLiteral("third"));
    CHECK(picker.selected() == QStringLiteral("A"));
    // A NEW name asks nothing.
    inManager(picker, saveAs(QStringLiteral("C")));
    CHECK(asked.size() == 2u);
    picker.reload(QStringLiteral("A"));   // the picker shows A again for what follows

    // RENAME: the manager opens with the picker's profile chosen in its list; the button wants a chosen profile and a
    // different name.
    inManager(picker, [](ui::ProfileManagerDialog& m) {
        REQUIRE(m.list()->currentItem() != nullptr);
        CHECK(m.list()->currentItem()->text() == QStringLiteral("A"));
        CHECK(m.nameField()->text() == QStringLiteral("A"));
        CHECK_FALSE(m.renameButton()->isEnabled());   // the same name
        m.nameField()->setText(QStringLiteral("Alpha"));
        CHECK(m.renameButton()->isEnabled());
        m.renameButton()->click();
        CHECK(m.refusal().isEmpty());
    });
    CHECK(store.profileNames(core::ProfileKind::HeaderFooter)
          == QStringList{QStringLiteral("Alpha"), QStringLiteral("B"), QStringLiteral("C")});
    CHECK(centreOf(store, QStringLiteral("Alpha")) == QStringLiteral("third"));
    CHECK(picker.selected() == QStringLiteral("Alpha"));   // ITS profile, under its new name
    // Another profile renamed onto a TAKEN name: refused by key in the manager, nothing changed; renamed to a free one,
    // the picker still shows Alpha.
    inManager(picker, [](ui::ProfileManagerDialog& m) {
        const QList<QListWidgetItem*> b = m.list()->findItems(QStringLiteral("B"), Qt::MatchExactly);
        REQUIRE(b.size() == 1);
        m.list()->setCurrentRow(m.list()->row(b.front()));
        CHECK(m.nameField()->text() == QStringLiteral("B"));
        m.nameField()->setText(QStringLiteral("Alpha"));
        m.renameButton()->click();
        CHECK_FALSE(m.refusal().isEmpty());
        m.nameField()->setText(QStringLiteral("Beta"));
        m.renameButton()->click();
        CHECK(m.refusal().isEmpty());
    });
    CHECK(store.profileNames(core::ProfileKind::HeaderFooter)
          == QStringList{QStringLiteral("Alpha"), QStringLiteral("Beta"), QStringLiteral("C")});
    CHECK(picker.selected() == QStringLiteral("Alpha"));

    // DELETE asks. Answered NO: kept. YES on ANOTHER profile: gone, the picker still on Alpha. YES on ITS profile: (none).
    // With nothing chosen in the list, Delete and Rename are disabled.
    answer = false;
    const auto deleteNamed = [](const QString& name) {
        return [name](ui::ProfileManagerDialog& m) {
            const QList<QListWidgetItem*> found = m.list()->findItems(name, Qt::MatchExactly);
            REQUIRE(found.size() == 1);   // stops the case, not the binary, when an earlier step lost it
            m.list()->setCurrentRow(m.list()->row(found.front()));
            m.deleteButton()->click();
        };
    };
    inManager(picker, deleteNamed(QStringLiteral("C")));
    CHECK(store.profileNames(core::ProfileKind::HeaderFooter).contains(QStringLiteral("C")));
    CHECK(asked.back().contains(QStringLiteral("C")));
    answer = true;
    inManager(picker, deleteNamed(QStringLiteral("C")));
    CHECK_FALSE(store.profileNames(core::ProfileKind::HeaderFooter).contains(QStringLiteral("C")));
    CHECK(picker.selected() == QStringLiteral("Alpha"));
    inManager(picker, [](ui::ProfileManagerDialog& m) {
        m.deleteButton()->click();   // Alpha, chosen as the manager opened
        CHECK(m.shown().isEmpty());   // the manager's own answer -- the picker's fallback to (none) would hide its loss
        CHECK(m.list()->currentItem() == nullptr);
        CHECK_FALSE(m.deleteButton()->isEnabled());
        CHECK_FALSE(m.renameButton()->isEnabled());
    });
    CHECK(store.profileNames(core::ProfileKind::HeaderFooter) == QStringList{QStringLiteral("Beta")});
    CHECK(picker.selected().isEmpty());
    CHECK(dialog.choice().value().profile.isEmpty());

    // With NOBODY to ask, nothing is replaced: offscreen and no answer installed, the question answers no.
    ui::ProfileManagerDialog::setConfirmForTesting({});
    centre->setText(QStringLiteral("fourth"));
    inManager(picker, saveAs(QStringLiteral("Beta")));
    CHECK(centreOf(store, QStringLiteral("Beta")) == QStringLiteral("second"));

    // The store read again from its files: what the manager left, and nothing damaged.
    core::ProfileStore again(QDir(scratch.path()).filePath(QStringLiteral("stamps")));
    again.load();
    CHECK(again.profileNames(core::ProfileKind::HeaderFooter) == QStringList{QStringLiteral("Beta")});
    CHECK(again.damaged().isEmpty());
}

namespace {

// Pixels of a strongly blue hue in the first `columns` LOGICAL columns of `row` -- where an accent bar is drawn, left of
// the check box. Nothing else there is blue: the ground is white or grey (S6 guide I-46's measure, narrowed to the bar's
// place). Read in DEVICE pixels: on the `windows` platform the grab is at the screen's scale, 1.5 on this machine's
// primary -- measured, the first desktop run reading logical columns of a 1.5 grab found no bar where the image showed one.
int barPixels(const QImage& image, const QRect& row, int columns)
{
    const double scale = image.devicePixelRatio();
    const int top = static_cast<int>(row.top() * scale);
    const int bottom = static_cast<int>((row.bottom() + 1) * scale) - 1;
    const int left = static_cast<int>(row.left() * scale);
    const int right = static_cast<int>((row.left() + columns) * scale);
    int count = 0;
    for (int y = std::max(0, top); y <= std::min(image.height() - 1, bottom); ++y) {
        for (int x = std::max(0, left); x < std::min(image.width(), right); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            if (pixel.blue() - pixel.red() > 80 && pixel.blue() > pixel.green()) ++count;
        }
    }
    return count;
}

// The colour at a LOGICAL point of a grab, read at its device pixel.
QColor colourAt(const QImage& image, int x, int y)
{
    const double scale = image.devicePixelRatio();
    return image.pixelColor(static_cast<int>(x * scale), static_cast<int>(y * scale));
}

// The chosen row is still told apart: its ground, right of its text, against the SAME row unchosen -- the wash and
// nothing else. A comparison with ANOTHER row stayed different with no wash painted at all (planted control P2 stayed
// green against it), so it graded something besides the wash.
bool washed(QListWidget& list, const QImage& chosen, const QRect& row)
{
    QListWidgetItem* item = list.item(list.currentRow());
    item->setSelected(false);
    const QImage unchosen = list.viewport()->grab().toImage();
    item->setSelected(true);
    const int x = row.right() - 20;
    const int y = row.center().y();
    return colourAt(chosen, x, y) != colourAt(unchosen, x, y);
}

// What the windows11 style draws for a selected LIST item outside high contrast, where it draws it: its accent bar at the
// left of the item, inside the item's own painting -- the delegate's `CE_ItemViewItem`, which on the `windows` platform
// draws `PE_PanelItemViewItem` with the bar (measured, S7 guide I-37) -- here a strong blue over the item as the base
// style drew it. Modelled at `CE_ItemViewItem` rather than the panel because offscreen the base style's item painting
// does not ask the proxy for its panel: a stand-in at the panel drew nothing, and its control said so.
class AccentItemStyle final : public QProxyStyle {
public:
    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override
    {
        QProxyStyle::drawControl(element, option, painter, widget);
        if (element != CE_ItemViewItem || qstyleoption_cast<const QStyleOptionViewItem*>(option) == nullptr
            || !option->state.testFlag(State_Selected))
            return;
        const QRect& rect = option->rect;
        painter->fillRect(QRect(rect.left() + 3, rect.top() + rect.height() / 4, 3, rect.height() / 2), QColor(0x00, 0x78, 0xD4));
    }
};

// The Bates dialog shown with its third document chosen, and that row's rect in the list's viewport.
QRect chosenRow(ui::BatesDialog& dialog)
{
    dialog.show();
    QCoreApplication::processEvents();
    QListWidget* list = dialog.documentList();
    list->setFocus();
    QCoreApplication::processEvents();
    REQUIRE(list->currentRow() == 2);
    REQUIRE(list->item(2)->isSelected());
    return list->visualItemRect(list->item(2));
}

const std::vector<ui::BatesDialog::Document> kBatesDocuments{
    {QStringLiteral("merge-a.pdf"), 3, true}, {QStringLiteral("merge-b.pdf"), 2, true}, {QStringLiteral("merge-c.pdf"), 4, true}};

} // namespace

// S7 guide I-37, the user's request after M-07: the Bates dialog's chosen document showed the windows11 style's blue accent
// bar beside its grey; only the grey is wanted. Offscreen the real style draws no bar (an Unknown colour scheme is high
// contrast), so a stand-in paints one where windows11 does, and the CONTROL -- the stock delegate under it -- shows it.
// NOT covered (convention 19): the windows11 style itself -- the next case's, on the `windows` platform only.
TEST_CASE("decorate the Bates dialog shows its chosen document as a grey wash without an accent bar", "[decorate][I-37]")
{
    ui::BatesDialog dialog(kBatesDocuments, 2, core::BatesFormat{});
    const QRect row = chosenRow(dialog);
    QListWidget* list = dialog.documentList();
    auto* accent = new AccentItemStyle;
    accent->setParent(list);
    list->setStyle(accent);

    // The CONTROL first (convention 7): the stock delegate under the stand-in draws the bar.
    QAbstractItemDelegate* ours = list->itemDelegate();
    QStyledItemDelegate stock;
    list->setItemDelegate(&stock);
    CHECK(barPixels(list->viewport()->grab().toImage(), row, 8) > 0);
    list->setItemDelegate(ours);

    const QImage plain = list->viewport()->grab().toImage();
    CHECK(barPixels(plain, row, 8) == 0);
    // And the row is still told apart: a wash on the chosen row's ground, right of its text, against an unchosen row's.
    CHECK(washed(*list, plain, row));
    list->setStyle(nullptr);
}

// S7 guide I-37 on the REAL windows11 style, in the system's scheme and accent: `QT_QPA_PLATFORM=windows` only (CLAUDE.md
// -> Commands); offscreen it passes over. A window shows on the primary screen for a moment -- hands off the desktop.
TEST_CASE("decorate the Bates dialog shows no accent bar on the windows11 style", "[decorate][I-37][I-37-desktop]")
{
    if (QGuiApplication::platformName() != QStringLiteral("windows")) {
        SUCCEED("runs on QT_QPA_PLATFORM=windows only");
        return;
    }
    ui::BatesDialog dialog(kBatesDocuments, 2, core::BatesFormat{});
    const QRect row = chosenRow(dialog);
    QListWidget* list = dialog.documentList();
    INFO("style " << list->style()->name().toStdString());
    // The CONTROL: the stock delegate on the same list shows the bar -- this platform, scheme and style draw one.
    QAbstractItemDelegate* ours = list->itemDelegate();
    QStyledItemDelegate stock;
    list->setItemDelegate(&stock);
    CHECK(barPixels(list->viewport()->grab().toImage(), row, 8) > 0);
    list->setItemDelegate(ours);
    const QImage plain = list->viewport()->grab().toImage();
    CHECK(barPixels(plain, row, 8) == 0);
    CHECK(washed(*list, plain, row));
}

TEST_CASE("decorate the Bates dialog reads the documents chosen in their order, the format and the position", "[decorate][A-93]")
{
    std::vector<ui::BatesDialog::Document> documents{{QStringLiteral("merge-a.pdf"), 3, true},
                                                     {QStringLiteral("merge-b.pdf"), 4, true},
                                                     {QStringLiteral("locked.pdf"), 2, false}};
    ui::BatesDialog dialog(documents, 0, core::BatesFormat{QStringLiteral("CASE-"), QString(), 6, 1}, nullptr);
    driveLayout(&dialog);
    CHECK(dialog.sampleLabel()->text().contains(QStringLiteral("CASE-000001")));
    CHECK(dialog.documentList()->item(2)->flags() == Qt::NoItemFlags);   // not editable: never chosen
    dialog.documentList()->item(1)->setCheckState(Qt::Checked);
    // b before a: b moved up.
    dialog.documentList()->setCurrentRow(1);
    dialog.upButton()->click();
    dialog.positionBox()->setCurrentIndex(dialog.positionBox()->findData(static_cast<int>(core::HeaderFooterArea::HeaderRight)));
    dialog.suffixField()->setText(QStringLiteral("-X"));
    auto chosen = dialog.choice();
    REQUIRE(chosen);
    CHECK(chosen.value().order == std::vector<std::size_t>{1, 0});
    CHECK(chosen.value().spec.areas[2] == QStringLiteral("<<bates>>"));
    CHECK(chosen.value().spec.bates == core::BatesFormat{QStringLiteral("CASE-"), QStringLiteral("-X"), 6, 1});

    // Past the digits for 7 pages from 999,995: refused before anything runs.
    dialog.digitsField()->setValue(6);
    dialog.startField()->setValue(999995);
    CHECK(dialog.choice().error().messageKey == QLatin1String("error.decorate.batesOverflow"));
    for (int row = 0; row < dialog.documentList()->count(); ++row) dialog.documentList()->item(row)->setCheckState(Qt::Unchecked);
    CHECK(dialog.choice().error().messageKey == QLatin1String("error.decorate.noDocuments"));
}

TEST_CASE("decorate add, update, remove and Bates run from their actions, each one command, and are disabled with nobody to ask", "[decorate]")
{
    uitest::ShellFixture fixture;
    fixture.backend.editable = true;
    fixture.backend.pagesPerDocument = 4;
    auto window = std::make_unique<ui::MainWindow>(fixture.services());
    window->resize(1100, 850);
    window->openFiles({fakePdf(fixture.directory, QStringLiteral("first.pdf")), fakePdf(fixture.directory, QStringLiteral("second.pdf"))});
    driveLayout(window.get());
    REQUIRE(window->documentCount() == 2);
    fixture.pumpTiles();

    // NOBODY TO ASK (convention 16): the two dialogs' actions are disabled; the removals are not.
    CHECK_FALSE(fixture.actions.isEnabled(ActionId::HeaderFooterAdd));
    CHECK_FALSE(fixture.actions.isEnabled(ActionId::HeaderFooterUpdate));
    CHECK_FALSE(fixture.actions.isEnabled(ActionId::BatesAdd));
    CHECK(fixture.actions.isEnabled(ActionId::HeaderFooterRemove));
    CHECK(fixture.actions.isEnabled(ActionId::BatesRemove));

    Answers answers;
    std::optional<core::HeaderFooterSpec> startedFrom;
    ui::HeaderFooterDialog::setAnswerForTesting([&startedFrom](ui::HeaderFooterDialog::Mode mode, const core::HeaderFooterSpec& initial) {
        if (mode == ui::HeaderFooterDialog::Mode::Update) startedFrom = initial;
        core::HeaderFooterSpec spec = initial;
        spec.areas[1] = mode == ui::HeaderFooterDialog::Mode::Add ? QStringLiteral("Added") : QStringLiteral("Updated");
        return std::optional<ui::HeaderFooterDialog::Choice>(ui::HeaderFooterDialog::Choice{spec, QString()});
    });
    ui::DocumentWindow* front = window->currentDocument();
    REQUIRE(front != nullptr);
    uitest::FakeSink* sink = fixture.backend.sinkFor(front->handle());
    REQUIRE(fixture.actions.dispatch(ActionId::HeaderFooterAdd, core::KeyContext::Global));
    REQUIRE(sink->decorationPages.size() == 1);
    CHECK(sink->decorationPages.begin()->second == std::vector<int>{0, 1, 2, 3});
    CHECK(textOf(sink->lastDecorations.front().lines.front()) == QStringLiteral("Added"));

    // UPDATE starts from what was applied, and replaces it in ONE step.
    REQUIRE(fixture.actions.dispatch(ActionId::HeaderFooterUpdate, core::KeyContext::Global));
    REQUIRE(startedFrom);
    CHECK(startedFrom->areas[1] == QStringLiteral("Added"));
    REQUIRE(sink->decorationPages.size() == 1);
    CHECK(textOf(sink->lastDecorations.front().lines.front()) == QStringLiteral("Updated"));
    REQUIRE(front->journal()->undo());
    REQUIRE(sink->decorationPages.size() == 1);   // the update undone: the first header back
    REQUIRE(front->journal()->redo());

    REQUIRE(fixture.actions.dispatch(ActionId::HeaderFooterRemove, core::KeyContext::Global));
    CHECK(sink->decorationPages.empty());
    // A second remove finds nothing: refused, and no undo step.
    const int steps = [&] {
        int n = 0;
        while (front->journal()->canUndo() && front->journal()->undo()) ++n;
        for (int i = 0; i < n; ++i) front->journal()->redo();
        return n;
    }();
    CHECK(steps == 3);
    (void)fixture.actions.dispatch(ActionId::HeaderFooterRemove, core::KeyContext::Global);
    CHECK(sink->decorationPages.empty());

    // BATES across both documents, the second first: one command in EACH journal, consecutive numbers.
    ui::BatesDialog::setAnswerForTesting([](const std::vector<ui::BatesDialog::Document>& documents, std::size_t) {
        REQUIRE(documents.size() == 2);
        ui::BatesDialog::Choice choice;
        choice.order = {1, 0};
        choice.spec.areas[5] = QStringLiteral("<<bates>>");
        choice.spec.bates = core::BatesFormat{QStringLiteral("X-"), QString(), 4, 7};
        return std::optional<ui::BatesDialog::Choice>(choice);
    });
    REQUIRE(fixture.actions.dispatch(ActionId::BatesAdd, core::KeyContext::Global));
    uitest::FakeSink* firstTab = fixture.backend.sinkFor(window->documentAt(0)->handle());
    uitest::FakeSink* secondTab = fixture.backend.sinkFor(window->documentAt(1)->handle());
    REQUIRE(secondTab->lastDecorations.size() == 4);
    CHECK(textOf(secondTab->lastDecorations.front().lines.front()) == QStringLiteral("X-0007"));
    CHECK(textOf(secondTab->lastDecorations.back().lines.front()) == QStringLiteral("X-0010"));
    REQUIRE(firstTab->lastDecorations.size() == 4);
    CHECK(textOf(firstTab->lastDecorations.front().lines.front()) == QStringLiteral("X-0011"));
    CHECK(textOf(firstTab->lastDecorations.back().lines.front()) == QStringLiteral("X-0014"));
    CHECK(window->lastBatesReport().contains(QStringLiteral("X-0007")));
    CHECK(window->lastBatesReport().contains(QStringLiteral("X-0014")));
    CHECK(window->documentAt(0)->journal()->canUndo());

    // bates.remove in the document in front takes ITS numbers only.
    REQUIRE(window->currentDocument() == window->documentAt(1));
    REQUIRE(fixture.actions.dispatch(ActionId::BatesRemove, core::KeyContext::Global));
    CHECK(secondTab->decorationPages.empty());
    CHECK(firstTab->decorationPages.size() == 1);

    window.reset();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
