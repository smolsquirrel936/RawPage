// tst_formoverlay -- Stage 9 T6, guide cases A-37 … A-46, A-31's overlay half and A-36's status bar
// (`Stage9-Forms-Testing-Guide.md` §5.6): filling a form on the page (`ui/viewer/FormOverlay`, Q2, D9-8 … D9-12), through
// the shipped `MainWindow`, offscreen, layout driven (convention 12).
//
// THE DOCUMENT IS THE FAKE BACKEND'S, its form a reading this file writes (`formDocument`): eight fields on page 1 -- a
// required text field with a tooltip, a multiline one, a password, a check box, a combo box, a multi-select list, a
// read-only text field and a rich-text one -- and one text field on page 2. WHAT THAT DOES NOT COVER (convention 19): a
// real file's widgets and its `/Tabs` (`tst_formtaborder`, A-39's model half, over the corpus); the engine drawing the
// committed value (`tst_formwrite`); the fake's sink is told the fields and composes nothing.
//
// KEYS ARE PRESSED AS A PERSON PRESSES THEM: a `ShortcutOverride` then a `KeyPress`, sent to the focused widget through
// the application, where the window's `ShortcutBinder` sees it first -- so a chord the editor would swallow is a red here.

#include <catch2/catch_test_macros.hpp>

#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/FormCommands.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"
#include "core/settings/AutoCompleteHistory.h"
#include "tests/ui/ShellFixture.h"
#include "ui/dialogs/PreferencesDialog.h"
#include "ui/panes/FieldsPane.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/MessageBar.h"
#include "ui/shell/ShortcutBinder.h"
#include "ui/shell/SidebarDock.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/FormOverlay.h"
#include "ui/viewer/PageView.h"
#include "ui/viewer/TilePresenter.h"

#include <QApplication>
#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHelpEvent>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStringListModel>
#include <QToolTip>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <cmath>
#include <memory>
#include <string>

using namespace rawpage;
namespace FieldFlag = core::FieldFlag;
using core::FieldType;
using core::KeyContext;

namespace {

core::PdfRect box(double l, double b, double r, double t)
{
    return core::PdfRect{core::PdfPoint{l, b}, core::PdfSize{r - l, t - b}};
}

// The form: fields in /Fields order, each with one widget, listed on its page in that order (no /Tabs).
core::FormModel formDocument()
{
    core::FormModel::Reading reading;
    reading.present = true;
    reading.pages.resize(3);
    reading.tabs.resize(3);
    long long object = 20;
    const auto add = [&](const QString& name, FieldType type, std::uint32_t flags, const core::PdfRect& rect, int page,
                         const std::function<void(core::FormField&)>& more = {}) {
        core::FormField field;
        field.id = core::FieldId::ofObject(object);
        field.name = name;
        field.partialName = name;
        field.type = type;
        field.flags = flags;
        core::FieldWidget widget;
        widget.object = object;
        widget.page = page;
        widget.position = static_cast<int>(reading.pages[static_cast<std::size_t>(page)].size());
        widget.rect = rect;
        widget.hasRect = true;
        widget.appearance = true;
        field.widgets = {widget};
        if (more) more(field);
        reading.pages[static_cast<std::size_t>(page)].push_back(core::WidgetRef{reading.fields.size(), 0});
        reading.fields.push_back(std::move(field));
        ++object;
    };
    add(QStringLiteral("name"), FieldType::Text, FieldFlag::Required, box(100, 700, 300, 720), 0,
        [](core::FormField& f) { f.tooltip = QStringLiteral("Your full name"); });
    add(QStringLiteral("notes"), FieldType::Text, FieldFlag::Multiline, box(100, 560, 300, 640), 0);
    add(QStringLiteral("secret"), FieldType::Text, FieldFlag::Password, box(100, 500, 300, 520), 0);
    add(QStringLiteral("agree"), FieldType::CheckBox, 0, box(100, 450, 116, 466), 0, [](core::FormField& f) {
        f.value = core::FieldValue{core::ValueForm::Name, {QStringLiteral("Off")}};
        f.widgets[0].state = QStringLiteral("Off");
        f.widgets[0].states = {QStringLiteral("Yes"), QStringLiteral("Off")};
    });
    add(QStringLiteral("country"), FieldType::ComboBox, FieldFlag::Combo, box(100, 400, 300, 420), 0, [](core::FormField& f) {
        f.options = {core::FieldOption{QStringLiteral("NL"), QStringLiteral("Netherlands")},
                     core::FieldOption{QStringLiteral("TW"), QStringLiteral("Taiwan")}};
    });
    add(QStringLiteral("colours"), FieldType::ListBox, FieldFlag::MultiSelect, box(100, 300, 300, 380), 0, [](core::FormField& f) {
        f.options = {core::FieldOption{QStringLiteral("r"), QStringLiteral("Red")}, core::FieldOption{QStringLiteral("g"), QStringLiteral("Green")},
                     core::FieldOption{QStringLiteral("b"), QStringLiteral("Blue")}};
    });
    add(QStringLiteral("locked"), FieldType::Text, FieldFlag::ReadOnly, box(350, 700, 500, 720), 0);
    add(QStringLiteral("rich"), FieldType::Text, FieldFlag::RichText, box(350, 650, 500, 670), 0);
    add(QStringLiteral("address.city"), FieldType::Text, 0, box(100, 700, 300, 720), 1);
    return core::FormModel::fromReading(std::move(reading));
}

struct Fixture : uitest::ShellFixture {
    QString writeFile(const QString& name)
    {
        const QString path = QDir(directory.path()).filePath(name);
        QFile file(path);
        REQUIRE(file.open(QIODevice::WriteOnly));
        file.write("the fake backend decides, not these bytes");
        file.close();
        return QFileInfo(path).absoluteFilePath();
    }
};

void driveLayout(QWidget* root)
{
    root->show();
    for (QWidget* widget : root->findChildren<QWidget*>())
        if (QLayout* layout = widget->layout()) layout->activate();
    if (QLayout* layout = root->layout()) layout->activate();
    QCoreApplication::processEvents();
}

std::string text(const QStringList& list)
{
    return list.join(QStringLiteral(" | ")).toStdString();
}

struct Filling {
    Fixture fixture;
    std::unique_ptr<ui::MainWindow> window;
    ui::DocumentWindow* document = nullptr;
    ui::PageView* view = nullptr;
    ui::FormOverlay* forms = nullptr;

