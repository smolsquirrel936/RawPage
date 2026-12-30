// tst_formcalc -- Stage 9 T8, a form's format, keystroke, validate and calculate scripts in the shipped `MainWindow`
// (`Stage9-Forms-Testing-Guide.md` §5.8: A-60, A-61, A-62's product half, and the bar's calculation report with
// `forms/warnCalcOrder`), offscreen, layout driven (convention 12).
//
// THE DOCUMENT IS THE FAKE BACKEND'S, its form a reading this file writes -- a small invoice (`qty`, `price`, their
// product `line` and a script's `total`) and three fields for the keystroke rows -- with the one script thread the
// composition root carries. WHAT THAT DOES NOT COVER (convention 19): the corpus's invoices read from their files and
// computed through the engine's document (`tests/composition/tst_formcalcproduct`, A-56 and A-58) and every input set
// of every label (`tests/unit/tst_calc`); the fake's sink composes nothing, so a value is read from the model.

#include <catch2/catch_test_macros.hpp>

#include "core/cmd/CommandJournal.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"
#include "tests/ui/ShellFixture.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/MessageBar.h"
#include "ui/viewer/FormOverlay.h"
#include "ui/viewer/PageView.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLayout>
#include <QLineEdit>
#include <QMessageBox>

#include <memory>

using namespace rawpage;
using core::FieldType;

