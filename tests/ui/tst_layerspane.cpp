// tests/ui/tst_layerspane.cpp -- the Layers pane and its commands, driven as a person drives them. Stage 7 T17, decision
// D7-9; guide case A-108 (`Stage7-Assembly-Testing-Guide.md` §5.19), and A-109's registration half.
//
// WHAT THIS FILE IS AND IS NOT (convention 19). The window runs over `tests/ui/FakeBackend.h`: the tree is the one a case
// fills (`layers_`, shaped as `layers.pdf` is), every view the window hands the backend is RECORDED, never drawn, and every
// command reaches a recording sink (`FakeSink::layersSet`). So this proves the pane shows the tree, that its eye is a VIEW
// -- the scheduler keyed, the backend handed it, no command, nothing dirtied -- and that every other row is a command
// with the intent a person gave. **It does not see a byte written or a pixel drawn**: the sink's writing is
// `tests/unit/tst_layers.cpp`'s, what PDFium draws `tests/render/tst_layersengine.cpp`'s.

#include <catch2/catch_test_macros.hpp>

#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/doc/Document.h"
#include "core/doc/LayerTree.h"
#include "tests/ui/PaneMenuDriver.h"
#include "tests/ui/ShellFixture.h"
#include "ui/dialogs/LayerDialogs.h"
#include "ui/panes/LayersPane.h"
#include "ui/panes/ThumbnailsPane.h"
#include "ui/viewer/PageView.h"
#include "ui/viewer/TilePresenter.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/Catalog.h"
#include "ui/shell/MainWindow.h"
#include "ui/shell/SidebarDock.h"

#include <QCheckBox>
#include <QHeaderView>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QTemporaryDir>

#include <memory>
#include <optional>
#include <set>
#include <vector>

using namespace rawpage;
using core::ActionId;
using core::Layer;
using core::LayerId;
using core::LayerUsage;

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
        ui::LayerNameDialog::setAnswerForTesting({});
        ui::LayerMergeDialog::setAnswerForTesting({});
        ui::LayerPropertiesDialog::setAnswerForTesting({});
    }
};

// `layers.pdf`'s shape, by hand (`corpus/make-assembly.py`, `layers()`): object numbers 10 ... 17, and a watermark's
// group (18) listed and in no order.
enum : long long { kBase = 10, kAnnotations, kNotes, kMarkup, kEn, kFr, kPrint, kScreen, kWatermark };

LayerId id(long long number)
{
    return LayerId::ofObject(number);
}

core::LayerTree layersShape()
{
    core::LayerTree tree;
    const auto add = [&tree](long long number, const char* name) -> Layer& {
        Layer layer;
        layer.id = id(number);
        layer.name = QString::fromLatin1(name);
        tree.layers().push_back(layer);
        return tree.layers().back();
    };
    add(kBase, "Base drawing").locked = true;
    add(kAnnotations, "Annotations");
    add(kNotes, "Reviewer notes");
    add(kMarkup, "Markup");
    add(kEn, "English");
    add(kFr, "French").defaultOn = false;
    Layer& print = add(kPrint, "Print only");
    print.print = LayerUsage::On;
    print.view = LayerUsage::Off;
    print.autoPrint = print.autoView = true;
    Layer& screen = add(kScreen, "Screen only");
    screen.print = LayerUsage::Off;
    screen.view = LayerUsage::On;
    screen.autoPrint = screen.autoView = true;
    add(kWatermark, "Watermark").decoration = true;
    const auto node = [](long long number) {
        core::LayerNode out;
        out.layer = id(number);
        return out;
    };
    core::LayerNode annotations = node(kAnnotations);
    annotations.children = {node(kNotes), node(kMarkup)};
    core::LayerNode languages;
    languages.label = QStringLiteral("Languages");
    languages.children = {node(kEn), node(kFr)};
    tree.order() = {node(kBase), annotations, languages, node(kPrint), node(kScreen)};
    tree.radioGroups().push_back({id(kEn), id(kFr)});
    REQUIRE(tree.validate());
    return tree;
}