    explicit Filling(bool withForm = true)
    {
        fixture.backend.pagesPerDocument = 3;
        fixture.backend.editable = true;
        if (withForm) fixture.backend.formModel = formDocument();
        window = std::make_unique<ui::MainWindow>(fixture.services());
        window->resize(1100, 1000);
        window->openFiles({fixture.writeFile(QStringLiteral("form.pdf"))});
        driveLayout(window.get());
        document = window->currentDocument();
        REQUIRE(document != nullptr);
        view = window->currentView();
        REQUIRE(view != nullptr);
        REQUIRE(view->width() > 300);   // the geometry first (convention 12)
        forms = document->formOverlay();
        REQUIRE(forms != nullptr);
        window->raiseToForeground();
        view->setFocus();
        QCoreApplication::processEvents();
    }

    core::CommandJournal& journal() const { return *document->journal(); }
    const core::FormModel& model() const { return journal().document().forms(); }
    const core::FormField& field(const QString& name) const
    {
        for (const core::FormField& f : model().fields())
            if (f.name == name) return f;
        FAIL("no field " << name.toStdString());
        return model().fields().front();
    }
    core::WidgetRef ref(const QString& name) const
    {
        for (std::size_t i = 0; i < model().fields().size(); ++i)
            if (model().fields()[i].name == name) return core::WidgetRef{i, 0};
        FAIL("no field " << name.toStdString());
        return {};
    }
    QString focusedName() const
    {
        const core::FormField* f = forms->focusedField();
        return f != nullptr ? f->name : QString();
    }
    QRectF rectOf(const QString& name) const
    {
        const std::optional<QRectF> r = forms->widgetRect(view->annotationViewport(), ref(name));
        REQUIRE(r);
        return *r;
    }
    KeyContext context() const { return ui::ShortcutBinder::contextFor(QApplication::focusWidget()); }

