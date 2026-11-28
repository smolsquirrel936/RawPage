// tests/render/tst_tagsengine.cpp -- the tag tree as PDFIUM reads it, and the order overlay's boxes on PDFium's raster.
// Stage 7 T18, decisions D7-10 and D7-48; guide cases A-110's and A-111's engine halves and A-112's
// (`Stage7-Assembly-Testing-Guide.md` §5.20).
//
// THE ORACLES (D7-18) are independent of `StructureOps`: (1) PDFIUM'S OWN STRUCTURE API (`fpdf_structtree.h`, read
// through `PdfiumDocument::structureOfPage`), which builds each page's tree from the parent tree and `/P` -- not from the
// walk the first-party reader makes -- and must read every element that owns content on a page in the same order, with
// the same type, language and MCIDs; and the same after each edit is saved. (2) THE RASTER and PDFium's TEXT EXTRACTION
// for the overlay: every inked pixel of a page lies in some element's box (or in the page's artifact, the identity
// footer, found by its text), every box holds ink, and the text PDFium extracts inside each box is the text the generator
// wrote for that element, numbered in the logical order -- which `tagged.pdf` draws in a different order on purpose.
//
// WHAT IT DOES NOT COVER (convention 19). The boxes are measured through `IDocumentBackend::markedContentBoxes` and
// numbered by `core::orderBoxes`, as the window numbers them; that the window paints them where they land, at 150 % and
// at a fractional offset, is `tests/ui/tst_tagspane.cpp`'s. Acrobat's Tags panel is M-11's.

#include <catch2/catch_test_macros.hpp>

#include "TextOracle.h"
#include "core/backend.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/StructureCommands.h"
#include "core/doc/Document.h"
#include "core/doc/SaveCoordinator.h"
#include "core/doc/TagTree.h"
#include "core/render/RenderRequest.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/render/PdfiumDocument.h"
#include "platform/win/WinDurableFiles.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <optional>
#include <memory>
#include <string>
#include <vector>

using namespace rawpage;
using rawpage::test_oracle::corpusPath;
using core::TagElementId;
using core::TagTree;
using core::kTagRoot;
using pdf::render::PdfiumDocument;