struct Opened {
    uitest::ShellFixture fixture;
    std::unique_ptr<ui::MainWindow> window;
    ui::DocumentWindow* document = nullptr;
    ui::LayersPane* pane = nullptr;

    explicit Opened(core::LayerTree tree = layersShape())
    {
        fixture.backend.editable = true;
        fixture.backend.layers_ = std::move(tree);
        window = std::make_unique<ui::MainWindow>(fixture.services());
        window->resize(1100, 850);
        window->openFiles({fakePdf(fixture.directory, QStringLiteral("layers.pdf"))});
        driveLayout(window.get());
        REQUIRE(window->documentCount() == 1);
        fixture.pumpTiles();
        document = window->currentDocument();
        REQUIRE(document != nullptr);
        REQUIRE(document->journal() != nullptr);
        pane = window->layersPane();
        REQUIRE(pane != nullptr);
    }
    ~Opened()
    {
        window.reset();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    const uitest::FakeSink& sink() { return *fixture.backend.sinkFor(document->handle()); }
};

} // namespace

TEST_CASE("layerspane the tree as the file says and the eye a view never a command", "[layers][A-108]")
{
    Opened o;
    // CTRL+SHIFT+L -- `pane.layers` registered, the pane shown and given the focus.
    REQUIRE(o.fixture.actions.isRegistered(ActionId::PaneLayers));
    REQUIRE(o.fixture.actions.dispatch(ActionId::PaneLayers, core::KeyContext::Global));
    QCoreApplication::processEvents();
    CHECK(o.window->sidebar()->paneWidget(ActionId::PaneLayers) == o.pane);
    CHECK(o.pane->isVisibleTo(o.window.get()));

    // THE TREE AS A-105: eight groups -- the watermark's not shown -- nesting, the collection, the lock, the eyes at open.
    CHECK(o.pane->groupRowCount() == 8);
    CHECK(o.pane->nameOf(id(kWatermark)).isEmpty());
    CHECK(o.pane->depthOf(id(kNotes)) == 2);
    CHECK(o.pane->depthOf(id(kEn)) == 2);
    CHECK(o.pane->depthOf(id(kScreen)) == 1);
    CHECK(o.pane->collectionLabels() == QStringList{QStringLiteral("Languages")});
    CHECK(o.pane->lockedRow(id(kBase)));
    CHECK_FALSE(o.pane->lockedRow(id(kNotes)));
    CHECK(o.pane->eyeOf(id(kNotes)) == std::optional<bool>(true));
    CHECK(o.pane->eyeOf(id(kFr)) == std::optional<bool>(false));
    CHECK(o.pane->eyeOf(id(kPrint)) == std::optional<bool>(false));
    CHECK(o.pane->eyeOf(id(kScreen)) == std::optional<bool>(true));

    // THE EYE: a view, handed to the backend with the scheduler keyed by it -- no command, nothing dirtied.
    const int commandsBefore = o.sink().layerCommands;
    REQUIRE(o.pane->clickEye(id(kNotes)));
    QCoreApplication::processEvents();   // the pane's request is queued
    REQUIRE(o.fixture.backend.layerViews.size() == 1);
    const std::set<LayerId> hidden(o.fixture.backend.layerViews.back().second.begin(), o.fixture.backend.layerViews.back().second.end());
    CHECK(hidden == std::set<LayerId>{id(kNotes), id(kFr), id(kPrint)});
    CHECK(o.fixture.renderScheduler.layerView(o.document->handle()) == core::LayerView::key(hidden));
    CHECK(o.pane->eyeOf(id(kNotes)) == std::optional<bool>(false));
    CHECK_FALSE(o.document->isDirty());
    CHECK(o.sink().layerCommands == commandsBefore);
    // A radio group: French shown, English hidden.
    REQUIRE(o.pane->clickEye(id(kFr)));
    QCoreApplication::processEvents();
    CHECK(o.pane->eyeOf(id(kFr)) == std::optional<bool>(true));
    CHECK(o.pane->eyeOf(id(kEn)) == std::optional<bool>(false));
    // The locked group's eye cannot be ticked, and `layer.hide` is disabled on it.
    CHECK_FALSE(o.pane->clickEye(id(kBase)));
    REQUIRE(o.pane->selectLayer(id(kBase)));
    CHECK_FALSE(o.fixture.actions.isEnabled(ActionId::LayerHide));
    CHECK_FALSE(o.fixture.actions.isEnabled(ActionId::LayerShow));
    // `layer.show` and `layer.hide` the same view, from the selection.
    REQUIRE(o.pane->selectLayer(id(kEn)));
    CHECK(o.fixture.actions.isEnabled(ActionId::LayerShow));
    CHECK_FALSE(o.fixture.actions.isEnabled(ActionId::LayerHide));
    REQUIRE(o.fixture.actions.dispatch(ActionId::LayerShow, core::KeyContext::Global));
    CHECK(o.pane->eyeOf(id(kEn)) == std::optional<bool>(true));
    CHECK(o.pane->eyeOf(id(kFr)) == std::optional<bool>(false));
    CHECK_FALSE(o.document->isDirty());
    CHECK(o.sink().layerCommands == commandsBefore);
    // A refused view changes nothing: the eye stays, the key stays.
    const std::vector<long long> key = o.fixture.renderScheduler.layerView(o.document->handle());
    o.fixture.backend.failLayerViews = true;
    REQUIRE(o.pane->clickEye(id(kMarkup)));
    QCoreApplication::processEvents();
    CHECK(o.pane->eyeOf(id(kMarkup)) == std::optional<bool>(true));
    CHECK(o.fixture.renderScheduler.layerView(o.document->handle()) == key);
    o.fixture.backend.failLayerViews = false;

    // EVERY REQUEST the window makes now carries the view -- the page's tiles and, shown, the thumbnails -- or the
    // scheduler would supersede it for ever (`RenderScheduler::setLayerView`).
    REQUIRE_FALSE(key.empty());
    CHECK(o.document->view()->tiles().requestAt(0, core::render::TileRect{0, 0, 8, 8}, 1.0, core::PageRotation::None).hiddenLayers == key);
    REQUIRE(o.fixture.actions.dispatch(ActionId::PaneThumbnails, core::KeyContext::Global));
    driveLayout(o.window.get());
    o.fixture.pumpTiles();
    const core::render::RenderRequest* thumbnail = o.window->thumbnailsPane()->requestForPage(0);
    REQUIRE(thumbnail != nullptr);
    CHECK(thumbnail->hiddenLayers == key);
}