    void mouse(QEvent::Type type, QPoint pos) const
    {
        QMouseEvent event(type, QPointF(pos), QPointF(view->viewport()->mapToGlobal(pos)), Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view->viewport(), &event);
        QCoreApplication::processEvents();
    }
    void click(QPoint at) const
    {
        mouse(QEvent::MouseButtonPress, at);
        mouse(QEvent::MouseButtonRelease, at);
    }
    void clickField(const QString& name) const { click(rectOf(name).center().toPoint()); }
    bool key(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier, const QString& typed = QString()) const
    {
        QWidget* focus = QApplication::focusWidget();
        if (focus == nullptr) focus = view;
        QKeyEvent override(QEvent::ShortcutOverride, key, modifiers, typed);
        override.ignore();
        QCoreApplication::sendEvent(focus, &override);
        QKeyEvent event(QEvent::KeyPress, key, modifiers, typed);
        event.ignore();
        QCoreApplication::sendEvent(focus, &event);
        QKeyEvent release(QEvent::KeyRelease, key, modifiers, typed);
        QCoreApplication::sendEvent(focus, &release);
        QCoreApplication::processEvents();
        return event.isAccepted();
    }
    void type(const QString& textToType) const
    {
        for (const QChar c : textToType) key(static_cast<Qt::Key>(c.toUpper().unicode()), Qt::NoModifier, QString(c));
    }
    QLineEdit* line() const
    {
        ui::FormFieldEditor* editor = view->formEditor();
        return editor != nullptr ? qobject_cast<QLineEdit*>(editor->editor()) : nullptr;
    }
    // A frame: the viewport painted, as the screen would be.
    QImage frame() const { return view->viewport()->grab().toImage(); }
    bool drawnAs(const QString& name, const QString& value) const
    {
        for (const ui::FormOverlay::Drawn& d : forms->lastDrawn())
            if (d.id == field(name).id && d.text == value) return true;
        return false;
    }
};

} // namespace

// ==========================================================================================
// A-37 -- Forms -- Fill exactly while a field has the keyboard
// ==========================================================================================

TEST_CASE("Forms -- Fill is the context exactly while a field has the keyboard", "[formoverlay][9][9-A-37]")
{
    Filling f;
    CHECK(f.context() == KeyContext::Viewer);
    // A text field clicked: its editor has the keyboard, and the page's context is Fill.
    f.clickField(QStringLiteral("name"));
    REQUIRE(f.focusedName() == QStringLiteral("name"));
    REQUIRE(f.line() != nullptr);
    CHECK(QApplication::focusWidget() == f.line());
    CHECK(f.context() == KeyContext::FormsFill);
    // A check box clicked: no editor, the page keeps the keyboard, still Fill.
    f.clickField(QStringLiteral("agree"));
    CHECK(f.focusedName() == QStringLiteral("agree"));
    CHECK(f.view->formEditor() == nullptr);
    CHECK(f.context() == KeyContext::FormsFill);
    // A press on the page away from every field: the field let go, the Viewer again.
    f.click(QPoint(5, 5));
    CHECK_FALSE(f.forms->hasFocus());
    CHECK(f.context() == KeyContext::Viewer);
    // A read-only field takes no keyboard (the control: a click that could have focused it).
    f.clickField(QStringLiteral("locked"));
    CHECK_FALSE(f.forms->hasFocus());
    CHECK(f.context() == KeyContext::Viewer);
    // Another tool armed lets the field go.
    f.clickField(QStringLiteral("name"));
    REQUIRE(f.forms->hasFocus());
    f.view->tools().arm(ui::ToolKind::Snapshot);
    CHECK_FALSE(f.forms->hasFocus());
    CHECK(f.context() != KeyContext::FormsFill);
}

// ==========================================================================================
// A-38 -- every Forms -- Fill chord
// ==========================================================================================

TEST_CASE("Enter commits, Esc reverts then leaves, and each is one command", "[formoverlay][9][9-A-38]")
{
    Filling f;
    f.clickField(QStringLiteral("name"));
    REQUIRE(f.line() != nullptr);
    f.type(QStringLiteral("Ada"));
    CHECK(f.line()->text() == QStringLiteral("Ada"));
    CHECK(f.field(QStringLiteral("name")).value.isAbsent());   // typing is not committing
    // Enter: ONE command, the field's value, the editor keeps the keyboard.
    f.key(Qt::Key_Return);
    CHECK(f.field(QStringLiteral("name")).value.first() == QStringLiteral("Ada"));
    CHECK(f.journal().canUndo());
    CHECK(f.focusedName() == QStringLiteral("name"));
    // Esc after typing: the editor back to the committed value, the field kept.
    f.type(QStringLiteral("X"));
    REQUIRE(f.line()->text() != QStringLiteral("Ada"));
    f.key(Qt::Key_Escape);
    CHECK(f.line()->text() == QStringLiteral("Ada"));
    CHECK(f.focusedName() == QStringLiteral("name"));
    // Esc with nothing typed: the field let go.
    f.key(Qt::Key_Escape);
    CHECK_FALSE(f.forms->hasFocus());
    // Ctrl+Z through the shell: the value gone, one step.
    REQUIRE(f.journal().undo());
    CHECK(f.field(QStringLiteral("name")).value.isAbsent());
    CHECK_FALSE(f.journal().canUndo());
}

