// tests/ui/tst_tagspane.cpp -- the Tags pane, its commands and the order overlay, driven as a person drives them. Stage 7
// T18, decisions D7-10 and D7-48; guide cases A-112's surface half and A-113 (`Stage7-Assembly-Testing-Guide.md` §5.20).
//
// WHAT THIS FILE IS AND IS NOT (convention 19). The window runs over `tests/ui/FakeBackend.h`: the tree is the one a case
// fills (`tags_`, shaped by hand), each page's marked-content boxes are planted (`markedContentByPage`), every command
// reaches a recording sink (`FakeSink::structureSet`) and every export a recording backend. So this proves the pane shows
// the tree, that each row of its menu is a command with the intent a person gave, that the overlay is a VIEW -- no
// command, nothing dirtied -- and that it is PAINTED where the page maps each box, at 150 % and at a fractional device
// offset (A-123's trap). **It does not see a byte written or what PDFium measures**: that is `tests/unit/tst_tags.cpp`'s
// and `tests/render/tst_tagsengine.cpp`'s -- the latter is where a box is held to its content's INK.

#include <catch2/catch_test_macros.hpp>

#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/Document.h"
#include "core/cmd/commands/StructureCommands.h"
#include "core/doc/OutlineGenerator.h"
#include "core/doc/TagTree.h"
#include "tests/ui/PaneMenuDriver.h"
#include "tests/ui/ShellFixture.h"
#include "ui/dialogs/BookmarkDialogs.h"
#include "ui/dialogs/TagDialogs.h"
#include "ui/panes/TagsPane.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/SidebarDock.h"
#include "ui/viewer/PageView.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QImage>
#include <QLayout>
#include <QPainter>
#include <QPixmap>
#include <QTemporaryDir>

#include <cmath>
#include <memory>
#include <optional>
#include <vector>

using namespace rawpage;
using core::ActionId;
using core::TagElementId;
using core::kTagRoot;

namespace {

void driveLayout(QWidget* root)
{
    root->show();
    for (QWidget* widget : root->findChildren<QWidget*>())
        if (QLayout* layout = widget->layout()) layout->activate();
    if (QLayout* layout = root->layout()) layout->activate();
    QCoreApplication::processEvents();
}

QString fakePdf(const QTemporaryDir& directory, const QString& name)
{
    const QString path = QFileInfo(QDir(directory.path()).filePath(name)).absoluteFilePath();
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("%PDF-1.7\n% a fake page\n");
    return path;
}

struct Answers {
    ~Answers()
    {
        ui::TagTypeDialog::setAnswerForTesting({});
        ui::TagMoveDialog::setAnswerForTesting({});
        ui::TagLanguageDialog::setAnswerForTesting({});
        ui::TagExportDialog::setAnswerForTesting({});
    }
};

// A tree shaped by hand: H1(10) MCID 0; Sect(11) holding Heading(12) MCID 1 -- the role map makes it an H2 -- and
// P(13, its own fr) MCID 2; Caption(14) MCID 3; all on page 1. The document's language en-GB.
enum : TagElementId { kH1 = 10, kSect = 11, kHeading = 12, kPara = 13, kCaption = 14 };

core::TagTree tagsShape()
{
    core::TagTree tree;
    tree.setTagged(true);
    tree.setLanguage(QStringLiteral("en-GB"));
    tree.roleMap().emplace(QStringLiteral("Heading"), QStringLiteral("H2"));
    const auto content = [](int mcid) {
        core::TagContent c;
        c.mcid = mcid;
        c.page = 0;
        return core::TagKid::ofContent(c);
    };
    const auto element = [](TagElementId id, TagElementId parent, const char* type, std::vector<core::TagKid> kids) {
        core::TagElement e;
        e.id = id;
        e.parent = parent;
        e.type = QLatin1String(type);
        e.page = 0;
        e.kids = std::move(kids);
        return e;
    };
    REQUIRE(tree.add(element(kH1, kTagRoot, "H1", {content(0)})));
    REQUIRE(tree.add(element(kSect, kTagRoot, "Sect", {core::TagKid::ofElement(kHeading), core::TagKid::ofElement(kPara)})));
    REQUIRE(tree.add(element(kHeading, kSect, "Heading", {content(1)})));
    core::TagElement para = element(kPara, kSect, "P", {content(2)});
    para.language = QStringLiteral("fr");
    para.title = QStringLiteral("a paragraph");
    REQUIRE(tree.add(para));
    REQUIRE(tree.add(element(kCaption, kTagRoot, "Caption", {content(3)})));
    tree.rootKids() = {core::TagKid::ofElement(kH1), core::TagKid::ofElement(kSect), core::TagKid::ofElement(kCaption)};
    REQUIRE(tree.validate());
    return tree;
}

// What each MCID draws on page 1, in PDF points -- four lines down the top of an A4 page.
std::vector<core::MarkedContentBox> boxesShape()
{
    const auto at = [](int mcid, double left, double bottom, double width, double height) {
        return core::MarkedContentBox{mcid, core::PdfRect{core::PdfPoint{left, bottom}, core::PdfSize{width, height}}};
    };
    return {at(3, 48, 600, 180, 9), at(0, 48, 780, 300, 16), at(1, 48, 740, 220, 13), at(2, 48, 700, 400, 11)};
}

struct Opened {
    uitest::ShellFixture fixture;
    std::unique_ptr<ui::MainWindow> window;
    ui::DocumentWindow* document = nullptr;
    ui::TagsPane* pane = nullptr;

