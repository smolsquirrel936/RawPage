// tst_formscriptsproduct -- Stage 9 T7 through the product's composition and the shipped engine
// (`Stage9-Forms-Testing-Guide.md` §5.7, A-50 and A-51's open; decisions D9-13 … D9-16).
//
//   * `forms/scripts-hostile.pdf` OPENED as a person opens it -- the composition root's one script thread, the engine
//     reading the file, its document-level script run at open -- and EACH BUTTON CLICKED on the page. Every refusal is
//     on the message bar and in the log naming the document, the field, the trigger and the member; every stop says its
//     budget and offers *Run Scripts Again*, which is pressed; the escape's value is ONE command; and the window's event
//     loop turns throughout -- the longest gap between two ticks of a 10 ms timer is graded, while each script runs.
//
// WHAT IT DOES NOT COVER (convention 19): the core's table, budgets and every hostile row by itself
// (`tests/unit/tst_fieldscript`, A-47 and A-49, whose plants are red); the alert dialog and scripts-off
// (`tests/ui/tst_formscripts`, A-52 and A-53, over the fake backend). A click runs the button's scripts at the PRESS
// (the pane's press path, `PageView`), not at the release Acrobat's *Mouse Up* names; this case presses and releases.

#include <catch2/catch_test_macros.hpp>

#include "tests/composition/AnnotProduct.h"

#include "core/LogBuffer.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/MessageBar.h"
#include "ui/viewer/FormOverlay.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QPushButton>
#include <QTimer>

#include <algorithm>

using namespace rawpage;
using annot_product::Product;

namespace {

// The event loop's longest pause while `done` is false: a 10 ms timer's ticks, timed.
struct Responsiveness {
    qint64 longest = 0;
};

template <typename Done>
bool waitTurning(Product& product, Done done, Responsiveness& turning, int limitMs = 20000)
{
    QElapsedTimer clock;
    clock.start();
    qint64 last = 0;
    QTimer tick;
    tick.setInterval(10);
    QObject::connect(&tick, &QTimer::timeout, [&] {
        const qint64 now = clock.elapsed();
        turning.longest = std::max(turning.longest, now - last);
        last = now;
    });
    tick.start();
    while (!done() && clock.elapsed() < limitMs) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    tick.stop();
    (void)product;
    return done();
}

std::optional<core::WidgetRef> refOf(const core::FormModel& forms, const QString& name)
{
    for (std::size_t i = 0; i < forms.fields().size(); ++i)
        if (forms.fields()[i].name == name) return core::WidgetRef{i, 0};
    return std::nullopt;
}

void click(Product& product, QPoint at)
{
    for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, QPointF(at), QPointF(product.view->viewport()->mapToGlobal(at)), Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(product.view->viewport(), &event);
    }
}

bool logged(core::LogBuffer& log, const QStringList& words)
{
    for (const core::LogEntry& entry : log.entries()) {
        if (entry.subsystem != core::LogSubsystem::Script) continue;
        if (std::all_of(words.begin(), words.end(), [&](const QString& w) { return entry.message.contains(w); })) return true;
    }
    return false;
}

// The ScriptBlocked banner's own button -- the form's bar (Highlight Fields) is beside it.
QPushButton* barButton(ui::MessageBar* bar)
{
    QWidget* banner = bar->findChild<QWidget*>(QStringLiteral("messageBanner.ScriptBlocked"));
    if (banner == nullptr) return nullptr;
    for (QPushButton* button : banner->findChildren<QPushButton*>(QStringLiteral("messageAction")))
        if (button->isVisible()) return button;
    return nullptr;
}

} // namespace