namespace {

core::PdfRect box(double l, double b, double r, double t)
{
    return core::PdfRect{core::PdfPoint{l, b}, core::PdfSize{r - l, t - b}};
}

using Scripts = std::map<QString, QString>;

const QString kMoney = QStringLiteral("AFNumber_Format(2, 0, 0, 0, \"$\", true);");

// The small invoice -- or, `faulty`, one whose calculations are wrong in every way D9-18 names: a cycle (`a` and `b`
// read each other), a name the form lacks (`c` reads `nowhere`), a field /CO does not list (`d`), and a field run
// before one it reads (`e` before `line`).
core::FormModel calcForm(bool faulty)
{
    core::FormModel::Reading reading;
    reading.present = true;
    reading.pages.resize(1);
    reading.tabs.resize(1);
    long long object = 20;
    double y = 740;
    std::map<QString, core::FieldId> ids;
    const auto add = [&](const QString& name, const QString& value, std::uint32_t flags, const Scripts& scripts) {
        core::FormField field;
        field.id = core::FieldId::ofObject(object);
        field.name = name;
        field.partialName = name;
        field.type = FieldType::Text;
        field.flags = flags;
        field.value = core::FieldValue{core::ValueForm::Text, QStringList{value}};
        for (const auto& [trigger, script] : scripts) {
            core::FieldAction& action = field.actions[trigger];
            action.type = QStringLiteral("JavaScript");
            action.script = script;
        }
        core::FieldWidget widget;
        widget.object = object;
        widget.page = 0;
        widget.position = static_cast<int>(reading.pages[0].size());
        widget.rect = box(100, y - 20, 300, y);
        widget.hasRect = true;
        widget.appearance = true;
        field.widgets = {widget};
        ids[name] = field.id;
        reading.pages[0].push_back(core::WidgetRef{reading.fields.size(), 0});
        reading.fields.push_back(std::move(field));
        ++object;
        y -= 30;
    };
    add(QStringLiteral("qty"), QStringLiteral("2"), 0,
        {{QStringLiteral("K"), QStringLiteral("AFNumber_Keystroke(0, 0, 0, 0, \"\", true);")},
         {QStringLiteral("F"), QStringLiteral("AFNumber_Format(0, 0, 0, 0, \"\", true);")},
         {QStringLiteral("V"), QStringLiteral("AFRange_Validate(true, 0, true, 10000);")}});
    add(QStringLiteral("price"), QStringLiteral("10"), 0,
        {{QStringLiteral("K"), QStringLiteral("AFNumber_Keystroke(2, 0, 0, 0, \"$\", true);")}, {QStringLiteral("F"), kMoney}});
    add(QStringLiteral("line"), QStringLiteral("20"), core::FieldFlag::ReadOnly,
        {{QStringLiteral("C"), QStringLiteral("AFSimple_Calculate(\"PRD\", new Array (\"qty\", \"price\"));")}, {QStringLiteral("F"), kMoney}});
    add(QStringLiteral("total"), QStringLiteral("40"), core::FieldFlag::ReadOnly,
        {{QStringLiteral("C"), QStringLiteral("event.value = this.getField(\"line\").value * 2 + Number(this.getField(\"extra\").value);")},
         {QStringLiteral("F"), kMoney}});
    add(QStringLiteral("extra"), QStringLiteral("0"), 0, {});   // no script of its own: read by `total`
    // §3.3 rows 16 and 17, and a keystroke script that is a program, not a declaration.
    add(QStringLiteral("num"), QString(), 0, {{QStringLiteral("K"), QStringLiteral("AFNumber_Keystroke(2, 0, 0, 0, \"\", true);")}});
    add(QStringLiteral("mask"), QString(), 0, {{QStringLiteral("K"), QStringLiteral("AFSpecial_KeystrokeEx(\"999-AAA\");")}});
    add(QStringLiteral("prog"), QString(), 0, {{QStringLiteral("K"), QStringLiteral("event.rc = event.change != \"x\";")}});
    reading.calculationOrder = {ids[QStringLiteral("line")], ids[QStringLiteral("total")]};
    if (faulty) {
        add(QStringLiteral("a"), QString(), core::FieldFlag::ReadOnly, {{QStringLiteral("C"), QStringLiteral("event.value = getField(\"b\").value;")}});
        add(QStringLiteral("b"), QString(), core::FieldFlag::ReadOnly, {{QStringLiteral("C"), QStringLiteral("event.value = getField(\"a\").value;")}});
        add(QStringLiteral("c"), QString(), core::FieldFlag::ReadOnly, {{QStringLiteral("C"), QStringLiteral("event.value = getField(\"nowhere\").value;")}});
        add(QStringLiteral("d"), QString(), core::FieldFlag::ReadOnly, {{QStringLiteral("C"), QStringLiteral("event.value = 1;")}});
        add(QStringLiteral("e"), QString(), core::FieldFlag::ReadOnly, {{QStringLiteral("C"), QStringLiteral("event.value = getField(\"line\").value;")}});
        reading.calculationOrder = {ids[QStringLiteral("e")], ids[QStringLiteral("line")], ids[QStringLiteral("total")],
                                    ids[QStringLiteral("a")], ids[QStringLiteral("b")], ids[QStringLiteral("c")]};
    }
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

template <typename Done>
bool waitFor(Done done, int limitMs = 10000)
{
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < limitMs) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}

void key(int code, const QString& text = QString())
{
    QWidget* focus = QApplication::focusWidget();
    REQUIRE(focus != nullptr);
    QKeyEvent override(QEvent::ShortcutOverride, code, Qt::NoModifier, text);
    override.ignore();
    QCoreApplication::sendEvent(focus, &override);
    QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier, text);
    QCoreApplication::sendEvent(focus, &press);
    QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier, text);
    QCoreApplication::sendEvent(focus, &release);
}

struct Calc {
    Fixture fixture;
    std::unique_ptr<ui::MainWindow> window;
    ui::DocumentWindow* document = nullptr;
    ui::PageView* view = nullptr;
    ui::FormOverlay* forms = nullptr;

    explicit Calc(bool faulty = false, bool warnOrder = true, bool scriptsOn = true)
    {
        fixture.settings.set(core::keys::forms::warnCalcOrder, warnOrder);
        fixture.settings.set(core::keys::javascript::enableFormScripts, scriptsOn);
        fixture.backend.pagesPerDocument = 1;
        fixture.backend.editable = true;
        fixture.backend.formModel = calcForm(faulty);
        window = std::make_unique<ui::MainWindow>(fixture.services());
        window->resize(1100, 1000);
        window->openFiles({fixture.writeFile(QStringLiteral("calc.pdf"))});
        driveLayout(window.get());
        document = window->currentDocument();
        REQUIRE(document != nullptr);
        view = window->currentView();
        REQUIRE(view != nullptr);
        REQUIRE(view->width() > 300);   // the geometry first (convention 12)
        forms = document->formOverlay();
        REQUIRE(forms != nullptr);
        REQUIRE(document->hasScripts());
        view->setFocus();
    }

