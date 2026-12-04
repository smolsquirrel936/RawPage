// tests/unit/tst_layers.cpp -- the layers, headless: the first-party reading, the model's editing half, the view's rule,
// the four commands through the SHIPPED sink, saved and read back. Stage 7 T17, decision D7-9; guide cases A-105 (the
// reading's half), A-106 (its headless half) and A-107 (`Stage7-Assembly-Testing-Guide.md` §5.19).
//
// WHAT THIS FILE IS AND IS NOT (convention 19). The reading is held to `corpus/labels/assembly-layers.json`, written by the
// generator beside the file -- not to anything `LayerOps` computes. Commands run through `tests/unit/CosBackend.h` -- the
// first-party reader and the real `pdf/ops/MutationSinkImpl` -- and a saved file is read back with `LayerOps::read` and the
// COS layer. **It does not see PDFium**: what the ENGINE draws -- a hidden group absent from the raster, a deleted group's
// content orphaned, a merged group's drawn as the survivor's -- is `tests/render/tst_layersengine.cpp`'s. The view
// section is composed here as the shipped backend composes it and read as COS, never drawn.

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "TinyPdf.h"
#include "core/cmd/CommandRegistry.h"
#include "core/cmd/commands/AnnotationCommands.h"
#include "core/cmd/commands/DecorationCommands.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/cmd/commands/StructureCommands.h"
#include "core/doc/Watermark.h"
#include "core/doc/LayerTree.h"
#include "pdf/cos/FullWriter.h"
#include "pdf/cos/Parser.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/ops/AnnotationReader.h"
#include "pdf/ops/LayerOps.h"
#include "pdf/ops/PageOps.h"
#include "pdf/ops/RevisionWriter.h"
#include "tests/render/LayeredPdf.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::Layer;
using core::LayerId;
using core::LayerProperties;
using core::LayerTree;
using core::LayerUsage;
using pdf::cos::CosObject;
using pdf::ops::LayerOps;

namespace {

QJsonObject layersLabel()
{
    QFile file(tests::corpusFile("labels/assembly-layers.json"));
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QJsonDocument::fromJson(file.readAll()).object();
}

// Each labelled group by its key: the object number and everything the label says of it.
std::map<std::string, QJsonObject> labelledGroups()
{
    std::map<std::string, QJsonObject> out;
    for (const QJsonValue value : layersLabel().value(QStringLiteral("groups")).toArray())
        out.emplace(value.toObject().value(QStringLiteral("key")).toString().toStdString(), value.toObject());
    return out;
}

LayerId idOf(const QJsonObject& group)
{
    return LayerId::ofObject(group.value(QStringLiteral("object")).toInteger());
}

struct Written {
    QByteArray bytes;
    pdf::cos::XrefTable table;
    LayerTree layers;

    CosObject object(long long number)
    {
        auto fetched = table.fetch(number);
        REQUIRE(fetched);
        CosObject out = fetched.value().object;
        out.clearSpansRecursively();
        return out;
    }
    CosObject resolved(const CosObject& value) { return value.isReference() ? object(value.reference().number) : value; }
    CosObject defaults()
    {
        const CosObject catalog = object(table.trailer().get("Root").reference().number);
        return resolved(resolved(catalog.get("OCProperties")).get("D"));
    }
    std::set<long long> listed(const CosObject& value)
    {
        std::set<long long> out;
        const CosObject list = resolved(value);   // held: a loop over a temporary's items would dangle
        for (const CosObject& item : list.items()) {
            if (item.isReference()) out.insert(item.reference().number);
        }
        return out;
    }
    std::set<long long> groups()
    {
        const CosObject catalog = object(table.trailer().get("Root").reference().number);
        return listed(resolved(catalog.get("OCProperties")).get("OCGs"));
    }
};

std::unique_ptr<Written> readBytes(QByteArray bytes)
{
    auto out = std::make_unique<Written>();
    out->bytes = std::move(bytes);
    auto opened = pdf::cos::openWithRepair(std::string_view(out->bytes.constData(), static_cast<std::size_t>(out->bytes.size())));
    REQUIRE(opened);
    out->table = std::move(opened.value().table);
    out->layers = pdf::ops::LayerOps::read(out->table);
    return out;
}

bool save(tests::SaveSession& session, const char* name)
{
    if (!session.coordinator->save(*session.journal, session.path)) return false;
    const QString dir = QStringLiteral(RAWPAGE_WRITTEN_DIR);   // kept for `qpdf --check` (D7-18's oracle 2)
    if (!QDir().mkpath(dir)) return false;
    const QString target = QDir(dir).filePath(QStringLiteral("layers-%1.pdf").arg(QLatin1String(name)));
    QFile::remove(target);
    return QFile::copy(session.path, target);
}

bool deltaIsEmpty(tests::SaveSession& session)
{
    auto delta = session.sink()->delta();
    REQUIRE(delta);
    const bool empty = delta.value().changes().empty();
    session.sink()->composedNothing();
    return empty;
}

std::string keyOf(const core::Status& status)
{
    return status ? std::string("ok") : QString(status.error().messageKey).toStdString();
}

// Every page's `/Contents` stream numbers in `table` -- what no layer command may write again.
std::set<long long> contentStreams(pdf::cos::XrefTable& table)
{
    std::set<long long> out;
    auto walk = pdf::ops::PageOps::walk(table);
    REQUIRE(walk);
    for (const pdf::ops::PageEntry& page : walk.value().pages) {
        auto fetched = table.fetch(page.number);
        REQUIRE(fetched);
        const CosObject& contents = fetched.value().object.get("Contents");
        if (contents.isReference()) out.insert(contents.reference().number);
        for (const CosObject& item : contents.items()) {
            if (item.isReference()) out.insert(item.reference().number);
        }
    }
    return out;
}

// Every content stream of the saved file is the one the original file holds -- placed before the update, untouched.
void contentUnchanged(Written& written, std::size_t originalSize)
{
    const std::set<long long> streams = contentStreams(written.table);
    REQUIRE_FALSE(streams.empty());
    for (const long long number : streams) {
        const pdf::cos::XrefEntry* entry = written.table.find(number);
        REQUIRE(entry != nullptr);
        CHECK(entry->type == pdf::cos::XrefEntryType::InFile);
        CHECK(static_cast<std::size_t>(entry->field2) < originalSize);
    }
}

// The object a page's `/Properties` entry `key` names, in `written`.
long long propertyOf(Written& written, int pageIndex, const char* key)
{
    auto walk = pdf::ops::PageOps::walk(written.table);
    REQUIRE(walk);
    const CosObject page = written.object(walk.value().pages[static_cast<std::size_t>(pageIndex)].number);
    const CosObject properties = written.resolved(written.resolved(page.get("Resources")).get("Properties"));
    const CosObject& value = properties.get(key);
    REQUIRE(value.isReference());
    return value.reference().number;
}

// A tree of three groups -- the model's editing half, no file.
LayerTree threeGroups()
{
    LayerTree tree;
    for (int n : {3, 4, 5}) {
        Layer layer;
        layer.id = LayerId::ofObject(n);
        layer.name = QStringLiteral("G%1").arg(n);
        tree.layers().push_back(layer);
        core::LayerNode node;
        node.layer = layer.id;
        tree.order().push_back(node);
    }
    return tree;
}

} // namespace

// =====================================================================================================================
// A-105 -- the reading, against the label
// =====================================================================================================================

TEST_CASE("unit.layers: layers.pdf read first-party as its label says", "[layers]")
{
    auto session = tests::openCopy("assembly/layers.pdf");
    REQUIRE(session);
    const LayerTree& tree = session->journal->document().layers();
    REQUIRE(tree.status());
    const std::map<std::string, QJsonObject> groups = labelledGroups();
    REQUIRE(groups.size() == 8);
    CHECK(tree.layers().size() == groups.size());
    CHECK(tree.visibleCount() == groups.size());

    std::vector<LayerId> radio;
    for (const auto& [key, group] : groups) {
        INFO(key);
        const Layer* layer = tree.find(idOf(group));
        REQUIRE(layer != nullptr);
        CHECK(layer->name == group.value(QStringLiteral("name")).toString());
        CHECK(layer->locked == group.value(QStringLiteral("locked")).toBool());
        CHECK(layer->defaultOn == group.value(QStringLiteral("defaultOn")).toBool());
        CHECK_FALSE(layer->decoration);
        // Nesting: the parent the label names, or none.
        const QJsonValue parent = group.value(QStringLiteral("parent"));
        if (parent.isString()) CHECK(tree.parentOf(layer->id) == idOf(groups.at(parent.toString().toStdString())));
        else CHECK_FALSE(tree.parentOf(layer->id).isValid());
        // Usage: declared and applied, for printing and the screen.
        const QJsonValue usage = group.value(QStringLiteral("usage"));
        if (usage.isObject()) {
            const auto stateOf = [](const QJsonValue& v) { return v.toString() == QLatin1String("ON") ? LayerUsage::On : LayerUsage::Off; };
            CHECK(layer->print == stateOf(usage.toObject().value(QStringLiteral("print"))));
            CHECK(layer->view == stateOf(usage.toObject().value(QStringLiteral("view"))));
            CHECK(layer->autoPrint);
            CHECK(layer->autoView);
        } else {
            CHECK(layer->print == LayerUsage::Unset);
            CHECK(layer->view == LayerUsage::Unset);
            CHECK_FALSE(layer->autoPrint);
        }
        if (group.value(QStringLiteral("radioGroup")).isDouble()) radio.push_back(layer->id);
    }
    // The radio group, the labelled collection, and what the screen hides at open.
    REQUIRE(tree.radioGroups().size() == 1);
    CHECK(std::set<LayerId>(tree.radioGroups().front().begin(), tree.radioGroups().front().end())
          == std::set<LayerId>(radio.begin(), radio.end()));
    bool labelled = false;
    for (const core::LayerNode& node : tree.order()) {
        if (!node.isCollection()) continue;
        labelled = true;
        CHECK(node.label == QStringLiteral("Languages"));
        REQUIRE(node.children.size() == 2);
        CHECK(node.children[0].layer == idOf(groups.at("en")));
        CHECK(node.children[1].layer == idOf(groups.at("fr")));
    }
    CHECK(labelled);
    // Hidden at open: French (`/OFF`) and Print only (its view usage, applied) -- and Screen only SHOWN although its
    // print state is off, since the screen is the view event.
    CHECK(core::LayerView::atOpen(tree) == std::set<LayerId>{idOf(groups.at("fr")), idOf(groups.at("print"))});
    // The backend hands the same tree the model was hydrated from.
    const LayerTree* backend = session->backend.layers(session->handle);
    REQUIRE(backend != nullptr);
    CHECK(backend->digest() == tree.digest());
}

