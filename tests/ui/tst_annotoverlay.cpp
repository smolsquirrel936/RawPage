// tst_annotoverlay -- the annotation overlay, from mouse and key events. Stage 6 T5, guide cases A-42 …
// A-47 and A-39's last clause (`Stage6-Annotations-Testing-Guide.md` §5.6, §5.7).
//
// WHAT THIS SUITE IS TRYING TO CATCH: a drag that is two commands, or none; a gesture `Esc` abandoned that
// still changed the document; a locked annotation that moves; a burst of nudges that is ten undo steps; a
// properties bar that edits the wrong thing or nothing; an `Esc` that a widget owning it never sees; a
// pop-up that is a command; a refusal nobody is told about.
//
// WHAT IT DOES NOT COVER (convention 19):
//   * the BYTES and the PIXELS. The backend is `tests/ui/FakeBackend.h`, whose sink accepts every edit and
//     records it; that the sink writes what the command says is `tests/unit/tst_annotedit.cpp`'s, and that
//     the screen then shows what Save writes is `tests/render/tst_annotdisplay.cpp`'s;
//   * WHERE AN ANNOTATION IS DRAWN. The fake draws nothing, so a click here is aimed at the annotation's
//     MODEL geometry; that the same click lands on its ink is `tests/composition/tst_annotink.cpp`'s (A-41);
//   * the gesture under a real pointer: events are sent to the viewport, below Windows' input queue.

#include <catch2/catch_test_macros.hpp>

#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/AnnotationGeometry.h"
#include "core/doc/Document.h"
#include "tests/ui/ShellFixture.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/ShortcutBinder.h"
#include "ui/shell/StatusBar.h"
#include "ui/shell/ToolFinder.h"
#include "ui/viewer/AnnotationOverlay.h"
#include "ui/viewer/AnnotationTextEditor.h"
#include "ui/viewer/PageView.h"
#include "ui/viewer/PropertiesBar.h"
#include "ui/viewer/TilePresenter.h"
#include "ui/viewer/ToolDefaults.h"
#include "ui/write/FindReplaceBar.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QSpinBox>
#include <QWheelEvent>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <mutex>
#include <thread>

using namespace rawpage;
using core::Annotation;
using core::AnnotationId;
using core::AnnotationSubtype;
namespace AnnotationFlag = core::AnnotationFlag;

namespace {

core::PdfRect box(double l, double b, double r, double t)
{
    return core::PdfRect{core::PdfPoint{l, b}, core::PdfSize{r - l, t - b}};
}

// Four annotations on page 1 of a three-page fake document, read as the reader would hand them over:
// a rectangle, a locked rectangle beside it, a highlight over a line of text, and a note -- and, `withCaret`,
// a fifth: a caret holding inserted words (S6 guide I-26), kept out of the four every other case counts on.
core::AnnotationStore annotatedStore(bool withCaret = false)
{
    core::AnnotationStore::Reading reading;
    reading.pages.resize(3);
    const auto add = [&reading](Annotation a) {
        a.page = 0;
        core::AnnotationListingEntry entry;
        entry.fact = core::AnnotationFact{true, a.subtype, a.rect};
        entry.annotation = reading.annotations.size();
        reading.pages[0].push_back(entry);
        reading.annotations.push_back(std::move(a));
    };
    Annotation square;
    square.id = AnnotationId::ofObject(10);
    square.subtype = AnnotationSubtype::Square;
    square.rect = box(100, 600, 250, 700);
    square.borderWidth = 2;
    square.color = {1, 0, 0};
    square.hasAppearance = true;
    square.author = QStringLiteral("Ana");
    add(square);

    Annotation locked = square;
    locked.id = AnnotationId::ofObject(11);
    locked.rect = box(300, 600, 450, 700);
    locked.flags = AnnotationFlag::Print | AnnotationFlag::Locked;
    add(locked);

    Annotation highlight;
    highlight.id = AnnotationId::ofObject(12);
    highlight.subtype = AnnotationSubtype::Highlight;
    highlight.quadPoints = {100, 520, 300, 520, 100, 500, 300, 500};
    highlight.rect = box(100, 500, 300, 520);
    highlight.color = {1, 1, 0};
    highlight.hasAppearance = true;
    add(highlight);

    Annotation note;
    note.id = AnnotationId::ofObject(13);
    note.subtype = AnnotationSubtype::Text;
    note.rect = box(100, 400, 120, 420);
    note.author = QStringLiteral("Zoë");
    note.contents = QStringLiteral("Check this figure");
    note.hasAppearance = true;
    add(note);

    if (withCaret) {
        Annotation caret;
        caret.id = AnnotationId::ofObject(14);
        caret.subtype = AnnotationSubtype::Caret;
        caret.rect = box(400, 400, 412, 412);
        caret.author = QStringLiteral("Ana");
        caret.contents = QStringLiteral("inserted words");
        caret.color = {0, 0, 1};
        caret.hasAppearance = true;
        add(caret);
    }
    return core::AnnotationStore::fromReading(std::move(reading));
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

struct Annotated {
    Fixture fixture;
    std::unique_ptr<ui::MainWindow> window;
    ui::DocumentWindow* document = nullptr;
    ui::PageView* view = nullptr;
    ui::AnnotationOverlay* overlay = nullptr;

    explicit Annotated(bool withCaret = false)
    {
        fixture.backend.pagesPerDocument = 3;
        fixture.backend.editable = true;
        fixture.backend.annotations_ = annotatedStore(withCaret);
        window = std::make_unique<ui::MainWindow>(fixture.services());
        window->resize(1100, 900);
        window->setDeleteAnswerForTesting([](const QString&) { return true; });   // `Delete` asks first (I-32)
        window->openFiles({fixture.writeFile(QStringLiteral("annotated.pdf"))});
        driveLayout(window.get());
        document = window->currentDocument();
        REQUIRE(document != nullptr);
        view = window->currentView();
        REQUIRE(view != nullptr);
        REQUIRE(view->width() > 300);   // the geometry first (convention 12)
        overlay = document->annotations();
        REQUIRE(overlay != nullptr);
        REQUIRE(overlay->isActive());
        overlay->setClock([] { return std::int64_t{1791590400}; });
        window->raiseToForeground();
        view->setFocus();
        QCoreApplication::processEvents();
    }

    core::CommandJournal& journal() const { return *document->journal(); }
    const core::AnnotationStore& store() const { return journal().document().annotations(); }
    const Annotation& at(long long object) const
    {
        const std::optional<std::size_t> index = store().findObject(object);
        REQUIRE(index);
        return store().at(*index);
    }
    QRectF rectOf(long long object) const
    {
        const std::optional<QRectF> r =
            ui::AnnotationOverlay::widgetRectOf(view->annotationViewport(), 0, at(object).rect);
        REQUIRE(r);
        return *r;
    }
    // On a rectangle's left border, half way up: where a SQUARE is drawn.
    QPoint onBorderOf(long long object) const
    {
        const QRectF r = rectOf(object);
        return QPoint(qRound(r.left() + 1), qRound(r.center().y()));
    }
    // Page units per logical pixel at this view's scale, along x.
    double pointsPerPixel() const
    {
        return 1.0 / (view->annotationViewport().layout->presentedScale() / view->devicePixelRatioF());
    }

    void mouse(QEvent::Type type, QPoint pos, Qt::KeyboardModifiers modifiers = Qt::NoModifier) const
    {
        QMouseEvent event(type, QPointF(pos), QPointF(view->viewport()->mapToGlobal(pos)), Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, modifiers);
        QCoreApplication::sendEvent(view->viewport(), &event);
        QCoreApplication::processEvents();
    }
    // A move with NO button down -- a hover, through the page's own `mouseMoveEvent` (`mouse` holds the left button).
    void hoverAt(QPoint pos) const
    {
        QMouseEvent event(QEvent::MouseMove, QPointF(pos), QPointF(view->viewport()->mapToGlobal(pos)), Qt::NoButton,
                          Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view->viewport(), &event);
        QCoreApplication::processEvents();
    }
    void drag(QPoint from, QPoint to, Qt::KeyboardModifiers modifiers = Qt::NoModifier) const
    {
        mouse(QEvent::MouseButtonPress, from, modifiers);
        mouse(QEvent::MouseMove, QPoint((from.x() + to.x()) / 2, (from.y() + to.y()) / 2), modifiers);
        mouse(QEvent::MouseMove, to, modifiers);
        mouse(QEvent::MouseButtonRelease, to, modifiers);
    }
    void click(QPoint at, Qt::KeyboardModifiers modifiers = Qt::NoModifier) const
    {
        mouse(QEvent::MouseButtonPress, at, modifiers);
        mouse(QEvent::MouseButtonRelease, at, modifiers);
    }
    // A key as a person presses one: to the focused widget, through the application -- where the window's
    // `ShortcutBinder` sees it first, as every chord in the product is seen.
    bool key(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier, QWidget* to = nullptr) const
    {
        QWidget* focus = to != nullptr ? to : QApplication::focusWidget();
        if (focus == nullptr) focus = view;
        QKeyEvent override(QEvent::ShortcutOverride, key, modifiers);
        override.ignore();
        QCoreApplication::sendEvent(focus, &override);
        QKeyEvent event(QEvent::KeyPress, key, modifiers);
        event.ignore();
        QCoreApplication::sendEvent(focus, &event);
        QCoreApplication::processEvents();
        return event.isAccepted();
    }
    void wait(int milliseconds) const
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < milliseconds) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    int steps() const
    {
        int count = 0;
        core::CommandJournal& j = journal();
        while (j.canUndo()) {
            REQUIRE(j.undo());
            ++count;
        }
        for (int i = 0; i < count; ++i) REQUIRE(j.redo());
        return count;
    }
};

} // namespace

