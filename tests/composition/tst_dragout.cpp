// tst_dragout -- Stage 8 T19 (`Stage8-SaveExport-Plan.md` D8-31): dragging the selection out of the window, through the
// product's own composition and engine. Guide cases A-101 and A-102 (`Stage8-SaveExport-Testing-Guide.md` §5.21).
//
// A-101: what each drag offers is what a COPY of the same selection put on the clipboard, flavour by flavour -- a text
// selection, a column, a table, a snapshot and the thumbnails -- offered as a copy; the thumbnails' PDF made only when a
// target asks for it, opening with the identities of the pages dragged; the document changed by nothing; and a document
// that forbids copying starts no drag. A-102: a press inside a selection is Stage 5's press -- a click, a one-pixel move, a
// `Shift`+click, a double click -- graded against the same gesture made on the selection directly, and a drag starts only
// past the platform's distance, from inside a selection, never from a pointer that is selecting.
//
// WHAT IT DOES NOT COVER (convention 19):
// * **The platform's drag.** `QDrag::exec` is a nested loop an offscreen case cannot drive, so every drag here reaches
//   `ui::selectiondrag::run` and a RUNNER installed in its place plays the target: it is given the data exactly as `exec`
//   would be. Windows' conversion of each flavour (CF_HTML, CF_DIB, CF_HDROP) and what Word, Excel, PowerPoint and
//   Explorer make of them are M-11's.
// * **The thumbnails' press and move.** The pane's data is taken from `ThumbnailsPane::dragData`, which its mouse move
//   hands to `run` (Stage 7's `tests/ui/tst_thumbnailsedit.cpp` drives the pane's drops); so "a copy, never a move" is
//   graded for the thumbnails as the source unchanged -- the pane offers a move for its own reordering, and never reads
//   what a target outside did.

#include <catch2/catch_test_macros.hpp>

#include "AnnotProduct.h"
#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/CopiedPages.h"
#include "core/text/PageTextModel.h"
#include "core/text/TextSelection.h"
#include "ui/panes/ThumbnailsPane.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/StatusBar.h"
#include "ui/viewer/SelectionDrag.h"
#include "ui/viewer/SelectionOverlay.h"
#include "ui/viewer/ToolController.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QStyleHints>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <tuple>

using namespace rawpage;
using annot_product::Product;
using core::ActionId;

namespace {

QString attachmentsOf(const QString& scratch)
{
    return QDir(scratch).filePath(QStringLiteral("attachments"));
}

// The product with a session folder in its scratch directory -- where a thumbnails drag's file is made.
std::unique_ptr<Product> product()
{
    return std::make_unique<Product>([](app::CompositionRoot::Options& options, const QString& scratch) {
        options.attachmentRoot = attachmentsOf(scratch);
    });
}

int dragDistance()
{
    return QGuiApplication::styleHints()->startDragDistance();
}

// Long enough that the next press is not the next click of the last one (`PageView`'s counter).
void apart()
{
    const int interval = QGuiApplication::styleHints()->mouseDoubleClickInterval() + 60;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < interval) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
}

