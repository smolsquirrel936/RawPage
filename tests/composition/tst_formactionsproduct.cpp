// tst_formactionsproduct -- Stage 9 T9 through the product's composition and the shipped engine
// (`Stage9-Forms-Testing-Guide.md` §5.9: A-63, A-64, A-65 and A-67's open; decision D9-20).
//
//   * `forms/actions.pdf` OPENED as a person opens it and EACH BUTTON CLICKED on the page -- a press and a release over it:
//     GoTo goes to page 2; the https URI is asked about and, with nobody to answer, not opened; the `file:` URI refused;
//     the JavaScript runs; ResetForm resets every field, or the two it names, each ONE command; Hide hides `email`;
//     each SubmitForm saves the data in the format its flags name -- FDF, XFDF, HTML as XFDF -- or offers Save a Copy,
//     and SENDS NOTHING; Named runs the two it maps and reports the one it does not; ImportData, Launch, Sound, Movie and
//     Rendition are reported, on the bar, not run (A-63).
//   * the `chain` button's three scripts run in their order, each over what the one before it set (A-64): `log` holds
//     first, second, third -- run together over one snapshot, it would hold `third` alone.
//   * the `triggers` field's six triggers each run once: Mouse Enter and Exit by the pointer, Mouse Down and Up by a click,
//     Focus by the click and Blur by a click elsewhere (A-65).
//   * a copy of the form that clears itself on open -- `SetFormOpenActionCommand`, saved -- opened again: its fields are
//     their defaults, as ONE command an undo takes back (A-67's open).
//
// WHAT IT DOES NOT COVER (convention 19): what each kind DOES decided with no display (`tests/unit/tst_formactions`, the
// planner and the reader); a submit offered to a PERSON -- the box and the save dialog, replaced here by
// `MainWindow::setSubmitAnswerForTesting` -- and a print actually printed (offscreen, `file.print` is disabled, so the
// mapped `Print` is refused, convention 16) -- guide M-08's. That NOTHING IS SENT is the build's: no Qt6Network linked
// (A-63's `objdump`, by hand) and no call that would send, and this case's opened-nothing is LinkOpenDialog's no.

#include <catch2/catch_test_macros.hpp>

#include "tests/composition/AnnotProduct.h"

#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/FormCommands.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"
#include "ui/shell/MainWindow.h"
#include "ui/viewer/FormOverlay.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QMouseEvent>

#include <algorithm>

using namespace rawpage;
using annot_product::Product;

namespace {

template <typename Done>
bool waitFor(Done done, int limitMs = 20000)
{
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < limitMs) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}

struct ActionsForm {
    Product product;
    ui::DocumentWindow* document = nullptr;
    ui::FormOverlay* overlay = nullptr;

    explicit ActionsForm(const char* relative = "forms/actions.pdf")
    {
        product.open(relative);
        document = product.document();
        REQUIRE(document != nullptr);
        overlay = document->formOverlay();
        REQUIRE(overlay != nullptr);
        REQUIRE(overlay->isFillable());
        idle();
    }
    // A file of the case's own, written into THIS product's scratch directory and opened.
    explicit ActionsForm(const QByteArray& bytes)
    {
        const QString path = QDir(product.scratch.path()).filePath(QStringLiteral("cleared.pdf"));
        QFile file(path);
        REQUIRE(file.open(QIODevice::WriteOnly));
        REQUIRE(file.write(bytes) == bytes.size());
        file.close();
        product.openFile(path);
        document = product.document();
        REQUIRE(document != nullptr);
        overlay = document->formOverlay();
        REQUIRE(overlay != nullptr);
        idle();
    }

    const core::FormModel& forms() const { return document->journal()->document().forms(); }
    core::WidgetRef ref(const QString& name) const
    {
        for (std::size_t i = 0; i < forms().fields().size(); ++i)
            if (forms().fields()[i].name == name) return core::WidgetRef{i, 0};
        FAIL("no field " << name.toStdString());
        return {};
    }
    const core::FormField& field(const QString& name) const { return forms().fields()[ref(name).field]; }
    QString value(const QString& name) const { return field(name).value.first(); }
    QPoint centre(const QString& name) const
    {
        const std::optional<QRectF> rect = overlay->widgetRect(product.view->annotationViewport(), ref(name));
        REQUIRE(rect);
        REQUIRE(product.view->viewport()->rect().contains(rect->center().toPoint()));
        return rect->center().toPoint();
    }
    void send(QEvent::Type type, QPoint at, Qt::MouseButtons buttons) const
    {
        QMouseEvent event(type, QPointF(at), QPointF(product.view->viewport()->mapToGlobal(at)),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons, Qt::NoModifier);
        QCoreApplication::sendEvent(product.view->viewport(), &event);
    }
    void clickAt(QPoint at) const
    {
        send(QEvent::MouseButtonPress, at, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, at, Qt::NoButton);
    }
    // Every step run, every script's answer taken.
    void idle() const
    {
        REQUIRE(waitFor([&] { return document->actionsIdle(); }));
        QCoreApplication::processEvents();
    }
    void click(const QString& name) const
    {
        clickAt(centre(name));
        idle();
    }
    // The outcome the shell recorded for the last step it took.
    QString lastOutcome() const
    {
        const auto& taken = product.window->lastFormActions();
        return taken.empty() ? QString() : taken.back().outcome;
    }
    void backToFirstPage() const
    {
        product.view->goToPage(0);
        const_cast<Product&>(product).settle();
    }
};

} // namespace