    Opened()
    {
        fixture.backend.editable = true;
        fixture.backend.tags_ = tagsShape();
        fixture.backend.markedContentByPage[0] = boxesShape();
        window = std::make_unique<ui::MainWindow>(fixture.services());
        window->resize(1100, 850);
        window->openFiles({fakePdf(fixture.directory, QStringLiteral("tagged.pdf"))});
        driveLayout(window.get());
        REQUIRE(window->documentCount() == 1);
        fixture.pumpTiles();
        document = window->currentDocument();
        REQUIRE(document != nullptr);
        REQUIRE(document->journal() != nullptr);
        pane = window->tagsPane();
        REQUIRE(pane != nullptr);
    }
    ~Opened()
    {
        window.reset();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    const uitest::FakeSink& sink() { return *fixture.backend.sinkFor(document->handle()); }
};

bool near(const QColor& a, const QColor& b)
{
    return std::abs(a.red() - b.red()) < 40 && std::abs(a.green() - b.green()) < 40 && std::abs(a.blue() - b.blue()) < 40;
}

} // namespace

TEST_CASE("tagspane the tree as the file says and Ctrl+Shift+E shows it", "[tags][A-113]")
{
    Opened o;
    // CTRL+SHIFT+E -- `pane.tags` registered (the chord's binding is `tst_keybindings`' A-113 half), the pane shown and
    // given the focus.
    REQUIRE(o.fixture.actions.isRegistered(ActionId::PaneTags));
    REQUIRE(o.fixture.actions.dispatch(ActionId::PaneTags, core::KeyContext::Global));
    QCoreApplication::processEvents();
    CHECK(o.window->sidebar()->paneWidget(ActionId::PaneTags) == o.pane);
    CHECK(o.pane->isVisibleTo(o.window.get()));

    // THE TREE: the document's row with its language, then every element in logical order, nested.
    CHECK(o.pane->languageOf(kTagRoot) == QStringLiteral("en-GB"));
    CHECK(o.pane->elementRowCount() == 5);
    CHECK(o.pane->rowOrder() == std::vector<TagElementId>{kH1, kSect, kHeading, kPara, kCaption});
    CHECK(o.pane->depthOf(kH1) == 1);
    CHECK(o.pane->depthOf(kHeading) == 2);
    CHECK(o.pane->typeTextOf(kH1) == QStringLiteral("H1"));
    // A role-mapped type says what it maps to; a standard one is not remapped (D7-48(b)).
    CHECK(o.pane->typeTextOf(kHeading).contains(QStringLiteral("Heading")));
    CHECK(o.pane->typeTextOf(kHeading).contains(QStringLiteral("H2")));
    CHECK(o.pane->typeTextOf(kCaption) == QStringLiteral("Caption"));
    CHECK(o.pane->titleOf(kPara) == QStringLiteral("a paragraph"));
    CHECK(o.pane->languageOf(kPara) == QStringLiteral("fr"));
    CHECK(o.pane->languageOf(kH1).isEmpty());   // its own: none -- the inherited one is the row's tooltip
    CHECK(o.pane->pageOf(kH1) == QStringLiteral("1"));
    CHECK(o.pane->editableRow(kHeading));
}

TEST_CASE("tagspane every command from its menu reaches the sink with its intent", "[tags][A-113]")
{
    Opened o;
    Answers answers;
    // THE MENU: each row a registered action; auto-tag and mark-artifact are not on it, and stay unregistered (Q2).
    for (const ActionId action : ui::TagsPane::menuActions()) CHECK(o.fixture.actions.isRegistered(action));
    CHECK_FALSE(o.fixture.actions.isRegistered(ActionId::TagAutoTag));
    CHECK_FALSE(o.fixture.actions.isRegistered(ActionId::TagMarkArtifact));

    // WITH NOBODY TO ASK each question's action is disabled (convention 16) -- and with nothing selected.
    REQUIRE(o.pane->selectElement(kPara));
    CHECK_FALSE(o.fixture.actions.isEnabled(ActionId::TagRetype));
    CHECK_FALSE(o.fixture.actions.isEnabled(ActionId::TagMove));
    CHECK_FALSE(o.fixture.actions.isEnabled(ActionId::TagSetLanguage));
    CHECK_FALSE(o.fixture.actions.isEnabled(ActionId::TagExport));

    // RETYPE: the choices every standard type and the role map's own, the element's own type first offered.
    ui::TagTypeDialog::setAnswerForTesting([](const std::vector<QString>& choices, const QString& current) {
        CHECK(current == QStringLiteral("P"));
        CHECK(std::find(choices.begin(), choices.end(), QStringLiteral("H3")) != choices.end());
        CHECK(std::find(choices.begin(), choices.end(), QStringLiteral("Heading")) != choices.end());
        return std::optional<QString>(QStringLiteral("H3"));
    });
    REQUIRE(o.fixture.actions.isEnabled(ActionId::TagRetype));
    REQUIRE(o.fixture.actions.dispatch(ActionId::TagRetype, core::KeyContext::Global));
    CHECK(o.sink().structureSet.find(kPara)->type == QStringLiteral("H3"));
    CHECK(o.pane->typeTextOf(kPara) == QStringLiteral("H3"));
    CHECK(o.document->isDirty());

    // MOVE: the parents offered are the document and every element not the one moved or under it.
    REQUIRE(o.pane->selectElement(kSect));
    ui::TagMoveDialog::setAnswerForTesting([](const std::vector<TagElementId>& parents) {
        CHECK(parents.front() == kTagRoot);
        CHECK(std::find(parents.begin(), parents.end(), kSect) == parents.end());
        CHECK(std::find(parents.begin(), parents.end(), kHeading) == parents.end());
        CHECK(std::find(parents.begin(), parents.end(), kCaption) != parents.end());
        return std::optional<ui::TagMoveDialog::Choice>(ui::TagMoveDialog::Choice{kTagRoot, 2});
    });
    REQUIRE(o.fixture.actions.dispatch(ActionId::TagMove, core::KeyContext::Global));
    CHECK(o.sink().structureSet.elementKids(kTagRoot) == std::vector<TagElementId>{kH1, kCaption, kSect});
    CHECK(o.pane->rowOrder() == std::vector<TagElementId>{kH1, kCaption, kSect, kHeading, kPara});

    // LANGUAGE on an element, then on the document's row -- the catalog's.
    REQUIRE(o.pane->selectElement(kHeading));
    ui::TagLanguageDialog::setAnswerForTesting([](const QString& current) {
        CHECK(current.isEmpty());
        return std::optional<QString>(QStringLiteral("de"));
    });
    REQUIRE(o.fixture.actions.dispatch(ActionId::TagSetLanguage, core::KeyContext::Global));
    CHECK(o.sink().structureSet.find(kHeading)->language == QStringLiteral("de"));
    REQUIRE(o.pane->selectElement(kTagRoot));
    CHECK_FALSE(o.fixture.actions.isEnabled(ActionId::TagRetype));   // the document's row has no type
    CHECK_FALSE(o.fixture.actions.isEnabled(ActionId::TagMove));
    ui::TagLanguageDialog::setAnswerForTesting([](const QString& current) {
        CHECK(current == QStringLiteral("en-GB"));
        return std::optional<QString>(QStringLiteral("fr-CA"));
    });
    REQUIRE(o.fixture.actions.dispatch(ActionId::TagSetLanguage, core::KeyContext::Global));
    CHECK(o.sink().structureSet.language() == QStringLiteral("fr-CA"));
    CHECK(o.pane->languageOf(kTagRoot) == QStringLiteral("fr-CA"));

    // EACH ONE UNDOABLE: four undos, the tree as it opened.
    const int commands = o.sink().structureCommands;
    for (int i = 0; i < 4; ++i) REQUIRE(o.document->journal()->undo());
    CHECK(o.sink().structureCommands == commands + 4);
    CHECK(o.document->journal()->document().tags().digest() == tagsShape().digest());
    CHECK(o.pane->rowOrder() == std::vector<TagElementId>{kH1, kSect, kHeading, kPara, kCaption});

    // EXPORT: the tree as it stands, to the file asked for, with the syntax its name says.
    ui::TagExportDialog::setAnswerForTesting([&o] {
        return std::optional<std::pair<QString, core::TagExportFormat>>(
            std::make_pair(o.fixture.directory.filePath(QStringLiteral("tree.xml")), core::TagExportFormat::Xml));
    });
    REQUIRE(o.fixture.actions.dispatch(ActionId::TagExport, core::KeyContext::Global));
    REQUIRE(o.fixture.backend.tagExports.size() == 1);
    CHECK(o.fixture.backend.tagExports.front().second == core::TagExportFormat::Xml);
    CHECK(o.fixture.backend.tagExportBytes.front().contains("type=\"Heading\" standard=\"H2\""));
}

// Stage 7 guide I-38 (A-113), the Layers pane's fault in this pane's identical code: a MOUSE right-click's point, given
// in the viewport's coordinates, was read as the tree's, so the menu acted on the row ABOVE the one clicked. Each click
// lands 2 px inside the TOP of its row. `tests/ui/PaneMenuDriver.h` says what the delivery does not cover.
TEST_CASE("tagspane a right-click acts on the row under the pointer and the menu key on the current row", "[tags][A-113][S7-I-38]")
{
    Opened o;
    Answers answers;
    REQUIRE(o.fixture.actions.dispatch(ActionId::PaneTags, core::KeyContext::Global));
    driveLayout(o.window.get());
    REQUIRE_FALSE(o.pane->isHeaderHidden());
    REQUIRE(o.pane->header()->height() > 2);
    const auto rectOf = [&o](TagElementId id) {
        REQUIRE(o.pane->selectElement(id));
        const QRect rect = o.pane->visualItemRect(o.pane->currentItem());
        REQUIRE(rect.height() > 4);
        return rect;
    };
    const QRect h1 = rectOf(kH1);
    const QRect para = rectOf(kPara);
    const auto topOf = [](const QRect& rect) { return QPoint(rect.center().x(), rect.top() + 2); };

    // RETYPE FROM THE MENU on the paragraph, another row current: the paragraph is retyped, the heading above it is not.
    ui::TagTypeDialog::setAnswerForTesting([](const std::vector<QString>&, const QString&) { return std::optional<QString>(QStringLiteral("H3")); });
    REQUIRE(o.pane->selectElement(kCaption));
    std::optional<TagElementId> chosenWhileOpen;
    const uitest::MenuPick retyped = uitest::rightClickPane(o.pane, topOf(para), QContextMenuEvent::Mouse,
                                                            ui::catalog::translateAction(ActionId::TagRetype),
                                                            [&o, &chosenWhileOpen] { chosenWhileOpen = o.pane->selectedElement(); });
    QCoreApplication::processEvents();
    CHECK(retyped.menuShown);
    CHECK(retyped.rowFound);
    CHECK(retyped.rowEnabled);
    CHECK(chosenWhileOpen == std::optional<TagElementId>(kPara));
    REQUIRE(o.sink().structureSet.find(kPara) != nullptr);
    CHECK(o.sink().structureSet.find(kPara)->type == QStringLiteral("H3"));
    CHECK(o.sink().structureSet.find(kHeading)->type == QStringLiteral("Heading"));

    // THE FIRST ROW under the header -- the document's own row is above *H1*, so the first element row is reachable too.
    REQUIRE(o.pane->selectElement(kCaption));
    const uitest::MenuPick first = uitest::rightClickPane(o.pane, topOf(h1), QContextMenuEvent::Mouse, QString());
    CHECK(first.menuShown);
    CHECK(o.pane->selectedElement() == std::optional<TagElementId>(kH1));

    // THE MENU KEY keeps the current row, though Qt's guessed point falls on *H1*'s row in the pane's coordinates.
    REQUIRE(o.pane->selectElement(kCaption));
    const uitest::MenuPick key = uitest::rightClickPane(o.pane, o.pane->viewport()->mapTo(o.pane, h1.center()),
                                                        QContextMenuEvent::Keyboard, QString());
    CHECK(key.menuShown);
    CHECK(o.pane->selectedElement() == std::optional<TagElementId>(kCaption));
}

TEST_CASE("tagspane the order overlay is a view painted on its content at 150 percent", "[tags][A-112]")
{
    Opened o;
    const int commandsBefore = o.sink().structureCommands;
    CHECK(o.fixture.actions.isEnabled(ActionId::TagOrderOverlay));
    CHECK_FALSE(o.fixture.actions.isChecked(ActionId::TagOrderOverlay));
    REQUIRE(o.fixture.actions.dispatch(ActionId::TagOrderOverlay, core::KeyContext::Global));
    o.fixture.pumpTiles();
    QCoreApplication::processEvents();
    CHECK(o.fixture.actions.isChecked(ActionId::TagOrderOverlay));
    // A VIEW: no command, nothing dirtied -- and the page measured on the engine's thread.
    CHECK(o.sink().structureCommands == commandsBefore);
    CHECK_FALSE(o.document->isDirty());
    CHECK(o.fixture.backend.markedContentReads >= 1);

    // NUMBERED IN LOGICAL ORDER -- H1, the Heading, the P, the Caption -- though the caption's content is listed first.
    ui::PageView* view = o.document->view();
    REQUIRE(view != nullptr);
    const std::vector<core::TagOrderBox>& boxes = view->orderBoxes();
    REQUIRE(boxes.size() == 4);
    const TagElementId order[] = {kH1, kHeading, kPara, kCaption};
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(boxes[i].id == order[i]);
        CHECK(boxes[i].number == static_cast<int>(i) + 1);
        CHECK(boxes[i].page == 0);
    }