TEST_CASE("Tab and Shift+Tab move through the form, committing as they go", "[formoverlay][9][9-A-38][9-A-39]")
{
    Filling f;
    f.clickField(QStringLiteral("name"));
    f.type(QStringLiteral("Bo"));
    f.key(Qt::Key_Tab);
    // Tab COMMITTED the text and moved on, by /Annots order, skipping the read-only field.
    CHECK(f.field(QStringLiteral("name")).value.first() == QStringLiteral("Bo"));
    CHECK(f.focusedName() == QStringLiteral("notes"));
    QStringList visited{f.focusedName()};
    for (int i = 0; i < 6; ++i) {
        f.key(Qt::Key_Tab);
        visited << f.focusedName();
    }
    // Onto page 2 (forms/tabAcrossPages on), and round to page 1's first.
    CHECK(text(visited) == "notes | secret | agree | country | colours | rich | address.city");
    f.key(Qt::Key_Tab);
    CHECK(f.focusedName() == QStringLiteral("name"));
    f.key(Qt::Key_Backtab, Qt::ShiftModifier);
    CHECK(f.focusedName() == QStringLiteral("address.city"));
    f.key(Qt::Key_Backtab, Qt::ShiftModifier);
    CHECK(f.focusedName() == QStringLiteral("rich"));
    // forms/tabAcrossPages off: Tab from page 1's last stop stays there.
    f.fixture.settings.set(core::keys::forms::tabAcrossPages, false);
    QCoreApplication::processEvents();
    f.key(Qt::Key_Tab);
    CHECK(f.focusedName() == QStringLiteral("rich"));
}

TEST_CASE("Space, the arrows, Ctrl+Enter and F2 do the Fill table's commands", "[formoverlay][9][9-A-38]")
{
    Filling f;
    // SPACE on a check box: toggled, one command each time.
    f.forms->clearFocus();
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("agree"))));
    f.key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK(f.field(QStringLiteral("agree")).value.first() == QStringLiteral("Yes"));
    f.key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK(f.field(QStringLiteral("agree")).value.first() == QStringLiteral("Off"));
    // A CLICK on it presses it too.
    f.clickField(QStringLiteral("agree"));
    CHECK(f.field(QStringLiteral("agree")).value.first() == QStringLiteral("Yes"));

    // SPACE in a text field is a space -- the editor keeps it (the control for the dispatch above).
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("name"))));
    f.type(QStringLiteral("A"));
    f.key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    f.type(QStringLiteral("B"));
    CHECK(f.line()->text() == QStringLiteral("A B"));

    // F2: editing begun -- nothing selected, the caret at the end.
    f.line()->selectAll();
    f.key(Qt::Key_F2);
    CHECK_FALSE(f.line()->hasSelectedText());
    CHECK(f.line()->cursorPosition() == f.line()->text().size());

    // CTRL+ENTER in a multiline field: a new line, not a commit.
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("notes"))));
    auto* lines = qobject_cast<QPlainTextEdit*>(f.view->formEditor()->editor());
    REQUIRE(lines != nullptr);
    f.type(QStringLiteral("a"));
    f.key(Qt::Key_Return, Qt::ControlModifier);
    f.type(QStringLiteral("b"));
    CHECK(lines->toPlainText() == QStringLiteral("a\nb"));
    f.key(Qt::Key_Return);   // ENTER commits the multiline field
    CHECK(f.field(QStringLiteral("notes")).value.first() == QStringLiteral("a\nb"));

    // UP and DOWN in a list: the widget's own -- the current row moves; SPACE chooses it.
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("colours"))));
    auto* list = qobject_cast<QListWidget*>(f.view->formEditor()->editor());
    REQUIRE(list != nullptr);
    list->setCurrentRow(0, QItemSelectionModel::NoUpdate);
    f.key(Qt::Key_Down);
    CHECK(list->currentRow() == 1);
    f.key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    f.key(Qt::Key_Return);
    CHECK(f.field(QStringLiteral("colours")).value.items.contains(QStringLiteral("g")));

    // A COMBO: Space opens its list; a choice committed is the option's EXPORT value.
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("country"))));
    auto* combo = qobject_cast<QComboBox*>(f.view->formEditor()->editor());
    REQUIRE(combo != nullptr);
    combo->setCurrentIndex(1);
    f.key(Qt::Key_Return);
    CHECK(f.field(QStringLiteral("country")).value.first() == QStringLiteral("TW"));
}