// ==========================================================================================
// A-42 -- one gesture, one command
// ==========================================================================================

TEST_CASE("a drag moves the annotation by one command and one undo puts it back", "[annotoverlay][A-42]")
{
    Annotated a;
    const core::PdfRect before = a.at(10).rect;
    const QPoint from = a.onBorderOf(10);
    a.drag(from, from + QPoint(40, 0));

    CHECK(a.overlay->selection() == std::vector<AnnotationId>{AnnotationId::ofObject(10)});
    CHECK(a.steps() == 1);   // ONE command, however many moves the drag reported
    REQUIRE(a.journal().undoName());
    CHECK(a.journal().undoName()->key == QLatin1String("command.annot.move"));
    const core::PdfRect after = a.at(10).rect;
    CHECK(std::abs(after.left() - (before.left() + 40 * a.pointsPerPixel())) < 0.5);
    CHECK(after.bottom() == before.bottom());
    CHECK(a.fixture.backend.sinkFor(a.document->handle())->annotationEdits >= 1);

    REQUIRE(a.journal().undo());
    CHECK(a.at(10).rect == before);
}

TEST_CASE("a Shift drag keeps to eight directions and a Shift resize keeps the proportions", "[annotoverlay][A-42]")
{
    Annotated a;
    const core::PdfRect before = a.at(10).rect;
    const QPoint from = a.onBorderOf(10);
    // Mostly right and a little down: constrained, it is straight right.
    a.drag(from, from + QPoint(60, 7), Qt::ShiftModifier);
    CHECK(a.at(10).rect.bottom() == before.bottom());
    CHECK(a.at(10).rect.left() > before.left());
    REQUIRE(a.journal().undo());

    // The bottom-right handle, dragged out unevenly with Shift: the box grows by one factor both ways.
    a.click(from);
    REQUIRE(a.overlay->hasSelection());
    const QRectF r = a.rectOf(10);
    const QPoint handle(qRound(r.right()), qRound(r.bottom()));
    a.drag(handle, handle + QPoint(30, 4), Qt::ShiftModifier);
    CHECK(a.steps() == 1);
    REQUIRE(a.journal().undoName());
    CHECK(a.journal().undoName()->key == QLatin1String("command.annot.edit"));   // a resize is an edit
    const core::PdfRect resized = a.at(10).rect;
    const double sx = resized.size.width / before.size.width;
    const double sy = resized.size.height / before.size.height;
    CHECK(sx > 1.0);
    CHECK(std::abs(sx - sy) < 0.02);
    // The top-left corner (in PDF space: left and top) is where it was: the drag moved the opposite corner.
    CHECK(std::abs(resized.left() - before.left()) < 0.5);
    CHECK(std::abs(resized.top() - before.top()) < 0.5);
}

TEST_CASE("an Alt drag duplicates as one command and Esc during a drag changes nothing", "[annotoverlay][A-42]")
{
    Annotated a;
    const std::size_t count = a.store().size();
    const QPoint from = a.onBorderOf(10);
    a.drag(from, from + QPoint(0, 60), Qt::AltModifier);
    CHECK(a.store().size() == count + 1);
    CHECK(a.steps() == 1);
    CHECK(a.journal().undoName()->key == QLatin1String("command.annot.add"));
    CHECK(a.at(10).rect == annotatedStore().at(0).rect);   // the original did not move
    // The copy is a new annotation (D6-4): its own identity, the original's look, moved.
    const Annotation& copy = a.store().at(a.store().size() - 1);
    CHECK(copy.id.kind == AnnotationId::Kind::Created);
    CHECK(copy.subtype == AnnotationSubtype::Square);
    CHECK(copy.color == a.at(10).color);
    CHECK(copy.rect.bottom() < a.at(10).rect.bottom());
    REQUIRE(a.journal().undo());
    CHECK(a.store().size() == count);

    // ESC MID-DRAG: abandoned -- nothing constructed, nothing changed, and the journal as it was.
    const QByteArray hash = a.journal().document().modelHash();
    a.mouse(QEvent::MouseButtonPress, from);
    a.mouse(QEvent::MouseMove, from + QPoint(50, 50));
    CHECK(a.overlay->isDragging());
    CHECK(a.key(Qt::Key_Escape, Qt::NoModifier, a.view));
    CHECK_FALSE(a.overlay->isDragging());
    a.mouse(QEvent::MouseButtonRelease, from + QPoint(50, 50));
    CHECK(a.journal().document().modelHash() == hash);
    CHECK(a.steps() == 0);
}

