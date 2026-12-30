// tst_formscripts -- Stage 9 T7, a form's scripts in the shipped `MainWindow` (`Stage9-Forms-Testing-Guide.md` §5.7: A-51's
// product half, A-52's setting, A-53's dialog, and the bar's own setting), offscreen, layout driven (convention 12).
//
// THE DOCUMENT IS THE FAKE BACKEND'S, its form a reading this file writes: a text field `out`, three push buttons whose
// activation actions are JavaScript, and one document-level script defining a function. The fixture carries the one
// script thread as `app/CompositionRoot` does. WHAT THAT DOES NOT COVER (convention 19): a real file's actions read by
// `pdf/ops/FormReader` (`tests/unit/tst_formmodel`, A-51's reader half) and the engine's document under the scripts
// (`tests/composition/tst_formscriptsproduct`, A-50); the fake's sink composes nothing, so a value is read from the model.

#include <catch2/catch_test_macros.hpp>

#include "core/cmd/CommandJournal.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"
#include "tests/ui/ShellFixture.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/MessageBar.h"
#include "ui/viewer/FormOverlay.h"
#include "ui/viewer/PageView.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLayout>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>

#include <memory>

using namespace rawpage;
using core::FieldType;

namespace {

core::PdfRect box(double l, double b, double r, double t)
{
    return core::PdfRect{core::PdfPoint{l, b}, core::PdfSize{r - l, t - b}};
}

core::FormModel scriptedForm()
{
    core::FormModel::Reading reading;
    reading.present = true;
    reading.pages.resize(1);
    reading.tabs.resize(1);
    reading.documentScripts = {core::DocumentScript{QStringLiteral("helpers"), QStringLiteral("function twice(x) { return x * 2; }")}};
    long long object = 20;
    const auto add = [&](const QString& name, FieldType type, const core::PdfRect& rect, const QString& script) {
        core::FormField field;
        field.id = core::FieldId::ofObject(object);
        field.name = name;
        field.partialName = name;
        field.type = type;
        field.flags = type == FieldType::PushButton ? core::FieldFlag::Pushbutton : 0;
        core::FieldWidget widget;
        widget.object = object;
        widget.page = 0;
        widget.position = static_cast<int>(reading.pages[0].size());
        widget.rect = rect;
        widget.hasRect = true;
        widget.appearance = true;
        if (!script.isEmpty()) {
            core::FieldAction& action = widget.actions[QStringLiteral("A")];
            action.type = QStringLiteral("JavaScript");
            action.script = script;
        }
        field.widgets = {widget};
        reading.pages[0].push_back(core::WidgetRef{reading.fields.size(), 0});
        reading.fields.push_back(std::move(field));
        ++object;
    };
    add(QStringLiteral("out"), FieldType::Text, box(100, 700, 300, 720), {});
    add(QStringLiteral("go"), FieldType::PushButton, box(100, 640, 200, 670), QStringLiteral("this.getField(\"out\").value = twice(21);"));
    add(QStringLiteral("ask"), FieldType::PushButton, box(100, 580, 200, 610),
        QStringLiteral("var r = app.alert({cMsg: \"Proceed?\", nIcon: 2, nType: 2}); this.getField(\"out\").value = \"answer \" + r;"));
    add(QStringLiteral("bad"), FieldType::PushButton, box(100, 520, 200, 550), QStringLiteral("app.launchURL(\"https://example.com/\");"));
    // Stage 9 T9 (D9-4): what a script sets of a field besides its value -- written, not logged as T7 left it.
    add(QStringLiteral("paint"), FieldType::PushButton, box(100, 460, 200, 490),
        QStringLiteral("var f = this.getField(\"out\"); f.display = display.hidden; f.fillColor = color.red; f.readonly = true;"));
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

struct Scripted {
    Fixture fixture;
    std::unique_ptr<ui::MainWindow> window;
    ui::DocumentWindow* document = nullptr;
    ui::PageView* view = nullptr;
    ui::FormOverlay* forms = nullptr;

    explicit Scripted(bool scriptsOn = true)
    {
        fixture.settings.set(core::keys::javascript::enableFormScripts, scriptsOn);
        fixture.backend.pagesPerDocument = 1;
        fixture.backend.editable = true;
        fixture.backend.formModel = scriptedForm();
        window = std::make_unique<ui::MainWindow>(fixture.services());
        window->resize(1100, 1000);
        window->openFiles({fixture.writeFile(QStringLiteral("scripted.pdf"))});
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
        // The document-level script, run at open.
        REQUIRE(waitFor([&] { return document->scriptAnswersTaken() >= 1; }));
    }

    const core::FormModel& model() const { return document->journal()->document().forms(); }
    core::WidgetRef ref(const QString& name) const
    {
        for (std::size_t i = 0; i < model().fields().size(); ++i)
            if (model().fields()[i].name == name) return core::WidgetRef{i, 0};
        FAIL("no field " << name.toStdString());
        return {};
    }
    QString out() const { return model().fields()[ref(QStringLiteral("out")).field].value.first(); }
    void click(const QString& name) const
    {
        const std::optional<QRectF> rect = forms->widgetRect(view->annotationViewport(), ref(name));
        REQUIRE(rect);
        const QPoint at = rect->center().toPoint();
        for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent event(type, QPointF(at), QPointF(view->viewport()->mapToGlobal(at)), Qt::LeftButton,
                              type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(view->viewport(), &event);
        }
        QCoreApplication::processEvents();
    }
    // A press and its answer taken.
    void press(const QString& name) const
    {
        const int before = document->scriptAnswersTaken();
        click(name);
        REQUIRE(waitFor([&] { return document->scriptAnswersTaken() > before; }));
        QCoreApplication::processEvents();
    }
    QMessageBox* alert() const { return window->findChild<QMessageBox*>(QStringLiteral("scriptAlert")); }
};

} // namespace

TEST_CASE("a button calls a document-level script's function, by a click and by Space, as one command", "[formscripts][9][9-A-51]")
{
    Scripted s;
    CHECK(s.document->scriptReport().isEmpty());
    const std::size_t position = s.document->journal()->position();
    s.press(QStringLiteral("go"));
    CHECK(s.out() == QStringLiteral("42"));
    CHECK(s.document->journal()->position() == position + 1);
    // Undone, then SPACE on the button with the keyboard: the same press.
    REQUIRE(s.document->journal()->undo());
    CHECK(s.out().isEmpty());
    REQUIRE(s.view->focusFormField(s.ref(QStringLiteral("go"))));
    const int before = s.document->scriptAnswersTaken();
    QWidget* focus = QApplication::focusWidget();
    REQUIRE(focus != nullptr);
    QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    override.ignore();
    QCoreApplication::sendEvent(focus, &override);
    QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    QCoreApplication::sendEvent(focus, &space);
    REQUIRE(waitFor([&] { return s.document->scriptAnswersTaken() > before; }));
    QCoreApplication::processEvents();
    CHECK(s.out() == QStringLiteral("42"));
}

TEST_CASE("a blocked call is on the bar while warnBlockedScript is on, and only in the log when it is off", "[formscripts][9][9-A-50]")
{
    Scripted s;
    ui::MessageBar* bar = s.window->messageBar();
    s.press(QStringLiteral("bad"));
    REQUIRE(bar->isShowing(ui::MessageBar::Kind::ScriptBlocked));
    const QString said = bar->textFor(ui::MessageBar::Kind::ScriptBlocked);
    CHECK(said.contains(QStringLiteral("scripted.pdf")));
    CHECK(said.contains(QStringLiteral("bad")));
    CHECK(said.contains(QStringLiteral("app.launchURL")));
    CHECK_FALSE(said.contains(QStringLiteral("forms.")));

    // OFF: the report is kept, the bar says nothing -- the next tab switch or report reads the key again.
    s.fixture.settings.set(core::keys::javascript::warnBlockedScript, false);
    s.press(QStringLiteral("bad"));
    CHECK_FALSE(bar->isShowing(ui::MessageBar::Kind::ScriptBlocked));
    CHECK_FALSE(s.document->scriptReport().isEmpty());
}

TEST_CASE("scripts off: nothing run, each said, and a change applies to the next press", "[formscripts][9][9-A-52]")
{
    {
        Scripted s(false);
        // The document-level script at open was not run, and said so.
        const QString notRun = ui::catalog::translate(QStringLiteral("forms.script.notRun")).section(QLatin1Char(':'), 1, 1).trimmed().left(12);
        REQUIRE_FALSE(notRun.isEmpty());
        CHECK(s.document->scriptReport().contains(QStringLiteral("helpers")));
        CHECK(s.window->messageBar()->isShowing(ui::MessageBar::Kind::ScriptBlocked));
        s.press(QStringLiteral("go"));
        CHECK(s.out().isEmpty());
        CHECK(s.document->scriptReport().contains(QStringLiteral("go")));
        CHECK(s.document->scriptReport().contains(notRun));
        // Turned ON in Preferences: the next press runs -- but `twice` was never defined, so it throws, which says nothing.
        s.fixture.settings.set(core::keys::javascript::enableFormScripts, true);
        s.press(QStringLiteral("go"));
        CHECK(s.out().isEmpty());
    }
    // THE CONTROL: on, the same press sets the value.
    Scripted on;
    on.press(QStringLiteral("go"));
    CHECK(on.out() == QStringLiteral("42"));
}

TEST_CASE("app.alert is a dialog in the window, and a two-second wait aborts nothing", "[formscripts][9][9-A-53][run-serial]")
{
    Scripted s;
    const int before = s.document->scriptAnswersTaken();
    s.click(QStringLiteral("ask"));
    REQUIRE(waitFor([&] { return s.alert() != nullptr && s.alert()->isVisible(); }));
    QMessageBox* box = s.alert();
    CHECK(box->text() == QStringLiteral("Proceed?"));
    CHECK(box->icon() == QMessageBox::Question);
    CHECK(box->standardButtons() == (QMessageBox::Yes | QMessageBox::No));
    CHECK(box->windowModality() == Qt::WindowModal);   // open() on a parented box: modal to its window, not the application
    // Two seconds with the dialog open -- ten times the event's budget -- the event loop turning.
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 2000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    CHECK(s.document->scriptAnswersTaken() == before);   // still waiting on the person
    box->button(QMessageBox::Yes)->click();
    REQUIRE(waitFor([&] { return s.document->scriptAnswersTaken() > before; }));
    QCoreApplication::processEvents();
    CHECK(s.out() == QStringLiteral("answer 4"));   // Yes
    CHECK_FALSE(s.document->scriptsStopped());
    CHECK(s.document->scriptReport().isEmpty());
}

TEST_CASE("a window closed with a script's alert open answers it and leaves nothing waiting", "[formscripts][9][9-A-53]")
{
    Scripted s;
    s.click(QStringLiteral("ask"));
    REQUIRE(waitFor([&] { return s.alert() != nullptr && s.alert()->isVisible(); }));
    s.window.reset();   // the tab, its scripts and the dialog with it
    QCoreApplication::processEvents();
    // The script thread is free: a post after the window went runs at once.
    bool ran = false;
    s.fixture.scriptThread.post([&ran] { ran = true; });
    s.fixture.scriptThread.drain();
    CHECK(ran);
}

TEST_CASE("what a script sets of a field besides its value is one command, and an undo takes it back", "[formscripts][9][9-A-51][D9-4]")
{
    Scripted s;
    const std::size_t position = s.document->journal()->position();
    const auto out = [&s]() -> const core::FormField& { return s.model().fields()[s.ref(QStringLiteral("out")).field]; };
    REQUIRE((out().widgets[0].annotationFlags & 2u) == 0);
    REQUIRE_FALSE(out().isReadOnly());
    s.press(QStringLiteral("paint"));
    CHECK((out().widgets[0].annotationFlags & 2u) != 0);   // display.hidden: /F Hidden
    CHECK(out().widgets[0].look.background == std::vector<double>{1.0, 0.0, 0.0});
    CHECK(out().isReadOnly());
    CHECK(out().value.first().isEmpty());   // the value as it was
    CHECK(s.document->journal()->position() == position + 1);
    REQUIRE(s.document->journal()->undo());
    CHECK((out().widgets[0].annotationFlags & 2u) == 0);
    CHECK(out().widgets[0].look.background.empty());
    CHECK_FALSE(out().isReadOnly());
}