TEST_CASE("every action of actions.pdf, clicked in the product, does what D9-20 says and sends nothing", "[formactionsproduct][9][9-A-63][run-serial]")
{
    ActionsForm f;
    REQUIRE(f.document->hasScripts());
    QStringList saved;
    ui::MainWindow::setSubmitAnswerForTesting([&](const QString& proposed) -> std::optional<QString> {
        saved << proposed;
        return proposed;
    });
    struct Reset {
        ~Reset() { ui::MainWindow::setSubmitAnswerForTesting({}); }
    } reset;
    core::CommandJournal& journal = *f.document->journal();

    // GOTO: page 2.
    f.click(QStringLiteral("goto"));
    CHECK(f.lastOutcome() == QStringLiteral("follow:navigate"));
    CHECK(waitFor([&] { return f.product.view->controller().currentPage() == 1; }));
    f.backToFirstPage();

    // URI: https asked about -- nobody answers, nothing opened -- and `file:` refused (D7-35(h)).
    f.click(QStringLiteral("uri-https"));
    CHECK(f.lastOutcome() == QStringLiteral("follow:openUri"));
    f.click(QStringLiteral("uri-file"));
    CHECK(f.lastOutcome() == QStringLiteral("follow:refused"));

    // RESETFORM NAMED: name and email back to their defaults, `log` untouched -- one command.
    REQUIRE(f.value(QStringLiteral("name")) == QStringLiteral("Ada"));
    std::size_t position = journal.position();
    f.click(QStringLiteral("reset-named"));
    CHECK(f.value(QStringLiteral("name")).isEmpty());
    CHECK(f.value(QStringLiteral("email")).isEmpty());
    CHECK(journal.position() == position + 1);
    REQUIRE(journal.undo());
    CHECK(f.value(QStringLiteral("name")) == QStringLiteral("Ada"));
    CHECK(f.value(QStringLiteral("email")) == QStringLiteral("ada@example.com"));

    // JAVASCRIPT: runs.
    f.click(QStringLiteral("javascript"));
    CHECK(f.value(QStringLiteral("log")).contains(QStringLiteral("javascript ran")));

    // RESETFORM ALL: every field to its default, the log among them -- one command.
    position = journal.position();
    f.click(QStringLiteral("reset-all"));
    CHECK(f.value(QStringLiteral("name")).isEmpty());
    CHECK(f.value(QStringLiteral("log")).isEmpty());
    CHECK(journal.position() == position + 1);
    REQUIRE(journal.undo());
    CHECK(f.value(QStringLiteral("name")) == QStringLiteral("Ada"));

    // HIDE: email hidden, one command, undone.
    position = journal.position();
    f.click(QStringLiteral("hide"));
    CHECK((f.field(QStringLiteral("email")).widgets[0].annotationFlags & 2u) != 0);
    CHECK(journal.position() == position + 1);
    CHECK(f.document->isDirty());

    // SUBMIT: the data saved in the format the flags name, NOTHING SENT.
    f.click(QStringLiteral("submit-fdf"));
    REQUIRE(f.lastOutcome().startsWith(QStringLiteral("saved:")));
    CHECK(f.lastOutcome().endsWith(QStringLiteral(".fdf")));
    f.click(QStringLiteral("submit-xfdf"));
    CHECK(f.lastOutcome().endsWith(QStringLiteral(".xfdf")));
    f.click(QStringLiteral("submit-html"));
    CHECK(f.lastOutcome().endsWith(QStringLiteral(".xfdf")));   // HTML form encoding has no file: XFDF
    REQUIRE(saved.size() == 3);
    {
        QFile fdf(saved[0]);
        REQUIRE(fdf.open(QIODevice::ReadOnly));
        const QByteArray bytes = fdf.readAll();
        CHECK(bytes.startsWith("%FDF-"));
        CHECK(bytes.contains("/Fields"));
        CHECK(bytes.contains("/T (email)"));
        CHECK(bytes.contains("(ada@example.com)"));
        CHECK_FALSE(bytes.contains("/Annots"));
        QFile xfdf(saved[2]);
        REQUIRE(xfdf.open(QIODevice::ReadOnly));
        const QByteArray xml = xfdf.readAll();
        CHECK(xml.contains("<field name=\"name\">"));
        CHECK(xml.contains("<value>Ada</value>"));
        CHECK_FALSE(xml.contains("<annots>"));
    }
    f.click(QStringLiteral("submit-pdf"));
    CHECK(f.lastOutcome() == QStringLiteral("offered:saveCopy"));

    // NAMED: mapped -- the next page, and Print, refused with nobody to ask (convention 16) -- and unmapped, said.
    f.click(QStringLiteral("named-next"));
    CHECK(f.lastOutcome() == QStringLiteral("ran:nav.nextPage"));
    CHECK(waitFor([&] { return f.product.view->controller().currentPage() == 1; }));
    f.backToFirstPage();
    f.click(QStringLiteral("named-print"));
    CHECK(f.lastOutcome().startsWith(QStringLiteral("refused:")));
    f.click(QStringLiteral("named-unmapped"));
    CHECK(f.lastOutcome() == QStringLiteral("reported"));
    CHECK(f.document->scriptReport().contains(QStringLiteral("AcroSendMail:SendMail")));

    // REPORTED, NOT RUN: each said by its type, as a blocked call is (the report is the last said).
    const std::vector<std::pair<QString, QString>> reported = {
        {QStringLiteral("import"), QStringLiteral("ImportData")}, {QStringLiteral("launch"), QStringLiteral("Launch")},
        {QStringLiteral("sound"), QStringLiteral("Sound")},       {QStringLiteral("movie"), QStringLiteral("Movie")},
        {QStringLiteral("rendition"), QStringLiteral("Rendition")}};
    for (const auto& [name, type] : reported) {
        INFO(name.toStdString());
        f.click(name);
        CHECK(f.lastOutcome() == QStringLiteral("reported"));
        CHECK(f.document->scriptReport().contains(type));
    }
}