TEST_CASE("text markup is selected by a click and a drag across it is the tool's", "[annotoverlay][D6-30]")
{
    Annotated a;
    const QRectF r = a.rectOf(12);
    const QPoint inside(qRound(r.center().x()), qRound(r.center().y()));
    a.click(inside);
    CHECK(a.overlay->selection() == std::vector<AnnotationId>{AnnotationId::ofObject(12)});
    a.key(Qt::Key_Escape, Qt::NoModifier, a.view);
    CHECK_FALSE(a.overlay->hasSelection());
    // A drag over it moves nothing: the words are not the annotation's to carry away.
    a.drag(inside, inside + QPoint(80, 0));
    CHECK(a.steps() == 0);
    CHECK_FALSE(a.overlay->hasSelection());
}

// ==========================================================================================
// A-43 -- Delete, and the flags
// ==========================================================================================

TEST_CASE("Delete removes the selection as one step and a locked annotation is neither moved nor deleted",
          "[annotoverlay][A-43][D6-27]")
{
    Annotated a;
    const std::size_t count = a.store().size();
    a.click(a.onBorderOf(10));
    REQUIRE(a.overlay->hasSelection());
    // Selected: the page is in Annotation tools, where `Delete` is the selected annotation.
    CHECK(ui::ShortcutBinder::declaredContext(a.view) == core::KeyContext::AnnotationTools);
    CHECK(a.key(Qt::Key_Delete));
    CHECK(a.store().size() == count - 1);
    CHECK_FALSE(a.overlay->hasSelection());
    CHECK(ui::ShortcutBinder::declaredContext(a.view) == core::KeyContext::Viewer);
    REQUIRE(a.journal().undo());
    CHECK(a.store().size() == count);

    // LOCKED: selected, not picked up -- a drag moves nothing and constructs nothing.
    const core::PdfRect lockedAt = a.at(11).rect;
    const QPoint locked = a.onBorderOf(11);
    a.drag(locked, locked + QPoint(40, 40));
    CHECK(a.overlay->selection() == std::vector<AnnotationId>{AnnotationId::ofObject(11)});
    CHECK(a.at(11).rect == lockedAt);
    const int stepsBefore = a.steps();
    // And `Delete` is REFUSED by key, and the status bar says why (A-39's clause, through a lock).
    a.key(Qt::Key_Delete);
    CHECK(a.steps() == stepsBefore);
    CHECK(a.store().size() == count);
    REQUIRE(a.window->statusBar() != nullptr);
    CHECK(a.window->statusBar()->message()->text().contains(QStringLiteral("locked")));

    // THE LOCK COMES OFF BY COMMAND -- the properties bar's box -- and is one undo step. The selection shows the bar
    // by itself (S7 D7-42).
    REQUIRE(a.document->propertiesBarShown());
    ui::PropertiesBar* bar = a.document->propertiesBar();
    REQUIRE(bar->subject() == ui::PropertiesBar::Subject::Selection);
    REQUIRE(bar->lockedBox()->isChecked());
    bar->lockedBox()->setChecked(false);
    CHECK_FALSE(a.at(11).hasFlag(AnnotationFlag::Locked));
    CHECK(a.journal().undoName()->key == QLatin1String("command.annot.lock"));
    a.drag(locked, locked + QPoint(40, 0));
    CHECK(a.at(11).rect.left() > lockedAt.left());
    REQUIRE(a.journal().undo());
    REQUIRE(a.journal().undo());
    CHECK(a.at(11).hasFlag(AnnotationFlag::Locked));
    CHECK(a.at(11).rect == lockedAt);
}

// ==========================================================================================
// A-44 -- a burst of nudges is one step
// ==========================================================================================

TEST_CASE("a burst of arrows is one move and arrows with nothing selected scroll", "[annotoverlay][A-44]")
{
    Annotated a;
    // Nothing selected: an arrow scrolls the page as before.
    a.view->setZoom(core::render::Zoom{4.0});
    const core::DevicePoint scrolled = a.view->controller().scroll();
    CHECK(a.key(Qt::Key_Right, Qt::NoModifier, a.view));
    CHECK(a.view->controller().scroll().x > scrolled.x);
    a.view->setZoom(core::render::Zoom{1.0});
    QCoreApplication::processEvents();

    const core::PdfRect before = a.at(10).rect;
    a.click(a.onBorderOf(10));
    REQUIRE(a.overlay->hasSelection());
    for (int i = 0; i < 10; ++i) CHECK(a.key(Qt::Key_Right, Qt::NoModifier, a.view));
    CHECK(a.steps() == 0);   // still a burst: nothing committed yet, and the preview shows where
    CHECK(a.overlay->hasPendingNudge());
    a.wait(ui::AnnotationOverlay::kNudgeSettleMs + 100);
    CHECK(a.steps() == 1);
    for (int i = 0; i < 3; ++i) CHECK(a.key(Qt::Key_Up, Qt::ControlModifier, a.view));
    a.wait(ui::AnnotationOverlay::kNudgeSettleMs + 100);
    CHECK(a.steps() == 2);

    // The plan's steps (D6-31): a point a plain arrow, a tenth with Ctrl -- up on screen is up the page.
    const core::PdfRect after = a.at(10).rect;
    CHECK(std::abs(after.left() - (before.left() + 10 * ui::AnnotationOverlay::kNudgePoints)) < 1e-6);
    CHECK(std::abs(after.bottom() - (before.bottom() + 3 * ui::AnnotationOverlay::kFineNudgePoints)) < 1e-6);
}

// ==========================================================================================
// A-45 -- one properties bar, showing the tool's defaults then the selection
// ==========================================================================================
// Stage 7 D7-42 (the user's choice, 2026-11-22) REWROTE this case: until then `Ctrl+E` toggled the bar from either
// context (D6-9). Now the bar SHOWS ITSELF while an annotation tool is armed or an annotation selected, HIDES when
// neither holds, FLOATS over the top of the page area so the page never moves under a press, and `Ctrl+E` is bound
// in neither context.