TEST_CASE("Ctrl+Alt+G toggles highlighting from the page and the field; Ctrl+Shift+K shows the tooltip", "[formoverlay][9][9-A-38]")
{
    Filling f;
    REQUIRE(f.fixture.settings.get(core::keys::forms::highlightFields));
    // FROM THE PAGE (a Viewer row, Q7 (a)).
    REQUIRE(f.context() == KeyContext::Viewer);
    f.key(Qt::Key_G, Qt::ControlModifier | Qt::AltModifier);
    CHECK_FALSE(f.fixture.settings.get(core::keys::forms::highlightFields));
    CHECK_FALSE(f.forms->display().highlight);
    // FROM A FIELD (the Fill row).
    f.clickField(QStringLiteral("name"));
    REQUIRE(f.context() == KeyContext::FormsFill);
    f.key(Qt::Key_G, Qt::ControlModifier | Qt::AltModifier);
    CHECK(f.fixture.settings.get(core::keys::forms::highlightFields));
    // CTRL+SHIFT+K: the field's /TU, beside it.
    f.key(Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
    CHECK(QToolTip::text() == QStringLiteral("Your full name"));
    CHECK(f.view->formShowTooltip() == QStringLiteral("Your full name"));
    // A field with no /TU says its name.
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("notes"))));
    CHECK(f.view->formShowTooltip() == QStringLiteral("notes"));
    // THE FILL CONTEXT RESOLVES THROUGH THE VIEWER (D9-39): a Viewer chord still acts with a field focused.
    REQUIRE(f.context() == KeyContext::FormsFill);
    const double before = f.view->controller().zoom().factor;
    f.key(Qt::Key_Equal, Qt::ControlModifier, QStringLiteral("="));
    CHECK(f.view->controller().zoom().factor > before);
}

// ==========================================================================================
// A-40 -- the editor sits on its widget
// ==========================================================================================

TEST_CASE("the editor sits on its widget at every zoom and rotation", "[formoverlay][9][9-A-40]")
{
    Filling f;
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("name"))));
    for (const int rotations : {0, 1, 2, 3}) {
        for (const double zoom : {0.5, 1.0, 2.33, 4.0}) {
            f.view->setZoom(core::render::Zoom{zoom});
            REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("name"))));
            QCoreApplication::processEvents();
            ui::FormFieldEditor* editor = f.view->formEditor();
            REQUIRE(editor != nullptr);
            const QRectF want = f.rectOf(QStringLiteral("name"));
            const QRect got = editor->geometry();
            INFO("zoom " << zoom << ", view rotated " << rotations * 90 << ": want " << want.x() << "," << want.y() << " "
                         << want.width() << "x" << want.height() << ", got " << got.x() << "," << got.y() << " "
                         << got.width() << "x" << got.height());
            const double dpr = f.view->devicePixelRatioF();
            CHECK(std::fabs(got.left() - want.left()) * dpr <= 1.0);
            CHECK(std::fabs(got.top() - want.top()) * dpr <= 1.0);
            CHECK(std::fabs(got.width() - want.width()) * dpr <= 1.0);
            // A line is never shorter than its text (the deviation recorded at T6): at least the widget's height.
            CHECK((got.height() - want.height()) * dpr >= -1.0);
        }
        f.view->rotateViewClockwise();
        QCoreApplication::processEvents();
    }
}

// ==========================================================================================
// A-41 -- the display keys
// ==========================================================================================