namespace {

constexpr double kScale = 2.0;

struct Live {
    QTemporaryDir scratch;
    pdf::DocumentBackendImpl backend;
    platform::win::WinDurableFiles durableFiles;
    QString path;
    core::DocumentHandle handle;
    std::unique_ptr<core::CommandJournal> journal;
    std::unique_ptr<core::SaveCoordinator> coordinator;
};

std::unique_ptr<Live> openLive(const char* relative)
{
    auto live = std::make_unique<Live>();
    REQUIRE(live->scratch.isValid());
    live->path = live->scratch.filePath(QString::fromLatin1(relative).section(QLatin1Char('/'), -1));
    REQUIRE(QFile::copy(corpusPath(relative), live->path));
    QFile::setPermissions(live->path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    auto handle = live->backend.open(live->path, nullptr);
    REQUIRE(handle);
    live->handle = handle.value();
    core::Document document;
    REQUIRE(document.hydrate(live->backend, live->handle));
    live->journal = std::make_unique<core::CommandJournal>(std::move(document), live->backend.mutationSink(live->handle));
    Live* self = live.get();
    live->journal->setShowHandler([self](const core::Scope&) { return self->backend.showEdits(self->handle, {}); },
                                  [self] { return self->backend.settleEdits(self->handle); });
    live->coordinator = std::make_unique<core::SaveCoordinator>(live->backend, &live->durableFiles);
    return live;
}

// ONE ELEMENT THAT OWNS CONTENT ON A PAGE: what both readings are compared in.
struct Owner {
    QString type;
    QString language;
    std::vector<int> mcids;
    bool operator==(const Owner&) const = default;
};

std::string describe(const std::vector<Owner>& owners)
{
    std::string out;
    for (const Owner& o : owners) {
        out += o.type.toStdString() + "[" + o.language.toStdString() + "]";
        for (const int m : o.mcids) out += " " + std::to_string(m);
        out += "; ";
    }
    return out;
}

// PDFium's: depth first over its page tree, each element with MCIDs of its own -- PDFium counts an element kid as
// MCID -1 (MEASURED at T18: `tagged-headings.pdf`'s Document reads eighteen of them), which names no content.
void ownersOf(const std::vector<PdfiumDocument::StructureNode>& nodes, std::vector<Owner>& into)
{
    for (const PdfiumDocument::StructureNode& node : nodes) {
        std::vector<int> mcids;
        for (const int mcid : node.mcids)
            if (mcid >= 0) mcids.push_back(mcid);
        if (!mcids.empty()) into.push_back(Owner{node.type, node.language, mcids});
        ownersOf(node.children, into);
    }
}

std::vector<Owner> pdfiumOwners(const PdfiumDocument& document, int page)
{
    auto tree = document.structureOfPage(page);
    REQUIRE(tree);
    std::vector<Owner> out;
    ownersOf(tree.value(), out);
    return out;
}

// The first-party reading's: the tree's own `onPage`, each with its type and own language. The type as PDFIUM names it
// -- `FPDF_StructElement_GetType` answers the type the `/RoleMap` maps it to, ONE step, a standard type included
// (MEASURED at T18: `tagged.pdf`'s `Caption` reads `P`) -- which is not the product's rule (`TagTree::standardType`
// does not remap a standard type, D7-48(b)), so the step is the oracle's, taken here.
std::vector<Owner> firstPartyOwners(const TagTree& tree, int page)
{
    std::vector<Owner> out;
    for (const core::TagOnPage& on : tree.onPage(page)) {
        const core::TagElement* element = tree.find(on.id);
        const auto mapped = tree.roleMap().find(element->type);
        out.push_back(Owner{mapped != tree.roleMap().end() ? mapped->second : element->type, element->language, on.mcids});
    }
    return out;
}

std::unique_ptr<PdfiumDocument> openEngine(const QString& path)
{
    auto opened = PdfiumDocument::open(path, {});
    REQUIRE(opened);
    return std::move(opened).value();
}

core::RasterImage raster(core::IDocumentBackend& backend, core::DocumentHandle handle, int index)
{
    const core::Page* page = backend.pages(handle)->at(index);
    REQUIRE(page != nullptr);
    const core::PdfSize shown = page->displaySize();
    core::render::RenderRequest request;
    request.document = handle;
    request.pageIndex = index;
    request.deviceScale = kScale;
    request.revision = core::Revision::initial();
    request.flags = core::render::RenderFlags::None;
    request.tile = core::render::TileRect{0, 0, static_cast<int>(std::ceil(shown.width * kScale)), static_cast<int>(std::ceil(shown.height * kScale))};
    auto image = backend.rasterizer(handle)->raster(request);
    REQUIRE(image);
    return std::move(image).value();
}

bool inked(const core::RasterImage& image, int x, int y)
{
    const auto* px = reinterpret_cast<const unsigned char*>(image.pixels.constData()) + static_cast<std::ptrdiff_t>(y) * image.bytesPerLine + x * 4;
    return px[0] < 200 || px[1] < 200 || px[2] < 200;
}

// A page rectangle in device pixels of `image` (y down), grown by `slack` pixels.
struct DeviceBox {
    double left, top, right, bottom;
    bool contains(double x, double y) const { return x >= left && x <= right && y >= top && y <= bottom; }
};
DeviceBox deviceOf(const core::RasterImage& image, const core::PdfRect& rect, double slack)
{
    const double pageHeight = image.height / kScale;
    return DeviceBox{rect.left() * kScale - slack, (pageHeight - rect.top()) * kScale - slack, rect.right() * kScale + slack,
                     (pageHeight - rect.bottom()) * kScale + slack};
}

// The text PDFium extracts whose glyph origins lie inside `rect`, in content order.
QString textInside(const core::text::PageTextModel& model, const core::PdfRect& rect)
{
    QString out;
    // By each glyph's box CENTRE: an origin sits left of a glyph's ink by its side bearing (a bold 1 at 20 pt is over a
    // point out), and the box the engine measures is the ink's.
    for (const core::text::TextChar& c : model.chars()) {
        const double x = c.box.left() + c.box.size.width / 2.0, y = c.box.bottom() + c.box.size.height / 2.0;
        if (x >= rect.left() && x <= rect.right() && y >= rect.bottom() && y <= rect.top()) out += QString::fromUcs4(&c.codepoint, 1);
    }
    return out.simplified();
}

// The union of the glyph boxes of `needle`'s first occurrence on the page; nullopt when it is not there.
std::optional<core::PdfRect> boxOfText(const core::text::PageTextModel& model, const QString& needle)
{
    QString text;
    std::vector<std::size_t> index;
    for (std::size_t i = 0; i < model.chars().size(); ++i) {
        text += QString::fromUcs4(&model.chars()[i].codepoint, 1);
        while (static_cast<std::size_t>(text.size()) > index.size()) index.push_back(i);
    }
    const qsizetype at = text.indexOf(needle);
    if (at < 0) return std::nullopt;
    double l = 1e9, b = 1e9, r = -1e9, t = -1e9;
    for (qsizetype k = at; k < at + needle.size(); ++k) {
        const core::PdfRect& box = model.chars()[index[static_cast<std::size_t>(k)]].box;
        l = std::min(l, box.left());
        b = std::min(b, box.bottom());
        r = std::max(r, box.right());
        t = std::max(t, box.top());
    }
    return core::PdfRect{core::PdfPoint{l, b}, core::PdfSize{r - l, t - b}};
}

// THE INK CHECK: every inked pixel inside a box or an artifact rectangle (each grown by two device pixels -- anti-aliasing),
// and every box holding ink.
void boxesCoverTheInk(const core::RasterImage& image, const std::vector<core::TagOrderBox>& boxes,
                      const std::vector<core::PdfRect>& artifacts)
{
    std::vector<DeviceBox> devices;
    for (const core::TagOrderBox& box : boxes) devices.push_back(deviceOf(image, box.bounds, 2.0));
    std::vector<DeviceBox> outside;
    for (const core::PdfRect& rect : artifacts) outside.push_back(deviceOf(image, rect, 2.0));
    std::vector<int> inkIn(boxes.size(), 0);
    int stray = 0;
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            if (!inked(image, x, y)) continue;
            bool placed = false;
            for (std::size_t b = 0; b < devices.size(); ++b) {
                if (devices[b].contains(x + 0.5, y + 0.5)) {
                    ++inkIn[b];
                    placed = true;
                }
            }
            if (!placed) {
                bool artifact = false;
                for (const DeviceBox& box : outside) artifact = artifact || box.contains(x + 0.5, y + 0.5);
                if (!artifact) ++stray;
            }
        }
    }
    CHECK(stray == 0);
    for (std::size_t b = 0; b < boxes.size(); ++b) {
        INFO("box " << boxes[b].number);
        CHECK(inkIn[b] > 20);
    }
}