TEST_CASE("layerspane rename in place and every command from its menu", "[layers][A-108]")
{
    Opened o;
    Answers answers;
    // THE MENU: each row a registered action; `layer.flatten` is not one of them, and stays unregistered (Q2).
    for (const ActionId action : ui::LayersPane::menuActions()) CHECK(o.fixture.actions.isRegistered(action));
    CHECK_FALSE(o.fixture.actions.isRegistered(ActionId::LayerFlatten));

    // RENAME IN PLACE: what is typed is a command with the new name, and the pane shows what the model then holds.
    REQUIRE(o.pane->selectLayer(id(kNotes)));
    QTreeWidgetItem* row = o.pane->currentItem();
    REQUIRE(row != nullptr);
    row->setText(0, QStringLiteral("Notes, renamed"));
    QCoreApplication::processEvents();
    CHECK(o.sink().layersSet.find(id(kNotes))->name == QStringLiteral("Notes, renamed"));
    CHECK(o.pane->nameOf(id(kNotes)) == QStringLiteral("Notes, renamed"));
    CHECK(o.document->isDirty());

    // NEW: with nobody to ask it is disabled; with an answer, an empty group at the top level, selected.
    CHECK_FALSE(o.fixture.actions.isEnabled(ActionId::LayerCreate));
    ui::LayerNameDialog::setAnswerForTesting([](const QString& initial) {
        CHECK(initial.contains(QStringLiteral("9")));   // the next number after the eight a person sees
        return std::optional<QString>(QStringLiteral("Stamps"));
    });
    REQUIRE(o.fixture.actions.dispatch(ActionId::LayerCreate, core::KeyContext::Global));
    const core::LayerTree& made = o.sink().layersSet;
    REQUIRE(made.layers().size() == 10);
    const Layer& created = made.layers().back();
    CHECK(created.name == QStringLiteral("Stamps"));
    CHECK(created.id.isCreated());
    CHECK_FALSE(made.parentOf(created.id).isValid());
    CHECK(o.pane->selectedLayer() == std::optional<LayerId>(created.id));

    // LOCK: the lock turned over, by command.
    REQUIRE(o.pane->selectLayer(id(kMarkup)));
    REQUIRE(o.fixture.actions.dispatch(ActionId::LayerLock, core::KeyContext::Global));
    CHECK(o.sink().layersSet.find(id(kMarkup))->locked);
    CHECK(o.pane->lockedRow(id(kMarkup)));

    // MERGE: into the group the person names -- the choices every other group a person sees.
    std::vector<LayerId> offered;
    ui::LayerMergeDialog::setAnswerForTesting([&offered](const std::vector<LayerId>& choices) {
        offered = choices;
        return std::optional<LayerId>(id(kNotes));
    });
    REQUIRE(o.pane->selectLayer(id(kMarkup)));
    REQUIRE(o.fixture.actions.dispatch(ActionId::LayerMerge, core::KeyContext::Global));
    CHECK(offered.size() == 8);   // nine a person sees, less the one merged
    CHECK(std::find(offered.begin(), offered.end(), id(kWatermark)) == offered.end());
    CHECK(o.sink().layersSet.find(id(kMarkup)) == nullptr);
    REQUIRE(o.sink().layersSet.merges().size() == 1);
    CHECK(o.sink().layersSet.merges().front() == std::make_pair(id(kMarkup), id(kNotes)));

    // PROPERTIES: what the dialog answers, as one command.
    ui::LayerPropertiesDialog::setAnswerForTesting([](const core::LayerProperties& initial) {
        core::LayerProperties out = initial;
        out.defaultOn = false;
        out.print = LayerUsage::Off;
        out.parent = id(kBase);
        return std::optional<core::LayerProperties>(out);
    });
    REQUIRE(o.pane->selectLayer(id(kScreen)));
    REQUIRE(o.fixture.actions.dispatch(ActionId::LayerProperties, core::KeyContext::Global));
    const Layer* screen = o.sink().layersSet.find(id(kScreen));
    REQUIRE(screen != nullptr);
    CHECK_FALSE(screen->defaultOn);
    CHECK(screen->print == LayerUsage::Off);
    CHECK(o.sink().layersSet.parentOf(id(kScreen)) == id(kBase));
    CHECK(o.pane->depthOf(id(kScreen)) == 2);

    // DELETE: gone from the tree and the pane; undone, back.
    REQUIRE(o.pane->selectLayer(id(kEn)));
    REQUIRE(o.fixture.actions.dispatch(ActionId::LayerDelete, core::KeyContext::Global));
    CHECK(o.sink().layersSet.find(id(kEn)) == nullptr);
    CHECK(o.pane->nameOf(id(kEn)).isEmpty());
    REQUIRE(o.document->journal()->undo());
    QCoreApplication::processEvents();
    CHECK(o.pane->nameOf(id(kEn)) == QStringLiteral("English"));
    // A watermark's group is never chosen: nothing selected names it, so no command reaches it.
    CHECK_FALSE(o.pane->selectLayer(id(kWatermark)));
}