TEST_CASE("the properties bar shows itself for an armed tool and a selection and hides when there is neither",
          "[annotoverlay][A-45][D6-9][D7-42]")
{
    Annotated a;
    ui::PropertiesBar* bar = a.document->propertiesBar();
    REQUIRE(bar != nullptr);
    CHECK_FALSE(a.document->propertiesBarShown());

    // `Ctrl+E` is nothing in the Viewer now: the bar does not come.
    REQUIRE(ui::ShortcutBinder::declaredContext(a.view) == core::KeyContext::Viewer);
    (void)a.key(Qt::Key_E, Qt::ControlModifier);
    CHECK_FALSE(a.document->propertiesBarShown());

    // WHERE THE PAGE IS before the bar comes -- the bar must not move it.
    const QPoint pageOrigin = a.view->mapTo(a.window.get(), QPoint(0, 0));
    const QSize pageSize = a.view->size();

    // A tool armed: Annotation tools, and the bar shows itself, with the tool's defaults.
    CHECK(a.key(Qt::Key_H, Qt::ControlModifier | Qt::AltModifier));
    REQUIRE(a.view->tools().armedAnnotation() == ui::AnnotationToolKind::Highlight);
    CHECK(ui::ShortcutBinder::declaredContext(a.view) == core::KeyContext::AnnotationTools);
    REQUIRE(a.document->propertiesBarShown());
    CHECK(bar->subject() == ui::PropertiesBar::Subject::ToolDefaults);
    // FLOATING (D7-42): the page has not moved or shrunk, and the bar lies over its top edge, across its width.
    CHECK(a.view->mapTo(a.window.get(), QPoint(0, 0)) == pageOrigin);
    CHECK(a.view->size() == pageSize);
    const QRect barRect(bar->mapTo(a.window.get(), QPoint(0, 0)), bar->size());
    const QRect pageRect(pageOrigin, pageSize);
    CHECK(barRect.top() == pageRect.top());
    CHECK(barRect.left() <= pageRect.left());
    CHECK(barRect.right() >= pageRect.right());
    CHECK(barRect.height() > 0);
    CHECK(barRect.height() < pageRect.height() / 2);
    CHECK(bar->isVisible());
    // `Ctrl+E` in Annotation tools is nothing either: the bar stays.
    (void)a.key(Qt::Key_E, Qt::ControlModifier);
    CHECK(a.document->propertiesBarShown());
    // Changing a tool's property is the session's and constructs nothing (since T8 a session CHANGE over the
    // settings family, `ui/viewer/ToolDefaults`).
    bar->opacityBox()->setValue(40);
    REQUIRE(ui::sessionToolChange(ui::AnnotationToolKind::Highlight));
    CHECK(ui::sessionToolChange(ui::AnnotationToolKind::Highlight)->opacity == 0.4);
    CHECK(a.steps() == 0);
    ui::clearSessionToolChanges();   // the session is shared

    // A selection: the bar shows it, and a colour is ONE `SetAnnotationAppearance`.
    a.click(a.onBorderOf(10));
    REQUIRE(a.overlay->hasSelection());
    CHECK(a.document->propertiesBarShown());
    CHECK(bar->subject() == ui::PropertiesBar::Subject::Selection);
    bar->colourBox()->setCurrentIndex(6);   // blue
    CHECK(a.steps() == 1);
    CHECK(a.journal().undoName()->key == QLatin1String("command.annot.setAppearance"));
    CHECK(a.at(10).color == std::vector<double>{0.0, 0.0, 1.0});

    // ITS TEXT, by `Enter` in the field: ONE `EditAnnotation`.
    bar->textField()->setFocus();
    bar->textField()->setText(QStringLiteral("Mind the margin"));
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(bar->textField(), &enter);
    CHECK(a.at(10).contents == QStringLiteral("Mind the margin"));
    CHECK(a.journal().undoName()->key == QLatin1String("command.annot.edit"));

    // The selection cleared with the tool still armed: the bar stays, back on the tool's defaults.
    a.overlay->select({});
    QCoreApplication::processEvents();
    REQUIRE_FALSE(a.overlay->hasSelection());
    CHECK(a.document->propertiesBarShown());
    CHECK(bar->subject() == ui::PropertiesBar::Subject::ToolDefaults);

    // And the tool put away with nothing selected: NOTHING TO SHOW, so the bar goes -- and the focus it held goes
    // back to the page, not on to whatever follows in the tab chain.
    // A control of the tool's defaults has the focus (its text field is not one of them); the page's `Esc` -- sent to
    // the page, as a person's would be after a click there -- puts the tool away.
    REQUIRE(bar->opacityBox()->isEnabled());
    bar->opacityBox()->setFocus();
    QCoreApplication::processEvents();
    REQUIRE(bar->isAncestorOf(QApplication::focusWidget()));
    CHECK(a.key(Qt::Key_Escape, Qt::NoModifier, a.view));
    REQUIRE_FALSE(a.view->tools().armedAnnotation().has_value());
    CHECK_FALSE(a.document->propertiesBarShown());
    CHECK(QApplication::focusWidget() == a.view);
    CHECK(a.view->mapTo(a.window.get(), QPoint(0, 0)) == pageOrigin);

    // A selection with no tool armed shows it again.
    a.click(a.onBorderOf(10));
    REQUIRE(a.overlay->hasSelection());
    CHECK(a.document->propertiesBarShown());
    CHECK(bar->subject() == ui::PropertiesBar::Subject::Selection);
    a.overlay->select({});
    QCoreApplication::processEvents();
    CHECK_FALSE(a.document->propertiesBarShown());
}

// ==========================================================================================
// A-46 -- Esc returns to the Selection tool, and every other Esc reaches its widget
// ==========================================================================================

TEST_CASE("Esc puts an annotation tool away and every widget that owns Esc keeps it", "[annotoverlay][A-46][D6-9]")
{
    Annotated a;
    CHECK(a.key(Qt::Key_R, Qt::ControlModifier | Qt::AltModifier));
    REQUIRE(a.view->tools().armed() == ui::ToolKind::Annotate);
    CHECK(a.key(Qt::Key_Escape, Qt::NoModifier, a.view));
    CHECK(a.view->tools().armed() == ui::ToolKind::Select);
    CHECK(ui::ShortcutBinder::declaredContext(a.view) == core::KeyContext::Viewer);
    // `edit.cancel` is STILL not registered (Stage 4's I-06): nothing in the shell consumed the key above.
    CHECK_FALSE(a.fixture.actions.isRegistered(core::ActionId::EditCancel));

    // The properties bar's text field: its `Esc` puts its text back, and is its own.
    a.click(a.onBorderOf(10));
    REQUIRE(a.document->propertiesBarShown());   // the selection shows it (S7 D7-42)
    QLineEdit* field = a.document->propertiesBar()->textField();
    field->setFocus();
    field->setText(QStringLiteral("typed, then thought better of"));
    CHECK(a.key(Qt::Key_Escape, Qt::NoModifier, field));
    CHECK(field->text().isEmpty());
    CHECK(a.overlay->hasSelection());   // the page's Esc did not run: the selection is still there
    CHECK(a.steps() == 0);

    // The tool finder's: its result list goes, its query stays, and the annotation stays selected.
    ui::ToolFinder* finder = a.window->toolFinder();
    REQUIRE(finder != nullptr);
    finder->focusSearchBox();
    finder->searchBox()->setText(QStringLiteral("zoom"));
    QCoreApplication::processEvents();
    REQUIRE(finder->resultsVisible());
    a.key(Qt::Key_Escape, Qt::NoModifier, finder->searchBox());
    CHECK_FALSE(finder->resultsVisible());
    CHECK(finder->searchBox()->text() == QStringLiteral("zoom"));
    CHECK(a.overlay->hasSelection());

    // The find bar's: it closes the bar, and the annotation stays selected.
    ui::FindReplaceBar* find = a.document->findBar();
    find->open();
    QCoreApplication::processEvents();
    REQUIRE(find->isOpen());
    QWidget* findFocus = QApplication::focusWidget();
    REQUIRE(findFocus != nullptr);
    a.key(Qt::Key_Escape, Qt::NoModifier, findFocus);
    CHECK_FALSE(find->isOpen());
    CHECK(a.overlay->hasSelection());
}

// ==========================================================================================
// A-47 -- pop-ups are never a tile and never a command
// ==========================================================================================