std::vector<core::TagOrderBox> measuredBoxes(core::IDocumentBackend& backend, core::DocumentHandle handle, const TagTree& tree, int page)
{
    std::vector<core::MarkedContentBox> measured;
    REQUIRE(backend.markedContentBoxes(handle, page, measured));
    return core::orderBoxes(page, tree.onPage(page), measured);
}

} // namespace

// =====================================================================================================================
// A-110's engine half -- PDFium reads what the first-party reader reads
// =====================================================================================================================

TEST_CASE("render.tags: PDFium's structure API reads each page as the first-party reading does", "[tags]")
{
    for (const char* relative : {"ordinary/tagged.pdf", "assembly/tagged-headings.pdf"}) {
        INFO(relative);
        auto live = openLive(relative);
        const TagTree* tree = live->backend.tags(live->handle);
        REQUIRE(tree != nullptr);
        REQUIRE(tree->status());
        auto engine = openEngine(corpusPath(relative));
        CHECK(engine->catalogLanguage() == tree->language());
        int compared = 0;
        for (int page = 0; page < live->backend.pages(live->handle)->count(); ++page) {
            INFO("page " << page + 1);
            const std::vector<Owner> first = firstPartyOwners(*tree, page);
            const std::vector<Owner> theirs = pdfiumOwners(*engine, page);
            INFO("first-party: " << describe(first));
            INFO("PDFium:      " << describe(theirs));
            CHECK(first == theirs);
            compared += static_cast<int>(first.size());
        }
        CHECK(compared == static_cast<int>(std::count_if(tree->elements().begin(), tree->elements().end(), [&](const core::TagElement& e) {
                  for (const core::TagKid& kid : e.kids) if (!kid.isElement) return true;
                  return false;
              })));
    }
}