// Stage 7 guide I-38 (A-108): the right-click is how a person reaches every command above, and no case had made one --
// each chose its row with `selectLayer`. The pane read a MOUSE right-click's point, which Qt gives in the viewport's
// coordinates, as the tree's, so it moved up by the header's height and the menu acted on the row ABOVE: M-10's walk,
// 2026-11-29, merged *Reviewer notes* into *Markup* when *Markup* was right-clicked. Each click lands 2 px inside the TOP
// of its row, so a shift up by any part of the header -- whose height is checked below -- leaves the row.
// `tests/ui/PaneMenuDriver.h` says what the delivery does not cover.
TEST_CASE("layerspane a right-click acts on the row under the pointer and the menu key on the current row", "[layers][A-108][S7-I-38]")
{
    Opened o;
    Answers answers;
    REQUIRE(o.fixture.actions.dispatch(ActionId::PaneLayers, core::KeyContext::Global));
    driveLayout(o.window.get());
    // THE PRECONDITION the fault needs: a header shown above the rows, at least the 2 px the clicks stand inside a row.
    REQUIRE_FALSE(o.pane->isHeaderHidden());
    REQUIRE(o.pane->header()->height() > 2);
    const auto rectOf = [&o](long long number) {
        REQUIRE(o.pane->selectLayer(id(number)));
        const QRect rect = o.pane->visualItemRect(o.pane->currentItem());
        REQUIRE(rect.height() > 4);
        return rect;
    };
    const QRect base = rectOf(kBase);
    const QRect markup = rectOf(kMarkup);
    const auto topOf = [](const QRect& rect) { return QPoint(rect.center().x(), rect.top() + 2); };

    // MERGE FROM THE MENU on *Markup*, another row current: the menu opens on *Markup*, and *Markup* is what merges.
    ui::LayerMergeDialog::setAnswerForTesting([](const std::vector<LayerId>&) { return std::optional<LayerId>(id(kNotes)); });
    REQUIRE(o.pane->selectLayer(id(kScreen)));
    std::optional<LayerId> chosenWhileOpen;
    const uitest::MenuPick merged = uitest::rightClickPane(o.pane, topOf(markup), QContextMenuEvent::Mouse,
                                                           ui::catalog::translateAction(ActionId::LayerMerge),
                                                           [&o, &chosenWhileOpen] { chosenWhileOpen = o.pane->selectedLayer(); });
    QCoreApplication::processEvents();
    CHECK(merged.menuShown);
    CHECK(merged.rowFound);
    CHECK(merged.rowEnabled);
    CHECK(chosenWhileOpen == std::optional<LayerId>(id(kMarkup)));
    REQUIRE(o.sink().layersSet.merges().size() == 1);
    CHECK(o.sink().layersSet.merges().front() == std::make_pair(id(kMarkup), id(kNotes)));
    CHECK(o.sink().layersSet.find(id(kNotes)) != nullptr);
    REQUIRE(o.document->journal()->undo());
    QCoreApplication::processEvents();

    // THE FIRST ROW is reachable: a click just under the header chooses *Base drawing*, not nothing.
    REQUIRE(o.pane->selectLayer(id(kScreen)));
    const uitest::MenuPick first = uitest::rightClickPane(o.pane, topOf(base), QContextMenuEvent::Mouse, QString());
    CHECK(first.menuShown);
    CHECK(o.pane->selectedLayer() == std::optional<LayerId>(id(kBase)));

    // THE MENU KEY keeps the current row, wherever Qt's guessed point falls -- here on *Base drawing*'s row, in the
    // pane's coordinates, which a lookup by that point would choose.
    REQUIRE(o.pane->selectLayer(id(kEn)));
    const uitest::MenuPick key = uitest::rightClickPane(o.pane, o.pane->viewport()->mapTo(o.pane, base.center()),
                                                        QContextMenuEvent::Keyboard, QString());
    CHECK(key.menuShown);
    CHECK(o.pane->selectedLayer() == std::optional<LayerId>(id(kEn)));
}