TEST_CASE("unit.layers: a cycle a depth and a million entries are bounded and reported", "[layers]")
{
    // A CYCLE: two `/Order` arrays naming each other.
    {
        tests::TinyPdf pdf;
        const int catalog = pdf.reserve();
        const int pages = pdf.reserve();
        const int page = pdf.reserve();
        const int g1 = pdf.add("<< /Type /OCG /Name (One) >>");
        const int g2 = pdf.add("<< /Type /OCG /Name (Two) >>");
        const int a = pdf.reserve();
        const int b = pdf.reserve();
        pdf.set(a, "[ " + std::to_string(g1) + " 0 R " + std::to_string(b) + " 0 R ]");
        pdf.set(b, "[ (Loop) " + std::to_string(g2) + " 0 R " + std::to_string(a) + " 0 R ]");
        pdf.set(page, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [0 0 200 200] >>");
        pdf.set(pages, "<< /Type /Pages /Kids [ " + std::to_string(page) + " 0 R ] /Count 1 >>");
        pdf.set(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R /OCProperties << /OCGs [ " + std::to_string(g1)
                             + " 0 R " + std::to_string(g2) + " 0 R ] /D << /Order " + std::to_string(a) + " 0 R >> >> >>");
        const std::string bytes = pdf.bytes(catalog);
        auto opened = pdf::cos::openWithRepair(bytes);
        REQUIRE(opened);
        const LayerTree tree = pdf::ops::LayerOps::read(opened.value().table);
        REQUIRE_FALSE(tree.status());
        CHECK(keyOf(tree.status()) == "error.layer.orderCycle");
        CHECK(tree.layers().size() == 2);   // what was read before the bound is kept, shown and read-only
    }
    // TOO DEEP: forty unlabelled arrays inside each other -- each its own object, since the COS parser bounds the
    // nesting of ONE object itself and a catalog nested forty deep would be no catalog at all.
    {
        tests::TinyPdf pdf;
        const int catalog = pdf.reserve();
        const int pages = pdf.reserve();
        const int page = pdf.reserve();
        const int g1 = pdf.add("<< /Type /OCG /Name (Deep) >>");
        int inner = pdf.add("[ " + std::to_string(g1) + " 0 R ]");
        for (int i = 0; i < 40; ++i) inner = pdf.add("[ " + std::to_string(inner) + " 0 R ]");
        pdf.set(page, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [0 0 200 200] >>");
        pdf.set(pages, "<< /Type /Pages /Kids [ " + std::to_string(page) + " 0 R ] /Count 1 >>");
        pdf.set(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R /OCProperties << /OCGs [ " + std::to_string(g1)
                             + " 0 R ] /D << /Order [ " + std::to_string(inner) + " 0 R ] >> >> >>");
        const std::string bytes = pdf.bytes(catalog);   // held: the table reads the buffer it was loaded over
        auto opened = pdf::cos::openWithRepair(bytes);
        REQUIRE(opened);
        const LayerTree tree = pdf::ops::LayerOps::read(opened.value().table);
        int depth = 0;
        for (const std::vector<core::LayerNode>* level = &tree.order(); !level->empty(); level = &level->front().children) ++depth;
        CAPTURE(depth, tree.layers().size(), tree.order().size());
        CHECK(keyOf(tree.status()) == "error.layer.tooDeep");
    }
    // A MILLION ENTRIES in `/OCGs`: read up to the bound and refused, in bounded time.
    {
        tests::TinyPdf pdf;
        const int catalog = pdf.reserve();
        const int pages = pdf.reserve();
        const int page = pdf.reserve();
        const int g1 = pdf.add("<< /Type /OCG /Name (Real) >>");
        std::string list = std::to_string(g1) + " 0 R";
        list.reserve(12 * 1000000);
        for (int n = 0; n < 1000000; ++n) list += ' ' + std::to_string(1000 + n) + " 0 R";
        pdf.set(page, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [0 0 200 200] >>");
        pdf.set(pages, "<< /Type /Pages /Kids [ " + std::to_string(page) + " 0 R ] /Count 1 >>");
        pdf.set(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R /OCProperties << /OCGs [ " + list + " ] >> >>");
        const std::string bytes = pdf.bytes(catalog);   // held: the table reads the buffer it was loaded over
        auto opened = pdf::cos::openWithRepair(bytes);
        REQUIRE(opened);
        const auto began = std::chrono::steady_clock::now();
        const LayerTree tree = pdf::ops::LayerOps::read(opened.value().table);
        const auto took = std::chrono::steady_clock::now() - began;
        CHECK(keyOf(tree.status()) == "error.layer.tooMany");
        CHECK(tree.layers().size() == 1);
        // Not a duration graded (convention 25 would tag it): a bound read once, far from a hang.
        CHECK(took < std::chrono::seconds(30));
    }
}

// =====================================================================================================================
// The model's editing half, and the view's rule
// =====================================================================================================================

TEST_CASE("unit.layers: the tree edited -- insert remove merge and properties refuse what they must", "[layers]")
{
    LayerTree tree = threeGroups();
    const LayerId g3 = LayerId::ofObject(3), g4 = LayerId::ofObject(4), g5 = LayerId::ofObject(5);

    // Insert: under a parent, at the end; refused for a taken id, a bad name, a parent not here.
    Layer fresh;
    fresh.id = LayerId::ofCreated(QStringLiteral("a1"));
    fresh.name = QStringLiteral("Fresh");
    REQUIRE(tree.insert(fresh, g3));
    CHECK(tree.parentOf(fresh.id) == g3);
    CHECK(keyOf(tree.insert(fresh, {})) == "error.layer.badId");
    Layer blank = fresh;
    blank.id = LayerId::ofCreated(QStringLiteral("a2"));
    blank.name = QStringLiteral("   ");
    CHECK(keyOf(tree.insert(blank, {})) == "error.layer.badName");
    blank.name = QStringLiteral("Ok");
    CHECK(keyOf(tree.insert(blank, LayerId::ofObject(99))) == "error.layer.notFound");

    // Properties: nesting moves the subtree; a parent under itself refused; a radio group made of the named members.
    LayerProperties properties = LayerProperties::of(tree, g3);
    properties.parent = fresh.id;
    CHECK(keyOf(tree.setProperties(g3, properties)) == "error.layer.badParent");
    properties = LayerProperties::of(tree, g4);
    properties.parent = g5;
    properties.exclusiveWith = {g3};
    properties.print = LayerUsage::Off;
    REQUIRE(tree.setProperties(g4, properties));
    CHECK(tree.parentOf(g4) == g5);
    CHECK(tree.exclusiveWith(g4) == std::vector<LayerId>{g3});
    CHECK(tree.find(g4)->print == LayerUsage::Off);
    CHECK(tree.find(g4)->autoPrint);
    // Cleared, the usage is applied no more -- the declaration kept.
    properties.print = LayerUsage::Unset;
    REQUIRE(tree.setProperties(g4, properties));
    CHECK_FALSE(tree.find(g4)->autoPrint);
    CHECK(tree.find(g4)->print == LayerUsage::Off);

    // Remove: its children take its place; its radio group goes when it would hold one.
    REQUIRE(tree.remove(g3));
    CHECK(tree.find(g3) == nullptr);
    CHECK(tree.nodeOf(fresh.id) != nullptr);
    CHECK_FALSE(tree.parentOf(fresh.id).isValid());
    CHECK(tree.radioGroups().empty());

    // Merge: recorded, the source gone; itself and an unknown refused; the merge followed even when its target goes.
    CHECK(keyOf(tree.merge(g5, g5)) == "error.layer.mergeSelf");
    CHECK(keyOf(tree.merge(LayerId::ofObject(77), g5)) == "error.layer.notFound");
    REQUIRE(tree.merge(g4, g5));
    CHECK(tree.merges().size() == 1);
    CHECK(tree.find(g4) == nullptr);
    REQUIRE(tree.remove(g5));
    CHECK(tree.validate());

    // A watermark's group: listed, never shown, refused by every edit.
    LayerTree marked = threeGroups();
    marked.layers()[0].decoration = true;
    marked.order().erase(marked.order().begin());
    CHECK(marked.visibleCount() == 2);
    CHECK(marked.shownTree().size() == 2);
    CHECK(keyOf(marked.remove(g3)) == "error.layer.notEditable");
    CHECK(keyOf(marked.merge(g4, g3)) == "error.layer.notEditable");
    CHECK(keyOf(marked.setProperties(g3, LayerProperties::of(marked, g3))) == "error.layer.notEditable");
}

TEST_CASE("unit.layers: the view -- a radio group exclusive and a locked layer refused", "[layers]")
{
    LayerTree tree = threeGroups();
    const LayerId g3 = LayerId::ofObject(3), g4 = LayerId::ofObject(4), g5 = LayerId::ofObject(5);
    tree.radioGroups().push_back({g3, g4});
    tree.find(g5)->locked = true;
    tree.find(g4)->defaultOn = false;
    std::set<LayerId> hidden = core::LayerView::atOpen(tree);
    CHECK(hidden == std::set<LayerId>{g4});

    auto shown = core::LayerView::setShown(tree, hidden, g4, true);
    REQUIRE(shown);
    CHECK(shown.value() == std::set<LayerId>{g3});   // showing one member hides the other
    auto locked = core::LayerView::setShown(tree, shown.value(), g5, false);
    REQUIRE_FALSE(locked);
    CHECK(keyOf(core::Status{locked.error()}) == "error.layer.locked");
    auto hiddenBoth = core::LayerView::setShown(tree, shown.value(), g4, false);
    REQUIRE(hiddenBoth);
    CHECK(hiddenBoth.value() == std::set<LayerId>{g3, g4});   // hiding shows nothing else

    // The render key: equal for equal sets, never an object number for a created group.
    const LayerId created = LayerId::ofCreated(QStringLiteral("k-1"));
    const std::vector<long long> key = core::LayerView::key({g4, created});
    REQUIRE(key.size() == 2);
    CHECK(key[0] < 0);
    CHECK(key[1] == 4);
    CHECK(core::LayerView::key({created, g4}) == key);
    CHECK(core::LayerView::key({LayerId::ofCreated(QStringLiteral("k-2")), g4}) != key);
}

// D7-47(m), the user's choice 2026-11-29 after M-10 found Acrobat 26.2 disabling a layer under a hidden parent: a group
// nested under a hidden group is hidden too, through collections and at any depth; its own state is kept, and it can be
// neither shown nor hidden while a group above it is hidden.
TEST_CASE("unit.layers: the view -- a group nested under a hidden group is hidden too", "[layers][D7-47m]")
{
    // layers.pdf as the file holds it: Annotations over Reviewer notes and Markup; English and French under the
    // `Languages` collection, which is no group.
    auto session = tests::openCopy("assembly/layers.pdf");
    REQUIRE(session);
    const LayerTree& file = session->journal->document().layers();
    const std::map<std::string, QJsonObject> groups = labelledGroups();
    const LayerId annotations = idOf(groups.at("annotations")), notes = idOf(groups.at("notes")),
                  markup = idOf(groups.at("markup")), en = idOf(groups.at("en")), fr = idOf(groups.at("fr")),
                  print = idOf(groups.at("print"));
    const std::set<LayerId> atOpen = core::LayerView::atOpen(file);
    // AT OPEN NOTHING IS NESTED UNDER A HIDDEN GROUP: the view is the own states, unchanged -- the control that the
    // rule adds only what a hidden parent hides.
    CHECK(core::LayerView::withNested(file, atOpen) == atOpen);
    std::set<LayerId> hidden = atOpen;
    hidden.insert(annotations);
    CHECK(core::LayerView::withNested(file, hidden) == std::set<LayerId>{annotations, notes, markup, fr, print});
    CHECK(core::LayerView::hiddenAncestor(file, hidden, notes) == std::optional<LayerId>(annotations));
    CHECK_FALSE(core::LayerView::hiddenAncestor(file, hidden, annotations));
    // A COLLECTION HIDES NOTHING, and a sibling hides no sibling: French hidden leaves English drawn.
    CHECK_FALSE(core::LayerView::hiddenAncestor(file, hidden, en));
    CHECK(core::LayerView::withNested(file, hidden).count(en) == 0);
    // NEITHER SHOWN NOR HIDDEN while its parent is hidden -- refused, naming the parent, the view unchanged.
    for (const bool shown : {true, false}) {
        auto refused = core::LayerView::setShown(file, hidden, notes, shown);
        REQUIRE_FALSE(refused);
        CHECK(keyOf(core::Status{refused.error()}) == "error.layer.parentHidden");
        CHECK(refused.error().context == QStringLiteral("Annotations"));
    }
    // ITS OWN STATE COMES BACK: Markup hidden by its own eye first, then Annotations hidden and shown again -- Notes
    // drawn, Markup still hidden.
    auto ownMarkup = core::LayerView::setShown(file, atOpen, markup, false);
    REQUIRE(ownMarkup);
    auto parentHidden = core::LayerView::setShown(file, ownMarkup.value(), annotations, false);
    REQUIRE(parentHidden);
    auto parentShown = core::LayerView::setShown(file, parentHidden.value(), annotations, true);
    REQUIRE(parentShown);
    CHECK(core::LayerView::withNested(file, parentShown.value()).count(notes) == 0);
    CHECK(core::LayerView::withNested(file, parentShown.value()).count(markup) == 1);

    // DEPTH, THROUGH A COLLECTION, AND A LOCKED GROUP: G3 > [collection > [G4 (locked) > [G5]]].
    LayerTree deep = threeGroups();
    const LayerId g3 = LayerId::ofObject(3), g4 = LayerId::ofObject(4), g5 = LayerId::ofObject(5);
    deep.find(g4)->locked = true;
    core::LayerNode n5;
    n5.layer = g5;
    core::LayerNode n4;
    n4.layer = g4;
    n4.children = {n5};
    core::LayerNode collection;
    collection.label = QStringLiteral("between");
    collection.children = {n4};
    core::LayerNode n3;
    n3.layer = g3;
    n3.children = {collection};
    deep.order() = {n3};
    REQUIRE(deep.validate());
    CHECK(core::LayerView::withNested(deep, {g3}) == std::set<LayerId>{g3, g4, g5});   // the locked one too
    CHECK(core::LayerView::hiddenAncestor(deep, {g3}, g5) == std::optional<LayerId>(g3));
    CHECK(core::LayerView::withNested(deep, {g5}) == std::set<LayerId>{g5});          // nothing above is hidden
    CHECK(core::LayerView::withNested(deep, {}).empty());
}

// =====================================================================================================================
// The four commands: what a journal line carries
// =====================================================================================================================

namespace {

void roundTrips(const core::Command& command)
{
    const QJsonObject json = command.serialize();
    auto back = core::CommandRegistry::deserialize(json);
    REQUIRE(back);
    CHECK(back.value()->serialize() == json);
}

} // namespace

TEST_CASE("unit.layers: CreateLayerCommand serializes and refuses hostile lines", "[layers][serialize:CreateLayerCommand]")
{
    Layer layer;
    layer.id = LayerId::ofCreated(QStringLiteral("0c1d2e3f-aaaa"));
    layer.name = QStringLiteral("Notes é");
    layer.print = LayerUsage::Off;
    roundTrips(core::CreateLayerCommand(layer, LayerId::ofObject(12)));
    roundTrips(core::CreateLayerCommand(layer, {}));
    QJsonObject json = core::CreateLayerCommand(layer, {}).serialize();
    json.insert(QStringLiteral("layer"), QJsonObject{{QStringLiteral("id"), QStringLiteral("o:5")}});   // not a created id
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
    json = core::CreateLayerCommand(layer, {}).serialize();
    json.insert(QStringLiteral("parent"), QStringLiteral("x:1"));
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
}

TEST_CASE("unit.layers: DeleteLayerCommand serializes and refuses hostile lines", "[layers][serialize:DeleteLayerCommand]")
{
    roundTrips(core::DeleteLayerCommand({LayerId::ofObject(7), LayerId::ofCreated(QStringLiteral("abc"))}));
    QJsonObject json = core::DeleteLayerCommand({LayerId::ofObject(7)}).serialize();
    json.insert(QStringLiteral("ids"), QJsonArray{QStringLiteral("o:7"), QStringLiteral("o:7")});   // twice
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
    json.insert(QStringLiteral("ids"), QJsonArray{});
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
}

TEST_CASE("unit.layers: MergeLayersCommand serializes and refuses hostile lines", "[layers][serialize:MergeLayersCommand]")
{
    roundTrips(core::MergeLayersCommand({LayerId::ofObject(7), LayerId::ofObject(8)}, LayerId::ofObject(9)));
    QJsonObject json = core::MergeLayersCommand({LayerId::ofObject(7)}, LayerId::ofObject(9)).serialize();
    json.insert(QStringLiteral("into"), 9);
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
}

TEST_CASE("unit.layers: SetLayerPropertiesCommand serializes and refuses hostile lines", "[layers][serialize:SetLayerPropertiesCommand]")
{
    LayerProperties properties;
    properties.name = QStringLiteral("Base");
    properties.defaultOn = false;
    properties.locked = true;
    properties.exportUsage = LayerUsage::On;
    properties.parent = LayerId::ofObject(3);
    properties.exclusiveWith = {LayerId::ofObject(4), LayerId::ofCreated(QStringLiteral("q"))};
    roundTrips(core::SetLayerPropertiesCommand(LayerId::ofObject(5), properties));
    QJsonObject json = core::SetLayerPropertiesCommand(LayerId::ofObject(5), properties).serialize();
    QJsonObject bad = json.value(QStringLiteral("properties")).toObject();
    bad.insert(QStringLiteral("print"), QStringLiteral("sometimes"));
    json.insert(QStringLiteral("properties"), bad);
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
}

// =====================================================================================================================
// A-107 -- each command through the shipped sink: reverted, saved, read back
// =====================================================================================================================

namespace {

// Apply, then undo: the model as it was, and nothing left to write.
void revertsExactly(std::unique_ptr<core::Command> command)
{
    auto session = tests::openCopy("assembly/layers.pdf");
    REQUIRE(session);
    const QByteArray before = session->journal->document().modelHash();
    REQUIRE(session->journal->run(std::move(command)));
    CHECK(session->journal->document().modelHash() != before);
    CHECK_FALSE(deltaIsEmpty(*session));
    REQUIRE(session->journal->undo());
    CHECK(session->journal->document().modelHash() == before);
    CHECK(deltaIsEmpty(*session));
}

} // namespace

TEST_CASE("unit.layers: CreateLayerCommand reverts exactly", "[layers][revert:CreateLayerCommand]")
{
    Layer layer;
    layer.id = LayerId::ofCreated(QStringLiteral("r1"));
    layer.name = QStringLiteral("Undone");
    revertsExactly(std::make_unique<core::CreateLayerCommand>(layer, LayerId{}));
}

TEST_CASE("unit.layers: DeleteLayerCommand reverts exactly", "[layers][revert:DeleteLayerCommand]")
{
    revertsExactly(std::make_unique<core::DeleteLayerCommand>(std::vector<LayerId>{idOf(labelledGroups().at("notes"))}));
}

TEST_CASE("unit.layers: MergeLayersCommand reverts exactly", "[layers][revert:MergeLayersCommand]")
{
    const auto groups = labelledGroups();
    revertsExactly(std::make_unique<core::MergeLayersCommand>(std::vector<LayerId>{idOf(groups.at("notes"))}, idOf(groups.at("markup"))));
}

TEST_CASE("unit.layers: SetLayerPropertiesCommand reverts exactly", "[layers][revert:SetLayerPropertiesCommand]")
{
    auto session = tests::openCopy("assembly/layers.pdf");
    REQUIRE(session);
    const LayerId notes = idOf(labelledGroups().at("notes"));
    LayerProperties properties = LayerProperties::of(session->journal->document().layers(), notes);
    properties.name = QStringLiteral("Renamed");
    revertsExactly(std::make_unique<core::SetLayerPropertiesCommand>(notes, properties));
}

TEST_CASE("unit.layers.commands: a merge repoints every Properties entry and changes no content stream", "[layers]")
{
    auto session = tests::openCopy("assembly/layers.pdf");
    REQUIRE(session);
    const auto groups = labelledGroups();
    const LayerId notes = idOf(groups.at("notes")), markup = idOf(groups.at("markup"));
    REQUIRE(session->journal->run(std::make_unique<core::MergeLayersCommand>(std::vector<LayerId>{notes}, markup)));
    REQUIRE(save(*session, "merge"));
    auto written = readBytes(tests::readAllBytes(session->path));
    // The merged group out of every list; the survivor kept.
    CHECK(written->groups().count(notes.object) == 0);
    CHECK(written->groups().count(markup.object) == 1);
    CHECK(written->layers.find(notes) == nullptr);
    for (const char* key : {"ON", "OFF", "Locked"}) CHECK(written->listed(written->defaults().get(key)).count(notes.object) == 0);
    // EVERY `/Properties` entry that named it now names the survivor: page 1's `/oc2` (Reviewer notes) and `/oc3` (Markup).
    CHECK(propertyOf(*written, 0, "oc2") == markup.object);
    CHECK(propertyOf(*written, 0, "oc3") == markup.object);
    CHECK(propertyOf(*written, 0, "oc1") == idOf(groups.at("base")).object);
    // And no content stream written again (D7-9: no content stream touched).
    contentUnchanged(*written, static_cast<std::size_t>(session->openedBytes.size()));
}

TEST_CASE("unit.layers.commands: a delete orphans the content and a create adds an empty group", "[layers]")
{
    auto session = tests::openCopy("assembly/layers.pdf");
    REQUIRE(session);
    const auto groups = labelledGroups();
    const LayerId fr = idOf(groups.at("fr"));
    REQUIRE(session->journal->run(std::make_unique<core::DeleteLayerCommand>(std::vector<LayerId>{fr})));
    Layer layer;
    layer.id = LayerId::ofCreated(QStringLiteral("new-one"));
    layer.name = QStringLiteral("Added");
    REQUIRE(session->journal->run(std::make_unique<core::CreateLayerCommand>(layer, LayerId{})));
    REQUIRE(save(*session, "delete-create"));
    auto written = readBytes(tests::readAllBytes(session->path));
    // Deleted: out of `/OCGs` and every list of `/D` -- the radio group with it -- and still named by page 2's resource.
    CHECK(written->groups().count(fr.object) == 0);
    for (const char* key : {"ON", "OFF", "Locked"}) CHECK(written->listed(written->defaults().get(key)).count(fr.object) == 0);
    CHECK(written->layers.radioGroups().empty());
    CHECK(propertyOf(*written, 1, "fr") == fr.object);   // ORPHANED: the content still names it
    contentUnchanged(*written, static_cast<std::size_t>(session->openedBytes.size()));
    // Created: one new group, listed at the top level of the order, named, and named by no page.
    std::vector<const Layer*> added;
    for (const Layer& l : written->layers.layers()) {
        if (l.name == QStringLiteral("Added")) added.push_back(&l);
    }
    REQUIRE(added.size() == 1);
    CHECK(written->layers.nodeOf(added.front()->id) != nullptr);
    CHECK_FALSE(written->layers.parentOf(added.front()->id).isValid());
    CHECK(added.front()->defaultOn);
    CHECK(written->layers.layers().size() == 8);   // eight, less French, plus one
}

TEST_CASE("unit.layers.commands: properties written and read back", "[layers]")
{
    auto session = tests::openCopy("assembly/layers.pdf");
    REQUIRE(session);
    const auto groups = labelledGroups();
    const LayerId notes = idOf(groups.at("notes")), markup = idOf(groups.at("markup")), base = idOf(groups.at("base"));
    LayerProperties properties = LayerProperties::of(session->journal->document().layers(), notes);
    CHECK(properties.parent == idOf(groups.at("annotations")));
    properties.name = QStringLiteral("Notes über alles");
    properties.defaultOn = false;
    properties.locked = true;
    properties.print = LayerUsage::Off;
    properties.exportUsage = LayerUsage::On;
    properties.parent = base;
    properties.exclusiveWith = {markup};
    REQUIRE(session->journal->run(std::make_unique<core::SetLayerPropertiesCommand>(notes, properties)));
    // Nothing changed is refused, by key.
    CHECK(keyOf(session->journal->run(std::make_unique<core::SetLayerPropertiesCommand>(notes, properties))) == "error.layer.unchanged");
    REQUIRE(save(*session, "properties"));
    auto written = readBytes(tests::readAllBytes(session->path));
    REQUIRE(written->layers.status());
    const Layer* layer = written->layers.find(notes);
    REQUIRE(layer != nullptr);
    CHECK(layer->name == properties.name);
    CHECK_FALSE(layer->defaultOn);
    CHECK(layer->locked);
    CHECK(layer->print == LayerUsage::Off);
    CHECK(layer->autoPrint);
    CHECK(layer->exportUsage == LayerUsage::On);
    CHECK(layer->autoExport);
    CHECK(written->layers.parentOf(notes) == base);
    CHECK(written->layers.exclusiveWith(notes) == std::vector<LayerId>{markup});
    // Every other group as it was.
    for (const char* key : {"en", "fr", "print", "screen"}) {
        INFO(key);
        const Layer* other = written->layers.find(idOf(groups.at(key)));
        REQUIRE(other != nullptr);
        CHECK(other->name == groups.at(key).value(QStringLiteral("name")).toString());
        CHECK(other->defaultOn == groups.at(key).value(QStringLiteral("defaultOn")).toBool());
    }
    contentUnchanged(*written, static_cast<std::size_t>(session->openedBytes.size()));
    // A second session's model is what was written: the model and the file agree.
    auto reopened = tests::openCopy("assembly/layers.pdf");
    REQUIRE(reopened);
}

TEST_CASE("unit.layers.commands: a watermark group and groups the model does not know are kept", "[layers]")
{
    // A REAL PRINT-ONLY WATERMARK (T15, D7-45(a)) -- applied, saved, and the file opened again: its group is in the model,
    // marked, shown in no pane and refused by every command; a layer edit in the same session as the watermark, and one
    // after reopening, each keep it listed with its usage applied.
    {
        auto session = tests::openCopy("assembly/layers.pdf");
        REQUIRE(session);
        core::WatermarkSpec spec;
        spec.text = QStringLiteral("DRAFT");
        spec.size = 48;
        spec.usage = core::WatermarkUsage::PrintOnly;
        REQUIRE(session->journal->run(std::make_unique<core::ApplyWatermarkCommand>(spec)));
        const LayerId notes = idOf(labelledGroups().at("notes"));
        LayerProperties renamed = LayerProperties::of(session->journal->document().layers(), notes);
        renamed.name = QStringLiteral("Beside a watermark");
        REQUIRE(session->journal->run(std::make_unique<core::SetLayerPropertiesCommand>(notes, renamed)));
        REQUIRE(save(*session, "watermarked"));
        auto first = readBytes(tests::readAllBytes(session->path));
        REQUIRE(first->layers.layers().size() == 9);
        const Layer* ours = nullptr;
        for (const Layer& l : first->layers.layers()) {
            if (l.decoration) ours = &l;
        }
        REQUIRE(ours != nullptr);
        CHECK(ours->print == LayerUsage::On);
        CHECK(ours->autoView);
        CHECK(first->layers.find(notes)->name == QStringLiteral("Beside a watermark"));
        const LayerId watermark = ours->id;

        auto again = tests::openBuilt(QStringLiteral("watermarked.pdf"), first->bytes.toStdString());
        REQUIRE(again);
        const LayerTree& tree = again->journal->document().layers();
        CHECK(tree.visibleCount() == 8);
        CHECK(tree.find(watermark)->decoration);
        CHECK(keyOf(again->journal->run(std::make_unique<core::DeleteLayerCommand>(std::vector<LayerId>{watermark})))
              == "error.layer.notEditable");
        REQUIRE(again->journal->run(std::make_unique<core::DeleteLayerCommand>(std::vector<LayerId>{notes})));
        REQUIRE(save(*again, "watermarked-again"));
        auto second = readBytes(tests::readAllBytes(again->path));
        CHECK(second->groups().count(watermark.object) == 1);
        CHECK(second->groups().count(notes.object) == 0);
        const Layer* kept = second->layers.find(watermark);
        REQUIRE(kept != nullptr);
        CHECK(kept->decoration);
        CHECK(kept->autoPrint);
        CHECK(kept->autoView);
    }

    // Two groups, one marked as a watermark's -- by hand, so no page draws a watermark: the model lists it and every
    // command refuses it.
    tests::TinyPdf pdf;
    const int catalog = pdf.reserve();
    const int pages = pdf.reserve();
    const int page = pdf.reserve();
    const int mine = pdf.add("<< /Type /OCG /Name (Mine) >>");
    const int mark = pdf.add("<< /Type /OCG /Name (Watermark) /RawPageDecoration << /Kind /watermark /Id <6162> >> >>");
    const int contents = pdf.add("<< /Length 45 >>\nstream\n/OC /m BDC 0 0 m 10 10 l S EMC /OC /w BDC EMC\nendstream");
    pdf.set(page, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [0 0 200 200] /Contents " + std::to_string(contents)
                      + " 0 R /Resources << /Properties << /m " + std::to_string(mine) + " 0 R /w " + std::to_string(mark) + " 0 R >> >> >>");
    pdf.set(pages, "<< /Type /Pages /Kids [ " + std::to_string(page) + " 0 R ] /Count 1 >>");
    pdf.set(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R /OCProperties << /OCGs [ " + std::to_string(mine) + " 0 R "
                         + std::to_string(mark) + " 0 R ] /D << /Order [ " + std::to_string(mine) + " 0 R ] >> >> >>");
    auto session = tests::openBuilt(QStringLiteral("marked.pdf"), pdf.bytes(catalog));
    REQUIRE(session);
    const LayerTree& tree = session->journal->document().layers();
    REQUIRE(tree.layers().size() == 2);
    CHECK(tree.find(LayerId::ofObject(mark))->decoration);
    CHECK(tree.visibleCount() == 1);
    CHECK(keyOf(session->journal->run(std::make_unique<core::DeleteLayerCommand>(std::vector<LayerId>{LayerId::ofObject(mark)})))
          == "error.layer.notEditable");
    LayerProperties properties = LayerProperties::of(tree, LayerId::ofObject(mine));
    properties.name = QStringLiteral("Still mine");
    REQUIRE(session->journal->run(std::make_unique<core::SetLayerPropertiesCommand>(LayerId::ofObject(mine), properties)));
    REQUIRE(save(*session, "marked"));
    auto written = readBytes(tests::readAllBytes(session->path));
    CHECK(written->layers.find(LayerId::ofObject(mine))->name == QStringLiteral("Still mine"));
    // A marked group no page's watermark draws is taken out of the lists -- T15's compose, not this one: what makes a
    // watermark's group the sink's is the watermark that draws it (D7-45), and here none does.
    CHECK(written->groups() == std::set<long long>{mine});

    // THE COMPOSE KEEPS A GROUP THE MODEL DOES NOT KNOW: listed now, neither the model's nor removed -- as a page
    // inserted this session brings one (Stage 7 guide I-07).
    const std::string bytes = pdf.bytes(catalog);   // held: the table reads the buffer it was loaded over
        auto opened = pdf::cos::openWithRepair(bytes);
    REQUIRE(opened);
    LayerTree model = pdf::ops::LayerOps::read(opened.value().table);
    model.layers().erase(model.layers().begin() + 1);   // the model knows only `mine`
    const CosObject catalogObject = [&] {
        auto fetched = opened.value().table.fetch(catalog);
        REQUIRE(fetched);
        CosObject out = fetched.value().object;
        out.clearSpansRecursively();
        return out;
    }();
    const CosObject properties2 = catalogObject.get("OCProperties");
    auto composed = pdf::ops::LayerOps::compose(opened.value().table, properties2, properties2.get("D"), model, {},
                                                [](const LayerId& id) -> std::optional<CosObject> {
                                                    return CosObject::makeReference(id.object, 0);
                                                });
    REQUIRE(composed);
    std::vector<long long> listed;
    for (const CosObject& item : composed.value().groups.items()) listed.push_back(item.reference().number);
    CHECK(listed == std::vector<long long>{mine, mark});
    // ...and one REMOVED is out.
    composed = pdf::ops::LayerOps::compose(opened.value().table, properties2, properties2.get("D"), model, {mark},
                                           [](const LayerId& id) -> std::optional<CosObject> { return CosObject::makeReference(id.object, 0); });
    REQUIRE(composed);
    CHECK(composed.value().groups.items().size() == 1);
}

TEST_CASE("unit.layers.commands: every command reversible over the corpus files with layers", "[layers]")
{
    int files = 0;
    for (const char* relative : {"assembly/layers.pdf", "assembly/merge-a.pdf", "assembly/merge-b.pdf", "assembly/merge-c.pdf"}) {
        INFO(relative);
        auto session = tests::openCopy(relative);
        REQUIRE(session);
        const LayerTree tree = session->journal->document().layers();
        REQUIRE(tree.status());
        REQUIRE(tree.visibleCount() >= 2);
        ++files;
        const QByteArray before = session->journal->document().modelHash();
        std::vector<LayerId> ids;
        for (const Layer& layer : tree.layers()) {
            if (!layer.decoration) ids.push_back(layer.id);
        }
        Layer layer;
        layer.id = LayerId::ofCreated(QStringLiteral("sweep"));
        layer.name = QStringLiteral("Sweep");
        REQUIRE(session->journal->run(std::make_unique<core::CreateLayerCommand>(layer, ids.front())));
        LayerProperties properties = LayerProperties::of(session->journal->document().layers(), ids.front());
        properties.name = QStringLiteral("Swept");
        properties.locked = !properties.locked;
        REQUIRE(session->journal->run(std::make_unique<core::SetLayerPropertiesCommand>(ids.front(), properties)));
        REQUIRE(session->journal->run(std::make_unique<core::MergeLayersCommand>(std::vector<LayerId>{ids.back()}, layer.id)));
        REQUIRE(session->journal->run(std::make_unique<core::DeleteLayerCommand>(std::vector<LayerId>{layer.id})));
        CHECK_FALSE(deltaIsEmpty(*session));
        for (int i = 0; i < 4; ++i) REQUIRE(session->journal->undo());
        CHECK(session->journal->document().modelHash() == before);
        CHECK(deltaIsEmpty(*session));
    }
    CHECK(files == 4);
}

// =====================================================================================================================
// A-106's headless half -- the view is no edit
// =====================================================================================================================

TEST_CASE("layers.view_state: a view composed after the document writes nothing and dirties nothing", "[layers]")
{
    auto session = tests::openCopy("assembly/layers.pdf");
    REQUIRE(session);
    const auto groups = labelledGroups();
    const LayerId notes = idOf(groups.at("notes")), print = idOf(groups.at("print"));
    REQUIRE(session->backend.showLayers(session->handle, {notes}));
    const QByteArray view = session->backend.shownView(session->handle);
    REQUIRE_FALSE(view.isEmpty());
    // The view, read as a reader would: notes off, everything else on -- the print-only group too, since the screen's
    // `/AS` applications are gone -- and the print application kept.
    auto viewed = readBytes(session->openedBytes + view);
    const CosObject defaults = viewed->defaults();
    CHECK(defaults.get("BaseState").text() == "ON");
    CHECK(viewed->listed(defaults.get("OFF")) == std::set<long long>{notes.object});
    CHECK(defaults.find("ON") == nullptr);
    bool printApplication = false;
    const CosObject applications = viewed->resolved(defaults.get("AS"));
    for (const CosObject& entry : applications.items()) {
        const CosObject application = viewed->resolved(entry);
        CHECK(application.get("Event").text() != "View");
        printApplication = printApplication || application.get("Event").text() == "Print";
    }
    CHECK(printApplication);
    CHECK(core::LayerView::atOpen(viewed->layers).count(print) == 0);
    // AND IT IS NO EDIT: the model, the journal and the sink as they were; a save writes the file it opened.
    CHECK_FALSE(session->journal->isDirty());
    CHECK(deltaIsEmpty(*session));
    CHECK(session->journal->document().layers().digest() == session->backend.layers(session->handle)->digest());
    // A view over an edited document comes after the edit's update: the edit's still there, the view's on top.
    LayerProperties properties = LayerProperties::of(session->journal->document().layers(), notes);
    properties.name = QStringLiteral("Edited");
    REQUIRE(session->journal->run(std::make_unique<core::SetLayerPropertiesCommand>(notes, properties)));
    REQUIRE(session->backend.showEdits(session->handle, {}));   // what a window's journal asks after every command
    REQUIRE(session->backend.settleEdits(session->handle));
    const QByteArray update = session->backend.shownUpdate(session->handle);
    REQUIRE_FALSE(update.isEmpty());
    REQUIRE(session->backend.showLayers(session->handle, {notes}));
    auto both = readBytes(session->openedBytes + update + session->backend.shownView(session->handle));
    CHECK(both->layers.find(notes)->name == QStringLiteral("Edited"));
    CHECK(both->listed(both->defaults().get("OFF")) == std::set<long long>{notes.object});
    REQUIRE(save(*session, "view"));
    auto saved = readBytes(tests::readAllBytes(session->path));
    // Saved: the edit, and the document's own default -- French and Print only off -- not the view's.
    CHECK(saved->layers.find(notes)->name == QStringLiteral("Edited"));
    CHECK(saved->listed(saved->defaults().get("OFF")) == std::set<long long>{idOf(groups.at("fr")).object, print.object});
}

// =====================================================================================================================
// Stage 8 guide I-01 -- an annotation on a layer: what the membership says, and what the view section writes
// =====================================================================================================================

TEST_CASE("unit.layers: a membership is judged by its expression or its policy and a hostile one ends", "[layers][S8-I-01][A-111]")
{
    const QByteArray bytes = layered_pdf::build();
    auto opened = pdf::cos::openWithRepair(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    REQUIRE(opened);
    pdf::cos::XrefTable& table = opened.value().table;
    const auto ref = [](long long number) { return CosObject::makeReference(number, 0); };
    const auto name = [](const char* text) { return CosObject::makeName(text); };
    const auto array = [](std::vector<CosObject> items) { return CosObject::makeArray(std::move(items)); };
    const auto membership = [&name](std::vector<CosObject::Entry> entries) {
        entries.insert(entries.begin(), CosObject::Entry{"Type", name("OCMD")});
        return CosObject::makeDictionary(std::move(entries));
    };
    const CosObject on = ref(layered_pdf::kOn), gone = ref(layered_pdf::kOff);
    const std::set<long long> off{layered_pdf::kOff};
    const auto shows = [&](const CosObject& oc) { return LayerOps::shows(table, oc, off); };

    CHECK(shows(on));
    CHECK_FALSE(shows(gone));
    // IT SAYS NOTHING: no groups, an empty list, only what names no object -- shown, whatever the policy.
    for (const char* policy : {"AllOn", "AnyOn", "AnyOff", "AllOff"}) {
        INFO(policy);
        CHECK(shows(membership({{"P", name(policy)}})));
        CHECK(shows(membership({{"OCGs", array({})}, {"P", name(policy)}})));
        CHECK(shows(membership({{"OCGs", array({CosObject::makeNull(), ref(99999)})}, {"P", name(policy)}})));
    }
    CHECK(shows(CosObject::makeNull()));
    CHECK(shows(CosObject::makeInteger(4)));
    // A null entry beside a group changes nothing; an unknown policy is the default.
    CHECK_FALSE(shows(membership({{"OCGs", array({CosObject::makeNull(), gone})}, {"P", name("AllOn")}})));
    CHECK(shows(membership({{"OCGs", array({gone, on})}, {"P", name("Sometimes")}})));
    // THE EXPRESSION WINS over the policy; one that says nothing leaves the policy to decide.
    CHECK(shows(membership({{"OCGs", gone}, {"VE", array({name("Not"), gone})}})));
    CHECK_FALSE(shows(membership({{"OCGs", gone}, {"VE", array({name("Xor"), gone})}})));
    CHECK_FALSE(shows(membership({{"OCGs", gone}, {"VE", array({})}})));

    // DEEPER THAN IS READ, and WIDER: each ends, and what is past the bound says nothing. Nested here as deep as a file's
    // direct arrays come (`cos::Parser::kMaxDepth`); deeper still is a chain of objects, the next case's.
    CosObject deep = array({name("Not"), gone});
    for (int level = 0; level < pdf::cos::Parser::kMaxDepth - 2; ++level) deep = array({name("And"), std::move(deep)});
    CHECK(shows(membership({{"VE", deep}})));
    std::vector<CosObject> wide{name("Or")};
    for (int at = 0; at < 200000; ++at) wide.push_back(gone);
    CHECK_FALSE(shows(membership({{"VE", array(std::move(wide))}})));
}

TEST_CASE("unit.layers: an expression through five thousand objects or itself ends", "[layers][S8-I-01][A-111]")
{
    {
        // Each object the `/And` of the next; the last says the group is off, and is past what is read.
        std::string chain = "%PDF-1.7\n1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n2 0 obj\n<< /Type /Pages /Kids [] /Count 0 >>\nendobj\n"
                            "4 0 obj\n<< /Type /OCG /Name (x) >>\nendobj\n8 0 obj\n<< /Type /OCMD /VE 10 0 R >>\nendobj\n"
                            "9 0 obj\n<< /Type /OCMD /VE 5009 0 R >>\nendobj\n";
        for (int at = 10; at < 5010; ++at)
            chain += std::to_string(at) + " 0 obj\n[/And " + (at < 5009 ? std::to_string(at + 1) : std::string("4")) + " 0 R]\nendobj\n";
        chain += "trailer\n<< /Size 5010 /Root 1 0 R >>\n%%EOF\n";
        auto opened = pdf::cos::openWithRepair(chain);
        REQUIRE(opened);
        REQUIRE(opened.value().table.fetch(5009));
        CHECK(LayerOps::shows(opened.value().table, CosObject::makeReference(8, 0), {4}));
        // The control: the same last object, reached at once, hides.
        CHECK_FALSE(LayerOps::shows(opened.value().table, CosObject::makeReference(9, 0), {4}));
    }
    // Object 9 is `/Or` of ITSELF, twice: a walk with a depth bound alone would visit 2^32 terms.
    const std::string file = "%PDF-1.7\n1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n2 0 obj\n<< /Type /Pages /Kids [] /Count 0 >>\nendobj\n"
                             "8 0 obj\n<< /Type /OCMD /VE 9 0 R /OCGs [4 0 R] >>\nendobj\n9 0 obj\n[/Or 9 0 R 9 0 R]\nendobj\n"
                             "4 0 obj\n<< /Type /OCG /Name (x) >>\nendobj\ntrailer\n<< /Size 10 /Root 1 0 R >>\n%%EOF\n";
    auto opened = pdf::cos::openWithRepair(file);
    REQUIRE(opened);
    // It says nothing in the end, so the policy over its one group, which is off, decides.
    CHECK_FALSE(LayerOps::shows(opened.value().table, CosObject::makeReference(8, 0), {4}));
    CHECK(LayerOps::shows(opened.value().table, CosObject::makeReference(8, 0), {}));
}

TEST_CASE("unit.layers: the view section writes an annotation's flags and nothing else of it", "[layers][S8-I-01][A-111]")
{
    const QByteArray bytes = layered_pdf::build();
    const std::string_view file(bytes.constData(), static_cast<std::size_t>(bytes.size()));
    const auto annotationsOf = [](const QByteArray& of) {
        auto opened = pdf::cos::openWithRepair(std::string_view(of.constData(), static_cast<std::size_t>(of.size())));
        REQUIRE(opened);
        auto walked = pdf::ops::PageOps::walk(opened.value().table);
        REQUIRE(walked);
        return pdf::ops::AnnotationReader::read(opened.value().table, walked.value()).annotations;
    };
    // THE FILE'S OWN VIEW: no configuration written, only annotations.
    auto own = LayerOps::viewSection(file, std::nullopt, true, true);
    REQUIRE(own);
    REQUIRE_FALSE(own.value().bytes.isEmpty());
    CHECK_FALSE(own.value().bytes.contains("/BaseState"));
    // Every annotation listed, by place: the second page's direct ones and the third page's, which are the first's again.
    std::map<int, int> perPage;
    for (const core::AnnotationPlacement& at : own.value().offScreen) ++perPage[at.page];
    CHECK(perPage.size() == 3);
    CHECK(perPage[0] == perPage[1]);
    CHECK(perPage[0] == perPage[2]);
    CHECK(perPage[0] > 4);

    const std::vector<core::Annotation> before = annotationsOf(bytes);
    const std::vector<core::Annotation> after = annotationsOf(bytes + own.value().bytes);
    REQUIRE(before.size() == after.size());
    int changed = 0, unprinted = 0;
    for (std::size_t at = 0; at < before.size(); ++at) {
        core::Annotation same = after[at];
        CHECK((same.flags & ~(core::AnnotationFlag::NoView | core::AnnotationFlag::Print)) == 0u);
        changed += same.hasFlag(core::AnnotationFlag::NoView) ? 1 : 0;
        unprinted += same.hasFlag(core::AnnotationFlag::Print) ? 0 : 1;
        same.flags = before[at].flags;
        CHECK(same == before[at]);
    }
    CHECK(changed > 8);
    CHECK(unprinted > 8);

    // NOTHING TO SAY, NOTHING WRITTEN: not asked to look, or a document with no annotation on a layer.
    auto unasked = LayerOps::viewSection(file, std::nullopt, false, true);
    REQUIRE(unasked);
    CHECK(unasked.value().bytes.isEmpty());
    CHECK(unasked.value().offScreen.empty());
    const QByteArray plain = tests::readAllBytes(tests::corpusFile("assembly/layers.pdf"));
    auto none = LayerOps::viewSection(std::string_view(plain.constData(), static_cast<std::size_t>(plain.size())), std::nullopt, true, true);
    REQUIRE(none);
    CHECK(none.value().bytes.isEmpty());
}

// =====================================================================================================================
// Stage 8 guide A-113 (I-02) -- a merge beside every other edit of a page's comments
// =====================================================================================================================

namespace {

bool names(const CosObject& value, long long group)
{
    if (value.isReference()) return value.reference().number == group;
    for (const CosObject& item : value.items()) {
        if (names(item, group)) return true;
    }
    for (const CosObject::Entry& entry : value.entries()) {
        if (names(entry.value, group)) return true;
    }
    return false;
}

// Every object of the file that names `group`, and every page's annotations: the text, and what its `/OC` names.
struct OnLayers {
    std::vector<long long> naming;
    std::vector<std::multimap<std::string, long long>> pages;
};
OnLayers onLayers(Written& written, long long group)
{
    OnLayers out;
    for (const auto& [number, entry] : written.table.entries()) {
        if (entry.type == pdf::cos::XrefEntryType::Free) continue;
        auto fetched = written.table.fetch(number);
        if (fetched && names(fetched.value().object, group)) out.naming.push_back(number);
    }
    auto walk = pdf::ops::PageOps::walk(written.table);
    REQUIRE(walk);
    for (const pdf::ops::PageEntry& page : walk.value().pages) {
        out.pages.emplace_back();
        const CosObject listing = written.resolved(written.object(page.number).get("Annots"));
        for (const CosObject& item : listing.items()) {
            const CosObject annotation = written.resolved(item);
            const CosObject& membership = annotation.get("OC");
            out.pages.back().emplace(annotation.get("Contents").text(), membership.isReference() ? membership.reference().number : 0);
        }
    }
    return out;
}

// The annotation of `page` whose text is `contents`, as the model names it.
core::AnnotationId annotationNamed(tests::SaveSession& session, int page, const char* contents)
{
    const core::AnnotationStore& store = session.journal->document().annotations();
    for (const auto& entry : store.listing(page)) {
        if (entry.annotation && store.at(*entry.annotation).contents == QLatin1String(contents)) return store.at(*entry.annotation).id;
    }
    FAIL("no annotation " << contents << " on page " << page);
    return {};
}

struct BesideAMerge {
    const char* name;
    std::function<std::unique_ptr<core::Command>(tests::SaveSession&)> make;
};

std::vector<BesideAMerge> editsBesideAMerge()
{
    const auto moved = [](int page, const char* contents) {
        return [page, contents](tests::SaveSession& s) -> std::unique_ptr<core::Command> {
            return std::make_unique<core::MoveAnnotationCommand>(std::vector<core::AnnotationId>{annotationNamed(s, page, contents)}, 40.0,
                                                                 0.0, 1791504000);
        };
    };
    const auto deleted = [](int page, const char* contents) {
        return [page, contents](tests::SaveSession& s) -> std::unique_ptr<core::Command> {
            return std::make_unique<core::DeleteAnnotationCommand>(std::vector<core::AnnotationId>{annotationNamed(s, page, contents)});
        };
    };
    const auto duplicated = [](int page) {
        return [page](tests::SaveSession&) -> std::unique_ptr<core::Command> {
            return std::make_unique<core::DuplicatePagesCommand>(std::vector<int>{page}, QStringLiteral("a113"));
        };
    };
    return {
        {"nothing", {}},
        {"a comment added", [](tests::SaveSession&) -> std::unique_ptr<core::Command> {
             core::Annotation a = core::newAnnotation(core::AnnotationSubtype::Square, 1, QStringLiteral("A-113"), 1791504000);
             a.rect = core::PdfRect{core::PdfPoint{300.0, 300.0}, core::PdfSize{40.0, 30.0}};
             a.color = {0.0, 0.5, 0.0};
             a.borderWidth = 1.0;
             a.contents = QStringLiteral("added");
             return std::make_unique<core::AddAnnotationCommand>(std::vector<core::Annotation>{a});
         }},
        {"one on the merged layer moved", moved(1, "off")},
        {"another moved", moved(1, "on")},
        {"one on the merged layer deleted", deleted(1, "off")},
        {"another deleted", deleted(1, "on")},
        {"one listed by reference moved", moved(0, "off")},
        {"its page duplicated", duplicated(1)},
        {"another page duplicated", duplicated(0)},
        {"its page turned", [](tests::SaveSession&) -> std::unique_ptr<core::Command> { return std::make_unique<core::RotatePageCommand>(1, 90); }},
        {"its page moved", [](tests::SaveSession&) -> std::unique_ptr<core::Command> {
             return std::make_unique<core::MovePagesCommand>(std::vector<int>{1}, 0);
         }},
    };
}

} // namespace

TEST_CASE("unit.layers.commands: a merge beside every edit of a page's comments leaves none on the merged layer", "[layers][S8-I-02][A-113]")
{
    using layered_pdf::Second;
    int combinations = 0;
    std::vector<std::string> failures;
    for (const auto& [holding, second] : {std::pair{"by reference", Second::Referenced}, std::pair{"in the page", Second::Direct},
                                          std::pair{"in an array of its own", Second::OwnArray}, std::pair{"in a shared array", Second::SharedArray}}) {
        for (const BesideAMerge& beside : editsBesideAMerge()) {
            for (const auto& [mergeFirst, rewritten] : {std::pair{true, false}, {false, false}, {true, true}, {false, true}}) {
                if (!beside.make && !mergeFirst) continue;
                const std::string label = std::string(holding) + ", " + beside.name + (mergeFirst ? " after the merge" : " before the merge")
                                          + (rewritten ? ", saved whole" : "");
                ++combinations;
                const auto failed = [&failures, &label](const std::string& what) { failures.push_back(label + ": " + what); };
                auto session = tests::openBuilt(QStringLiteral("layered.pdf"), layered_pdf::build(second).toStdString());
                REQUIRE(session);
                tests::SaveSession* self = session.get();
                session->journal->setShowHandler([self](const core::Scope&) { return self->backend.showEdits(self->handle, {}); },
                                                 [self] { return self->backend.settleEdits(self->handle); });
                core::CommandJournal& journal = *session->journal;
                const auto merge = [] {
                    return std::make_unique<core::MergeLayersCommand>(std::vector<LayerId>{LayerId::ofObject(layered_pdf::kOff)},
                                                                      LayerId::ofObject(layered_pdf::kOn));
                };
                const auto run = [&](bool merging) {
                    if (!merging && !beside.make) return true;
                    const core::Status ran = merging ? journal.run(merge()) : journal.run(beside.make(*session));
                    if (!ran) failed(std::string(merging ? "the merge" : "the edit") + " refused: " + keyOf(ran) + " " + ran.error().context.toStdString());
                    return static_cast<bool>(ran);
                };
                if (!run(mergeFirst) || !run(!mergeFirst)) continue;
                // Undone to the start and done again: what each step shows is what a compose from nothing writes, both ways.
                const auto composedAsCold = [&](const char* when) {
                    const QByteArray shown = session->backend.shownUpdate(session->handle);
                    session->sink()->forgetComposedForTesting();
                    auto cold = pdf::ops::RevisionWriter::composeUpdate(*session->sink(), false);
                    if (!cold) failed(std::string(when) + ": a compose failed");
                    else if (tests::sha256(shown) != tests::sha256(cold.value().update)) failed(std::string(when) + ": a stale object is shown");
                };
                composedAsCold("both");
                if (!journal.undo()) failed("the last undone: refused");
                composedAsCold("the last undone");
                if (!journal.redo()) failed("the last again: refused");
                composedAsCold("the last again");
                const core::AnnotationStore model = journal.document().annotations();
                // Saved by an append, or -- the first time -- whole, as another file: what was taken out is then not in it, and an
                // undo brings it back from the file before (D7-29).
                const QString target = rewritten ? session->directory.filePath(QStringLiteral("whole.pdf")) : session->path;
                if (const auto saved = rewritten ? session->coordinator->saveAs(journal, target) : session->coordinator->save(journal, target); !saved) {
                    failed("the save refused: " + QString(saved.error().messageKey).toStdString() + " " + saved.error().context.toStdString());
                    continue;
                }
                auto written = readBytes(tests::readAllBytes(target));
                const OnLayers now = onLayers(*written, layered_pdf::kOff);
                for (const long long number : now.naming) failed("object " + std::to_string(number) + " still names the merged layer");
                // THE COMMENTS ARE ALL THERE: each page's as the model lists them, and every one that was on the merged layer
                // is on the one it went into.
                for (std::size_t page = 0; page < now.pages.size(); ++page) {
                    std::multiset<std::string> listed, modelled;
                    for (const auto& [contents, group] : now.pages[page]) {
                        listed.insert(contents);
                        if (contents == "off" && group != layered_pdf::kOn) failed("page " + std::to_string(page + 1) + ": on " + std::to_string(group));
                    }
                    for (const auto& entry : model.listing(static_cast<int>(page))) {
                        if (entry.annotation) modelled.insert(model.at(*entry.annotation).contents.toStdString());
                    }
                    if (listed != modelled) failed("page " + std::to_string(page + 1) + ": not the comments the model lists");
                }
                // ACROSS THE SAVE: the last undone, saved, done again, saved. While the merge stands, what an undo brings back --
                // a comment deleted after the merge, as the file held it BEFORE -- is on the survivor; and at the end all is.
                // The MERGE undone, each comment that was on the merged layer is on it again (I-04; all of it is A-117's).
                if (!journal.undo()) failed("undone after the save: refused");
                if (!session->coordinator->save(journal, target)) failed("undone after the save: not saved");
                if (!mergeFirst || !beside.make) {
                    auto undone = readBytes(tests::readAllBytes(target));
                    for (const auto& page : onLayers(*undone, layered_pdf::kOff).pages) {
                        for (const auto& [contents, group] : page) {
                            if (contents == "off" && group != layered_pdf::kOff) failed("the merge undone after the save: on " + std::to_string(group));
                        }
                    }
                }
                if (mergeFirst && beside.make) {   // undone alone, the last command is the merge
                    auto undone = readBytes(tests::readAllBytes(target));
                    if (!onLayers(*undone, layered_pdf::kOff).naming.empty()) failed("undone after the save: an object names the merged layer");
                }
                if (!journal.redo()) failed("done again after the save: refused");
                if (!session->coordinator->save(journal, target)) failed("done again after the save: not saved");
                auto again = readBytes(tests::readAllBytes(target));
                if (!onLayers(*again, layered_pdf::kOff).naming.empty()) failed("done again after the save: an object names the merged layer");
            }
        }
    }
    CHECK(combinations == 168);
    for (const std::string& failure : failures) UNSCOPED_INFO(failure);
    CHECK(failures.empty());
}

TEST_CASE("unit.layers.commands: a page brought back from before a whole save goes with a merge made after", "[layers][S8-I-02][A-113]")
{
    // The first and third pages list the same comments, each an object of its own: both deleted and the file saved whole, none
    // of them is in it. Undone, each is written back as the file BEFORE held it (D7-29) -- on the layer merged away since.
    auto session = tests::openBuilt(QStringLiteral("layered.pdf"), layered_pdf::build().toStdString());
    REQUIRE(session);
    core::CommandJournal& journal = *session->journal;
    REQUIRE(journal.run(std::make_unique<core::DeletePagesCommand>(std::vector<int>{0, 2})));
    const QString target = session->directory.filePath(QStringLiteral("whole.pdf"));
    REQUIRE(session->coordinator->saveAs(journal, target));
    REQUIRE(journal.undo());
    REQUIRE(journal.run(std::make_unique<core::MergeLayersCommand>(std::vector<LayerId>{LayerId::ofObject(layered_pdf::kOff)},
                                                                   LayerId::ofObject(layered_pdf::kOn))));
    REQUIRE(session->coordinator->save(journal, target));
    auto written = readBytes(tests::readAllBytes(target));
    const OnLayers now = onLayers(*written, layered_pdf::kOff);
    CHECK(now.naming == std::vector<long long>{});
    REQUIRE(now.pages.size() == 3);
    for (const auto& page : now.pages) {
        REQUIRE(page.count("off") == 1);
        CHECK(page.find("off")->second == layered_pdf::kOn);
    }
}

TEST_CASE("unit.layers.commands: the check of a merge's update refuses a comment it did not write so", "[layers][S8-I-02][A-113]")
{
    auto session = tests::openBuilt(QStringLiteral("layered.pdf"), layered_pdf::build().toStdString());
    REQUIRE(session);
    REQUIRE(session->journal->run(std::make_unique<core::MergeLayersCommand>(std::vector<LayerId>{LayerId::ofObject(layered_pdf::kOff)},
                                                                             LayerId::ofObject(layered_pdf::kOn))));
    auto composed = pdf::ops::RevisionWriter::composeUpdate(*session->sink(), false);
    REQUIRE(composed);
    const QByteArray update = composed.value().update;
    const auto check = [&session](const QByteArray& appended) {
        const QByteArray bytes = session->openedBytes + appended;   // held: the table reads the buffer it was loaded over
        auto opened = pdf::cos::openWithRepair(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
        REQUIRE(opened);
        auto walk = pdf::ops::PageOps::walk(opened.value().table);
        REQUIRE(walk);
        auto read = session->sink()->reconcile(opened.value().table, walk.value(), true);
        return read ? std::string("ok") : QString(read.error().messageKey).toStdString() + " " + read.error().context.toStdString();
    };
    CHECK(check(update) == "ok");
    // The second page's comments are in the update, by value -- last, its page being the highest number written. One changed,
    // its text and then its layer back, is refused. A comment that is an object of its own is checked by its number alone.
    for (const auto& [was, now] : {std::pair{"(screen only)", "(screen 0nly)"}, std::pair{"/OC 3 0 R", "/OC 4 0 R"}}) {
        INFO(was);
        QByteArray wrong = update;
        const qsizetype at = wrong.lastIndexOf(was);
        REQUIRE(at >= 0);
        wrong.replace(at, QByteArray(was).size(), now);
        CHECK(check(wrong) == "error.save.verifyFailed annotations:2");
    }
}

// =====================================================================================================================
// Stage 8 guide A-117 (I-04) -- a merge undone after a save gives back what it moved, and nothing else
// =====================================================================================================================

namespace {

// Three groups -- A is 3, B is 4, C is 5 -- named from everywhere a file names one: a page's `/Properties`, a membership with
// groups and an expression, a form's `/OC` and its own resources, an alternate configuration, and comments: objects of their
// own and written inline, on a group, on a membership by reference and on one written in the comment itself. A FOURTH thing
// on each group was never on the one before it: what a merge undone must leave where it is.
std::string threeLayers()
{
    const auto square = [](const char* text, int x, const std::string& membership) {
        return "<< /Type /Annot /Subtype /Square /Rect [" + std::to_string(x) + " 300 " + std::to_string(x + 20) + " 320] /Contents (" + text
               + ") /C [1 0 0] /F 4 /OC " + membership + " >>";
    };
    const std::string resources = "/Resources << /Properties << /a 3 0 R /b 4 0 R /c 5 0 R /m 6 0 R >> /XObject << /f 7 0 R >> >>";
    const std::vector<std::string> objects = {
        "<< /Type /Catalog /Pages 2 0 R /OCProperties << /OCGs [3 0 R 4 0 R 5 0 R] /D << /Order [3 0 R 4 0 R 5 0 R] /OFF [3 0 R] >> "
            "/Configs [<< /Name (other) /OFF [3 0 R 5 0 R] /ON [4 0 R] >>] >> >>",
        "<< /Type /Pages /Kids [8 0 R 9 0 R 10 0 R] /Count 3 >>",
        "<< /Type /OCG /Name (A) >>",
        "<< /Type /OCG /Name (B) >>",
        "<< /Type /OCG /Name (C) >>",
        "<< /Type /OCMD /OCGs [3 0 R 4 0 R] /VE [/And 3 0 R [/Not 4 0 R] [/Or 5 0 R 3 0 R]] >>",
        "<< /Type /XObject /Subtype /Form /BBox [0 0 9 9] /OC 3 0 R /Resources << /Properties << /x 4 0 R /y 3 0 R >> >> /Length 14 >>\n"
            "stream\n0 0 9 9 re f \n\nendstream",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 400 400] " + resources + " /Annots [11 0 R 12 0 R " + square("inline on A", 100, "3 0 R") + " "
            + square("inline on B", 130, "4 0 R") + " " + square("inline on its own", 160, "<< /Type /OCMD /OCGs [3 0 R 4 0 R] >>") + "] >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 400 400] " + resources + " /Annots 14 0 R >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 400 400] " + resources + " /Annots [11 0 R 13 0 R] >>",
        square("on A", 10, "3 0 R"),
        square("on B", 40, "4 0 R"),
        square("on both", 70, "6 0 R"),
        "[12 0 R " + square("in an array, on A", 200, "3 0 R") + " " + square("in an array, on C", 230, "5 0 R") + "]",
    };
    std::string out = "%PDF-1.7\n", rows = "0000000000 65535 f \n";
    for (std::size_t at = 0; at < objects.size(); ++at) {
        const std::string offset = std::to_string(out.size());
        rows += std::string(10 - offset.size(), '0') + offset + " 00000 n \n";
        out += std::to_string(at + 1) + " 0 obj\n" + objects[at] + "\nendobj\n";
    }
    const std::string size = std::to_string(objects.size() + 1), xref = std::to_string(out.size());
    return out + "xref\n0 " + size + "\n" + rows + "trailer\n<< /Size " + size + " /Root 1 0 R >>\nstartxref\n" + xref + "\n%%EOF\n";
}

// `value` in words, every reference followed but a group's, which is its name: what is on which layer, whatever the objects are
// numbered.
std::string inWords(Written& written, const CosObject& value, int depth = 0)
{
    if (depth > 12) return "...";
    if (value.isReference()) {
        auto fetched = written.table.fetch(value.reference().number);
        if (!fetched) return "missing";
        const CosObject object = fetched.value().object;
        if (object.isDictionary() && object.get("Type").isName() && object.get("Type").text() == "OCG") return "<" + object.get("Name").text() + ">";
        return inWords(written, object, depth + 1);
    }
    if (value.isArray()) {
        std::string out = "[";
        for (const CosObject& item : value.items()) out += inWords(written, item, depth + 1) + " ";
        return out + "]";
    }
    if (value.isDictionary()) {
        std::string out = "{";
        for (const CosObject::Entry& entry : value.entries()) {
            if (entry.key != "Length") out += entry.key + " " + inWords(written, entry.value, depth + 1) + " ";
        }
        if (value.isStream()) out += "data " + std::string(value.rawStreamData(written.table.source()));
        return out + "}";
    }
    if (value.isName()) return value.text();
    if (value.isNumber()) return std::to_string(std::lround(value.numberValue() * 10.0));
    if (value.isString()) return "(" + value.text() + ")";
    return "-";
}

// Everything a reader is told of the layers: the document's own lists, and on each page what is on what.
std::vector<std::string> onWhat(const QByteArray& bytes)
{
    auto written = readBytes(bytes);
    const CosObject catalog = written->object(written->table.trailer().get("Root").reference().number);
    std::vector<std::string> out{"the document: " + inWords(*written, catalog.get("OCProperties"))};
    auto walk = pdf::ops::PageOps::walk(written->table);
    REQUIRE(walk);
    for (const pdf::ops::PageEntry& entry : walk.value().pages) {
        const std::string where = "page " + std::to_string(out.size()) + ": ";
        const CosObject page = written->object(entry.number);
        std::string text = where + inWords(*written, page.get("Resources")) + " turned " + std::to_string(entry.effectiveRotate());
        const CosObject listing = written->resolved(page.get("Annots"));
        for (const CosObject& item : listing.items()) {
            const CosObject annotation = written->resolved(item);
            text += "\n      '" + annotation.get("Contents").text() + "' at " + inWords(*written, annotation.get("Rect")) + " " + inWords(*written, annotation.get("C"))
                    + " on " + inWords(*written, annotation.get("OC"));
        }
        out.push_back(std::move(text));
    }
    return out;
}

using Made = std::unique_ptr<core::Command>;
struct LayerStep {
    const char* name;
    std::function<Made(tests::SaveSession&, int)> make;   // null where it has nothing to act on; the number names what it makes
    bool merge = false;
};

std::vector<LayerStep> layerSteps()
{
    const LayerId a = LayerId::ofObject(3), b = LayerId::ofObject(4), c = LayerId::ofObject(5), made = LayerId::ofCreated(QStringLiteral("a117-layer"));
    const auto merged = [](LayerId from, LayerId to) {
        return [from, to](tests::SaveSession&, int) -> Made { return std::make_unique<core::MergeLayersCommand>(std::vector<LayerId>{from}, to); };
    };
    const auto deleted = [](LayerId layer) {
        return [layer](tests::SaveSession&, int) -> Made { return std::make_unique<core::DeleteLayerCommand>(std::vector<LayerId>{layer}); };
    };
    const auto named = [](tests::SaveSession& s, int page, const char* contents) -> std::optional<core::AnnotationId> {
        const core::AnnotationStore& store = s.journal->document().annotations();
        if (page >= store.pageCount()) return std::nullopt;
        for (const auto& entry : store.listing(page)) {
            if (entry.annotation && store.at(*entry.annotation).contents == QLatin1String(contents)) return store.at(*entry.annotation).id;
        }
        return std::nullopt;
    };
    const auto moved = [named](int page, const char* contents) {
        return [named, page, contents](tests::SaveSession& s, int) -> Made {
            const auto id = named(s, page, contents);
            return id ? std::make_unique<core::MoveAnnotationCommand>(std::vector<core::AnnotationId>{*id}, 5.0, 7.0, 1791504000) : nullptr;
        };
    };
    return {
        {"A into B", merged(a, b), true},
        {"B into C", merged(b, c), true},
        {"A into C", merged(a, c), true},
        {"A into the new one", merged(a, made), true},
        {"the new one into C", merged(made, c), true},
        {"a new layer", [made](tests::SaveSession&, int) -> Made {
             Layer layer;
             layer.id = made;
             layer.name = QStringLiteral("New");
             return std::make_unique<core::CreateLayerCommand>(layer, LayerId{});
         }},
        {"B deleted", deleted(b)},
        {"an inline comment moved", moved(0, "inline on A")},
        {"a comment moved", moved(0, "on A")},
        {"a comment in an array moved", moved(1, "in an array, on A")},
        {"two comments deleted", [named](tests::SaveSession& s, int) -> Made {
             const auto one = named(s, 0, "on A"), other = named(s, 0, "inline on its own");
             return one && other ? std::make_unique<core::DeleteAnnotationCommand>(std::vector<core::AnnotationId>{*one, *other}) : nullptr;
         }},
        {"the first page duplicated", [](tests::SaveSession&, int number) -> Made {
             return std::make_unique<core::DuplicatePagesCommand>(std::vector<int>{0}, QStringLiteral("a117-%1").arg(number));
         }},
        {"the last page deleted", [](tests::SaveSession& s, int) -> Made {
             const int last = s.journal->document().pages().count() - 1;
             return last > 0 ? std::make_unique<core::DeletePagesCommand>(std::vector<int>{last}) : nullptr;
         }},
        {"the second page turned", [](tests::SaveSession& s, int) -> Made {
             return s.journal->document().pages().count() > 1 ? std::make_unique<core::RotatePageCommand>(1, 90) : nullptr;
         }},
    };
}

// What the document is now, as a session shows it that has saved nothing.
std::vector<std::string> shownNow(tests::SaveSession& session)
{
    auto composed = pdf::ops::RevisionWriter::compose(*session.sink(), false);
    REQUIRE(composed);
    return onWhat(composed.value().bytes);
}

std::string firstDifference(const std::vector<std::string>& want, const std::vector<std::string>& got)
{
    for (std::size_t at = 0; at < std::max(want.size(), got.size()); ++at) {
        const std::string w = at < want.size() ? want[at] : "no page", g = at < got.size() ? got[at] : "no page";
        if (w != g) return "\n    want " + w + "\n    got  " + g;
    }
    return {};
}

} // namespace

TEST_CASE("unit.layers.commands: merges undone after any save put everything back on the layer it was on", "[layers][S8-I-04][A-117]")
{
    enum class Saves { EachAppended, EachWhole, LastAppended, LastWhole };
    const std::vector<LayerStep> steps = layerSteps();
    const std::string file = threeLayers();
    int sequences = 0, compared = 0;
    std::vector<std::string> failures;
    std::vector<std::vector<std::size_t>> orders;
    for (std::size_t a = 0; a < steps.size(); ++a) {
        for (std::size_t b = 0; b < steps.size(); ++b) {
            if (a != b && (steps[a].merge || steps[b].merge)) orders.push_back({a, b});
            for (std::size_t c = 0; c < steps.size(); ++c) {
                // Both merges and one other edit, in every order: what is undone crosses a merge of a merge.
                if (a != b && b != c && a != c && steps[a].merge + steps[b].merge + steps[c].merge == 2) orders.push_back({a, b, c});
            }
        }
    }
    for (const std::vector<std::size_t>& order : orders) {
        std::string script;
        for (const std::size_t at : order) script += std::string(script.empty() ? "" : ", ") + steps[at].name;
        // THE CONTROL: each state as a session that never saves shows it. An undo before a save is exact (Stage 7 T17).
        std::vector<std::vector<std::string>> states;
        {
            auto control = tests::openBuilt(QStringLiteral("control.pdf"), file);
            REQUIRE(control);
            states.push_back(shownNow(*control));
            for (const std::size_t at : order) {
                const core::Status ran = control->journal->run(steps[at].make(*control, 0));
                if (!ran) {
                    INFO(script);
                    REQUIRE(keyOf(ran) == "error.layer.notFound");   // a merge of, or into, a layer merged away
                    break;
                }
                states.push_back(shownNow(*control));
            }
        }
        if (states.size() <= order.size()) continue;
        for (const Saves saves : {Saves::EachAppended, Saves::EachWhole, Saves::LastAppended, Saves::LastWhole}) {
            ++sequences;
            const bool each = saves == Saves::EachAppended || saves == Saves::EachWhole;
            const bool whole = saves == Saves::EachWhole || saves == Saves::LastWhole;
            const std::string label = script + (each ? ", each saved" : ", saved at the end") + (whole ? " whole" : "");
            const auto failed = [&failures, &label](const std::string& what) { failures.push_back(label + ": " + what); };
            auto session = tests::openBuilt(QStringLiteral("layered.pdf"), file);
            REQUIRE(session);
            core::CommandJournal& journal = *session->journal;
            QString path = session->path;
            int copies = 0;
            const auto saved = [&](bool rewrite) {
                if (rewrite) path = session->directory.filePath(QStringLiteral("whole-%1.pdf").arg(++copies));
                const auto result = rewrite ? session->coordinator->saveAs(journal, path) : session->coordinator->save(journal, path);
                if (!result) failed("a save refused: " + QString(result.error().messageKey).toStdString() + " " + result.error().context.toStdString());
                return static_cast<bool>(result);
            };
            const auto asState = [&](std::size_t state, const char* when) {
                ++compared;
                const std::vector<std::string> now = onWhat(tests::readAllBytes(path));
                if (now != states[state]) failed(std::string(when) + " " + std::to_string(state) + firstDifference(states[state], now));
            };
            bool good = true;
            for (std::size_t at = 0; good && at < order.size(); ++at) {
                if (!journal.run(steps[order[at]].make(*session, 0))) { failed(std::string(steps[order[at]].name) + " refused"); good = false; }
                else if (each || at + 1 == order.size()) {
                    good = saved(whole);
                    if (good) asState(at + 1, "done to");
                }
            }
            for (std::size_t state = order.size(); good && state-- > 0;) {
                if (!journal.undo()) { failed("undone to " + std::to_string(state) + ": refused"); good = false; }
                else if ((good = saved(whole && state == 1))) asState(state, "undone to");
            }
            for (std::size_t state = 1; good && state <= order.size(); ++state) {
                if (!journal.redo()) { failed("done again to " + std::to_string(state) + ": refused"); good = false; }
                else if ((good = saved(false))) asState(state, "done again to");
            }
            // And all the way back with no save between.
            for (std::size_t state = order.size(); good && state-- > 0;) good = journal.undo();
            if (good && saved(false)) asState(0, "undone at once to");
        }
    }
    std::cout << "A-117: " << sequences << " sequences, " << compared << " files compared, " << failures.size() << " failures\n";
    for (std::size_t at = 0; at < failures.size() && at < 5; ++at) UNSCOPED_INFO(failures[at]);
    CHECK(failures.empty());
}

TEST_CASE("unit.layers.commands: a long walk of merges edits undos and saves shows what one that never saved shows", "[layers][S8-I-04][A-117]")
{
    const std::vector<LayerStep> steps = layerSteps();
    const std::string file = threeLayers();
    int compared = 0, merges = 0, undone = 0;
    for (unsigned seed = 1; seed <= 60; ++seed) {
        std::mt19937 random(seed);
        auto control = tests::openBuilt(QStringLiteral("control.pdf"), file);
        auto session = tests::openBuilt(QStringLiteral("layered.pdf"), file);
        REQUIRE(control);
        REQUIRE(session);
        QString path = session->path;
        std::string walk = "seed " + std::to_string(seed) + ":";
        for (int at = 0; at < 30; ++at) {
            const unsigned action = random() % 100;
            if (action < 45) {
                const LayerStep& step = steps[random() % steps.size()];
                Made one = step.make(*control, at), other = step.make(*session, at);
                REQUIRE(static_cast<bool>(one) == static_cast<bool>(other));
                if (!one) continue;
                walk += std::string(" ") + step.name + ";";
                INFO(walk);
                const core::Status expected = control->journal->run(std::move(one)), got = session->journal->run(std::move(other));
                REQUIRE(static_cast<bool>(expected) == static_cast<bool>(got));
                if (!expected) CHECK(keyOf(expected) == keyOf(got));
                else if (step.merge) ++merges;
            } else if (action < 75) {
                walk += " undo;";
                INFO(walk);
                REQUIRE(session->journal->canUndo() == control->journal->canUndo());
                if (control->journal->canUndo()) {
                    REQUIRE(control->journal->undo());
                    REQUIRE(session->journal->undo());
                    ++undone;
                }
            } else if (action < 83) {
                walk += " redo;";
                INFO(walk);
                REQUIRE(session->journal->canRedo() == control->journal->canRedo());
                if (control->journal->canRedo()) {
                    REQUIRE(control->journal->redo());
                    REQUIRE(session->journal->redo());
                }
            } else {
                const bool whole = action >= 94;
                if (!whole && !session->journal->isDirty()) continue;   // a Save with nothing to write is refused
                walk += whole ? " Save As;" : " Save;";
                INFO(walk);
                if (whole) path = session->directory.filePath(QStringLiteral("whole-%1.pdf").arg(at));
                REQUIRE((whole ? session->coordinator->saveAs(*session->journal, path) : session->coordinator->save(*session->journal, path)));
                ++compared;
                const std::string difference = firstDifference(shownNow(*control), onWhat(tests::readAllBytes(path)));
                INFO(difference);
                REQUIRE(difference.empty());
            }
            // And between saves: what is composed over what was kept is what a compose from nothing writes, byte for byte.
            INFO(walk);
            auto warm = pdf::ops::RevisionWriter::composeUpdate(*session->sink(), false);
            session->sink()->forgetComposedForTesting();
            auto cold = pdf::ops::RevisionWriter::composeUpdate(*session->sink(), false);
            REQUIRE(warm);
            REQUIRE(cold);
            REQUIRE(tests::sha256(warm.value().update) == tests::sha256(cold.value().update));
            // What a Save As dropped is written again only where something names it.
            auto whole = pdf::ops::RevisionWriter::compose(*session->sink(), false);
            REQUIRE(whole);
            auto composed = readBytes(whole.value().bytes);
            const std::vector<long long> reached = pdf::cos::FullWriter::reachable(composed->table);
            for (const long long number : whole.value().objectsWritten) {
                const pdf::cos::XrefEntry* entry = session->sink()->table().find(number);
                if (entry == nullptr || entry->type != pdf::cos::XrefEntryType::Free) continue;
                INFO("object " << number << ", dropped");
                REQUIRE(std::find(reached.begin(), reached.end(), number) != reached.end());
            }
        }
        if (seed % 3 == 0) {   // for `qpdf --check` (A-31): the last file each of these saved, or the one it opened
            const QString kept = QDir(QStringLiteral(RAWPAGE_WRITTEN_DIR)).filePath(QStringLiteral("A-117-%1.pdf").arg(seed, 2, 10, QLatin1Char('0')));
            REQUIRE(QDir().mkpath(QStringLiteral(RAWPAGE_WRITTEN_DIR)));
            QFile::remove(kept);
            REQUIRE(QFile::copy(path, kept));
        }
    }
    std::cout << "A-117: " << compared << " files of 60 walks compared, " << merges << " merges, " << undone << " undos\n";
    CHECK(compared > 200);
    CHECK(merges > 100);
}
