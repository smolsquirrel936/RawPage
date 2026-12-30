// tst_formcalcproduct -- Stage 9 T8 through the product's composition and the shipped engine
// (`Stage9-Forms-Testing-Guide.md` §5.8, A-56 and A-58's product halves; decisions D9-17 and D9-18).
//
//   * `forms/invoice.pdf` OPENED as a person opens it -- its document-level `taxRate` run at open -- and a quantity TYPED
//     into its field on the page and committed with `Tab`. The line total, the subtotal, the script's tax and the
//     simplified field notation's total follow, each formatted by its own script; the commit and its cascade are ONE
//     command, so one `Ctrl+Z` takes all five back to what the file held, and a redo brings them again.
//   * `forms/invoice-cycle.pdf` opened: the cycle named on the message bar by its three fields; a commit calculates each
//     of them once and the window's event loop never stops turning.
//
// WHAT IT DOES NOT COVER (convention 19): every input set of every invoice (`tests/unit/tst_calc`, A-56 … A-59, with no
// window); keystrokes filtered live, a refusal's box and the bar's setting (`tests/ui/tst_formcalc`, over the fake
// backend). The pixels: the values are read from the model, and what the engine draws of them is T4's and T5's.

#include <catch2/catch_test_macros.hpp>

#include "tests/composition/AnnotProduct.h"

#include "core/cmd/CommandJournal.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"
#include "ui/shell/MessageBar.h"
#include "ui/viewer/FormOverlay.h"
#include "ui/viewer/PageView.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTimer>

#include <algorithm>

using namespace rawpage;
using annot_product::Product;