TEST_CASE("highlight, required border, focus rectangle and tooltips follow their keys in both themes", "[formoverlay][9][9-A-41]")
{
    Filling f;
    (void)f.frame();
    // Highlighted: every widget page 1 shows but the hidden -- eight; the one required field bordered.
    CHECK(f.forms->lastHighlighted() == 8);
    CHECK(f.forms->lastRequiredBordered() == 1);
    f.fixture.settings.set(core::keys::forms::highlightFields, false);
    QCoreApplication::processEvents();
    (void)f.frame();
    CHECK(f.forms->lastHighlighted() == 0);
    CHECK(f.forms->lastRequiredBordered() == 0);
    f.fixture.settings.set(core::keys::forms::highlightFields, true);

    // THE COLOURS ARE THE KEYS': a colour set is the overlay's at once; one it cannot read keeps the default.
    f.fixture.settings.set(core::keys::forms::highlightColour, QStringLiteral("#00FF00"));
    f.fixture.settings.set(core::keys::forms::requiredFieldColour, QStringLiteral("#0000FF"));
    QCoreApplication::processEvents();
    CHECK(f.forms->display().highlightColour == QColor(0, 255, 0));
    CHECK(f.forms->display().requiredColour == QColor(0, 0, 255));
    f.fixture.settings.set(core::keys::forms::highlightColour, QStringLiteral("not a colour"));
    QCoreApplication::processEvents();
    CHECK(f.forms->display().highlightColour == QColor(0xCC, 0xD7, 0xFF));

    // THE FOCUS RECTANGLE follows its key.
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("agree"))));
    (void)f.frame();
    CHECK(f.forms->lastFocusRectDrawn());
    f.fixture.settings.set(core::keys::forms::showFocusRect, false);
    QCoreApplication::processEvents();
    (void)f.frame();
    CHECK_FALSE(f.forms->lastFocusRectDrawn());

    // TOOLTIPS: a hover's help event over a field shows its /TU while the key is on, and nothing when off.
    const QPoint over = f.rectOf(QStringLiteral("name")).center().toPoint();
    QToolTip::hideText();
    {
        QHelpEvent help(QEvent::ToolTip, over, f.view->viewport()->mapToGlobal(over));
        QCoreApplication::sendEvent(f.view->viewport(), &help);
    }
    CHECK(QToolTip::text() == QStringLiteral("Your full name"));
    QToolTip::hideText();
    QCoreApplication::processEvents();
    f.fixture.settings.set(core::keys::forms::showFieldTooltips, false);
    QCoreApplication::processEvents();
    CHECK_FALSE(f.forms->display().tooltips);

    // BOTH THEMES (convention 20): the highlight is the PAGE's colour, so the same pixel in the light and the dark theme.
    f.fixture.settings.set(core::keys::forms::highlightColour, QStringLiteral("#CCD7FF"));
    f.forms->clearFocus();
    f.fixture.pumpTiles();
    const QPoint inside = f.rectOf(QStringLiteral("notes")).center().toPoint();
    f.fixture.settings.set(core::keys::general::theme, core::Theme::Light);
    QCoreApplication::processEvents();
    const QImage light = f.frame();
    f.fixture.settings.set(core::keys::general::theme, core::Theme::Dark);
    QCoreApplication::processEvents();
    const QImage dark = f.frame();
    const double dpr = f.view->devicePixelRatioF();
    const QPoint pixel(static_cast<int>(inside.x() * dpr), static_cast<int>(inside.y() * dpr));
    CHECK(light.pixelColor(pixel) == dark.pixelColor(pixel));
    // The control: off, that pixel differs -- the highlight was drawn there.
    f.fixture.settings.set(core::keys::forms::highlightFields, false);
    QCoreApplication::processEvents();
    CHECK(f.frame().pixelColor(pixel) != dark.pixelColor(pixel));
}

// ==========================================================================================
// A-42 -- the message bar
// ==========================================================================================

TEST_CASE("a form has its message bar, with Highlight Fields; a document without fields has none", "[formoverlay][9][9-A-42]")
{
    {
        Filling f;
        ui::MessageBar* bar = f.window->messageBar();
        REQUIRE(bar != nullptr);
        REQUIRE(bar->isShowing(ui::MessageBar::Kind::HasForm));
        CHECK_FALSE(bar->textFor(ui::MessageBar::Kind::HasForm).contains(QStringLiteral("forms.")));   // the key resolved
        QPushButton* action = nullptr;
        for (QPushButton* button : bar->findChildren<QPushButton*>(QStringLiteral("messageAction")))
            if (button->isVisible()) action = button;
        REQUIRE(action != nullptr);
        REQUIRE(f.fixture.settings.get(core::keys::forms::highlightFields));
        action->click();
        QCoreApplication::processEvents();
        CHECK_FALSE(f.fixture.settings.get(core::keys::forms::highlightFields));
        CHECK_FALSE(f.forms->display().highlight);

        // forms/showFormBar off: a fillable form says nothing on the next open.
        f.fixture.settings.set(core::keys::forms::showFormBar, false);
        f.window->openFiles({f.fixture.writeFile(QStringLiteral("again.pdf"))});
        driveLayout(f.window.get());
        CHECK_FALSE(f.window->messageBar()->isShowing(ui::MessageBar::Kind::HasForm));
    }
    // THE CONTROL: no fields, no bar.
    Filling none(false);
    CHECK_FALSE(none.window->messageBar()->isShowing(ui::MessageBar::Kind::HasForm));
    CHECK_FALSE(none.forms->isFillable());
}

// ==========================================================================================
// A-43 -- auto-complete, through the overlay
// ==========================================================================================