TEST_CASE("a note's pop-up opens moves and closes as view state under each behaviour", "[annotoverlay][A-47][D6-28]")
{
    Annotated a;
    const QByteArray hash = a.journal().document().modelHash();
    const std::vector<core::render::RenderRequest> tilesBefore = a.view->tiles().heldRequests();
    const QRectF note = a.rectOf(13);
    const QPoint onNote(qRound(note.center().x()), qRound(note.center().y()));

    // Never: nothing shows by itself, not on hover.
    a.overlay->setPopupBehaviour(ui::AnnotationOverlay::PopupBehaviour::Never);
    a.mouse(QEvent::MouseMove, onNote);
    CHECK_FALSE(a.overlay->isPopupShown(AnnotationId::ofObject(13)));
    // On hover: it shows while the pointer is over the note.
    a.overlay->setPopupBehaviour(ui::AnnotationOverlay::PopupBehaviour::OnHover);
    a.overlay->hover(a.view->annotationViewport(), onNote);
    CHECK(a.overlay->isPopupShown(AnnotationId::ofObject(13)));
    a.overlay->hover(a.view->annotationViewport(), std::nullopt);
    CHECK_FALSE(a.overlay->isPopupShown(AnnotationId::ofObject(13)));
    // Always: every note's.
    a.overlay->setPopupBehaviour(ui::AnnotationOverlay::PopupBehaviour::Always);
    CHECK(a.overlay->isPopupShown(AnnotationId::ofObject(13)));
    CHECK_FALSE(a.overlay->isPopupShown(AnnotationId::ofObject(10)));   // a rectangle with no text has none (I-34)

    // A CLICK opens it under any behaviour (I-34; a double click until then); dragging its title moves it; its cross
    // closes it.
    a.overlay->setPopupBehaviour(ui::AnnotationOverlay::PopupBehaviour::Never);
    a.click(onNote);
    REQUIRE(a.overlay->isPopupShown(AnnotationId::ofObject(13)));
    const QRectF shown = *a.overlay->popupRect(a.view->annotationViewport(), AnnotationId::ofObject(13));
    const QPoint title(qRound(shown.left() + 20), qRound(shown.top() + 8));
    a.drag(title, title + QPoint(30, 25));
    const QRectF moved = *a.overlay->popupRect(a.view->annotationViewport(), AnnotationId::ofObject(13));
    CHECK(moved.left() == shown.left() + 30);
    CHECK(moved.top() == shown.top() + 25);
    a.click(QPoint(qRound(moved.right() - 10), qRound(moved.top() + 10)));
    CHECK_FALSE(a.overlay->isPopupShown(AnnotationId::ofObject(13)));

    // NOT A COMMAND AND NOT A TILE: the model, the history and every tile request as they were.
    CHECK(a.journal().document().modelHash() == hash);
    CHECK(a.steps() == 0);
    CHECK(a.view->tiles().heldRequests() == tilesBefore);
}

// ==========================================================================================
// S6 guide I-26 -- a caret's pop-up, as a note's
// ==========================================================================================
// M-02's preparation, 2026-10-20: a caret's text -- the words a person inserted -- could be read only in the Comments
// pane and the properties bar, while Acrobat shows it on hover; the user asked for a caret to behave as a note does.
// NOT COVERED (convention 19): the pop-up's paint -- `isPopupShown` and `popupRect` are what `paint` reads.

TEST_CASE("a caret's pop-up shows its inserted text under each behaviour as a note's does", "[annotoverlay][I-26][D6-28]")
{
    Annotated a(true);
    const QByteArray hash = a.journal().document().modelHash();
    const AnnotationId caret = AnnotationId::ofObject(14);
    REQUIRE(a.at(14).subtype == AnnotationSubtype::Caret);
    const QRectF mark = a.rectOf(14);
    const QPoint onCaret(qRound(mark.center().x()), qRound(mark.center().y()));
    const QPoint away(qRound(mark.center().x()), qRound(mark.center().y() + 80));

    // Never: nothing on hover.
    a.overlay->setPopupBehaviour(ui::AnnotationOverlay::PopupBehaviour::Never);
    a.hoverAt(onCaret);
    CHECK_FALSE(a.overlay->isPopupShown(caret));
    // On hover, through the page's own mouse moves: it shows over the caret and goes when the pointer leaves.
    a.overlay->setPopupBehaviour(ui::AnnotationOverlay::PopupBehaviour::OnHover);
    a.hoverAt(onCaret);
    CHECK(a.overlay->isPopupShown(caret));
    const std::optional<QRectF> shown = a.overlay->popupRect(a.view->annotationViewport(), caret);
    REQUIRE(shown);
    CHECK(shown->left() >= mark.right());   // beside the caret, where a note's opens when it has no Popup
    a.hoverAt(away);
    CHECK_FALSE(a.overlay->isPopupShown(caret));
    // Always: the caret's and the note's, and still not the rectangle's or the highlight's.
    a.overlay->setPopupBehaviour(ui::AnnotationOverlay::PopupBehaviour::Always);
    CHECK(a.overlay->isPopupShown(caret));
    CHECK(a.overlay->isPopupShown(AnnotationId::ofObject(13)));
    CHECK_FALSE(a.overlay->isPopupShown(AnnotationId::ofObject(10)));
    CHECK_FALSE(a.overlay->isPopupShown(AnnotationId::ofObject(12)));

    // A click opens it under Never (I-34), and its cross closes it -- as a note's (A-47).
    a.overlay->setPopupBehaviour(ui::AnnotationOverlay::PopupBehaviour::Never);
    a.click(onCaret);
    REQUIRE(a.overlay->isPopupShown(caret));
    const QRectF pinned = *a.overlay->popupRect(a.view->annotationViewport(), caret);
    a.click(QPoint(qRound(pinned.right() - 10), qRound(pinned.top() + 10)));
    CHECK_FALSE(a.overlay->isPopupShown(caret));

    // View state: no command, no byte.
    CHECK(a.journal().document().modelHash() == hash);
    CHECK(a.steps() == 0);
}

// ==========================================================================================
// S6 guide I-29 -- a pop-up is its thread's, and a reply is made from its foot
// ==========================================================================================
// M-04's re-walk, 2026-10-20: a reply to a note sits at the note's own rectangle with the same icon -- Acrobat's and
// `core::newReply`'s alike -- so the pointer on the note reached the reply's pop-up alone and the note's text could not
// be read on the page. The user asked for one pop-up for the thread, scrolling when it is long, with a reply button.
// NOT COVERED (convention 19): the paint -- `popupThread`, `popupRect`, `replyButtonRect` and `popupScroll` are what
// `paint` reads; and the click and the wheel under a real pointer: both are sent to the viewport.