void mouse(ui::PageView& view, QEvent::Type type, QPoint pos, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
{
    const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
    const Qt::MouseButtons buttons = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
    QMouseEvent event(type, QPointF(pos), view.viewport()->mapToGlobal(QPointF(pos)), button, buttons, modifiers);
    QCoreApplication::sendEvent(view.viewport(), &event);
    QCoreApplication::processEvents();
}

// Every format of `data` with its bytes -- what a target reading it would read.
std::map<QString, QByteArray> flavours(const QMimeData& data)
{
    std::map<QString, QByteArray> out;
    for (const QString& format : data.formats()) out[format] = data.data(format);
    return out;
}

std::map<QString, QByteArray> clipboardFlavours()
{
    const QMimeData* held = QGuiApplication::clipboard()->mimeData();
    REQUIRE(held != nullptr);
    return flavours(*held);
}

// A RUNNER IN PLACE OF `QDrag::exec`, playing a target that reads every flavour offered (see the header).
struct Recorder {
    struct Drag {
        Qt::DropActions supported;
        Qt::DropAction proposed = Qt::IgnoreAction;
        std::map<QString, QByteArray> data;
        QImage image;
    };
    std::vector<Drag> drags;
    ui::selectiondrag::Runner previous;

    Recorder()
    {
        previous = ui::selectiondrag::setRunner([this](QObject*, QMimeData& data, Qt::DropActions supported, Qt::DropAction proposed) {
            Drag drag{supported, proposed, flavours(data), {}};
            if (data.hasImage()) drag.image = qvariant_cast<QImage>(data.imageData());
            drags.push_back(std::move(drag));
            return Qt::CopyAction;
        });
    }
    ~Recorder() { ui::selectiondrag::setRunner(std::move(previous)); }
};

// The selection as a comparable value: its shape, its carets and what a copy of it says.
using SelectionState = std::tuple<int, int, int, int, int, QString>;
SelectionState stateOf(const ui::SelectionOverlay& overlay)
{
    const core::text::TextSelection& s = overlay.selection();
    return {static_cast<int>(s.kind()), s.start().page, s.start().caret, s.end().page, s.end().caret, overlay.copiedText().plain};
}

// The middle of the largest rectangle the selection paints on `page`, in viewport logical pixels -- on the highlight.
QPoint onHighlight(ui::PageView& view, const ui::SelectionOverlay& overlay, int page)
{
    const std::vector<core::DeviceRect> rects = overlay.highlightRects(view.layoutEngine().layout(), page);
    REQUIRE_FALSE(rects.empty());
    const core::DeviceRect visible = view.controller().visibleRect();
    const double dpr = view.devicePixelRatioF();
    // THE WIDEST RUN WHOSE MIDDLE IS ON SCREEN: a whole page's runs reach below the viewport.
    std::optional<QPoint> best;
    double widest = 0.0;
    for (const core::DeviceRect& r : rects) {
        const QPoint at(static_cast<int>(std::floor((r.left() + r.size.width / 2.0 - visible.left()) / dpr)),
                        static_cast<int>(std::floor((r.top() + r.size.height / 2.0 - visible.top()) / dpr)));
        if (!view.viewport()->rect().adjusted(8, 8, -8, -8).contains(at) || r.size.width <= widest) continue;
        widest = r.size.width;
        best = at;
    }
    REQUIRE(best.has_value());
    return *best;
}

void waitUntil(Product& p, const std::function<bool()>& done)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 30000) p.settle();
    REQUIRE(done());
}

// The whole document selected and copied, every page read -- the clipboard holds the copy.
void selectAllAndCopy(Product& p)
{
    ui::SelectionOverlay& overlay = *p.document()->selection();
    overlay.selectAll();
    REQUIRE(p.root->services().actions.dispatch(ActionId::EditCopy, core::KeyContext::Viewer));
    waitUntil(p, [&] { return !overlay.isCopyPending(); });
    p.settle();
}

// A press on `at` and a move past the drag distance -- a drag out, when the press was on a selection.
void dragFrom(ui::PageView& view, QPoint at)
{
    mouse(view, QEvent::MouseButtonPress, at);
    mouse(view, QEvent::MouseMove, at + QPoint(dragDistance() + 4, 2));
    mouse(view, QEvent::MouseButtonRelease, at + QPoint(dragDistance() + 4, 2));
}

QString identityAt(Product& p, ui::DocumentWindow* document, int index)
{
    core::IDocumentBackend& backend = p.root->services().backend;
    core::text::PageTextModel model;
    REQUIRE(backend.textExtractor(document->handle())->extractPage(document->handle(), index, model));
    return model.text();
}

void unchanged(ui::DocumentWindow* document)
{
    CHECK_FALSE(document->isDirty());
    CHECK(document->journal()->historySize() == 0);
}

struct ClipboardCleared {
    ~ClipboardCleared() { QGuiApplication::clipboard()->clear(); }
};

} // namespace

// =============================================================================================
// A-101 -- what is dragged is what would be copied
// =============================================================================================