TEST_CASE("layerspane the properties dialog reads every field and offers only parents a layer may take", "[layers][A-108]")
{
    const core::LayerTree tree = layersShape();
    ui::LayerPropertiesDialog dialog(tree, id(kAnnotations));
    driveLayout(&dialog);
    // Read back as loaded.
    CHECK(dialog.properties() == core::LayerProperties::of(tree, id(kAnnotations)));
    // A parent never itself or under itself: Annotations offers neither its notes nor its markup -- nor the watermark's.
    QStringList parents;
    for (int i = 0; i < dialog.parentBox()->count(); ++i) parents << dialog.parentBox()->itemText(i);
    CHECK_FALSE(parents.contains(QStringLiteral("Annotations")));
    CHECK_FALSE(parents.contains(QStringLiteral("Reviewer notes")));
    CHECK_FALSE(parents.contains(QStringLiteral("Watermark")));
    CHECK(parents.contains(QStringLiteral("Base drawing")));
    // Every field into the answer.
    dialog.nameField()->setText(QStringLiteral("Comments"));
    dialog.shownBox()->setChecked(false);
    dialog.lockedBox()->setChecked(true);
    dialog.printBox()->setCurrentIndex(2);
    dialog.viewBox()->setCurrentIndex(1);
    dialog.exportBox()->setCurrentIndex(1);
    dialog.parentBox()->setCurrentIndex(parents.indexOf(QStringLiteral("Base drawing")));
    for (int i = 0; i < dialog.exclusiveList()->count(); ++i) {
        if (dialog.exclusiveList()->item(i)->text() == QStringLiteral("Markup")) dialog.exclusiveList()->item(i)->setCheckState(Qt::Checked);
    }
    const core::LayerProperties p = dialog.properties();
    CHECK(p.name == QStringLiteral("Comments"));
    CHECK_FALSE(p.defaultOn);
    CHECK(p.locked);
    CHECK(p.print == LayerUsage::Off);
    CHECK(p.view == LayerUsage::On);
    CHECK(p.exportUsage == LayerUsage::On);
    CHECK(p.parent == id(kBase));
    CHECK(p.exclusiveWith == std::vector<LayerId>{id(kMarkup)});
    // The choices a merge offers: every group a person sees but the one merged.
    const std::vector<LayerId> choices = ui::LayerMergeDialog::choices(tree, id(kNotes));
    CHECK(choices.size() == 7);
    CHECK(std::find(choices.begin(), choices.end(), id(kNotes)) == choices.end());
}