TEST_CASE("auto-complete records what was committed and offers it in the next text field", "[formoverlay][9][9-A-43]")
{
    Filling f;
    // OFF (the default): a commit records nothing.
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("name"))));
    f.type(QStringLiteral("Ada"));
    f.key(Qt::Key_Return);
    CHECK(f.fixture.settings.get(core::keys::forms::autoCompleteHistory).isEmpty());
    CHECK(f.view->formEditor()->completions().isEmpty());

    // ON: committed text is recorded, and the next text field's editor offers it.
    f.fixture.settings.set(core::keys::forms::autoComplete, true);
    f.line()->setText(QStringLiteral("Grace Hopper"));
    f.key(Qt::Key_Return);
    CHECK(text(f.fixture.settings.get(core::keys::forms::autoCompleteHistory)) == "Grace Hopper");
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("address.city"))));
    REQUIRE(f.line() != nullptr);
    CHECK(text(f.view->formEditor()->completions()) == "Grace Hopper");

    // A PASSWORD: never recorded, and offered nothing (S1 if recorded).
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("secret"))));
    CHECK(f.view->formEditor()->completions().isEmpty());
    f.type(QStringLiteral("pw"));
    f.key(Qt::Key_Return);
    CHECK_FALSE(f.fixture.settings.get(core::keys::forms::autoCompleteHistory).contains(QStringLiteral("pw")));

    // PREFERENCES' CLEAR empties it.
    ui::PreferencesDialog dialog(f.fixture.services());
    REQUIRE(dialog.clearHistoryButton() != nullptr);
    REQUIRE(dialog.clearHistoryButton()->isEnabled());
    dialog.clearHistoryButton()->click();
    CHECK(f.fixture.settings.get(core::keys::forms::autoCompleteHistory).isEmpty());
    CHECK_FALSE(dialog.clearHistoryButton()->isEnabled());
}

// ==========================================================================================
// A-44 -- no flash of the old value (D9-8)
// ==========================================================================================

TEST_CASE("from the commit to the new revision's tiles every frame shows the committed value", "[formoverlay][9][9-A-44]")
{
    Filling f;
    f.fixture.pumpTiles();
    (void)f.frame();
    REQUIRE(f.view->tiles().pageShows(0, f.journal().revision()));
    CHECK(f.forms->lastDrawn().empty());   // nothing waits: the control for what follows

    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("name"))));
    f.type(QStringLiteral("Lin"));
    f.key(Qt::Key_Tab);   // committed, and the editor gone from the field
    REQUIRE(f.field(QStringLiteral("name")).value.first() == QStringLiteral("Lin"));
    REQUIRE(f.focusedName() != QStringLiteral("name"));
    // THE TILES ARE HELD BACK (the fixture pumps them only when asked): the page still shows the old value, and every
    // frame until it is told otherwise draws the committed one over it.
    REQUIRE_FALSE(f.view->tiles().pageShows(0, f.journal().revision()));
    for (int i = 0; i < 5; ++i) {
        (void)f.frame();
        CHECK(f.drawnAs(QStringLiteral("name"), QStringLiteral("Lin")));
    }
    // The new revision's tiles arrive: the overlay draws nothing more.
    f.fixture.pumpTiles();
    REQUIRE(f.view->tiles().pageShows(0, f.journal().revision()));
    (void)f.frame();
    CHECK_FALSE(f.drawnAs(QStringLiteral("name"), QStringLiteral("Lin")));
    // An UNDO is a change too: drawn until its tiles arrive.
    REQUIRE(f.journal().undo());
    QCoreApplication::processEvents();
    (void)f.frame();
    CHECK(f.drawnAs(QStringLiteral("name"), QString()));
}

// ==========================================================================================
// A-45 -- the Fields pane
// ==========================================================================================

TEST_CASE("the Fields pane lists the model and a row focuses its field on its page", "[formoverlay][9][9-A-45]")
{
    Filling f;
    // Ctrl+Shift+I shows it.
    f.key(Qt::Key_I, Qt::ControlModifier | Qt::ShiftModifier);
    REQUIRE(f.window->sidebar()->currentPane() == core::ActionId::PaneFields);
    ui::FieldsPane* pane = f.window->fieldsPane();
    REQUIRE(pane != nullptr);
    // Its tree is the model: every field a row, `address.city` under `address`.
    CHECK(pane->fieldCount() == static_cast<int>(f.model().fields().size()));
    CHECK(text(pane->rowTexts()) == "name | notes | secret | agree | country | colours | locked | rich | address |   city");
    // Activating `city`: the field has the keyboard and its page -- page 2 -- is the current page.
    QTreeWidgetItem* city = nullptr;
    for (QTreeWidgetItemIterator it(pane->tree()); *it != nullptr; ++it)
        if ((*it)->text(0) == QStringLiteral("city")) city = *it;
    REQUIRE(city != nullptr);
    emit pane->tree()->itemDoubleClicked(city, 0);
    QCoreApplication::processEvents();
    CHECK(f.focusedName() == QStringLiteral("address.city"));
    CHECK(f.view->controller().currentPage() == 1);
    // A field focused on the page becomes the pane's current row.
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("agree"))));
    QCoreApplication::processEvents();
    REQUIRE(pane->tree()->currentItem() != nullptr);
    CHECK(pane->tree()->currentItem()->text(0) == QStringLiteral("agree"));
    // The control: a read-only row is shown, says so, and focuses nothing.
    for (QTreeWidgetItemIterator it(pane->tree()); *it != nullptr; ++it)
        if ((*it)->text(0) == QStringLiteral("locked")) emit pane->tree()->itemDoubleClicked(*it, 0);
    QCoreApplication::processEvents();
    CHECK(f.focusedName() == QStringLiteral("agree"));
    CHECK(f.window->statusBar()->message()->text().contains(QStringLiteral("locked")));
}