    // PAINTED WHERE THE PAGE MAPS EACH BOX, at 150 % and at an odd offset (so a box edge falls between device pixels):
    // just outside each box the outline's colour, just inside it the page.
    const QPoint offset(3, 5);
    const double dpr = 1.5;
    QPixmap pixmap(QSize(static_cast<int>(std::ceil((view->viewport()->width() + offset.x()) * dpr)),
                         static_cast<int>(std::ceil((view->viewport()->height() + offset.y()) * dpr))));
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::white);
    view->viewport()->render(&pixmap, offset);
    const QImage image = pixmap.toImage();
    const QColor outline = ui::PageView::orderBoxColour();
    int checked = 0;
    for (const core::TagOrderBox& box : boxes) {
        INFO("box " << box.number);
        const std::optional<QRectF> at = view->widgetRectOf(box.page, box.bounds);
        REQUIRE(at.has_value());
        if (!QRectF(view->viewport()->rect()).contains(*at)) continue;
        const QRectF device((at->left() + offset.x()) * dpr, (at->top() + offset.y()) * dpr, at->width() * dpr, at->height() * dpr);
        const int midY = static_cast<int>(device.center().y());
        const int midX = static_cast<int>(device.center().x());
        // The outline: a 2-pixel pen centred one pixel out -- its middle 1.5 device pixels outside each edge.
        CHECK(near(image.pixelColor(static_cast<int>(std::floor(device.left() - 1.5)), midY), outline));
        CHECK(near(image.pixelColor(static_cast<int>(std::floor(device.right() + 1.5)), midY), outline));
        CHECK(near(image.pixelColor(midX, static_cast<int>(std::floor(device.bottom() + 1.5))), outline));
        // Inside: never the outline -- the ink it surrounds stays readable.
        CHECK_FALSE(near(image.pixelColor(static_cast<int>(std::ceil(device.left() + 2.0)), midY), outline));
        CHECK_FALSE(near(image.pixelColor(midX, midY), outline));
        ++checked;
    }
    CHECK(checked == 4);

    // A MOVE RENUMBERS: the caption to the front of the top level, measured again after the command.
    ui::TagMoveDialog::setAnswerForTesting([](const std::vector<TagElementId>&) {
        return std::optional<ui::TagMoveDialog::Choice>(ui::TagMoveDialog::Choice{kTagRoot, 0});
    });
    REQUIRE(o.pane->selectElement(kCaption));
    REQUIRE(o.fixture.actions.dispatch(ActionId::TagMove, core::KeyContext::Global));
    o.fixture.pumpTiles();
    QCoreApplication::processEvents();
    REQUIRE(view->orderBoxes().size() == 4);
    CHECK(view->orderBoxes().front().id == kCaption);
    CHECK(view->orderBoxes().front().number == 1);
    ui::TagMoveDialog::setAnswerForTesting({});

    // OFF: nothing painted, the action unchecked, still nothing dirtied by the overlay itself.
    REQUIRE(o.fixture.actions.dispatch(ActionId::TagOrderOverlay, core::KeyContext::Global));
    CHECK(view->orderBoxes().empty());
    CHECK_FALSE(o.fixture.actions.isChecked(ActionId::TagOrderOverlay));
}

