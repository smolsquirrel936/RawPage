// tests/unit/tst_tags.cpp -- the tag tree, headless: the first-party reading, the model's editing half, the overlay's
// numbering, the three commands through the SHIPPED sink -- saved and read back -- and the tree's export. Stage 7 T18,
// decisions D7-10 and D7-48; guide cases A-110 (the reading's half), A-111 (its first-party half), A-112's numbering and
// A-127 (`Stage7-Assembly-Testing-Guide.md` §5.20).
//
// THE ORACLES (D7-18). `tagged-headings.pdf` is held to its label (`corpus/labels/assembly-tagged-headings.json`, written
// by the generator beside the file). `ordinary/tagged.pdf` HAS NO LABEL -- it is a Stage 2 fixture -- so it is held to its
// generator's own text (`corpus/make-ordinary.py`, `tagged()`): four elements `H1`, `P`, `P`, `Caption` titled *heading*,
// *first paragraph*, *second paragraph*, *caption*, MCIDs 0 ... 3 on its one page, `/RoleMap << /Caption /P >>`, `/Lang
// (en-GB)`. Nothing `StructureOps` computes is the oracle for what it reads. A saved file is read back with
// `StructureOps::read` -- the reader under test, held to the label above -- and with the COS layer for what no command may
// write (a content stream, the parent tree).
//
// WHAT IT DOES NOT COVER (convention 19). It does not see PDFium: that the engine's own structure API reads the edited
// tree the same way, and that each overlay box covers its ink, are `tests/render/tst_tagsengine.cpp`'s. The pane and the
// window are `tests/ui/tst_tagspane.cpp`'s.

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "TinyPdf.h"
#include "core/cmd/CommandRegistry.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/cmd/commands/StructureCommands.h"
#include "core/doc/PageMap.h"
#include "core/doc/TagTree.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/ops/PageOps.h"
#include "pdf/ops/StructureOps.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QXmlStreamReader>

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::TagContent;
using core::TagElement;
using core::TagElementId;
using core::TagKid;
using core::TagTree;
using core::kTagRoot;
using pdf::cos::CosObject;

namespace {

QJsonObject headingsLabel()
{
    QFile file(tests::corpusFile("labels/assembly-tagged-headings.json"));
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QJsonDocument::fromJson(file.readAll()).object();
}

std::string keyOf(const core::Status& status)
{
    return status ? std::string("ok") : QString(status.error().messageKey).toStdString();
}

struct Written {
    QByteArray bytes;
    pdf::cos::XrefTable table;
    TagTree tags;