namespace {

// Waits for `done` with the event loop turning, and records the longest pause between two ticks of a 10 ms timer.
template <typename Done>
bool waitTurning(Done done, qint64& longest, int limitMs = 20000)
{
    QElapsedTimer clock;
    clock.start();
    qint64 last = 0;
    QTimer tick;
    tick.setInterval(10);
    QObject::connect(&tick, &QTimer::timeout, [&] {
        const qint64 now = clock.elapsed();
        longest = std::max(longest, now - last);
        last = now;
    });
    tick.start();
    while (!done() && clock.elapsed() < limitMs) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    tick.stop();
    return done();
}

std::size_t indexOf(const core::FormModel& forms, const QString& name)
{
    for (std::size_t i = 0; i < forms.fields().size(); ++i)
        if (forms.fields()[i].name == name) return i;
    FAIL("no field " << name.toStdString());
    return 0;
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

// The field given the keyboard on the page, its text replaced by `text` typed key by key, and `Tab` pressed.
void type(Product& product, const core::FormModel& forms, const QString& name, const QString& text)
{
    REQUIRE(product.view->focusFormField(core::WidgetRef{indexOf(forms, name), 0}));
    QCoreApplication::processEvents();
    ui::FormFieldEditor* editor = product.view->formEditor();
    REQUIRE(editor != nullptr);
    auto* line = qobject_cast<QLineEdit*>(editor->editor());
    REQUIRE(line != nullptr);
    line->selectAll();
    for (const QChar c : text) key(c.unicode(), QString(c));
    REQUIRE(line->text() == text);
    key(Qt::Key_Tab);
}

struct Shown {
    QString value;
    QString display;
};

Shown shown(const core::FormModel& forms, const QString& name)
{
    const core::FormField& field = forms.fields()[indexOf(forms, name)];
    return Shown{field.value.first(), field.display.value_or(field.value.first())};
}

} // namespace

TEST_CASE("the invoice computes in the product and one undo takes the commit and its cascade back", "[formcalcproduct][9][9-A-56][run-serial]")
{
    Product product;
    product.open("forms/invoice.pdf");
    ui::DocumentWindow* document = product.document();
    REQUIRE(document->hasScripts());
    const core::FormModel& forms = document->journal()->document().forms();
    ui::FormOverlay* overlay = document->formOverlay();
    REQUIRE(overlay != nullptr);
    qint64 longest = 0;
    REQUIRE(waitTurning([&] { return document->scriptAnswersTaken() >= 1; }, longest));   // taxRate, at open
    CHECK(document->calculationReport().isEmpty());
    CHECK_FALSE(product.window->messageBar()->isShowing(ui::MessageBar::Kind::FormCalculation));

    const QStringList names{QStringLiteral("qty1"), QStringLiteral("line1"), QStringLiteral("subtotal"), QStringLiteral("tax"),
                            QStringLiteral("total")};
    std::vector<Shown> before;
    for (const QString& name : names) before.push_back(shown(forms, name));
    const std::size_t position = document->journal()->position();

    type(product, forms, QStringLiteral("qty1"), QStringLiteral("1250"));
    // Committed to the script thread: drawn pending until it answers (D9-8), never the old value.
    CHECK(overlay->isPending(forms.fields()[indexOf(forms, QStringLiteral("qty1"))].id));
    REQUIRE(waitTurning([&] { return document->commitsInFlight() == 0 && overlay->pendingCount() == 0; }, longest));
    product.settle();

    CHECK(document->journal()->position() == position + 1);   // ONE command
    CHECK(shown(forms, QStringLiteral("qty1")).value == QStringLiteral("1250"));
    CHECK(shown(forms, QStringLiteral("qty1")).display == QStringLiteral("1,250"));
    CHECK(shown(forms, QStringLiteral("line1")).value == QStringLiteral("15625"));
    CHECK(shown(forms, QStringLiteral("line1")).display == QStringLiteral("$15,625.00"));
    CHECK(shown(forms, QStringLiteral("subtotal")).display == QStringLiteral("$15,665.00"));
    CHECK(shown(forms, QStringLiteral("tax")).value == QStringLiteral("1566.5"));   // the script's, with taxRate from open
    CHECK(shown(forms, QStringLiteral("tax")).display == QStringLiteral("$1,566.50"));
    CHECK(shown(forms, QStringLiteral("total")).value == QStringLiteral("17231.5"));
    CHECK(shown(forms, QStringLiteral("total")).display == QStringLiteral("$17,231.50"));
    CHECK(document->scriptReport().isEmpty());

    // ONE UNDO: every one of the five as the file held it.
    REQUIRE(document->journal()->undo());
    product.settle();
    for (qsizetype i = 0; i < names.size(); ++i) {
        INFO(names[i].toStdString());
        CHECK(shown(forms, names[i]).value == before[static_cast<std::size_t>(i)].value);
        CHECK(shown(forms, names[i]).display == before[static_cast<std::size_t>(i)].display);
    }
    REQUIRE(document->journal()->redo());
    product.settle();
    CHECK(shown(forms, QStringLiteral("total")).display == QStringLiteral("$17,231.50"));
    CHECK(longest < 250);
}

TEST_CASE("a cycle is named on the bar and a commit through it calculates each field once", "[formcalcproduct][9][9-A-58][run-serial]")
{
    Product product;
    product.open("forms/invoice-cycle.pdf");
    ui::DocumentWindow* document = product.document();
    const core::FormModel& forms = document->journal()->document().forms();
    ui::MessageBar* bar = product.window->messageBar();
    qint64 longest = 0;
    REQUIRE(waitTurning([&] { return document->scriptAnswersTaken() >= 1; }, longest));
    REQUIRE(bar->isShowing(ui::MessageBar::Kind::FormCalculation));
    const QString said = bar->textFor(ui::MessageBar::Kind::FormCalculation);
    CHECK(said.contains(QStringLiteral("invoice-cycle.pdf")));
    for (const char* name : {"subtotal", "total", "tax"}) CHECK(said.contains(QString::fromLatin1(name)));
    CHECK_FALSE(said.contains(QStringLiteral("forms.")));

    const std::size_t position = document->journal()->position();
    type(product, forms, QStringLiteral("qty1"), QStringLiteral("3"));
    REQUIRE(waitTurning([&] { return document->commitsInFlight() == 0 && document->formOverlay()->pendingCount() == 0; }, longest));
    product.settle();
    CHECK(document->journal()->position() == position + 1);
    // 3 x 12.5 = 37.5, and the subtotal reads the total the file held, once -- never iterated (the label's rule).
    CHECK(shown(forms, QStringLiteral("line1")).value == QStringLiteral("37.5"));
    CHECK(shown(forms, QStringLiteral("subtotal")).value == QStringLiteral("149"));   // 37.5 + 40 + 0 + 71.5
    CHECK(longest < 250);
}