    const core::FormModel& model() const { return document->journal()->document().forms(); }
    std::size_t index(const QString& name) const
    {
        for (std::size_t i = 0; i < model().fields().size(); ++i)
            if (model().fields()[i].name == name) return i;
        FAIL("no field " << name.toStdString());
        return 0;
    }
    const core::FormField& field(const QString& name) const { return model().fields()[index(name)]; }
    QString value(const QString& name) const { return field(name).value.first(); }
    QString shown(const QString& name) const { return field(name).display.value_or(value(name)); }
    QLineEdit* focus(const QString& name) const
    {
        REQUIRE(view->focusFormField(core::WidgetRef{index(name), 0}));
        QCoreApplication::processEvents();
        REQUIRE(view->formEditor() != nullptr);
        auto* line = qobject_cast<QLineEdit*>(view->formEditor()->editor());
        REQUIRE(line != nullptr);
        REQUIRE(QApplication::focusWidget() == line);
        return line;
    }
    void typeKeys(const QString& text) const
    {
        for (const QChar c : text) key(c.unicode(), QString(c));
    }
    // Every commit answered and applied.
    void settle() const
    {
        REQUIRE(waitFor([&] { return document->commitsInFlight() == 0 && forms->pendingCount() == 0; }));
        QCoreApplication::processEvents();
    }
    QMessageBox* refusal() const { return window->findChild<QMessageBox*>(QStringLiteral("scriptRefusal")); }
};

} // namespace

TEST_CASE("a commit runs its cascade and formats, as one command one undo takes back", "[formcalc][9][9-A-56][9-A-62]")
{
    Calc c;
    CHECK(c.document->calculationReport().isEmpty());
    const std::size_t position = c.document->journal()->position();
    QLineEdit* line = c.focus(QStringLiteral("qty"));
    line->selectAll();
    c.typeKeys(QStringLiteral("5"));
    key(Qt::Key_Tab);
    // PENDING until the script thread answers -- drawn as typed over its widget, never the old value (D9-8).
    const core::FieldId qty = c.field(QStringLiteral("qty")).id;
    REQUIRE(c.forms->isPending(qty));
    c.view->viewport()->repaint();
    bool drawn = false;
    for (const ui::FormOverlay::Drawn& d : c.forms->lastDrawn()) drawn = drawn || (d.id == qty && d.text == QStringLiteral("5"));
    CHECK(drawn);
    c.settle();

    CHECK(c.document->journal()->position() == position + 1);   // ONE command: the commit and its cascade
    CHECK(c.value(QStringLiteral("qty")) == QStringLiteral("5"));
    CHECK(c.value(QStringLiteral("line")) == QStringLiteral("50"));
    CHECK(c.shown(QStringLiteral("line")) == QStringLiteral("$50.00"));
    CHECK(c.value(QStringLiteral("total")) == QStringLiteral("100"));
    CHECK(c.shown(QStringLiteral("total")) == QStringLiteral("$100.00"));

    REQUIRE(c.document->journal()->undo());
    QCoreApplication::processEvents();
    CHECK(c.value(QStringLiteral("qty")) == QStringLiteral("2"));
    CHECK(c.value(QStringLiteral("line")) == QStringLiteral("20"));
    CHECK(c.value(QStringLiteral("total")) == QStringLiteral("40"));
    REQUIRE(c.document->journal()->redo());
    QCoreApplication::processEvents();
    CHECK(c.value(QStringLiteral("total")) == QStringLiteral("100"));
}