    CosObject object(long long number)
    {
        auto fetched = table.fetch(number);
        REQUIRE(fetched);
        CosObject out = fetched.value().object;
        out.clearSpansRecursively();
        return out;
    }
    CosObject catalog() { return object(table.trailer().get("Root").reference().number); }
};

std::unique_ptr<Written> readBytes(QByteArray bytes)
{
    auto out = std::make_unique<Written>();
    out->bytes = std::move(bytes);
    auto opened = pdf::cos::openWithRepair(std::string_view(out->bytes.constData(), static_cast<std::size_t>(out->bytes.size())));
    REQUIRE(opened);
    REQUIRE(opened.value().report.isEmpty());   // no repair: the update reads as written
    out->table = std::move(opened.value().table);
    out->tags = pdf::ops::StructureOps::read(out->table);
    return out;
}

TagTree readBuilt(const std::string& bytes)
{
    auto opened = pdf::cos::openWithRepair(bytes);
    REQUIRE(opened);
    return pdf::ops::StructureOps::read(opened.value().table);
}

bool save(tests::SaveSession& session, const char* name)
{
    auto saved = session.coordinator->save(*session.journal, session.path);
    if (!saved) {
        UNSCOPED_INFO("save refused: " << QString(saved.error().messageKey).toStdString() << " " << saved.error().context.toStdString());
        return false;
    }
    const QString dir = QStringLiteral(RAWPAGE_WRITTEN_DIR);   // kept for `qpdf --check` (D7-18's oracle 2)
    if (!QDir().mkpath(dir)) return false;
    const QString target = QDir(dir).filePath(QStringLiteral("tags-%1.pdf").arg(QLatin1String(name)));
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

// Every object number `table` places at or past `originalSize`: what the update wrote.
std::set<long long> writtenSince(pdf::cos::XrefTable& table, std::size_t originalSize)
{
    std::set<long long> out;
    for (const auto& [number, entry] : table.entries()) {
        if (entry.type == pdf::cos::XrefEntryType::InFile && static_cast<std::size_t>(entry.field2) >= originalSize) out.insert(number);
    }
    return out;
}

// Every page's `/Contents` stream numbers -- what no tag command may write again.
std::set<long long> contentStreams(pdf::cos::XrefTable& table)
{
    std::set<long long> out;
    auto walk = pdf::ops::PageOps::walk(table);
    REQUIRE(walk);
    for (const pdf::ops::PageEntry& page : walk.value().pages) {
        auto fetched = table.fetch(page.number);
        REQUIRE(fetched);
        const CosObject contents = fetched.value().object.get("Contents");
        if (contents.isReference()) out.insert(contents.reference().number);
        for (const CosObject& item : contents.items()) {
            if (item.isReference()) out.insert(item.reference().number);
        }
    }
    return out;
}

// The element of `tree` whose title is `title`.
TagElementId titled(const TagTree& tree, const char* title)
{
    for (const TagElement& element : tree.elements()) {
        if (element.title == QLatin1String(title)) return element.id;
    }
    FAIL("no element titled " << title);
    return kTagRoot;
}

// The MCIDs an element owns, in order.
std::vector<int> mcidsOf(const TagElement& element)
{
    std::vector<int> out;
    for (const TagKid& kid : element.kids) {
        if (!kid.isElement && kid.content.kind == TagContent::Kind::MarkedContent) out.push_back(kid.content.mcid);
    }
    return out;
}

// A hand-made tree: the root holds Sect(10, lang fr, page 0) and P(20); Sect holds P(11, MCID 0) and Span(12, MCID 1,
// page 1 own).
TagTree handTree()
{
    TagTree tree;
    tree.setTagged(true);
    tree.setLanguage(QStringLiteral("en"));
    tree.roleMap().emplace(QStringLiteral("Heading"), QStringLiteral("H2"));
    const auto content = [](int mcid, int page) {
        TagContent c;
        c.mcid = mcid;
        c.page = page;
        return TagKid::ofContent(c);
    };
    TagElement sect;
    sect.id = 10;
    sect.type = QStringLiteral("Sect");
    sect.language = QStringLiteral("fr");
    sect.page = 0;
    sect.kids = {TagKid::ofElement(11), TagKid::ofElement(12)};
    TagElement p11;
    p11.id = 11;
    p11.parent = 10;
    p11.type = QStringLiteral("P");
    p11.kids = {content(0, 0)};
    TagElement span;
    span.id = 12;
    span.parent = 10;
    span.type = QStringLiteral("Heading");
    span.page = 1;
    span.kids = {content(1, 1)};
    TagElement p20;
    p20.id = 20;
    p20.type = QStringLiteral("P");
    p20.kids = {content(2, 2)};
    REQUIRE(tree.add(sect));
    REQUIRE(tree.add(p11));
    REQUIRE(tree.add(span));
    REQUIRE(tree.add(p20));
    tree.rootKids() = {TagKid::ofElement(10), TagKid::ofElement(20)};
    REQUIRE(tree.validate());
    return tree;
}

void roundTrips(const core::Command& command)
{
    const QJsonObject json = command.serialize();
    auto back = core::CommandRegistry::deserialize(json);
    REQUIRE(back);
    CHECK(back.value()->serialize() == json);
}

// Apply, then undo, through the shipped sink: the model as it was, and nothing left to write.
void revertsExactly(const char* relative, const std::function<std::unique_ptr<core::Command>(const TagTree&)>& make)
{
    auto session = tests::openCopy(relative);
    REQUIRE(session);
    const QByteArray before = session->journal->document().modelHash();
    REQUIRE(session->journal->run(make(session->journal->document().tags())));
    CHECK(session->journal->document().modelHash() != before);
    CHECK_FALSE(deltaIsEmpty(*session));
    REQUIRE(session->journal->undo());
    CHECK(session->journal->document().modelHash() == before);
    CHECK(deltaIsEmpty(*session));
}

} // namespace

// =====================================================================================================================
// A-110 -- the reading
// =====================================================================================================================

TEST_CASE("unit.tags: tagged.pdf read first-party as its generator wrote it", "[tags]")
{
    auto session = tests::openCopy("ordinary/tagged.pdf");
    REQUIRE(session);
    const TagTree& tree = session->journal->document().tags();
    REQUIRE(tree.status());
    REQUIRE(tree.validate());
    CHECK(tree.tagged());
    CHECK(tree.language() == QStringLiteral("en-GB"));
    REQUIRE(tree.roleMap().count(QStringLiteral("Caption")) == 1);
    CHECK(tree.roleMap().at(QStringLiteral("Caption")) == QStringLiteral("P"));
    // FOUR ELEMENTS at the top level, in the LOGICAL order -- heading, paragraphs, caption -- which is not the order the
    // content draws them in (the caption first): the generator's point.
    const std::vector<core::TagRow> rows = tree.preorder();
    REQUIRE(rows.size() == 4);
    const char* types[] = {"H1", "P", "P", "Caption"};
    const char* titles[] = {"heading", "first paragraph", "second paragraph", "caption"};
    for (std::size_t i = 0; i < rows.size(); ++i) {
        INFO(i);
        const TagElement* element = tree.find(rows[i].id);
        REQUIRE(element != nullptr);
        CHECK(rows[i].depth == 1);
        CHECK(element->type == QLatin1String(types[i]));
        CHECK(element->title == QLatin1String(titles[i]));
        CHECK(element->isEditable());
        CHECK(element->page == 0);                    // its own `/Pg`
        CHECK(mcidsOf(*element) == std::vector<int>{static_cast<int>(i)});
        CHECK(element->language.isEmpty());
        CHECK(tree.effectiveLanguage(rows[i].id) == QStringLiteral("en-GB"));   // the document's, inherited
    }
    // `Caption` IS a standard type, and a standard type is taken as written (D7-48(b)): the file's
    // `/RoleMap << /Caption /P >>` is read and kept, and not followed. A type the standard does not name is followed --
    // the hand tree's `Heading` below.
    CHECK(tree.standardType(QStringLiteral("Caption")) == QStringLiteral("Caption"));
    CHECK(tree.standardType(QStringLiteral("H1")) == QStringLiteral("H1"));
    // The overlay's input for page 1: all four, in logical order, each with its own MCID.
    const std::vector<core::TagOnPage> onPage = tree.onPage(0);
    REQUIRE(onPage.size() == 4);
    for (std::size_t i = 0; i < onPage.size(); ++i) CHECK(onPage[i].mcids == std::vector<int>{static_cast<int>(i)});
    CHECK(tree.onPage(1).empty());
    // And the headings D7-10 generates from: the H1 alone.
    const std::vector<core::TagHeading> headings = tree.headingsOn(0);
    REQUIRE(headings.size() == 1);
    CHECK(headings.front().level == 1);
    CHECK(headings.front().mcids == std::vector<int>{0});
}

TEST_CASE("unit.tags: tagged-headings.pdf read first-party as its label says", "[tags]")
{
    const QJsonObject label = headingsLabel();
    REQUIRE(label.value(QStringLiteral("tagged")).toBool());
    auto session = tests::openCopy("assembly/tagged-headings.pdf");
    REQUIRE(session);
    const TagTree& tree = session->journal->document().tags();
    REQUIRE(tree.status());
    CHECK(tree.language() == QStringLiteral("en-GB"));
    // ONE `Document` element at the top, every heading and paragraph under it -- the label's count of each.
    const QJsonArray headings = label.value(QStringLiteral("headings")).toArray();
    const int paragraphs = label.value(QStringLiteral("paragraphs")).toInt();
    REQUIRE(tree.rootKids().size() == 1);
    const TagElementId document = tree.rootKids().front().element;
    CHECK(tree.find(document)->type == QStringLiteral("Document"));
    // An object of its own -- the root's `/K` is a single REFERENCE to it, which a reader that resolved `/K` whole read as
    // an element written in place (found by this task's save verify, before any commit).
    CHECK(document > 0);
    CHECK(tree.find(document)->isEditable());
    CHECK(tree.size() == static_cast<std::size_t>(headings.size() + paragraphs + 1));
    // EACH LABELLED HEADING: the element the label names by object, its type its level's, on the page the label says, in
    // the label's order among the headings.
    std::vector<TagElementId> headingOrder;
    for (const core::TagRow& row : tree.preorder()) {
        if (core::headingLevelOf(tree.standardType(tree.find(row.id)->type)) > 0) headingOrder.push_back(row.id);
    }
    REQUIRE(headingOrder.size() == static_cast<std::size_t>(headings.size()));
    for (qsizetype i = 0; i < headings.size(); ++i) {
        const QJsonObject heading = headings[i].toObject();
        INFO(heading.value(QStringLiteral("text")).toString().toStdString());
        const TagElementId id = heading.value(QStringLiteral("object")).toInteger();
        CHECK(headingOrder[static_cast<std::size_t>(i)] == id);
        const TagElement* element = tree.find(id);
        REQUIRE(element != nullptr);
        CHECK(element->type == QStringLiteral("H%1").arg(heading.value(QStringLiteral("level")).toInt()));
        CHECK(element->parent == document);
        CHECK(tree.effectivePage(id) == heading.value(QStringLiteral("pageIndex")).toInt());
        CHECK(mcidsOf(*element).size() == 1);
    }
    // The headings per page are the label's per page.
    for (int page = 0; page < 3; ++page) {
        int labelled = 0;
        for (const QJsonValue value : headings) labelled += value.toObject().value(QStringLiteral("pageIndex")).toInt() == page ? 1 : 0;
        CHECK(tree.headingsOn(page).size() == static_cast<std::size_t>(labelled));
    }
}

TEST_CASE("unit.tags: an untagged document and an encrypted one", "[tags]")
{
    // UNTAGGED: an empty tree, editable -- its language can still be set -- with the catalog's language.
    auto untagged = tests::openCopy("assembly/untagged-headings.pdf");
    REQUIRE(untagged);
    const TagTree& tree = untagged->journal->document().tags();
    CHECK(tree.status());
    CHECK_FALSE(tree.tagged());
    CHECK(tree.isEmpty());
    REQUIRE(untagged->journal->run(std::make_unique<core::SetStructureLanguageCommand>(kTagRoot, QStringLiteral("de-CH"))));
    CHECK(untagged->journal->document().tags().language() == QStringLiteral("de-CH"));
    // ENCRYPTED: read by nothing first-party (D2-6), so refused with the reason, and every tag command with it.
    tests::SaveSession probe;
    REQUIRE(probe.directory.isValid());
    const QString path = probe.directory.filePath(QStringLiteral("aes-128.pdf"));
    REQUIRE(QFile::copy(tests::corpusFile("encrypted/aes-128.pdf"), path));
    auto handle = probe.backend.open(path, nullptr);
    if (handle) {
        const TagTree* encrypted = probe.backend.tags(handle.value());
        REQUIRE(encrypted != nullptr);
        CHECK(keyOf(encrypted->status()) == "error.edit.encrypted");
    }
}

TEST_CASE("unit.tags: a cycle a shared element a depth and too many are bounded and reported", "[tags]")
{
    const auto catalogWith = [](tests::TinyPdf& pdf, int catalog, int pages, int page, const std::string& root) {
        pdf.set(page, "<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [0 0 200 200] >>");
        pdf.set(pages, "<< /Type /Pages /Kids [ " + std::to_string(page) + " 0 R ] /Count 1 >>");
        pdf.set(catalog, "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R /StructTreeRoot " + root + " 0 R >>");
    };
    const auto ref = [](int n) { return std::to_string(n) + " 0 R"; };
    // A CYCLE: an element whose kid is its own parent.
    {
        tests::TinyPdf pdf;
        const int catalog = pdf.reserve(), pages = pdf.reserve(), page = pdf.reserve();
        const int root = pdf.reserve(), a = pdf.reserve(), b = pdf.reserve();
        pdf.set(a, "<< /Type /StructElem /S /Sect /K [ " + ref(b) + " ] >>");
        pdf.set(b, "<< /Type /StructElem /S /P /K [ " + ref(a) + " ] >>");
        pdf.set(root, "<< /Type /StructTreeRoot /K [ " + ref(a) + " ] >>");
        catalogWith(pdf, catalog, pages, page, std::to_string(root));
        const TagTree tree = readBuilt(pdf.bytes(catalog));
        CHECK(keyOf(tree.status()) == "error.tag.reachedTwice");
        CHECK(tree.size() == 2);   // what was read before the bound is kept, shown and read-only
    }
    // SHARED: one element under two parents.
    {
        tests::TinyPdf pdf;
        const int catalog = pdf.reserve(), pages = pdf.reserve(), page = pdf.reserve();
        const int root = pdf.reserve(), a = pdf.reserve(), b = pdf.reserve(), c = pdf.reserve();
        pdf.set(a, "<< /Type /StructElem /S /Sect /K [ " + ref(c) + " ] >>");
        pdf.set(b, "<< /Type /StructElem /S /Sect /K [ " + ref(c) + " ] >>");
        pdf.set(c, "<< /Type /StructElem /S /P >>");
        pdf.set(root, "<< /Type /StructTreeRoot /K [ " + ref(a) + " " + ref(b) + " ] >>");
        catalogWith(pdf, catalog, pages, page, std::to_string(root));
        CHECK(keyOf(readBuilt(pdf.bytes(catalog)).status()) == "error.tag.reachedTwice");
    }
    // TOO DEEP: seventy elements each inside the last.
    {
        tests::TinyPdf pdf;
        const int catalog = pdf.reserve(), pages = pdf.reserve(), page = pdf.reserve(), root = pdf.reserve();
        int inner = pdf.add("<< /Type /StructElem /S /Span >>");
        for (int i = 0; i < 70; ++i) inner = pdf.add("<< /Type /StructElem /S /Div /K [ " + ref(inner) + " ] >>");
        pdf.set(root, "<< /Type /StructTreeRoot /K [ " + ref(inner) + " ] >>");
        catalogWith(pdf, catalog, pages, page, std::to_string(root));
        const TagTree tree = readBuilt(pdf.bytes(catalog));
        CHECK(keyOf(tree.status()) == "error.tag.tooDeep");
        CHECK(tree.size() == static_cast<std::size_t>(core::kMaxTagDepth));
    }
    // TOO MANY: one more element than the bound, read up to it, in bounded time.
    {
        tests::TinyPdf pdf;
        const int catalog = pdf.reserve(), pages = pdf.reserve(), page = pdf.reserve(), root = pdf.reserve();
        std::string kids;
        kids.reserve(12 * (core::kMaxTagElements + 1));
        for (std::size_t n = 0; n <= core::kMaxTagElements; ++n) kids += ' ' + ref(pdf.add("<< /S /P >>"));
        pdf.set(root, "<< /Type /StructTreeRoot /K [" + kids + " ] >>");
        catalogWith(pdf, catalog, pages, page, std::to_string(root));
        const std::string bytes = pdf.bytes(catalog);
        const auto began = std::chrono::steady_clock::now();
        const TagTree tree = readBuilt(bytes);
        const auto took = std::chrono::steady_clock::now() - began;
        CHECK(keyOf(tree.status()) == "error.tag.tooMany");
        CHECK(tree.size() == core::kMaxTagElements);
        // Not a duration graded (convention 25 would tag it): a bound read once, far from a hang.
        CHECK(took < std::chrono::seconds(60));
    }
    // A DIRECT ELEMENT: read, shown, given a negative id, and edited by nothing.
    {
        tests::TinyPdf pdf;
        const int catalog = pdf.reserve(), pages = pdf.reserve(), page = pdf.reserve(), root = pdf.reserve();
        pdf.set(root, "<< /Type /StructTreeRoot /K [ << /Type /StructElem /S /P /K 0 >> ] >>");
        catalogWith(pdf, catalog, pages, page, std::to_string(root));
        TagTree tree = readBuilt(pdf.bytes(catalog));
        REQUIRE(tree.status());
        REQUIRE(tree.size() == 1);
        const TagElement& direct = tree.elements().front();
        CHECK(direct.id < 0);
        CHECK_FALSE(direct.isEditable());
        CHECK(direct.page == -1);
        CHECK(mcidsOf(direct) == std::vector<int>{0});
        CHECK(keyOf(tree.retype(direct.id, QStringLiteral("H1"))) == "error.tag.notEditable");
        CHECK(keyOf(tree.setElementLanguage(direct.id, QStringLiteral("fr"))) == "error.tag.notEditable");
    }
}

// =====================================================================================================================
// The model's editing half, the overlay's numbering, the export's text
// =====================================================================================================================

TEST_CASE("unit.tags: the tree edited -- retype move and language refuse what they must", "[tags]")
{
    // RETYPE: a standard type or the role map's own; never an unknown name, a name a PDF name cannot carry, or the same.
    {
        TagTree tree = handTree();
        CHECK(keyOf(tree.retype(11, QStringLiteral("H3"))) == "ok");
        CHECK(tree.find(11)->type == QStringLiteral("H3"));
        CHECK(keyOf(tree.retype(11, QStringLiteral("Heading"))) == "ok");   // the role map names it
        CHECK(tree.standardType(tree.find(11)->type) == QStringLiteral("H2"));
        CHECK(keyOf(tree.retype(11, QStringLiteral("Heading"))) == "error.tag.unchanged");
        CHECK(keyOf(tree.retype(11, QStringLiteral("Paragraph"))) == "error.tag.unknownType");
        CHECK(keyOf(tree.retype(11, QStringLiteral("P P"))) == "error.tag.unknownType");
        CHECK(keyOf(tree.retype(99, QStringLiteral("P"))) == "error.tag.notFound");
    }
    // MOVE: into itself refused, a place past the end refused, the place it is at refused; otherwise it goes before the
    // element at that place, its content with it.
    {
        TagTree tree = handTree();
        CHECK(keyOf(tree.move(10, 11, 0)) == "error.tag.intoItself");
        CHECK(keyOf(tree.move(10, 10, 0)) == "error.tag.intoItself");
        CHECK(keyOf(tree.move(20, kTagRoot, 1)) == "error.tag.unchanged");
        CHECK(keyOf(tree.move(20, 10, 3)) == "error.tag.badPosition");
        CHECK(keyOf(tree.move(20, 10, -1)) == "error.tag.badPosition");
        CHECK(keyOf(tree.move(20, 77, 0)) == "error.tag.notFound");
        REQUIRE(keyOf(tree.move(20, 10, 1)) == "ok");   // between P(11) and Span(12)
        CHECK(tree.elementKids(10) == std::vector<TagElementId>{11, 20, 12});
        CHECK(tree.elementKids(kTagRoot) == std::vector<TagElementId>{10});
        CHECK(*tree.parentOf(20) == 10);
        CHECK(tree.find(20)->kids.size() == 1);   // its content went with it
        REQUIRE(tree.validate());
        REQUIRE(keyOf(tree.move(12, kTagRoot, 0)) == "ok");   // to the front of the top level
        CHECK(tree.elementKids(kTagRoot) == std::vector<TagElementId>{12, 10});
        REQUIRE(tree.validate());
    }
    // WHAT A MOVE KEEPS: a language and a page the element INHERITED are made its own where the new place gives another;
    // one it states, or one the new place gives the same, is left alone.
    {
        TagTree tree = handTree();
        REQUIRE(tree.effectiveLanguage(11) == QStringLiteral("fr"));
        REQUIRE(tree.effectivePage(11) == 0);
        REQUIRE(keyOf(tree.move(11, kTagRoot, 2)) == "ok");
        CHECK(tree.find(11)->language == QStringLiteral("fr"));   // was the Sect's, now its own
        CHECK(tree.find(11)->page == 0);                          // likewise
        TagTree again = handTree();
        REQUIRE(keyOf(again.move(12, kTagRoot, 0)) == "ok");      // states its page; inherits the Sect's fr
        CHECK(again.find(12)->page == 1);
        CHECK(again.find(12)->language == QStringLiteral("fr"));
        TagTree same = handTree();
        REQUIRE(keyOf(same.move(20, 10, 0)) == "ok");             // the root's en -> the Sect's fr: its own en? none -> kept
        CHECK(same.find(20)->language == QStringLiteral("en"));
        CHECK(same.find(20)->page == -1);                         // it had no page to keep
    }
    // LANGUAGE: the document's and an element's; empty clears; a tag not shaped as RFC 5646's refused.
    {
        TagTree tree = handTree();
        CHECK(keyOf(tree.setElementLanguage(kTagRoot, QStringLiteral("en-GB"))) == "ok");
        CHECK(tree.language() == QStringLiteral("en-GB"));
        CHECK(keyOf(tree.setElementLanguage(10, QString())) == "ok");
        CHECK(tree.effectiveLanguage(11) == QStringLiteral("en-GB"));
        CHECK(keyOf(tree.setElementLanguage(11, QStringLiteral("zh-Hant-TW"))) == "ok");
        CHECK(keyOf(tree.setElementLanguage(11, QStringLiteral("zh-Hant-TW"))) == "error.tag.unchanged");
        for (const char* bad : {"en_GB", "-en", "en-", "toolonglanguage", "1en", "en--GB"})
            CHECK(keyOf(tree.setElementLanguage(11, QLatin1String(bad))) == "error.tag.badLanguage");
    }
    // PAGES THROUGH A PAGE COMMAND (D7-3): remapped; a removed page's content dropped, an element's own page cleared.
    {
        TagTree tree = handTree();
        const auto map = core::PageMap::removal(3, {1});
        REQUIRE(map);
        tree.applyPageMap(*map);
        CHECK(tree.find(12)->page == -1);
        CHECK(tree.find(12)->kids.empty());           // MCID 1 was on page 2
        CHECK(tree.find(20)->kids.front().content.page == 1);   // page 3 is page 2 now
        CHECK(tree.find(11)->kids.front().content.page == 0);
        REQUIRE(tree.validate());
    }
}

TEST_CASE("unit.tags: the order overlay numbers each element's box in logical order", "[tags]")
{
    std::vector<core::TagOnPage> elements = {{10, {3}}, {11, {0, 2}}, {12, {5}}, {13, {1}}};
    std::vector<core::MarkedContentBox> measured = {
        {0, core::PdfRect{core::PdfPoint{10, 700}, core::PdfSize{100, 12}}},
        {2, core::PdfRect{core::PdfPoint{10, 680}, core::PdfSize{200, 12}}},
        {3, core::PdfRect{core::PdfPoint{10, 470}, core::PdfSize{50, 8}}},
        {1, core::PdfRect{core::PdfPoint{300, 100}, core::PdfSize{20, 20}}},
        {1, core::PdfRect{core::PdfPoint{320, 90}, core::PdfSize{20, 20}}},
    };
    const std::vector<core::TagOrderBox> boxes = core::orderBoxes(4, elements, measured);
    // Element 12's MCID drew nothing: it has no box and takes no number.
    REQUIRE(boxes.size() == 3);
    CHECK(boxes[0].id == 10);
    CHECK(boxes[0].number == 1);
    CHECK(boxes[1].id == 11);
    CHECK(boxes[1].number == 2);
    CHECK(boxes[1].bounds == core::PdfRect{core::PdfPoint{10, 680}, core::PdfSize{200, 32}});   // the union of 0 and 2
    CHECK(boxes[2].id == 13);
    CHECK(boxes[2].number == 3);
    CHECK(boxes[2].bounds == core::PdfRect{core::PdfPoint{300, 90}, core::PdfSize{40, 30}});    // one MCID drawn twice
    for (const core::TagOrderBox& box : boxes) CHECK(box.page == 4);
}

TEST_CASE("unit.tags: the headings follow the role map and a retype", "[tags]")
{
    TagTree tree = handTree();
    // Span(12)'s type `Heading` maps to H2; its MCID is on page 2.
    std::vector<core::TagHeading> headings = tree.headingsOn(1);
    REQUIRE(headings.size() == 1);
    CHECK(headings.front().level == 2);
    CHECK(headings.front().mcids == std::vector<int>{1});
    CHECK(tree.headingsOn(0).empty());
    // A retype the document has not saved is a heading at once -- the tree is D7-10's source, not the file.
    REQUIRE(tree.retype(11, QStringLiteral("H4")));
    headings = tree.headingsOn(0);
    REQUIRE(headings.size() == 1);
    CHECK(headings.front().level == 4);
    // A heading's text is every sequence under it on the page: the Sect retyped H1 takes P(11)'s MCID 0.
    REQUIRE(tree.retype(10, QStringLiteral("H1")));
    headings = tree.headingsOn(0);
    REQUIRE(headings.size() == 2);
    CHECK(headings[0].level == 1);
    CHECK(headings[0].mcids == std::vector<int>{0});
}

// =====================================================================================================================
// Serialize and revert -- mutation-lint's two tags per command
// =====================================================================================================================

TEST_CASE("unit.tags: RetagElementCommand serializes and refuses hostile lines", "[tags][serialize:RetagElementCommand]")
{
    roundTrips(core::RetagElementCommand(12, QStringLiteral("H2")));
    QJsonObject json = core::RetagElementCommand(12, QStringLiteral("H2")).serialize();
    json.insert(QStringLiteral("id"), 0);   // the root has no type
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
    json.insert(QStringLiteral("id"), 1.5);
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
    json = core::RetagElementCommand(12, QStringLiteral("H2")).serialize();
    json.insert(QStringLiteral("as"), QString(200, QLatin1Char('H')));
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
}

TEST_CASE("unit.tags: MoveStructureElementCommand serializes and refuses hostile lines", "[tags][serialize:MoveStructureElementCommand]")
{
    roundTrips(core::MoveStructureElementCommand(9, kTagRoot, 0));
    roundTrips(core::MoveStructureElementCommand(9, 11, 3));
    QJsonObject json = core::MoveStructureElementCommand(9, 11, 3).serialize();
    json.insert(QStringLiteral("position"), -1);
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
    json = core::MoveStructureElementCommand(9, 11, 3).serialize();
    json.insert(QStringLiteral("parent"), -4);
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
    json.insert(QStringLiteral("parent"), QStringLiteral("11"));
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
}

TEST_CASE("unit.tags: SetStructureLanguageCommand serializes and refuses hostile lines", "[tags][serialize:SetStructureLanguageCommand]")
{
    roundTrips(core::SetStructureLanguageCommand(kTagRoot, QStringLiteral("en-GB")));
    roundTrips(core::SetStructureLanguageCommand(7, QString()));
    QJsonObject json = core::SetStructureLanguageCommand(7, QStringLiteral("fr")).serialize();
    json.insert(QStringLiteral("language"), QStringLiteral("fr_FR"));
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
    json.insert(QStringLiteral("language"), 3);
    CHECK_FALSE(core::CommandRegistry::deserialize(json));
}

TEST_CASE("unit.tags: RetagElementCommand reverts exactly", "[tags][revert:RetagElementCommand]")
{
    revertsExactly("ordinary/tagged.pdf", [](const TagTree& tree) {
        return std::make_unique<core::RetagElementCommand>(titled(tree, "first paragraph"), QStringLiteral("H2"));
    });
}

TEST_CASE("unit.tags: MoveStructureElementCommand reverts exactly", "[tags][revert:MoveStructureElementCommand]")
{
    revertsExactly("ordinary/tagged.pdf",
                   [](const TagTree& tree) { return std::make_unique<core::MoveStructureElementCommand>(titled(tree, "caption"), kTagRoot, 0); });
}

TEST_CASE("unit.tags: SetStructureLanguageCommand reverts exactly", "[tags][revert:SetStructureLanguageCommand]")
{
    revertsExactly("ordinary/tagged.pdf",
                   [](const TagTree&) { return std::make_unique<core::SetStructureLanguageCommand>(kTagRoot, QStringLiteral("fr-FR")); });
    revertsExactly("ordinary/tagged.pdf", [](const TagTree& tree) {
        return std::make_unique<core::SetStructureLanguageCommand>(titled(tree, "heading"), QStringLiteral("de"));
    });
}

// =====================================================================================================================
// A-111's first-party half -- each command through the shipped sink, saved and read back
// =====================================================================================================================

TEST_CASE("unit.tags.commands: retype move and language written and read back and no content stream changed", "[tags]")
{
    auto session = tests::openCopy("assembly/tagged-headings.pdf");
    REQUIRE(session);
    const QJsonObject label = headingsLabel();
    const TagTree before = session->journal->document().tags();
    const TagElementId document = before.rootKids().front().element;
    // The first PARAGRAPH (the second element: the H1 is first), and the last element of all.
    const std::vector<TagElementId> kids = before.elementKids(document);
    const TagElementId paragraph = kids[1];
    REQUIRE(before.find(paragraph)->type == QStringLiteral("P"));
    const TagElementId last = kids.back();

    REQUIRE(session->journal->run(std::make_unique<core::RetagElementCommand>(paragraph, QStringLiteral("H2"))));
    REQUIRE(session->journal->run(std::make_unique<core::MoveStructureElementCommand>(last, kTagRoot, 0)));
    REQUIRE(session->journal->run(std::make_unique<core::SetStructureLanguageCommand>(kTagRoot, QStringLiteral("fr-FR"))));
    REQUIRE(session->journal->run(std::make_unique<core::SetStructureLanguageCommand>(kids[0], QStringLiteral("de"))));
    REQUIRE(save(*session, "commands"));

    auto written = readBytes(tests::readAllBytes(session->path));
    REQUIRE(written->tags.status());
    // READ BACK FIRST-PARTY: what each command did, and nothing else.
    CHECK(written->tags.find(paragraph)->type == QStringLiteral("H2"));
    CHECK(written->tags.elementKids(kTagRoot) == std::vector<TagElementId>{last, document});
    CHECK(*written->tags.parentOf(last) == kTagRoot);
    CHECK(written->tags.language() == QStringLiteral("fr-FR"));
    CHECK(written->tags.find(kids[0])->language == QStringLiteral("de"));
    for (const TagElement& element : before.elements()) {
        INFO(element.id);
        const TagElement* now = written->tags.find(element.id);
        REQUIRE(now != nullptr);
        if (element.id != paragraph) CHECK(now->type == element.type);
        CHECK(mcidsOf(*now) == mcidsOf(element));   // every element keeps its content
        if (element.id != last) CHECK(now->parent == element.parent);
    }
    // THE MOVED ELEMENT'S `/P` names the root, and the page it inherited from the Document -- none: the Document has no
    // `/Pg` -- is its own one already (the generator writes `/Pg` on every element), so nothing was added.
    const CosObject moved = written->object(last);
    REQUIRE(moved.get("P").isReference());
    CHECK(moved.get("P").reference().number == written->catalog().get("StructTreeRoot").reference().number);
    // WHAT WAS WRITTEN: the four elements' dictionaries, the Document's (its `/K`), the root's and the catalog's -- and
    // never a content stream, the parent tree or a page (no MCID changes owner, no page changes).
    const std::set<long long> since = writtenSince(written->table, static_cast<std::size_t>(session->openedBytes.size()));
    for (const long long stream : contentStreams(written->table)) CHECK(since.count(stream) == 0);
    const CosObject root = written->object(written->catalog().get("StructTreeRoot").reference().number);
    REQUIRE(root.get("ParentTree").isReference());
    CHECK(since.count(root.get("ParentTree").reference().number) == 0);
    for (const long long number : {paragraph, last, kids[0], document, written->table.trailer().get("Root").reference().number,
                                   written->catalog().get("StructTreeRoot").reference().number}) {
        INFO(number);
        CHECK(since.count(number) == 1);
    }
    auto walk = pdf::ops::PageOps::walk(written->table);
    REQUIRE(walk);
    for (const pdf::ops::PageEntry& page : walk.value().pages) CHECK(since.count(page.number) == 0);
    // And a session opened on the saved file reads the same tree.
    auto reopened = tests::openCopy("assembly/tagged-headings.pdf");
    REQUIRE(reopened);
    tests::SaveSession fresh;
    REQUIRE(fresh.directory.isValid());
    fresh.path = fresh.directory.filePath(QStringLiteral("again.pdf"));
    REQUIRE(QFile::copy(session->path, fresh.path));
    auto handle = fresh.backend.open(fresh.path, nullptr);
    REQUIRE(handle);
    CHECK(fresh.backend.tags(handle.value())->digest() == written->tags.digest());
    (void)label;
}

TEST_CASE("unit.tags.commands: a move keeps the page and the language an element inherited and its unknown keys", "[tags]")
{
    // The root holds Sect A (`/Pg` page 1, `/Lang fr`) with E (no `/Pg`, no `/Lang`, an unknown key, MCID 0), and Sect B
    // (`/Pg` page 2). E moved under B would otherwise say its content is on page 2, in B's language.
    tests::TinyPdf pdf;
    const int catalog = pdf.reserve(), pages = pdf.reserve(), page1 = pdf.reserve(), page2 = pdf.reserve();
    const int root = pdf.reserve(), a = pdf.reserve(), b = pdf.reserve(), e = pdf.reserve();
    const auto ref = [](int n) { return std::to_string(n) + " 0 R"; };
    pdf.set(e, "<< /Type /StructElem /S /P /P " + ref(a) + " /RawPageProbe (kept) /K 0 >>");
    pdf.set(a, "<< /Type /StructElem /S /Sect /P " + ref(root) + " /Pg " + ref(page1) + " /Lang (fr) /K [ " + ref(e) + " ] >>");
    pdf.set(b, "<< /Type /StructElem /S /Sect /P " + ref(root) + " /Pg " + ref(page2) + " /K [ 0 ] >>");
    pdf.set(root, "<< /Type /StructTreeRoot /K [ " + ref(a) + " " + ref(b) + " ] >>");
    const int content1 = pdf.add("<< /Length 0 >>\nstream\n\nendstream");
    const int content2 = pdf.add("<< /Length 0 >>\nstream\n\nendstream");
    pdf.set(page1, "<< /Type /Page /Parent " + ref(pages) + " /MediaBox [0 0 200 200] /Contents " + ref(content1) + " >>");
    pdf.set(page2, "<< /Type /Page /Parent " + ref(pages) + " /MediaBox [0 0 200 200] /Contents " + ref(content2) + " >>");
    pdf.set(pages, "<< /Type /Pages /Kids [ " + ref(page1) + " " + ref(page2) + " ] /Count 2 >>");
    pdf.set(catalog, "<< /Type /Catalog /Pages " + ref(pages) + " /StructTreeRoot " + ref(root) + " /Lang (en) >>");
    auto session = tests::openBuilt(QStringLiteral("inherit.pdf"), pdf.bytes(catalog));
    REQUIRE(session);
    REQUIRE(session->journal->run(std::make_unique<core::MoveStructureElementCommand>(e, b, 0)));
    // The model says so at once ...
    const TagTree& model = session->journal->document().tags();
    CHECK(model.find(e)->page == 0);
    CHECK(model.find(e)->language == QStringLiteral("fr"));
    CHECK(model.effectivePage(e) == 0);
    REQUIRE(save(*session, "inherit"));
    // ... and the file: `/Pg` page 1 and `/Lang (fr)` written onto E, its unknown key kept, `/P` naming B.
    auto written = readBytes(tests::readAllBytes(session->path));
    const CosObject moved = written->object(e);
    REQUIRE(moved.get("Pg").isReference());
    CHECK(moved.get("Pg").reference().number == page1);
    CHECK(moved.get("Lang").text() == "fr");
    CHECK(moved.get("RawPageProbe").text() == "kept");
    CHECK(moved.get("P").reference().number == b);
    CHECK(written->tags.effectivePage(e) == 0);
    // B's `/K` holds its own MCID 0, then E: place 0 is before B's first element kid, and it has none -- so the end.
    const std::vector<TagKid>& bKids = written->tags.find(b)->kids;
    REQUIRE(bKids.size() == 2);
    CHECK(bKids.back().isElement);
    CHECK(bKids.back().element == e);
    CHECK_FALSE(bKids.front().isElement);
    CHECK(written->tags.find(a)->kids.empty());
}

TEST_CASE("unit.tags.commands: a page delete drops the content items a move wrote and the undo puts them back", "[tags]")
{
    auto session = tests::openCopy("assembly/tagged-headings.pdf");
    REQUIRE(session);
    const QByteArray before = session->journal->document().modelHash();
    const TagElementId document = session->journal->document().tags().rootKids().front().element;
    const std::vector<TagElementId> kids = session->journal->document().tags().elementKids(document);
    // An element of page 2 moved to the root, then page 2 deleted: the moved element's MCID is on the page gone.
    TagElementId onPage2 = kTagRoot;
    for (const TagElementId id : kids) {
        if (session->journal->document().tags().effectivePage(id) == 1) {
            onPage2 = id;
            break;
        }
    }
    REQUIRE(onPage2 != kTagRoot);
    REQUIRE(session->journal->run(std::make_unique<core::MoveStructureElementCommand>(onPage2, kTagRoot, 1)));
    REQUIRE(session->journal->run(std::make_unique<core::DeletePagesCommand>(std::vector<int>{1})));
    const TagTree& model = session->journal->document().tags();
    CHECK(model.find(onPage2)->kids.empty());   // its content item went with the page
    CHECK(model.onPage(1).size() > 0);           // the old page 3, now page 2
    REQUIRE(save(*session, "delete"));
    auto written = readBytes(tests::readAllBytes(session->path));
    REQUIRE(written->tags.status());
    CHECK(written->tags.elementKids(kTagRoot) == std::vector<TagElementId>{document, onPage2});
    CHECK(written->tags.find(onPage2)->kids.empty());
    CHECK_FALSE(written->object(onPage2).has("Pg"));   // the repair's: no element names the page gone
    // Both undone: the model as it opened.
    REQUIRE(session->journal->undo());
    REQUIRE(session->journal->undo());
    CHECK(session->journal->document().modelHash() == before);
}

TEST_CASE("unit.tags.commands: a list the repair strips and a move reorders keeps both", "[tags]")
{
    // Sect S owns MCID 0 on page 1, an MCR of MCID 0 on page 2 and the element E. E moved to the top level, then page 2
    // deleted: the REPAIR strips S's page-2 MCR from S's `/K` -- writing the key from the disk's value, E included -- and
    // the move took E out of the same `/K`. Both must hold: the tag compose runs after the repair, on what it left
    // (`Stage7-Assembly-Plan.md` D7-48(f)).
    tests::TinyPdf pdf;
    const int catalog = pdf.reserve(), pages = pdf.reserve(), page1 = pdf.reserve(), page2 = pdf.reserve();
    const int root = pdf.reserve(), sect = pdf.reserve(), e = pdf.reserve();
    const auto ref = [](int n) { return std::to_string(n) + " 0 R"; };
    pdf.set(e, "<< /Type /StructElem /S /P /P " + ref(sect) + " /Pg " + ref(page1) + " /K 1 >>");
    pdf.set(sect, "<< /Type /StructElem /S /Sect /P " + ref(root) + " /Pg " + ref(page1) + " /K [ 0 << /Type /MCR /Pg " + ref(page2)
                      + " /MCID 0 >> " + ref(e) + " ] >>");
    pdf.set(root, "<< /Type /StructTreeRoot /K [ " + ref(sect) + " ] >>");
    const int content1 = pdf.add("<< /Length 0 >>\nstream\n\nendstream");
    const int content2 = pdf.add("<< /Length 0 >>\nstream\n\nendstream");
    pdf.set(page1, "<< /Type /Page /Parent " + ref(pages) + " /MediaBox [0 0 200 200] /Contents " + ref(content1) + " >>");
    pdf.set(page2, "<< /Type /Page /Parent " + ref(pages) + " /MediaBox [0 0 200 200] /Contents " + ref(content2) + " >>");
    pdf.set(pages, "<< /Type /Pages /Kids [ " + ref(page1) + " " + ref(page2) + " ] /Count 2 >>");
    pdf.set(catalog, "<< /Type /Catalog /Pages " + ref(pages) + " /StructTreeRoot " + ref(root) + " >>");
    auto session = tests::openBuilt(QStringLiteral("strip.pdf"), pdf.bytes(catalog));
    REQUIRE(session);
    REQUIRE(session->journal->run(std::make_unique<core::MoveStructureElementCommand>(e, kTagRoot, 1)));
    REQUIRE(session->journal->run(std::make_unique<core::DeletePagesCommand>(std::vector<int>{1})));
    REQUIRE(save(*session, "strip"));
    auto written = readBytes(tests::readAllBytes(session->path));
    REQUIRE(written->tags.status());   // E reached once: not under S and the root both
    CHECK(written->tags.elementKids(kTagRoot) == std::vector<TagElementId>{sect, e});
    CHECK(written->tags.elementKids(sect).empty());
    const TagElement* s = written->tags.find(sect);
    REQUIRE(s != nullptr);
    CHECK(mcidsOf(*s) == std::vector<int>{0});   // its page-1 MCID kept, the page-2 one stripped
    CHECK(s->kids.size() == 1);
}

TEST_CASE("unit.tags.commands: every command reversible over the corpus files with tags", "[tags]")
{
    int files = 0;
    for (const char* relative : {"ordinary/tagged.pdf", "assembly/tagged-headings.pdf"}) {
        INFO(relative);
        auto session = tests::openCopy(relative);
        REQUIRE(session);
        const TagTree tree = session->journal->document().tags();
        REQUIRE(tree.status());
        ++files;
        const QByteArray before = session->journal->document().modelHash();
        const std::vector<core::TagRow> rows = tree.preorder();
        REQUIRE(rows.size() >= 3);
        REQUIRE(session->journal->run(std::make_unique<core::RetagElementCommand>(rows[1].id, QStringLiteral("BlockQuote"))));
        REQUIRE(session->journal->run(std::make_unique<core::MoveStructureElementCommand>(rows.back().id, kTagRoot, 0)));
        REQUIRE(session->journal->run(std::make_unique<core::SetStructureLanguageCommand>(kTagRoot, QString())));
        REQUIRE(session->journal->run(std::make_unique<core::SetStructureLanguageCommand>(rows[2].id, QStringLiteral("ja-JP"))));
        CHECK_FALSE(deltaIsEmpty(*session));
        for (int i = 0; i < 4; ++i) REQUIRE(session->journal->undo());
        CHECK(session->journal->document().modelHash() == before);
        CHECK(deltaIsEmpty(*session));
    }
    CHECK(files == 2);
}

TEST_CASE("unit.tags.commands: a tree the sink does not hold is refused and the model unchanged", "[tags]")
{
    auto session = tests::openCopy("ordinary/tagged.pdf");
    REQUIRE(session);
    TagTree foreign = session->journal->document().tags();
    TagElement stranger;
    stranger.id = 99999;
    stranger.type = QStringLiteral("P");
    REQUIRE(foreign.add(stranger));
    foreign.rootKids().push_back(TagKid::ofElement(99999));
    REQUIRE(foreign.validate());
    CHECK(keyOf(session->sink()->setStructure(foreign)) == "error.tag.notWritten");
    // A command the model refuses reaches no sink.
    const QByteArray before = session->journal->document().modelHash();
    CHECK_FALSE(session->journal->run(std::make_unique<core::RetagElementCommand>(titled(session->journal->document().tags(), "heading"),
                                                                                  QStringLiteral("NotAType"))));
    CHECK(session->journal->document().modelHash() == before);
    CHECK(deltaIsEmpty(*session));
}

// =====================================================================================================================
// A-127 -- the export
// =====================================================================================================================

TEST_CASE("tags.export: the text and the XML list every element and nothing else", "[tags]")
{
    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    for (const char* relative : {"ordinary/tagged.pdf", "assembly/tagged-headings.pdf"}) {
        INFO(relative);
        auto session = tests::openCopy(relative);
        REQUIRE(session);
        const TagTree& tree = session->journal->document().tags();
        const std::vector<core::TagRow> rows = tree.preorder();
        const QString stem = QString::fromLatin1(relative).section(QLatin1Char('/'), -1).section(QLatin1Char('.'), 0, 0);

        // THE TEXT: the document's line, then one per element in logical order, indented two spaces a level.
        const QString text = directory.filePath(stem + QStringLiteral(".txt"));
        REQUIRE(session->backend.writeTagExport(tree, core::TagExportFormat::Text, text, false));
        const QStringList lines = QString::fromUtf8(tests::readAllBytes(text)).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        REQUIRE(lines.size() == static_cast<qsizetype>(rows.size()) + 1);
        CHECK(lines.front() == QStringLiteral("Document lang=en-GB"));
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const TagElement* element = tree.find(rows[i].id);
            const QString line = lines[static_cast<qsizetype>(i) + 1];
            INFO(line.toStdString());
            CHECK(line.startsWith(QString(rows[i].depth * 2, QLatin1Char(' ')) + element->type));
            CHECK(line.at(rows[i].depth * 2 - 1) == QLatin1Char(' '));
            CHECK(line.at(rows[i].depth * 2) != QLatin1Char(' '));
            const QString standard = tree.standardType(element->type);
            CHECK(line.contains(QStringLiteral(" -> ")) == (standard != element->type));
            CHECK(line.contains(QLatin1Char('"')) == !element->title.isEmpty());
            CHECK(!line.contains(QStringLiteral("page")));   // and nothing else: no page, no object, no MCID
        }
        if (QLatin1String(relative) == QLatin1String("ordinary/tagged.pdf"))
            CHECK(lines.back() == QStringLiteral("  Caption \"caption\""));

        // THE XML: one element per element, nested as the tree nests them, its attributes the four and no other.
        const QString xml = directory.filePath(stem + QStringLiteral(".xml"));
        REQUIRE(session->backend.writeTagExport(tree, core::TagExportFormat::Xml, xml, false));
        QXmlStreamReader reader(tests::readAllBytes(xml));
        std::vector<core::TagRow> seen;
        int depth = 0;
        QString rootLanguage;
        while (!reader.atEnd()) {
            reader.readNext();
            if (reader.isStartElement() && reader.name() == QLatin1String("tags")) rootLanguage = reader.attributes().value(QStringLiteral("lang")).toString();
            if (reader.isStartElement() && reader.name() == QLatin1String("element")) {
                ++depth;
                for (const QXmlStreamAttribute& attribute : reader.attributes()) {
                    const QString name = attribute.name().toString();
                    CHECK((name == QLatin1String("type") || name == QLatin1String("standard") || name == QLatin1String("title")
                           || name == QLatin1String("lang")));
                }
                const core::TagRow row{0, depth};
                seen.push_back(row);
                const std::size_t at = seen.size() - 1;
                REQUIRE(at < rows.size());
                CHECK(reader.attributes().value(QStringLiteral("type")).toString() == tree.find(rows[at].id)->type);
                CHECK(depth == rows[at].depth);
            }
            if (reader.isEndElement() && reader.name() == QLatin1String("element")) --depth;
        }
        CHECK_FALSE(reader.hasError());
        CHECK(seen.size() == rows.size());
        CHECK(rootLanguage == QStringLiteral("en-GB"));

        // A FILE THERE ALREADY is replaced only when asked.
        CHECK(keyOf(session->backend.writeTagExport(tree, core::TagExportFormat::Text, text, false)) == "error.tag.exportExists");
        CHECK(session->backend.writeTagExport(tree, core::TagExportFormat::Text, text, true));
    }
}