TEST_CASE("drag out: a text selection a column and a table offer what a copy puts on the clipboard as a copy", "[dragout][A-101]")
{
    ClipboardCleared cleared;
    auto p = product();
    ui::PageView* view = p->open("ordinary/text-a4.pdf");
    ui::SelectionOverlay& overlay = *p->document()->selection();

    // THE TEXT: the whole document, copied, then dragged from page 1's highlight.
    selectAllAndCopy(*p);
    const std::map<QString, QByteArray> copied = clipboardFlavours();
    REQUIRE(copied.count(QStringLiteral("text/plain")) == 1);
    REQUIRE(copied.count(QStringLiteral("text/html")) == 1);
    const SelectionState before = stateOf(overlay);
    {
        Recorder recorder;
        apart();
        dragFrom(*view, onHighlight(*view, overlay, 0));
        REQUIRE(recorder.drags.size() == 1);
        CHECK(recorder.drags[0].supported == Qt::DropActions(Qt::CopyAction));
        CHECK(recorder.drags[0].proposed == Qt::CopyAction);
        CHECK(recorder.drags[0].data == copied);
    }
    CHECK(stateOf(overlay) == before);   // a drag out selects nothing

    // A COLUMN, made by `Alt`+drag across page 1's body, copied and dragged.
    overlay.clear();
    const QPoint from = annot_product::toWidget(*view, 0, 80, 120);
    const QPoint to = annot_product::toWidget(*view, 0, 300, 320);
    apart();
    mouse(*view, QEvent::MouseButtonPress, from, Qt::AltModifier);
    mouse(*view, QEvent::MouseMove, (from + to) / 2, Qt::AltModifier);
    mouse(*view, QEvent::MouseMove, to, Qt::AltModifier);
    mouse(*view, QEvent::MouseButtonRelease, to, Qt::AltModifier);
    p->settle();
    REQUIRE(overlay.selection().kind() == core::text::TextSelection::Kind::Column);
    REQUIRE(overlay.copiedText().isTable);
    REQUIRE(p->root->services().actions.dispatch(ActionId::EditCopy, core::KeyContext::Viewer));
    p->settle();
    const std::map<QString, QByteArray> column = clipboardFlavours();
    CHECK(column.at(QStringLiteral("text/html")).contains("<table"));   // a column is copied as a table (D5-9)
    {
        Recorder recorder;
        apart();
        dragFrom(*view, onHighlight(*view, overlay, 0));
        REQUIRE(recorder.drags.size() == 1);
        CHECK(recorder.drags[0].supported == Qt::DropActions(Qt::CopyAction));
        CHECK(recorder.drags[0].data == column);
    }
    CHECK(overlay.selection().kind() == core::text::TextSelection::Kind::Column);
    unchanged(p->document());

    // A TABLE, met by a flow selection: tab-separated cells and an HTML table, as Excel takes them.
    ui::PageView* tableView = p->open("ordinary/table-ruled.pdf");
    ui::SelectionOverlay& tableOverlay = *p->document()->selection();
    selectAllAndCopy(*p);
    const std::map<QString, QByteArray> table = clipboardFlavours();
    CHECK(table.at(QStringLiteral("text/html")).contains("<table"));
    CHECK(table.at(QStringLiteral("text/plain")).contains('\t'));
    {
        Recorder recorder;
        apart();
        dragFrom(*tableView, onHighlight(*tableView, tableOverlay, 0));
        REQUIRE(recorder.drags.size() == 1);
        CHECK(recorder.drags[0].supported == Qt::DropActions(Qt::CopyAction));
        CHECK(recorder.drags[0].data == table);
    }
    unchanged(p->document());
}

