// tst_layerannotproduct -- A COMMENT ON A LAYER through the product's composition and the shipped engine: what a person
// sees, can click and reads in the Comments pane. Stage 8 guide I-01, case A-112 (`Stage8-SaveExport-Testing-Guide.md` §5).
//
// `tst_layerannots` holds the drawing to PDFium's own verdict on the content beside each annotation; this holds the WINDOW
// to the drawing: a comment its layer hides is treated as one its flags hide (D6-27, `Stage6-Annotations-Plan.md` §3).

#include <catch2/catch_test_macros.hpp>

#include "tests/composition/AnnotProduct.h"
#include "tests/render/LayeredPdf.h"

#include "core/cmd/commands/PageCommands.h"
#include "ui/panes/CommentsPane.h"

#include <QAbstractItemModel>
#include <QMouseEvent>
#include <QTreeView>

#include <cstring>
#include <set>
#include <string>

using namespace rawpage;
using annot_product::Product;
using core::AnnotationId;
using core::LayerId;
namespace lp = layered_pdf;

namespace {

int rowNamed(const char* name)
{
    for (std::size_t at = 0; at < lp::rows().size(); ++at)
        if (std::strcmp(lp::rows()[at].name, name) == 0) return static_cast<int>(at);
    FAIL("no such row");
    return -1;
}

core::PdfRect annotRect(int row)
{
    return core::PdfRect{core::PdfPoint{lp::kAnnotLeft, lp::rowBottom(row)}, core::PdfSize{lp::kBoxWidth, lp::kBoxHeight}};
}

// The ink of the row's annotation on the raster the product asks for.
bool isDrawn(Product& product, const char* name)
{
    const QImage sheet = product.page(0, true);
    const QPointF at = annot_product::onSheet(*product.view, 0, annotRect(rowNamed(name))).center();
    return qGray(sheet.pixel(at.toPoint())) < 200;
}

// On its EDGE, where an unfilled square is hit (D6-30).
QPoint edgeOf(Product& product, const char* name)
{
    const QRectF box = annot_product::onSheet(*product.view, 0, annotRect(rowNamed(name)));
    return annot_product::toWidget(*product.view, 0, static_cast<int>(std::lround(box.left())), static_cast<int>(std::lround(box.center().y())));
}

void click(Product& product, QPoint at)
{
    QWidget* surface = product.view->viewport();
    const QPointF global = surface->mapToGlobal(QPointF(at));
    QMouseEvent press(QEvent::MouseButtonPress, at, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(surface, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(surface, &release);
    QCoreApplication::processEvents();
}

AnnotationId idOf(Product& product, const char* name)
{
    for (const std::size_t at : product.store().onPage(0))
        if (product.store().at(at).contents == QLatin1String(name)) return product.store().at(at).id;
    FAIL("no such annotation");
    return {};
}

// What the Comments pane's first column says of page 1's comment `name`.
QString listedAs(ui::CommentsPane& pane, const AnnotationId& id)
{
    REQUIRE(pane.selectComment(id));
    const QModelIndex at = pane.view()->currentIndex();
    return at.sibling(at.row(), 0).data(Qt::DisplayRole).toString();
}

} // namespace

TEST_CASE("a comment its layer hides is not drawn not clicked and listed as hidden until the layer is shown", "[layerannotproduct][S8-I-01][A-112]")
{
    Product product;
    const QString path = QDir(product.scratch.path()).filePath(QStringLiteral("layered.pdf"));
    {
        QFile file(path);
        REQUIRE(file.open(QIODevice::WriteOnly));
        const QByteArray bytes = lp::build();
        REQUIRE(file.write(bytes) == bytes.size());
    }
    product.openFile(path);
    ui::CommentsPane* pane = product.window->commentsPane();
    REQUIRE(pane != nullptr);
    const AnnotationId on = idOf(product, "on"), off = idOf(product, "off");
    const LayerId offLayer = LayerId::ofObject(lp::kOff), onLayer = LayerId::ofObject(lp::kOn);
    const QString unmarked = QStringLiteral("off");

    // AS OPENED: the file hides one layer.
    CHECK(isDrawn(product, "on"));
    CHECK_FALSE(isDrawn(product, "off"));
    click(product, edgeOf(product, "on"));
    CHECK(product.overlay()->selection() == std::vector<AnnotationId>{on});
    click(product, edgeOf(product, "off"));
    CHECK(product.overlay()->selection().empty());
    const QString marked = listedAs(*pane, off);
    CHECK(marked != unmarked);
    CHECK(marked.startsWith(unmarked));
    CHECK(listedAs(*pane, on) == QStringLiteral("on"));
    product.overlay()->clearSelection();

    // SHOWN by the person: drawn, clicked, listed plainly.
    REQUIRE(product.document()->setLayerShown(offLayer, true));
    product.settle();
    CHECK(isDrawn(product, "off"));
    CHECK(listedAs(*pane, off) == unmarked);
    product.overlay()->clearSelection();
    click(product, edgeOf(product, "off"));
    CHECK(product.overlay()->selection() == std::vector<AnnotationId>{off});

    // HIDDEN again while it is selected: the selection lets it go, with nothing framed on an empty page.
    REQUIRE(product.document()->setLayerShown(offLayer, false));
    product.settle();
    CHECK_FALSE(isDrawn(product, "off"));
    CHECK(product.overlay()->selection().empty());

    // AND AFTER A COMMAND that moves where each is listed: page 1 goes behind page 2, the same comments stay hidden.
    REQUIRE(product.document()->setLayerShown(onLayer, false));
    const std::set<AnnotationId> before = product.overlay()->offScreen();
    CHECK(before.count(on) == 1);
    CHECK(before.count(off) == 1);
    REQUIRE(product.document()->journal()->run(std::make_unique<core::MovePagesCommand>(std::vector<int>{0}, 2)));
    product.settle();
    CHECK(product.overlay()->offScreen() == before);
    REQUIRE(product.document()->journal()->undo());
    // A DUPLICATE'S comments are new ones, and the window learns that they are hidden too -- and that they are gone.
    REQUIRE(product.document()->journal()->run(std::make_unique<core::DuplicatePagesCommand>(std::vector<int>{0})));
    product.settle();
    std::set<std::string> copies;
    for (const std::size_t at : product.store().onPage(1)) {
        const core::Annotation& copy = product.store().at(at);
        CHECK(before.count(copy.id) == 0);
        if (product.overlay()->offScreen().count(copy.id) != 0) copies.insert(copy.contents.toStdString());
    }
    CHECK(copies.count("on") == 1);
    CHECK(copies.count("off") == 1);
    CHECK(copies.count("not") == 0);   // shown while *off* is hidden
    REQUIRE(product.document()->journal()->undo());
    product.settle();
    CHECK(product.overlay()->offScreen() == before);
    REQUIRE(product.document()->setLayerShown(onLayer, true));
    REQUIRE(product.document()->setLayerShown(offLayer, true));
    CHECK(product.overlay()->offScreen().count(off) == 0);

    // No edit was made by any of it but the move and its undo.
    CHECK_FALSE(product.document()->journal()->isDirty());
}