// ==========================================================================================
// A-46 -- headless (flow K)
// ==========================================================================================

TEST_CASE("a value set with no widget equals the overlay's", "[formoverlay][9][9-A-46]")
{
    Filling f;
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("country"))));
    auto* combo = qobject_cast<QComboBox*>(f.view->formEditor()->editor());
    REQUIRE(combo != nullptr);
    combo->setCurrentIndex(0);
    f.key(Qt::Key_Return);
    const core::FormField byOverlay = f.field(QStringLiteral("country"));
    REQUIRE(byOverlay.value.first() == QStringLiteral("NL"));
    REQUIRE(f.journal().undo());
    REQUIRE(f.field(QStringLiteral("country")).value.isAbsent());
    // THE SAME VALUE, BUILT AND RUN WITH NO WIDGET -- what a batch does (flow K).
    core::FieldValueChange change;
    change.id = byOverlay.id;
    change.value = core::typedValue(f.field(QStringLiteral("country")), QStringLiteral("Netherlands"));
    REQUIRE(f.journal().run(std::make_unique<core::SetFieldValuesCommand>(std::vector<core::FieldValueChange>{change})));
    CHECK(f.field(QStringLiteral("country")) == byOverlay);
}

// ==========================================================================================
// A-31's overlay half, A-36's status bar
// ==========================================================================================

TEST_CASE("a password typed is the overlay's alone: bullets, no command, gone with the window", "[formoverlay][9][9-A-31]")
{
    Filling f;
    const uitest::FakeSink* sink = f.fixture.backend.sinkFor(f.document->handle());
    REQUIRE(sink != nullptr);
    const int fieldCommands = sink->fieldCommands;
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("secret"))));
    REQUIRE(f.line() != nullptr);
    CHECK(f.line()->echoMode() == QLineEdit::Password);
    f.type(QStringLiteral("hunter"));
    f.key(Qt::Key_Tab);
    // No command, no value, the sink told nothing; the session holds it, and the screen shows bullets.
    CHECK_FALSE(f.journal().canUndo());
    CHECK(f.field(QStringLiteral("secret")).value.isAbsent());
    CHECK(sink->fieldCommands == fieldCommands);
    CHECK(f.forms->passwordText(f.field(QStringLiteral("secret")).id) == QStringLiteral("hunter"));
    (void)f.frame();
    CHECK(f.drawnAs(QStringLiteral("secret"), QString(6, QChar(0x2022))));
    // Back into the field: the editor opens on what was typed.
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("secret"))));
    CHECK(f.line()->text() == QStringLiteral("hunter"));
    // The document closed and opened again: gone.
    f.window->closeAllDocuments();
    QCoreApplication::processEvents();
    f.window->openFiles({f.fixture.writeFile(QStringLiteral("reopened.pdf"))});
    driveLayout(f.window.get());
    REQUIRE(f.window->currentDocument() != nullptr);
    CHECK(f.window->currentDocument()->formOverlay()->passwordCount() == 0);
}

TEST_CASE("a rich-text field filled plainly says so on the status bar", "[formoverlay][9][9-A-36]")
{
    Filling f;
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("rich"))));
    f.type(QStringLiteral("plain"));
    f.key(Qt::Key_Return);
    REQUIRE(f.field(QStringLiteral("rich")).value.first() == QStringLiteral("plain"));
    const QString said = f.window->statusBar()->message()->text();
    CHECK(said.contains(QStringLiteral("rich")));
    CHECK_FALSE(said.contains(QStringLiteral("forms.status")));   // the key resolved
    // The control: a plain field's commit says nothing of formatting.
    f.window->statusBar()->setMessage(QString());
    REQUIRE(f.view->focusFormField(f.ref(QStringLiteral("name"))));
    f.type(QStringLiteral("x"));
    f.key(Qt::Key_Return);
    CHECK_FALSE(f.window->statusBar()->message()->text().contains(QStringLiteral("rich")));
}