TEST_CASE("drag out: the snapshot kept on screen is dragged as the picture the clipboard was given", "[dragout][A-101]")
{
    ClipboardCleared cleared;
    auto p = product();
    ui::PageView* view = p->open("ordinary/text-a4.pdf");
    REQUIRE(p->root->services().actions.dispatch(ActionId::ToolSnapshot, core::KeyContext::Viewer));
    REQUIRE(view->tools().armed() == ui::ToolKind::Snapshot);

    const auto snapshot = [&](QPoint a, QPoint b) {
        QGuiApplication::clipboard()->setText(QStringLiteral("before"));
        apart();
        mouse(*view, QEvent::MouseButtonPress, a);
        mouse(*view, QEvent::MouseMove, (a + b) / 2);
        mouse(*view, QEvent::MouseMove, b);
        mouse(*view, QEvent::MouseButtonRelease, b);
        waitUntil(*p, [&] { return view->heldSnapshotImage() != nullptr; });
    };
    snapshot(annot_product::toWidget(*view, 0, 60, 80), annot_product::toWidget(*view, 0, 360, 260));
    const QImage clipboardImage = QGuiApplication::clipboard()->image();
    REQUIRE_FALSE(clipboardImage.isNull());
    const QStringList clipboardFormats = QGuiApplication::clipboard()->mimeData()->formats();
    CHECK(view->heldSnapshotImage()->convertToFormat(QImage::Format_RGB32) == clipboardImage.convertToFormat(QImage::Format_RGB32));
    const std::optional<QRect> held = view->heldSnapshot();
    REQUIRE(held.has_value());
    CHECK(held->contains(annot_product::toWidget(*view, 0, 200, 170)));

    {
        Recorder recorder;
        apart();
        dragFrom(*view, held->center());
        REQUIRE(recorder.drags.size() == 1);
        const Recorder::Drag& drag = recorder.drags[0];
        CHECK(drag.supported == Qt::DropActions(Qt::CopyAction));
        QStringList formats;
        for (const auto& [format, bytes] : drag.data) formats << format;
        QStringList expected = clipboardFormats;
        formats.sort();
        expected.sort();
        CHECK(formats == expected);
        REQUIRE_FALSE(drag.image.isNull());
        CHECK(drag.image.convertToFormat(QImage::Format_RGB32) == clipboardImage.convertToFormat(QImage::Format_RGB32));
    }
    // The drag took nothing: the kept snapshot is still there, the clipboard as the snapshot left it.
    CHECK(view->heldSnapshot().has_value());
    CHECK(QGuiApplication::clipboard()->image().convertToFormat(QImage::Format_RGB32) == clipboardImage.convertToFormat(QImage::Format_RGB32));

    // A CLICK inside it is not a snapshot, and lets it go; so do `Esc` and another tool.
    {
        Recorder recorder;
        apart();
        mouse(*view, QEvent::MouseButtonPress, held->center());
        mouse(*view, QEvent::MouseButtonRelease, held->center());
        CHECK(recorder.drags.empty());
        CHECK_FALSE(view->heldSnapshot().has_value());
    }
    snapshot(annot_product::toWidget(*view, 0, 60, 80), annot_product::toWidget(*view, 0, 300, 200));
    REQUIRE(view->heldSnapshot().has_value());
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(view, &escape);
    CHECK_FALSE(view->heldSnapshot().has_value());
    snapshot(annot_product::toWidget(*view, 0, 60, 80), annot_product::toWidget(*view, 0, 300, 200));
    REQUIRE(view->heldSnapshot().has_value());
    REQUIRE(p->root->services().actions.dispatch(ActionId::ToolSelect, core::KeyContext::Viewer));
    CHECK_FALSE(view->heldSnapshot().has_value());
    unchanged(p->document());
}