// D7-47(m), the user's choice 2026-11-29 after M-10 found Acrobat 26.2 disabling a layer under a hidden parent: a group
// nested under a hidden group is HIDDEN TOO. The engine is handed the own states with the nested groups added -- when a
// person hides the parent, at open, and after a command -- the nested rows' eyes are unticked and cannot be ticked, and
// each group's own state comes back when its parent is shown. Over the fake backend, which RECORDS each view: that the
// engine then draws none of a nested group's content is `/OFF`'s, which `render.layers.view_state` holds (convention 19).
TEST_CASE("layerspane a group nested under a hidden group is hidden too", "[layers][A-108][D7-47m]")
{
    Opened o;
    const auto lastView = [&o] {
        REQUIRE_FALSE(o.fixture.backend.layerViews.empty());
        const auto& v = o.fixture.backend.layerViews.back().second;
        return std::set<LayerId>(v.begin(), v.end());
    };
    // AT OPEN no group is under a hidden one, so nothing is handed: the engine draws by the file's own rule, as before.
    CHECK(o.fixture.backend.layerViews.empty());
    CHECK_FALSE(o.pane->hiddenByParent(id(kNotes)));

    // MARKUP hidden by its own eye first, then ANNOTATIONS hidden: both children hidden, the view keyed by them.
    REQUIRE(o.pane->clickEye(id(kMarkup)));
    QCoreApplication::processEvents();
    REQUIRE(o.pane->clickEye(id(kAnnotations)));
    QCoreApplication::processEvents();
    const std::set<LayerId> nested{id(kAnnotations), id(kNotes), id(kMarkup), id(kFr), id(kPrint)};
    CHECK(lastView() == nested);
    CHECK(o.fixture.renderScheduler.layerView(o.document->handle()) == core::LayerView::key(nested));
    CHECK(o.document->drawnHiddenLayers() == nested);
    CHECK(o.document->hiddenLayers() == std::set<LayerId>{id(kAnnotations), id(kMarkup), id(kFr), id(kPrint)});
    CHECK_FALSE(o.document->isDirty());
    // THE NESTED ROWS: unticked, not tickable, saying why; `layer.show` and `layer.hide` disabled on them.
    CHECK(o.pane->hiddenByParent(id(kNotes)));
    CHECK(o.pane->hiddenByParent(id(kMarkup)));
    CHECK(o.pane->eyeOf(id(kNotes)) == std::optional<bool>(false));
    CHECK_FALSE(o.pane->clickEye(id(kNotes)));
    CHECK_FALSE(o.pane->hiddenByParent(id(kAnnotations)));
    CHECK_FALSE(o.pane->hiddenByParent(id(kEn)));   // under a collection, which hides nothing
    REQUIRE(o.pane->selectLayer(id(kNotes)));
    CHECK_FALSE(o.fixture.actions.isEnabled(ActionId::LayerShow));
    CHECK_FALSE(o.fixture.actions.isEnabled(ActionId::LayerHide));
    // A RENAME of a nested row is a rename, never read as its eye: one command, the view not handed again.
    // Counted at the PANE's signal too: a rename misread as the eye asks to hide it, which the window refuses (a nested
    // group cannot be hidden), so no view would show it.
    const std::size_t viewsBefore = o.fixture.backend.layerViews.size();
    int eyeRequests = 0;
    const QMetaObject::Connection counting =
        QObject::connect(o.pane, &ui::LayersPane::visibilityRequested, o.pane, [&eyeRequests] { ++eyeRequests; });
    QTreeWidgetItem* row = o.pane->currentItem();
    REQUIRE(row != nullptr);
    row->setText(0, QStringLiteral("Notes"));
    QCoreApplication::processEvents();
    QObject::disconnect(counting);
    CHECK(eyeRequests == 0);
    const core::Layer* renamed = o.sink().layersSet.find(id(kNotes));
    REQUIRE(renamed != nullptr);   // no command reached the sink, which then holds no tree
    CHECK(renamed->name == QStringLiteral("Notes"));
    CHECK(o.fixture.backend.layerViews.size() == viewsBefore);
    CHECK(o.document->hiddenLayers().count(id(kNotes)) == 0);

    // ANNOTATIONS SHOWN AGAIN: each child as its own eye left it -- Notes drawn, Markup still hidden.
    REQUIRE(o.pane->clickEye(id(kAnnotations)));
    QCoreApplication::processEvents();
    CHECK(lastView() == std::set<LayerId>{id(kMarkup), id(kFr), id(kPrint)});
    CHECK_FALSE(o.pane->hiddenByParent(id(kNotes)));
    CHECK(o.pane->eyeOf(id(kNotes)) == std::optional<bool>(true));
    CHECK(o.pane->eyeOf(id(kMarkup)) == std::optional<bool>(false));
}