TEST_CASE("a hostile form's buttons, clicked in the product, are each refused or stopped and said", "[formscriptsproduct][9][9-A-50][9-A-51][run-serial]")
{
    Product product;
    core::LogBuffer& log = product.root->services().logBuffer;
    product.open("forms/scripts-hostile.pdf");
    ui::DocumentWindow* document = product.document();
    REQUIRE(document->hasScripts());
    const core::FormModel& forms = document->journal()->document().forms();
    REQUIRE(forms.documentScripts().size() == 1);   // "init"
    ui::FormOverlay* overlay = document->formOverlay();
    REQUIRE(overlay != nullptr);
    REQUIRE(overlay->isFillable());
    ui::MessageBar* bar = product.window->messageBar();
    REQUIRE(bar != nullptr);

    // A-51: THE DOCUMENT-LEVEL SCRIPT RAN AT OPEN, before any field event -- its answer taken, and nothing refused.
    Responsiveness turning;
    REQUIRE(waitTurning(product, [&] { return document->scriptAnswersTaken() >= 1; }, turning));
    CHECK(document->scriptReport().isEmpty());
    CHECK_FALSE(bar->isShowing(ui::MessageBar::Kind::ScriptBlocked));

    const auto press = [&](const QString& name) {
        const std::optional<core::WidgetRef> ref = refOf(forms, name);
        REQUIRE(ref);
        const std::optional<QRectF> rect = overlay->widgetRect(product.view->annotationViewport(), *ref);
        REQUIRE(rect);
        REQUIRE(product.view->viewport()->rect().contains(rect->center().toPoint()));
        const int before = document->scriptAnswersTaken();
        click(product, rect->center().toPoint());
        REQUIRE(waitTurning(product, [&] { return document->scriptAnswersTaken() > before; }, turning));
        QCoreApplication::processEvents();
    };
    const QString file = QStringLiteral("scripts-hostile.pdf");

    // BLOCKED: each member named, with the document, the field and the trigger, on the bar and in the log.
    const std::vector<std::pair<QString, QString>> blocked = {
        {QStringLiteral("launch-url"), QStringLiteral("app.launchURL")},
        {QStringLiteral("submit"), QStringLiteral("Doc.submitForm")},
        {QStringLiteral("read-file"), QStringLiteral("util.readFileIntoStream")},
        {QStringLiteral("timeout"), QStringLiteral("app.setTimeOut")},
        {QStringLiteral("net-http"), QStringLiteral("Net.HTTP")},
    };
    for (const auto& [name, member] : blocked) {
        INFO(name.toStdString());
        press(name);
        REQUIRE(bar->isShowing(ui::MessageBar::Kind::ScriptBlocked));
        const QString said = bar->textFor(ui::MessageBar::Kind::ScriptBlocked);
        CHECK(said.contains(file));
        CHECK(said.contains(name));
        CHECK(said.contains(member));
        CHECK(said.contains(ui::catalog::translate(QStringLiteral("forms.trigger.activate"))));
        CHECK_FALSE(said.contains(QStringLiteral("forms.")));   // every key resolved
        CHECK_FALSE(document->scriptsStopped());
        CHECK(barButton(bar) == nullptr);   // nothing paused: nothing to run again
        CHECK(logged(log, {QStringLiteral("blocked"), member, file, name}));
    }

    // STOPPED: each budget said by name, the document's scripts paused, and Run Scripts Again pressed on the bar.
    const std::vector<std::pair<QString, QString>> stops = {
        {QStringLiteral("loop"), QStringLiteral("forms.script.limit.time")},
        {QStringLiteral("allocate"), QString()},   // the memory limit or the time, whichever comes first (its label)
        {QStringLiteral("recurse"), QStringLiteral("forms.script.limit.stack")},
    };
    for (const auto& [name, limit] : stops) {
        INFO(name.toStdString());
        press(name);
        REQUIRE(document->scriptsStopped());
        const QString said = bar->textFor(ui::MessageBar::Kind::ScriptBlocked);
        CHECK(said.contains(file));
        CHECK(said.contains(name));
        if (!limit.isEmpty()) {
            CHECK(said.contains(ui::catalog::translate(limit)));
        } else {
            CHECK((said.contains(ui::catalog::translate(QStringLiteral("forms.script.limit.memory")))
                   || said.contains(ui::catalog::translate(QStringLiteral("forms.script.limit.time")))));
        }
        CHECK(logged(log, {QStringLiteral("stopped"), file, name}));
        // While paused, another button runs nothing and says nothing new.
        const QString before = document->scriptReport();
        press(QStringLiteral("launch-url"));
        CHECK(document->scriptReport() == before);
        // *Run Scripts Again*: a fresh runtime, the bar cleared, the document-level script run again.
        QPushButton* again = barButton(bar);
        REQUIRE(again != nullptr);
        CHECK(again->text() == ui::catalog::translate(QStringLiteral("forms.script.runAgain")));
        const int answers = document->scriptAnswersTaken();
        again->click();
        REQUIRE(waitTurning(product, [&] { return !document->scriptsStopped() && document->scriptAnswersTaken() > answers; }, turning));
        CHECK(document->scriptReport().isEmpty());
        CHECK_FALSE(bar->isShowing(ui::MessageBar::Kind::ScriptBlocked));
    }

    // A THROW stops nothing and is logged; the escape reads nothing of the engine's and its value is ONE command.
    press(QStringLiteral("throw"));
    CHECK_FALSE(document->scriptsStopped());
    CHECK(logged(log, {QStringLiteral("hostile throw")}));
    const std::optional<core::WidgetRef> logField = refOf(forms, QStringLiteral("log"));
    REQUIRE(logField);
    const std::size_t position = document->journal()->position();
    press(QStringLiteral("escape"));
    CHECK(forms.fields()[logField->field].value.first() == QStringLiteral("undefined,undefined"));
    CHECK(document->journal()->position() == position + 1);
    CHECK_FALSE(document->scriptsStopped());

    // RESPONSIVE THROUGHOUT: the window's loop never paused past a moment, while a script ran 200 ms, filled 64 MiB or
    // recursed to its stack's end on the script thread. 250 ms is the bound -- a frame budget is not the claim, a
    // window that does not freeze is (M-07's words), and a busy machine's paints are inside it.
    INFO("longest pause of the event loop: " << turning.longest << " ms");
    CHECK(turning.longest < 250);
}