TEST_CASE("drag out: thumbnails offer the copied pages and a PDF made only when a target asks for it", "[dragout][A-101]")
{
    ClipboardCleared cleared;
    auto p = product();
    p->open("assembly/refs-every-kind.pdf");
    ui::DocumentWindow* source = p->document();
    ui::ThumbnailsPane* pane = p->window->thumbnailsPane();
    REQUIRE(pane != nullptr);
    REQUIRE(pane->document() == source->handle());
    pane->setSelectedPages({2, 4, 6});

    // THE CLIPBOARD'S FLAVOUR, as `page.copy` makes it.
    REQUIRE(p->window->copyPages(source, {2, 4, 6}));
    const QByteArray copied = QGuiApplication::clipboard()->mimeData()->data(QLatin1String(core::kPagesMimeType));
    REQUIRE_FALSE(copied.isEmpty());

    const std::unique_ptr<QMimeData> data(pane->dragData());
    auto* deferred = dynamic_cast<ui::DeferredMimeData*>(data.get());
    REQUIRE(deferred != nullptr);
    const QStringList formats = data->formats();
    CHECK(formats.contains(QLatin1String(ui::ThumbnailsPane::kDragMimeType)));
    CHECK(formats.contains(QLatin1String(core::kPagesMimeType)));
    CHECK(formats.contains(QStringLiteral("text/uri-list")));
    CHECK(data->hasUrls());

    // NAMED, NOT MADE: nothing exists until a target asks.
    const QString attachments = attachmentsOf(p->scratch.path());
    const auto dragFolders = [&] {
        return QDir(attachments).entryList({QStringLiteral("drag-*")}, QDir::Dirs | QDir::NoDotAndDotDot);
    };
    CHECK_FALSE(deferred->made(QLatin1String(core::kPagesMimeType)));
    CHECK_FALSE(deferred->made(QStringLiteral("text/uri-list")));
    CHECK(dragFolders().isEmpty());

    // The pages, flavour for flavour the clipboard's.
    CHECK(data->data(QLatin1String(core::kPagesMimeType)) == copied);
    CHECK(deferred->made(QLatin1String(core::kPagesMimeType)));
    CHECK(dragFolders().isEmpty());

    // The file, when asked: one, in the session folder, under `page.extract`'s name.
    const QList<QUrl> urls = data->urls();
    INFO("text/uri-list: " << data->data(QStringLiteral("text/uri-list")).toStdString());
    REQUIRE(urls.size() == 1);
    REQUIRE(urls.front().isLocalFile());
    const QString path = urls.front().toLocalFile();
    CHECK(QFileInfo(path).isFile());
    CHECK(QFileInfo(path).absoluteFilePath().startsWith(QFileInfo(attachments).absoluteFilePath()));
    CHECK(QFileInfo(path).fileName()
          == ui::catalog::translate(ui::catalog::key::AssemblySuggestedName).arg(QStringLiteral("refs-every-kind")) + QLatin1String(".pdf"));
    CHECK(deferred->made(QStringLiteral("text/uri-list")));
    CHECK(data->urls() == urls);          // made once: asked again, the same file
    CHECK(dragFolders().size() == 1);

    // OPENING CLEAN, the identities of the pages dragged, in their order.
    p->window->openFiles({path});
    QCoreApplication::processEvents();
    ui::DocumentWindow* made = p->window->currentDocument();
    REQUIRE(made != nullptr);
    REQUIRE(made != source);
    CHECK(made->pageCount() == 3);
    CHECK(identityAt(*p, made, 0).contains(QStringLiteral("P-0003")));
    CHECK(identityAt(*p, made, 1).contains(QStringLiteral("P-0005")));
    CHECK(identityAt(*p, made, 2).contains(QStringLiteral("P-0007")));

    // The source: twelve pages, nothing to undo, nothing to save.
    CHECK(source->pageCount() == 12);
    unchanged(source);
}