// D7-47(a) and (m) AFTER A COMMAND -- the user's choices 2026-11-29, after M-10 step 6. The tab's view is FIXED AT OPEN:
// a command changing what the document does at open changes nothing on screen until it is opened again -- though the
// engine's own rule would now hide that group, so the window hands it the view the screen keeps -- while a command that
// NESTS a group under a hidden group hides it at once, and its undo shows it.
TEST_CASE("layerspane a command hides what it nests under a hidden group and never what the document does at open", "[layers][A-108][D7-47m]")
{
    Opened fresh;
    Answers answers;
    const auto lastView = [&fresh] {
        REQUIRE_FALSE(fresh.fixture.backend.layerViews.empty());
        const auto& v = fresh.fixture.backend.layerViews.back().second;
        return std::set<LayerId>(v.begin(), v.end());
    };
    // WHAT THE DOCUMENT DOES AT OPEN: Annotations not shown at open, no eye of this tab moved -- the document changes,
    // the screen does not. (Until this choice a tab no eye had moved followed it, and hid both nested groups at once.)
    ui::LayerPropertiesDialog::setAnswerForTesting([](const core::LayerProperties& initial) {
        core::LayerProperties out = initial;
        out.defaultOn = false;
        return std::optional<core::LayerProperties>(out);
    });
    REQUIRE(fresh.pane->selectLayer(id(kAnnotations)));
    REQUIRE(fresh.fixture.actions.dispatch(ActionId::LayerProperties, core::KeyContext::Global));
    QCoreApplication::processEvents();
    const core::Layer* annotations = fresh.sink().layersSet.find(id(kAnnotations));
    REQUIRE(annotations != nullptr);
    CHECK_FALSE(annotations->defaultOn);
    CHECK(fresh.document->hiddenLayers() == std::set<LayerId>{id(kFr), id(kPrint)});
    CHECK(fresh.pane->eyeOf(id(kAnnotations)) == std::optional<bool>(true));
    CHECK_FALSE(fresh.pane->hiddenByParent(id(kNotes)));
    // ... and the engine handed the view the screen keeps, since its own rule would now hide Annotations.
    CHECK(lastView() == std::set<LayerId>{id(kFr), id(kPrint)});
    CHECK(fresh.fixture.renderScheduler.layerView(fresh.document->handle()) == core::LayerView::key({id(kFr), id(kPrint)}));
    REQUIRE(fresh.document->journal()->undo());
    QCoreApplication::processEvents();
    CHECK(lastView() == std::set<LayerId>{id(kFr), id(kPrint)});

    // NESTED UNDER A HIDDEN GROUP BY A COMMAND: Annotations hidden by its eye, then Screen only moved under it -- hidden
    // at once, and shown again by the undo.
    REQUIRE(fresh.pane->clickEye(id(kAnnotations)));
    QCoreApplication::processEvents();
    ui::LayerPropertiesDialog::setAnswerForTesting([](const core::LayerProperties& initial) {
        core::LayerProperties out = initial;
        out.parent = id(kAnnotations);
        return std::optional<core::LayerProperties>(out);
    });
    REQUIRE(fresh.pane->selectLayer(id(kScreen)));
    REQUIRE(fresh.fixture.actions.dispatch(ActionId::LayerProperties, core::KeyContext::Global));
    QCoreApplication::processEvents();
    CHECK(lastView() == std::set<LayerId>{id(kAnnotations), id(kNotes), id(kMarkup), id(kScreen), id(kFr), id(kPrint)});
    CHECK(fresh.pane->hiddenByParent(id(kScreen)));
    REQUIRE(fresh.document->journal()->undo());
    QCoreApplication::processEvents();
    CHECK(lastView() == std::set<LayerId>{id(kAnnotations), id(kNotes), id(kMarkup), id(kFr), id(kPrint)});
    CHECK_FALSE(fresh.pane->hiddenByParent(id(kScreen)));
}

// D7-47(m) AT OPEN: a document whose parent group is hidden when it opens hands the view BEFORE any tile is asked for --
// the engine's own rule would draw the children.
TEST_CASE("layerspane a document opened with a hidden parent hands its nested groups at once", "[layers][A-108][D7-47m]")
{
    core::LayerTree tree = layersShape();
    tree.find(id(kAnnotations))->defaultOn = false;
    Opened o(std::move(tree));
    REQUIRE(o.fixture.backend.layerViews.size() == 1);
    const auto& v = o.fixture.backend.layerViews.front().second;
    const std::set<LayerId> nested{id(kAnnotations), id(kNotes), id(kMarkup), id(kFr), id(kPrint)};
    CHECK(std::set<LayerId>(v.begin(), v.end()) == nested);
    CHECK(o.fixture.renderScheduler.layerView(o.document->handle()) == core::LayerView::key(nested));
    CHECK(o.document->view()->tiles().requestAt(0, core::render::TileRect{0, 0, 8, 8}, 1.0, core::PageRotation::None).hiddenLayers
          == core::LayerView::key(nested));
    CHECK(o.pane->hiddenByParent(id(kNotes)));
    CHECK_FALSE(o.document->isDirty());
}