TEST_CASE("tagspane the headings generator is handed the tree's headings with an unsaved retype", "[tags][D7-10]")
{
    // D7-10'S HEADING SOURCE through the window: *Generate Bookmarks* from headings hands the engine, page by page, the
    // headings the TAG TREE names -- the role map followed, a retype not saved counted. What the engine then reads of
    // their text is `tests/render/tst_tagsengine.cpp`'s; the fake answers whatever it is asked (convention 19).
    Opened o;
    ui::GenerateBookmarksDialog::setAnswerForTesting([] { return std::optional<core::OutlineGeneratorOptions>(core::OutlineGeneratorOptions{}); });
    REQUIRE(o.fixture.actions.dispatch(ActionId::BookmarkGenerate, core::KeyContext::Global));
    o.fixture.pumpTiles();
    QCoreApplication::processEvents();
    REQUIRE(o.fixture.backend.headingsAskedFor.count(0) == 1);
    std::vector<core::TagHeading> asked = o.fixture.backend.headingsAskedFor.at(0);
    REQUIRE(asked.size() == 2);
    CHECK(asked[0].level == 1);
    CHECK(asked[0].mcids == std::vector<int>{0});
    CHECK(asked[1].level == 2);   // `Heading`, through the role map
    CHECK(asked[1].mcids == std::vector<int>{1});
    // A retype, not saved: the paragraph an H3 -- and asked for at the next run.
    REQUIRE(o.document->journal()->run(std::make_unique<core::RetagElementCommand>(kPara, QStringLiteral("H3"))));
    o.fixture.backend.headingsAskedFor.clear();
    REQUIRE(o.fixture.actions.dispatch(ActionId::BookmarkGenerate, core::KeyContext::Global));
    o.fixture.pumpTiles();
    QCoreApplication::processEvents();
    REQUIRE(o.fixture.backend.headingsAskedFor.count(0) == 1);
    asked = o.fixture.backend.headingsAskedFor.at(0);
    REQUIRE(asked.size() == 3);
    CHECK(asked[2].level == 3);
    CHECK(asked[2].mcids == std::vector<int>{2});
    ui::GenerateBookmarksDialog::setAnswerForTesting({});
}