TEST_CASE("drag out: a document that does not permit copying starts no drag and says why", "[dragout][A-101]")
{
    ClipboardCleared cleared;
    auto p = product();
    ui::PageView* view = p->open("encrypted/owner-empty-user.pdf");
    REQUIRE_FALSE(view->copyPermitted());
    const QString refused = ui::catalog::translateError(QStringLiteral("error.export.copyForbidden"), QString());
    ui::SelectionOverlay& overlay = *p->document()->selection();

    // THE TEXT: the whole document selected and read -- the copy refuses, and so does the drag.
    overlay.selectAll();
    waitUntil(*p, [&] {
        for (const int page : overlay.selection().missingPages(overlay.text()))
            (void)overlay.ensurePage(page, core::render::RenderPriority::Visible);
        return overlay.selection().missingPages(overlay.text()).empty();
    });
    const SelectionState whole = stateOf(overlay);
    p->window->statusBar()->message()->clear();
    const int started = ui::selectiondrag::started();
    {
        Recorder recorder;
        apart();
        const QPoint at = onHighlight(*view, overlay, 0);
        REQUIRE(view->textDragAt(at) == ui::ToolHost::DragOffer::Refused);
        dragFrom(*view, at);
        CHECK(recorder.drags.empty());
    }
    CHECK(ui::selectiondrag::started() == started);
    CHECK(p->window->statusBar()->message()->text() == refused);
    // AND THE GESTURE WAS THE SELECTION'S, from where it went down: the whole document is no longer selected.
    CHECK_FALSE(stateOf(overlay) == whole);

    // THE THUMBNAILS: the pages between documents, as `page.copy` gives them (D8-25's decision) -- but no file out.
    const std::unique_ptr<QMimeData> data(p->window->thumbnailsPane()->dragData());
    CHECK(data->formats().contains(QLatin1String(core::kPagesMimeType)));
    CHECK_FALSE(data->formats().contains(QStringLiteral("text/uri-list")));

    // THE SNAPSHOT: refused at the band, so nothing is kept to drag.
    REQUIRE(p->root->services().actions.dispatch(ActionId::ToolSnapshot, core::KeyContext::Viewer));
    apart();
    const QPoint a = annot_product::toWidget(*view, 0, 60, 80);
    const QPoint b = annot_product::toWidget(*view, 0, 300, 200);
    mouse(*view, QEvent::MouseButtonPress, a);
    mouse(*view, QEvent::MouseMove, b);
    mouse(*view, QEvent::MouseButtonRelease, b);
    p->settle();
    CHECK_FALSE(view->heldSnapshot().has_value());
    CHECK(ui::selectiondrag::started() == started);
    unchanged(p->document());
}

// =============================================================================================
// A-102 -- a selection is still a selection
// =============================================================================================