TEST_CASE("a field with no script of its own still runs the cascade that reads it", "[formcalc][9][9-A-56]")
{
    Calc c;
    const std::size_t position = c.document->journal()->position();
    QLineEdit* line = c.focus(QStringLiteral("extra"));
    line->selectAll();
    c.typeKeys(QStringLiteral("5"));
    key(Qt::Key_Return);
    c.settle();
    CHECK(c.document->journal()->position() == position + 1);
    CHECK(c.value(QStringLiteral("extra")) == QStringLiteral("5"));
    CHECK(c.value(QStringLiteral("total")) == QStringLiteral("45"));
    CHECK(c.shown(QStringLiteral("total")) == QStringLiteral("$45.00"));
}

TEST_CASE("two quick commits each calculate from the one before", "[formcalc][9][9-A-56]")
{
    Calc c;
    QLineEdit* line = c.focus(QStringLiteral("qty"));
    line->selectAll();
    c.typeKeys(QStringLiteral("3"));
    key(Qt::Key_Tab);   // to price, the qty commit not yet answered
    QLineEdit* price = qobject_cast<QLineEdit*>(c.view->formEditor()->editor());
    REQUIRE(price != nullptr);
    price->selectAll();
    c.typeKeys(QStringLiteral("7"));
    key(Qt::Key_Tab);
    c.settle();
    // The second commit's snapshot held the first one's qty: 3 x 7, not 2 x 7.
    CHECK(c.value(QStringLiteral("line")) == QStringLiteral("21"));
    CHECK(c.value(QStringLiteral("total")) == QStringLiteral("42"));
}

TEST_CASE("a refused value makes no command, keeps the old value and says why", "[formcalc][9][9-A-60]")
{
    Calc c;
    const std::size_t position = c.document->journal()->position();
    QLineEdit* line = c.focus(QStringLiteral("qty"));
    line->selectAll();
    c.typeKeys(QStringLiteral("20000"));
    key(Qt::Key_Return);
    c.settle();
    CHECK(c.document->journal()->position() == position);   // no command
    CHECK(c.value(QStringLiteral("qty")) == QStringLiteral("2"));
    CHECK(c.value(QStringLiteral("line")) == QStringLiteral("20"));
    REQUIRE(waitFor([&] { return c.refusal() != nullptr && c.refusal()->isVisible(); }));
    CHECK(c.refusal()->text().contains(QStringLiteral("10000")));
    CHECK_FALSE(c.refusal()->text().contains(QStringLiteral("forms.")));
    c.refusal()->accept();
    QCoreApplication::processEvents();
    c.window->activateWindow();   // offscreen, nothing gives the window back its activation when a box closes
    QCoreApplication::processEvents();
    // The box took the keyboard, so the field was let go; given it again, its editor opens on the value kept.
    line = c.focus(QStringLiteral("qty"));
    CHECK(line->text() == QStringLiteral("2"));

    // THE CONTROL: inside the range, committed.
    line->selectAll();
    c.typeKeys(QStringLiteral("9999"));
    key(Qt::Key_Return);
    c.settle();
    CHECK(c.document->journal()->position() == position + 1);
    CHECK(c.value(QStringLiteral("qty")) == QStringLiteral("9999"));
}

TEST_CASE("keystrokes are filtered as they are typed", "[formcalc][9][9-A-61]")
{
    Calc c;
    // §3.3 row 16: AFNumber_Keystroke(2, ...) -- `a` after `12` refused; `.3` after `12` accepted.
    QLineEdit* num = c.focus(QStringLiteral("num"));
    c.typeKeys(QStringLiteral("12"));
    c.typeKeys(QStringLiteral("a"));
    CHECK(num->text() == QStringLiteral("12"));
    c.typeKeys(QStringLiteral(".3"));
    CHECK(num->text() == QStringLiteral("12.3"));

    // Row 17: AFSpecial_KeystrokeEx("999-AAA") -- `123-abc` accepted; `12a-abc` refused at its `a`.
    QLineEdit* mask = c.focus(QStringLiteral("mask"));
    c.typeKeys(QStringLiteral("123-abc"));
    CHECK(mask->text() == QStringLiteral("123-abc"));
    mask->clear();
    c.typeKeys(QStringLiteral("12a-abc"));
    CHECK(mask->text() == QStringLiteral("12"));   // the `a` refused, and so is every letter after it where a digit must be
    mask->clear();   // left holding `12`, the move would commit it -- and an unfinished mask is refused at commit, in a box

    // A keystroke script that is a PROGRAM: posted, the character taken meanwhile and taken back when it refuses.
    QLineEdit* prog = c.focus(QStringLiteral("prog"));
    const int before = c.document->scriptAnswersTaken();
    c.typeKeys(QStringLiteral("a"));
    REQUIRE(waitFor([&] { return c.document->scriptAnswersTaken() > before; }));
    QCoreApplication::processEvents();
    REQUIRE(c.view->formEditor() != nullptr);
    CHECK(prog->text() == QStringLiteral("a"));   // accepted when it was typed, and still after its answer
    REQUIRE(QApplication::focusWidget() == prog);
    c.typeKeys(QStringLiteral("x"));
    REQUIRE(waitFor([&] { return c.document->scriptAnswersTaken() > before + 1; }));
    QCoreApplication::processEvents();
    CHECK(prog->text() == QStringLiteral("a"));
    c.typeKeys(QStringLiteral("b"));
    REQUIRE(waitFor([&] { return c.document->scriptAnswersTaken() > before + 2; }));
    QCoreApplication::processEvents();
    CHECK(prog->text() == QStringLiteral("ab"));
}