TEST_CASE("a note's pop-up is its thread's and scrolls and a reply is made from its foot", "[annotoverlay][I-29][D6-28]")
{
    Annotated a;
    const AnnotationId note = AnnotationId::ofObject(13);
    const auto view = [&a] { return a.view->annotationViewport(); };

    // A REPLY OVER THE NOTE -- made by the pop-up's own path, so at the note's rectangle -- and a STATUS, hidden.
    REQUIRE(a.overlay->reply(view(), note, QStringLiteral("I checked it")));
    REQUIRE(a.journal().run(std::make_unique<core::SetAnnotationStatusCommand>(std::vector<Annotation>{
        core::newStateReply(a.at(13), QStringLiteral("Review"), QStringLiteral("Accepted"), QStringLiteral("Ana"), 1791590400)})));
    std::vector<std::size_t> replies = a.store().replies(*a.store().findObject(13));
    REQUIRE(replies.size() == 1);
    const Annotation reply = a.store().at(replies.front());
    CHECK(reply.rect == a.at(13).rect);   // over the note's icon: the case the issue is
    CHECK(reply.contents == QStringLiteral("I checked it"));
    CHECK(reply.author == a.overlay->author());
    CHECK(a.steps() == 2);
    // Nothing for white space: no command.
    REQUIRE(a.overlay->reply(view(), note, QStringLiteral("  \n ")));
    CHECK(a.steps() == 2);

    // HOVER where both icons are: the topmost is the reply, and the pop-up is the NOTE's, listing the thread -- the
    // status reply not in it.
    const QRectF icon = a.rectOf(13);
    const QPoint onNote(qRound(icon.center().x()), qRound(icon.center().y()));
    REQUIRE(a.overlay->annotationAt(view(), onNote) == std::optional<AnnotationId>(reply.id));
    a.overlay->setPopupBehaviour(ui::AnnotationOverlay::PopupBehaviour::OnHover);
    a.hoverAt(onNote);
    CHECK(a.overlay->isPopupShown(note));
    CHECK_FALSE(a.overlay->isPopupShown(reply.id));
    CHECK(a.overlay->popupThread(note) == std::vector<AnnotationId>{note, reply.id});
    CHECK(a.overlay->popupThread(reply.id) == std::vector<AnnotationId>{note, reply.id});
    // Always: ONE pop-up for the thread, the note's.
    a.overlay->setPopupBehaviour(ui::AnnotationOverlay::PopupBehaviour::Always);
    CHECK(a.overlay->isPopupShown(note));
    CHECK_FALSE(a.overlay->isPopupShown(reply.id));
    // A click on the reply opens the note's under Never (I-34).
    a.overlay->setPopupBehaviour(ui::AnnotationOverlay::PopupBehaviour::Never);
    a.click(onNote);
    REQUIRE(a.overlay->isPopupShown(note));

    // THE REPLY BUTTON, through the page: an editor under the pop-up, the pop-up kept open; `Enter` makes ONE reply to
    // the thread's root; `Esc` makes nothing.
    const QRectF shown = *a.overlay->popupRect(view(), note);
    const std::optional<QRectF> button = a.overlay->replyButtonRect(view(), note);
    REQUIRE(button);
    CHECK(shown.contains(*button));
    CHECK(button->bottom() > shown.center().y());   // at its foot
    a.click(button->center().toPoint());
    ui::AnnotationTextEditor* editor = a.view->annotationTextEditor();
    REQUIRE(editor != nullptr);
    // Beside the thread it answers -- under it, or above it where the pane has no room below -- never over it.
    INFO("pop-up " << shown.top() << ".." << shown.bottom() << ", editor " << editor->geometry().top() << ".."
                   << editor->geometry().bottom() << ", pane " << a.view->viewport()->height());
    CHECK_FALSE(QRectF(editor->geometry()).intersects(shown));
    CHECK(editor->geometry().left() == qRound(shown.left()));
    CHECK(a.overlay->isPopupShown(note));
    editor->setPlainText(QStringLiteral("Thanks"));
    a.key(Qt::Key_Return, Qt::NoModifier, editor);
    CHECK(a.steps() == 3);
    replies = a.store().replies(*a.store().findObject(13));
    REQUIRE(replies.size() == 2);
    CHECK(a.store().at(replies.back()).contents == QStringLiteral("Thanks"));
    CHECK(a.overlay->popupThread(note).size() == 3);
    CHECK(a.overlay->isPopupShown(note));
    a.click(a.overlay->replyButtonRect(view(), note)->center().toPoint());
    REQUIRE(a.view->annotationTextEditor() != nullptr);
    a.view->annotationTextEditor()->setPlainText(QStringLiteral("never sent"));
    a.key(Qt::Key_Escape, Qt::NoModifier, a.view->annotationTextEditor());
    CHECK(a.steps() == 3);

    // A LONG THREAD grows to `kPopupMaxShare` of the pane and scrolls under the wheel; the page does not move under it.
    QString longText;
    for (int line = 1; line <= 80; ++line) longText += QStringLiteral("Line %1 of a long reply.\n").arg(line);
    REQUIRE(a.overlay->reply(view(), note, longText));
    const QRectF tall = *a.overlay->popupRect(view(), note);
    const double paneHeight = view().visible.size.height / view().dpr;
    CHECK(tall.height() > shown.height());
    CHECK(tall.height() <= paneHeight * ui::AnnotationOverlay::kPopupMaxShare + 1.0);
    const auto wheel = [&a](QPoint at, int delta) {
        QWheelEvent event(QPointF(at), QPointF(a.view->viewport()->mapToGlobal(at)), QPoint(), QPoint(0, delta),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(a.view->viewport(), &event);
        QCoreApplication::processEvents();
    };
    const double pageTop = view().visible.top();
    const QPoint inBody(qRound(tall.center().x()), qRound(tall.center().y()));
    CHECK(a.overlay->popupScroll(note) == 0.0);
    wheel(inBody, -120);
    const double once = a.overlay->popupScroll(note);
    CHECK(once > 0.0);
    CHECK(view().visible.top() == pageTop);
    for (int notch = 0; notch < 200; ++notch) wheel(inBody, -120);
    const double end = a.overlay->popupScroll(note);
    CHECK(end > once);
    wheel(inBody, -120);
    CHECK(a.overlay->popupScroll(note) == end);   // clamped at the thread's end
    wheel(inBody, 120);
    CHECK(a.overlay->popupScroll(note) < end);
    CHECK(view().visible.top() == pageTop);
    // The control: off the pop-up, the same wheel is the page's.
    wheel(QPoint(qRound(tall.left()) - 120, inBody.y()), -120);
    CHECK(view().visible.top() != pageTop);
}

// ==========================================================================================
// S6 guide I-34 -- every comment with text has a pop-up, and one click opens it
// ==========================================================================================
// After M-05, 2026-10-22: a highlight's, a shape's and a stamp's text could be read only in the Comments pane, and a
// pop-up opened by a double click. The user asked for one click to open any comment's pop-up -- typed text's excepted,
// its text being on the page -- and a press anywhere else to close it.
// NOT COVERED (convention 19): the paint, `(Empty)` included -- `isPopupShown`, `popupRect` and `popupThread` are what
// `paint` reads; and a press under a real pointer: events are sent to the viewport.

TEST_CASE("one click opens any comment's pop-up and a press anywhere else on the page closes it", "[annotoverlay][I-34][D6-28]")
{
    Annotated a;
    const auto view = [&a] { return a.view->annotationViewport(); };
    const AnnotationId square = AnnotationId::ofObject(10);
    const AnnotationId highlight = AnnotationId::ofObject(12);
    const AnnotationId note = AnnotationId::ofObject(13);
    a.overlay->setPopupBehaviour(ui::AnnotationOverlay::PopupBehaviour::Never);   // a click asks, whatever this says

    // NO TEXT, NO POP-UP: the square and the highlight as the fixture has them -- a click selects and opens nothing.
    CHECK_FALSE(a.overlay->hasPopup(square));
    CHECK_FALSE(a.overlay->hasPopup(highlight));
    a.click(a.onBorderOf(10));
    CHECK(a.overlay->selection() == std::vector<AnnotationId>{square});
    CHECK_FALSE(a.overlay->openedPopup());

    // GIVEN TEXT, each kind has one.
    Annotation boxed = a.at(10);
    boxed.contents = QStringLiteral("Is this box right?");
    Annotation marked = a.at(12);
    marked.contents = QStringLiteral("Source for this?");
    REQUIRE(a.journal().run(std::make_unique<core::EditAnnotationCommand>(std::vector<Annotation>{boxed, marked})));
    CHECK(a.overlay->hasPopup(square));
    CHECK(a.overlay->hasPopup(highlight));

    // ONE CLICK on the highlight -- text markup, which opens at the release that makes it a click.
    const QRectF band = a.rectOf(12);
    const QPoint onHighlight(qRound(band.center().x()), qRound(band.center().y()));
    a.click(onHighlight);
    CHECK(a.overlay->selection() == std::vector<AnnotationId>{highlight});
    CHECK(a.overlay->openedPopup() == std::optional<AnnotationId>(highlight));
    CHECK(a.overlay->isPopupShown(highlight));
    // A drag over the highlight's words is the tool's, a text selection, and opens nothing -- the one open goes.
    a.drag(onHighlight, onHighlight + QPoint(60, 0));
    CHECK_FALSE(a.overlay->openedPopup());

    // ONE AT A TIME: the square's, then the note's in its place; a second click on the note leaves it open (a double
    // click no longer toggles it).
    a.click(a.onBorderOf(10));
    CHECK(a.overlay->openedPopup() == std::optional<AnnotationId>(square));
    const QRectF icon = a.rectOf(13);
    const QPoint onNote(qRound(icon.center().x()), qRound(icon.center().y()));
    a.click(onNote);
    CHECK(a.overlay->openedPopup() == std::optional<AnnotationId>(note));
    CHECK_FALSE(a.overlay->isPopupShown(square));
    a.mouse(QEvent::MouseButtonDblClick, onNote);
    a.mouse(QEvent::MouseButtonRelease, onNote);
    CHECK(a.overlay->isPopupShown(note));

    // A PRESS ON ITS POP-UP keeps it; a press where nothing is closes it, and lets the selection go.
    const QRectF shown = *a.overlay->popupRect(view(), note);
    a.click(QPoint(qRound(shown.left() + 30), qRound(shown.center().y())));
    CHECK(a.overlay->isPopupShown(note));
    const QPoint nowhere(qRound(icon.center().x()), qRound(icon.bottom() + 150));
    REQUIRE_FALSE(a.overlay->annotationAt(view(), nowhere));
    a.click(nowhere);
    CHECK_FALSE(a.overlay->openedPopup());
    CHECK_FALSE(a.overlay->isPopupShown(note));
    CHECK_FALSE(a.overlay->hasSelection());

    // WITH ANOTHER TOOL -- the hand, which the overlay never sees: a press off the pop-up still closes it, one on it not.
    REQUIRE(a.overlay->openPopup(note));
    a.view->tools().arm(ui::ToolKind::Hand);
    const QRectF held = *a.overlay->popupRect(view(), note);
    a.click(QPoint(qRound(held.left() + 30), qRound(held.center().y())));
    CHECK(a.overlay->isPopupShown(note));
    a.click(nowhere);
    CHECK_FALSE(a.overlay->openedPopup());
    a.view->tools().arm(ui::ToolKind::Select);

    // TYPED TEXT HAS NONE -- its text is on the page -- and a REPLY WITH TEXT gives an empty comment its thread's.
    Annotation typed = core::newAnnotation(AnnotationSubtype::FreeText, 0, QStringLiteral("Ana"), 1791590400);
    typed.rect = box(400, 100, 500, 140);
    typed.contents = QStringLiteral("typed on the page");
    REQUIRE(a.journal().run(std::make_unique<core::AddAnnotationCommand>(std::vector<Annotation>{typed})));
    CHECK_FALSE(a.overlay->hasPopup(typed.id));
    Annotation emptied = a.at(10);
    emptied.contents.clear();
    REQUIRE(a.journal().run(std::make_unique<core::EditAnnotationCommand>(std::vector<Annotation>{emptied})));
    CHECK_FALSE(a.overlay->hasPopup(square));
    REQUIRE(a.overlay->reply(view(), square, QStringLiteral("It is.")));
    CHECK(a.overlay->hasPopup(square));
    REQUIRE(a.overlay->openPopup(square));
    CHECK(a.overlay->popupThread(square).size() == 2);
    // A comment that loses the last of its text closes its pop-up.
    REQUIRE(a.journal().undo());   // the reply
    CHECK_FALSE(a.overlay->openedPopup());

    // A REPLACEMENT: a click on its strikeout opens its CARET's pop-up, the words put in (a group member is its head's).
    Annotation caret = core::newAnnotation(AnnotationSubtype::Caret, 0, QStringLiteral("Ana"), 1791590400);
    caret.rect = box(400, 300, 412, 312);
    caret.contents = QStringLiteral("the new words");
    Annotation struck = core::newAnnotation(AnnotationSubtype::StrikeOut, 0, QStringLiteral("Ana"), 1791590400);
    struck.rect = box(300, 300, 400, 316);
    struck.quadPoints = {300, 316, 400, 316, 300, 300, 400, 300};
    struck.inReplyTo = caret.id;
    struck.replyType = core::ReplyType::Group;
    REQUIRE(a.journal().run(std::make_unique<core::AddAnnotationCommand>(std::vector<Annotation>{caret, struck})));
    CHECK(a.overlay->popupOwner(struck.id) == std::optional<AnnotationId>(caret.id));
    const std::optional<QRectF> struckAt = ui::AnnotationOverlay::widgetRectOf(view(), 0, struck.rect);
    REQUIRE(struckAt);
    a.click(QPoint(qRound(struckAt->center().x()), qRound(struckAt->center().y())));
    CHECK(a.overlay->openedPopup() == std::optional<AnnotationId>(caret.id));

    // HIDDEN: none, whatever its text (D6-27).
    Annotation hidden = a.at(13);
    hidden.flags |= AnnotationFlag::Hidden;
    REQUIRE(a.journal().run(std::make_unique<core::EditAnnotationCommand>(std::vector<Annotation>{hidden})));
    CHECK_FALSE(a.overlay->hasPopup(note));
}

// ==========================================================================================
// A-39's last clause -- an edit the show step refuses is said in the status bar
// ==========================================================================================

TEST_CASE("an edit the engine cannot be shown is refused and the status bar says so", "[annotoverlay][A-39]")
{
    Annotated a;
    a.fixture.backend.failShows = true;
    const core::PdfRect before = a.at(10).rect;
    const QPoint from = a.onBorderOf(10);
    a.drag(from, from + QPoint(40, 0));
    CHECK(a.at(10).rect == before);
    CHECK(a.steps() == 0);
    REQUIRE(a.window->statusBar() != nullptr);
    const QString said = a.window->statusBar()->message()->text();
    INFO(said.toStdString());
    CHECK_FALSE(said.isEmpty());
    CHECK_FALSE(said.contains(QStringLiteral("error.")));   // words, never a key
    a.fixture.backend.failShows = false;
    a.drag(from, from + QPoint(40, 0));   // the control: unrefused, the same drag moves it
    CHECK(a.at(10).rect != before);
}

// Stage 8 guide I-16: AN EDIT LANDED WHILE ITS PAGE'S TILE WAS BEING DRAWN, and another after it. The tile the engine was
// drawing shows the first, not the second: the view puts it up in place of the older one it held, and keeps asking for the
// newest. Until then it was dropped, and a stroke every 100 ms on a page whose tile takes 30 to 80 showed nothing new until
// the strokes stopped. The fake engine holds page 1's tiles until the case lets one through (`ShellFixture.h`).
TEST_CASE("an edit made while its page is drawn reaches the screen before the next edit's tile does", "[annotoverlay][S8-I-16]")
{
    Annotated a;
    a.fixture.pumpTiles();
    const ui::TilePresenter& tiles = a.view->tiles();
    REQUIRE(tiles.heldTileCount() > 0);
    core::render::RenderScheduler& scheduler = a.fixture.renderScheduler;
    struct Release {
        ~Release() { uitest::fakeHeldPage.store(-1); }
    } release;
    uitest::fakeHeldPasses.store(0);
    uitest::fakeHeldPage.store(0);

    const auto square = [&](double x) {
        Annotation drawn = core::newAnnotation(AnnotationSubtype::Square, 0, QStringLiteral("Ana"), 1791590400);
        drawn.rect = box(x, 600, x + 40, 640);
        drawn.color = {1, 0, 0};
        REQUIRE(a.journal().run(std::make_unique<core::AddAnnotationCommand>(std::vector<Annotation>{drawn})));
        QCoreApplication::processEvents();
    };
    const auto until = [&](const std::function<bool()>& done) {
        for (int i = 0; i < 2000 && !done(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            QCoreApplication::processEvents();
        }
        return done();
    };

    square(100);
    const core::Revision first = a.journal().revision();
    REQUIRE(until([] { return uitest::fakeHeldWaiting.load() == 1; }));   // its tile, in the engine
    square(200);                                                           // ... and the next edit lands
    REQUIRE(a.journal().revision() != first);
    const long long before = scheduler.stats().droppedSuperseded;
    uitest::fakeHeldPasses.store(1);                                       // the first edit's tile, and no other
    REQUIRE(until([&] { return scheduler.stats().droppedSuperseded > before && uitest::fakeHeldWaiting.load() == 1; }));
    scheduler.deliverReady();

    CHECK(scheduler.stats().deliveredOutdated == 1);
    bool shown = false;
    for (const core::render::RenderRequest& request : tiles.staleRequests())
        shown = shown || (request.pageIndex == 0 && request.revision == first);
    CHECK(shown);
    a.view->viewport()->repaint();
    CHECK(tiles.lastPaint().staleDrawn > 0);

    // And the newest arrives in its turn, and replaces it.
    uitest::fakeHeldPage.store(-1);
    a.fixture.pumpTiles();
    CHECK(tiles.staleTileCount() == 0);
}

// Stage 8 guide I-16, ITS OTHER HALF: AN EDIT THAT DOES NOT REACH A TILE THE ENGINE IS DRAWING. The view cancels every
// tile it waits for at each revision and asks again at once; the scheduler had kept that tile for the new revision, and
// the cancel threw it away -- so it was drawn again from the start, and on a page whose tile took longer than the time
// between two strokes, the edited row never finished. Now the ask takes the job back. The fake engine lets ONE of page
// 1's tiles through (`ShellFixture.h`): a second job for it would wait there, and the view would never see it.
TEST_CASE("an edit on another page while a page is drawn does not make the view draw it again", "[annotoverlay][S8-I-16]")
{
    Annotated a;
    a.fixture.pumpTiles();
    const ui::TilePresenter& tiles = a.view->tiles();
    REQUIRE(tiles.heldTileCount() > 0);
    core::render::RenderScheduler& scheduler = a.fixture.renderScheduler;
    struct Release {
        ~Release() { uitest::fakeHeldPage.store(-1); }
    } release;
    uitest::fakeHeldPasses.store(0);
    uitest::fakeHeldPage.store(0);

    const auto square = [&](int page, double x) {
        Annotation drawn = core::newAnnotation(AnnotationSubtype::Square, page, QStringLiteral("Ana"), 1791590400);
        drawn.rect = box(x, 600, x + 40, 640);
        drawn.color = {1, 0, 0};
        REQUIRE(a.journal().run(std::make_unique<core::AddAnnotationCommand>(std::vector<Annotation>{drawn})));
        QCoreApplication::processEvents();
    };
    const auto until = [&](const std::function<bool()>& done) {
        for (int i = 0; i < 2000 && !done(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            QCoreApplication::processEvents();
        }
        return done();
    };

    const auto entered = [](const core::render::TileRect& tile) {
        const std::lock_guard<std::mutex> lock(uitest::fakeHeldMutex);
        return std::count(uitest::fakeHeldEntered.begin(), uitest::fakeHeldEntered.end(), tile);
    };
    {
        const std::lock_guard<std::mutex> lock(uitest::fakeHeldMutex);
        uitest::fakeHeldEntered.clear();
    }

    square(0, 100);                                                        // page 1's tile, asked for again ...
    REQUIRE(until([] { return uitest::fakeHeldWaiting.load() == 1; }));   // ... and in the engine
    core::render::TileRect drawing;
    {
        const std::lock_guard<std::mutex> lock(uitest::fakeHeldMutex);
        REQUIRE(uitest::fakeHeldEntered.size() == 1);
        drawing = uitest::fakeHeldEntered.front();
    }
    const long long revivedBefore = scheduler.stats().revived;
    square(1, 100);                                                        // an edit on page 2 lands
    CHECK(scheduler.stats().revived > revivedBefore);                      // the view's ask took the job back
    uitest::fakeHeldPasses.store(1);                                       // that one tile through
    REQUIRE(until([] { return uitest::fakeHeldPasses.load() == 0; }));
    for (int i = 0; i < 200; ++i) {   // time for a second job of it, were there one, to reach the engine
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        scheduler.deliverReady();
        QCoreApplication::processEvents();
    }

    // Drawn ONCE: before, the view's cancel let it finish for nobody and its ask was a job of its own, drawn again.
    CHECK(entered(drawing) == 1);
    CHECK(scheduler.stats().deliveredOutdated == 0);

    // And everything else of page 1 through, and nothing superseded left on screen.
    uitest::fakeHeldPage.store(-1);
    a.fixture.pumpTiles();
    CHECK(tiles.staleTileCount() == 0);
}