TEST_CASE("drag out: a press inside a selection is Stage 5's press unless it goes past the drag distance", "[dragout][A-102]")
{
    ClipboardCleared cleared;
    auto p = product();
    ui::PageView* view = p->open("ordinary/text-a4.pdf");
    ui::SelectionOverlay& overlay = *p->document()->selection();
    const QPoint a = annot_product::toWidget(*view, 0, 80, 110);
    const QPoint b = annot_product::toWidget(*view, 0, 420, 260);

    // THE SELECTION EACH GESTURE STARTS FROM, made by a drag across page 1, the same each time.
    const auto base = [&] {
        overlay.clear();
        apart();
        mouse(*view, QEvent::MouseButtonPress, a);
        mouse(*view, QEvent::MouseMove, (a + b) / 2);
        mouse(*view, QEvent::MouseMove, b);
        mouse(*view, QEvent::MouseButtonRelease, b);
        p->settle();
        REQUIRE(overlay.hasSelection());
        apart();
    };
    const auto at = [&](QPoint widget) {
        const ui::PagePoint point = view->pagePointAt(widget);
        REQUIRE(point.isValid());
        return point;
    };
    // THE SAME GESTURE MADE ON THE SELECTION DIRECTLY -- Stage 5's answer.
    const auto direct = [&](QPoint press, QPoint release, ui::SelectionOverlay::PressOptions options) {
        base();
        const ui::PagePoint from = at(press);
        const ui::PagePoint until = at(release);
        overlay.press(from.page, from.point, options);
        if (!options.extend) overlay.drag(until.page, until.point);
        overlay.release();
        p->settle();
        return stateOf(overlay);
    };

    Recorder recorder;
    base();
    const SelectionState selected = stateOf(overlay);
    const QPoint inside = onHighlight(*view, overlay, 0);

    // A CLICK INSIDE: Stage 5's click.
    mouse(*view, QEvent::MouseButtonPress, inside);
    CHECK(stateOf(overlay) == selected);   // held: nothing has happened yet
    mouse(*view, QEvent::MouseButtonRelease, inside);
    p->settle();
    const SelectionState clicked = stateOf(overlay);
    CHECK(clicked == direct(inside, inside, {}));

    // PRESSED AND MOVED ONE PIXEL: Stage 5's.
    base();
    mouse(*view, QEvent::MouseButtonPress, inside);
    mouse(*view, QEvent::MouseMove, inside + QPoint(1, 0));
    mouse(*view, QEvent::MouseButtonRelease, inside + QPoint(1, 0));
    p->settle();
    const SelectionState nudged = stateOf(overlay);
    CHECK(nudged == direct(inside, inside + QPoint(1, 0), {}));

    // PRESSED OUTSIDE AND MOVED OVER THE OLD SELECTION: selecting, never dragging.
    base();
    const QPoint outside = annot_product::toWidget(*view, 0, 120, 560);
    REQUIRE(view->textDragAt(outside) == ui::ToolHost::DragOffer::None);
    mouse(*view, QEvent::MouseButtonPress, outside);
    mouse(*view, QEvent::MouseMove, inside);
    mouse(*view, QEvent::MouseMove, inside + QPoint(dragDistance() + 6, 0));
    mouse(*view, QEvent::MouseButtonRelease, inside + QPoint(dragDistance() + 6, 0));
    p->settle();
    const SelectionState reselected = stateOf(overlay);
    CHECK(reselected == direct(outside, inside + QPoint(dragDistance() + 6, 0), {}));

    // A `Shift`+CLICK INSIDE: it extends, as Stage 5's did.
    base();
    mouse(*view, QEvent::MouseButtonPress, inside, Qt::ShiftModifier);
    mouse(*view, QEvent::MouseButtonRelease, inside, Qt::ShiftModifier);
    p->settle();
    const SelectionState extended = stateOf(overlay);
    ui::SelectionOverlay::PressOptions extend;
    extend.extend = true;
    CHECK(extended == direct(inside, inside, extend));

    // A DOUBLE CLICK INSIDE: the word, as Stage 5's.
    base();
    mouse(*view, QEvent::MouseButtonPress, inside);
    mouse(*view, QEvent::MouseButtonRelease, inside);
    mouse(*view, QEvent::MouseButtonPress, inside);
    mouse(*view, QEvent::MouseButtonRelease, inside);
    p->settle();
    const SelectionState word = stateOf(overlay);
    ui::SelectionOverlay::PressOptions byWord;
    byWord.granularity = core::text::Granularity::Word;
    CHECK(word == direct(inside, inside, byWord));
    CHECK_FALSE(std::get<5>(word).isEmpty());

    // `Esc` WHILE THE PRESS IS HELD: nothing was done, and nothing is.
    base();
    mouse(*view, QEvent::MouseButtonPress, inside);
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(view, &escape);
    mouse(*view, QEvent::MouseButtonRelease, inside);
    p->settle();
    CHECK(stateOf(overlay) == selected);

    CHECK(recorder.drags.empty());   // NONE OF THE ABOVE DRAGGED

    // AND PAST THE DISTANCE FROM INSIDE, it does.
    base();
    dragFrom(*view, inside);
    CHECK(recorder.drags.size() == 1);
    CHECK(stateOf(overlay) == selected);
    unchanged(p->document());
}

TEST_CASE("drag out: a selection whose pages are not all read is selected over, not dragged", "[dragout][A-102]")
{
    ClipboardCleared cleared;
    auto p = product();
    ui::PageView* view = p->open("ordinary/text-900.pdf");
    ui::SelectionOverlay& overlay = *p->document()->selection();
    overlay.selectAll();
    p->settle();
    REQUIRE_FALSE(overlay.selection().missingPages(overlay.text()).empty());
    const core::text::TextPosition wholeEnd = overlay.selection().end();

    Recorder recorder;
    const QPoint inside = onHighlight(*view, overlay, 0);
    CHECK(view->textDragAt(inside) == ui::ToolHost::DragOffer::None);
    apart();
    dragFrom(*view, inside);
    p->settle();
    CHECK(recorder.drags.empty());
    // Stage 5's press: the selection is the gesture's now, on page 1, not the whole document.
    CHECK_FALSE(overlay.selection().end() == wholeEnd);
    CHECK(overlay.selection().end().page == 0);
    unchanged(p->document());
}