// =====================================================================================================================
// A-111's engine half -- each edit read back by PDFium
// =====================================================================================================================

TEST_CASE("render.tags.commands: retype move and language read back by PDFium and the headings follow an unsaved retype", "[tags]")
{
    auto live = openLive("ordinary/tagged.pdf");
    const TagTree& tree = live->journal->document().tags();
    const auto titled = [&tree](const char* title) {
        for (const core::TagElement& e : tree.elements())
            if (e.title == QLatin1String(title)) return e.id;
        FAIL("no element " << title);
        return kTagRoot;
    };
    const TagElementId heading = titled("heading"), first = titled("first paragraph"), caption = titled("caption");

    // D7-10'S HEADING SOURCE: the first paragraph retyped H2 and NOT saved is a heading the engine reads the text of.
    REQUIRE(live->journal->run(std::make_unique<core::RetagElementCommand>(first, QStringLiteral("H2"))));
    {
        std::vector<core::HeadingLine> lines;
        REQUIRE(live->backend.structureHeadings(live->handle, 0, live->journal->document().tags().headingsOn(0), lines));
        REQUIRE(lines.size() == 2);
        CHECK(lines[0].level == 1);
        CHECK(lines[0].text == QStringLiteral("tagged.pdf - marked content and a structure tree"));
        CHECK(lines[1].level == 2);
        CHECK(lines[1].top > 700.0);           // the first paragraph's line, set at 700
        CHECK(lines[1].top < 715.0);
    }
    REQUIRE(live->journal->run(std::make_unique<core::MoveStructureElementCommand>(caption, kTagRoot, 0)));
    REQUIRE(live->journal->run(std::make_unique<core::SetStructureLanguageCommand>(heading, QStringLiteral("de"))));
    REQUIRE(live->journal->run(std::make_unique<core::SetStructureLanguageCommand>(kTagRoot, QStringLiteral("fr-FR"))));
    REQUIRE(live->coordinator->save(*live->journal, live->path));

    // PDFIUM, ON THE SAVED FILE: the caption first, the heading in German, the paragraph an H2, the document in French.
    auto engine = openEngine(live->path);
    const std::vector<Owner> owners = pdfiumOwners(*engine, 0);
    INFO(describe(owners));
    REQUIRE(owners.size() == 4);
    CHECK(owners[0] == Owner{QStringLiteral("P"), QString(), {3}});   // the caption, its type through the role map
    CHECK(owners[1] == Owner{QStringLiteral("H1"), QStringLiteral("de"), {0}});
    CHECK(owners[2] == Owner{QStringLiteral("H2"), QString(), {1}});
    CHECK(owners[3] == Owner{QStringLiteral("P"), QString(), {2}});
    CHECK(engine->catalogLanguage() == QStringLiteral("fr-FR"));
    // And the first-party reading of the same file agrees, element for element.
    pdf::DocumentBackendImpl again;
    auto reopened = again.open(live->path, nullptr);
    REQUIRE(reopened);
    CHECK(firstPartyOwners(*again.tags(reopened.value()), 0) == owners);
}

// =====================================================================================================================
// A-112's engine half -- the overlay's boxes on the ink, in logical order
// =====================================================================================================================