TEST_CASE("the form's calculations are judged at open, the order only under warnCalcOrder", "[formcalc][9][9-A-57][9-A-58][9-A-59]")
{
    {
        Calc c(true, true);
        ui::MessageBar* bar = c.window->messageBar();
        REQUIRE(bar->isShowing(ui::MessageBar::Kind::FormCalculation));
        const QString said = bar->textFor(ui::MessageBar::Kind::FormCalculation);
        const QStringList lines = said.split(QLatin1Char('\n'));
        CHECK(lines.size() == 4);   // the cycle, the missing name, the unlisted field, the order
        CHECK(said.contains(QStringLiteral("calc.pdf")));
        CHECK(said.contains(QStringLiteral("a, b")));
        CHECK(said.contains(QStringLiteral("nowhere")));
        CHECK(said.contains(QStringLiteral("d")));
        CHECK(lines.last().contains(QStringLiteral("e")));
        CHECK(lines.last().contains(QStringLiteral("line")));
        CHECK_FALSE(said.contains(QStringLiteral("forms.")));
        // A commit through the cycle: each of its fields calculated once, nothing hangs.
        QLineEdit* line = c.focus(QStringLiteral("qty"));
        line->selectAll();
        c.typeKeys(QStringLiteral("4"));
        key(Qt::Key_Tab);
        c.settle();
        CHECK(c.value(QStringLiteral("line")) == QStringLiteral("40"));
        CHECK(c.value(QStringLiteral("e")) == QStringLiteral("20"));   // run before line, as /CO says: line's old value
    }
    {
        Calc c(true, false);
        const QString said = c.window->messageBar()->textFor(ui::MessageBar::Kind::FormCalculation);
        CHECK(said.split(QLatin1Char('\n')).size() == 3);   // forms/warnCalcOrder off: the order is not said
        CHECK_FALSE(said.contains(QStringLiteral("line")));
    }
    // THE CONTROL: a form with nothing wrong says nothing.
    Calc fine;
    CHECK_FALSE(fine.window->messageBar()->isShowing(ui::MessageBar::Kind::FormCalculation));
}

TEST_CASE("with scripts off a commit still calculates its declarations and says what it did not run", "[formcalc][9][9-A-52]")
{
    Calc c(false, true, false);
    QLineEdit* line = c.focus(QStringLiteral("qty"));
    line->selectAll();
    c.typeKeys(QStringLiteral("6"));
    key(Qt::Key_Tab);
    c.settle();
    CHECK(c.value(QStringLiteral("line")) == QStringLiteral("60"));      // AFSimple_Calculate: a declaration (D9-15)
    CHECK(c.shown(QStringLiteral("line")) == QStringLiteral("$60.00"));
    CHECK(c.value(QStringLiteral("total")) == QStringLiteral("40"));     // a program: not run
    CHECK(c.document->scriptReport().contains(QStringLiteral("total")));
}