TEST_CASE("a chain of actions runs in its order, each over what the one before it set", "[formactionsproduct][9][9-A-64][run-serial]")
{
    ActionsForm f;
    REQUIRE(f.document->hasScripts());
    f.click(QStringLiteral("chain"));
    CHECK(f.value(QStringLiteral("log")) == QStringLiteral("first\nsecond\nthird\n"));
    const QStringList run = f.document->actionsRun();
    REQUIRE(run.size() >= 3);
    CHECK(run.mid(run.size() - 3) == QStringList{QStringLiteral("A:JavaScript"), QStringLiteral("A:JavaScript"), QStringLiteral("A:JavaScript")});
}

TEST_CASE("each of the six triggers runs once: hover, press, focus", "[formactionsproduct][9][9-A-65][run-serial]")
{
    ActionsForm f;
    REQUIRE(f.document->hasScripts());
    const QPoint on = f.centre(QStringLiteral("triggers"));
    // Off every widget: straight above `triggers`, where the page holds only its caption.
    const std::optional<QRectF> rect = f.overlay->widgetRect(f.product.view->annotationViewport(), f.ref(QStringLiteral("triggers")));
    REQUIRE(rect);
    const QPoint off(on.x(), static_cast<int>(rect->top() - 3 * rect->height()));
    REQUIRE(f.product.view->viewport()->rect().contains(off));
    REQUIRE_FALSE(f.overlay->widgetAt(f.product.view->annotationViewport(), off));

    f.send(QEvent::MouseMove, on, Qt::NoButton);   // Mouse Enter
    f.idle();
    f.send(QEvent::MouseMove, off, Qt::NoButton);  // Mouse Exit
    f.idle();
    f.clickAt(on);                                  // Focus, Mouse Down, Mouse Up
    f.idle();
    f.clickAt(off);                                 // Blur
    f.idle();

    const QStringList lines = f.value(QStringLiteral("log")).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    INFO("log: " << lines.join(QLatin1Char(' ')).toStdString());
    for (const QString& trigger : {QStringLiteral("E"), QStringLiteral("X"), QStringLiteral("D"), QStringLiteral("U"),
                                   QStringLiteral("Fo"), QStringLiteral("Bl")})
        CHECK(lines.count(trigger) == 1);
    CHECK(lines.indexOf(QStringLiteral("E")) < lines.indexOf(QStringLiteral("X")));
    CHECK(lines.indexOf(QStringLiteral("D")) < lines.indexOf(QStringLiteral("U")));
    CHECK(lines.indexOf(QStringLiteral("Fo")) < lines.indexOf(QStringLiteral("Bl")));
}

TEST_CASE("a form that clears itself on open is cleared at open as one command an undo takes back", "[formactionsproduct][9][9-A-67][run-serial]")
{
    QByteArray saved;
    {
        ActionsForm f;
        core::CommandJournal& journal = *f.document->journal();
        REQUIRE_FALSE(f.forms().clearsOnOpen());
        REQUIRE(journal.run(std::make_unique<core::SetFormOpenActionCommand>(true)));
        CHECK(f.forms().clearsOnOpen());
        REQUIRE(f.document->save());
        // Carried as bytes: this product's scratch directory goes with it.
        QFile file(f.product.openedPath);
        REQUIRE(file.open(QIODevice::ReadOnly));
        saved = file.readAll();
    }
    ActionsForm f(saved);
    core::CommandJournal& journal = *f.document->journal();
    CHECK(f.forms().clearsOnOpen());
    CHECK(f.value(QStringLiteral("name")).isEmpty());
    CHECK(f.value(QStringLiteral("email")).isEmpty());
    CHECK(journal.position() == 1);
    REQUIRE(journal.undo());
    CHECK(f.value(QStringLiteral("name")) == QStringLiteral("Ada"));
}