TEST_CASE("render.tags: each order box covers its content's ink in logical order", "[tags]")
{
    // TAGGED.PDF: drawn caption first and heading last; read heading, paragraphs, caption.
    {
        auto live = openLive("ordinary/tagged.pdf");
        const TagTree& tree = live->journal->document().tags();
        const std::vector<core::TagOrderBox> boxes = measuredBoxes(live->backend, live->handle, tree, 0);
        REQUIRE(boxes.size() == 4);
        auto text = test_oracle::openCorpus("ordinary/tagged.pdf");
        const core::text::PageTextModel model = test_oracle::extract(*text, 0);
        CHECK(textInside(model, boxes[0].bounds) == QStringLiteral("tagged.pdf - marked content and a structure tree"));
        CHECK(textInside(model, boxes[3].bounds) == QStringLiteral("figure 1 - drawn first, read last"));
        // Numbered top to bottom -- the logical order -- though the caption at the bottom is drawn first.
        for (std::size_t i = 0; i < boxes.size(); ++i) CHECK(boxes[i].number == static_cast<int>(i) + 1);
        for (std::size_t i = 1; i < boxes.size(); ++i) CHECK(boxes[i].bounds.top() < boxes[i - 1].bounds.top());
        boxesCoverTheInk(raster(live->backend, live->handle, 0), boxes, {});
        // NUMBERED BY THE TREE, NOT BY THE MCIDs: the corpus's MCIDs run in the reading order, so only a MOVE tells the two
        // apart -- the caption (MCID 3) moved to the front, not saved, is number 1, its box still round its own ink.
        const TagElementId caption = boxes[3].id;
        REQUIRE(live->journal->run(std::make_unique<core::MoveStructureElementCommand>(caption, kTagRoot, 0)));
        const std::vector<core::TagOrderBox> moved = measuredBoxes(live->backend, live->handle, live->journal->document().tags(), 0);
        REQUIRE(moved.size() == 4);
        CHECK(moved[0].id == caption);
        CHECK(moved[0].number == 1);
        CHECK(textInside(model, moved[0].bounds) == QStringLiteral("figure 1 - drawn first, read last"));
        CHECK(textInside(model, moved[1].bounds) == QStringLiteral("tagged.pdf - marked content and a structure tree"));
    }
    // TAGGED-HEADINGS.PDF: every heading's text inside its own element's box, numbered in the label's order; the footer,
    // an artifact, the only ink outside every box.
    {
        QFile file(corpusPath("labels/assembly-tagged-headings.json"));
        REQUIRE(file.open(QIODevice::ReadOnly));
        const QJsonObject label = QJsonDocument::fromJson(file.readAll()).object();
        auto live = openLive("assembly/tagged-headings.pdf");
        const TagTree& tree = live->journal->document().tags();
        auto text = test_oracle::openCorpus("assembly/tagged-headings.pdf");
        for (int page = 0; page < 3; ++page) {
            INFO("page " << page + 1);
            const std::vector<core::TagOrderBox> boxes = measuredBoxes(live->backend, live->handle, tree, page);
            REQUIRE_FALSE(boxes.empty());
            const core::text::PageTextModel model = test_oracle::extract(*text, page);
            int lastNumber = 0;
            for (const QJsonValue value : label.value(QStringLiteral("headings")).toArray()) {
                const QJsonObject heading = value.toObject();
                if (heading.value(QStringLiteral("pageIndex")).toInt() != page) continue;
                const QString wanted = heading.value(QStringLiteral("text")).toString();
                INFO(wanted.toStdString());
                const TagElementId id = heading.value(QStringLiteral("object")).toInteger();
                const auto box = std::find_if(boxes.begin(), boxes.end(), [id](const core::TagOrderBox& b) { return b.id == id; });
                REQUIRE(box != boxes.end());
                CHECK(textInside(model, box->bounds) == wanted);
                CHECK(box->number > lastNumber);   // the label's order is the logical order
                lastNumber = box->number;
            }
            const QJsonObject pageLabel = label.value(QStringLiteral("pages")).toArray()[page].toObject();
            const std::optional<core::PdfRect> footer = boxOfText(model, pageLabel.value(QStringLiteral("identity")).toString());
            REQUIRE(footer);
            boxesCoverTheInk(raster(live->backend, live->handle, page), boxes, {*footer});
        }
    }
}
