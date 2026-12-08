// tests/unit/tst_flatten.cpp -- `FlattenContentCommand` through the SHIPPED sink and `SaveCoordinator`, saved and read back:
// who goes, who stays and what is said; the fields; undo, replay and an undo after a save. Stage 8 T6, decision D8-11; guide
// cases A-41, A-42 and A-43 (`Stage8-SaveExport-Testing-Guide.md` §5.8).
//
// THE ORACLES are the labels -- `corpus/labels/export-flatten-annots.json` (each annotation's object, flags, and whether it
// shows on screen and on paper), `export-flatten-fields.json` and `export-flatten-need-appearances.json` (each field's
// widget and fate) -- and a saved file read back by the COS layer: each page's `/Annots`, its content's decorations
// (`PageOps::contentLayers`), and the form's `/Fields` and `/CO`.
//
// WHAT IT DOES NOT COVER (convention 19). That what was baked draws as it did is `tests/render/tst_flattenengine.cpp`'s,
// through PDFium (A-40); the dialog and the screen are `tests/ui/tst_flattendialog.cpp`'s and the composition case's.

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "core/cmd/CommandRegistry.h"
#include "core/cmd/RecoveryJournal.h"
#include "core/cmd/commands/AnnotationCommands.h"
#include "core/cmd/commands/FlattenCommands.h"
#include "core/doc/AnnotationGeometry.h"
#include "core/doc/AnnotationStore.h"
#include "core/doc/Flatten.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/PageOps.h"
#include "pdf/ops/RevisionWriter.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <map>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::FlattenContentCommand;
using core::FlattenOptions;
using core::FlattenReading;
using pdf::cos::CosObject;

namespace {

QJsonObject labelOf(const char* name)
{
    QFile file(tests::corpusFile(std::string("labels/") + name));
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QJsonDocument::fromJson(file.readAll()).object();
}

template <typename T>
std::string keyOf(const core::Result<T>& result)
{
    return result ? std::string("ok") : QString(result.error().messageKey).toStdString();
}

// The objects the model lists on `page`, in order.
std::vector<long long> listed(const core::Document& document, int page)
{
    std::vector<long long> out;
    for (const core::AnnotationListingEntry& entry : document.annotations().listing(page)) {
        if (!entry.annotation) continue;
        const core::AnnotationId& id = document.annotations().at(*entry.annotation).id;
        out.push_back(id.kind == core::AnnotationId::Kind::Object ? id.object : -1);
    }
    return out;
}

struct Saved {
    QByteArray bytes;
    std::optional<pdf::cos::OpenedFile> opened;
    explicit Saved(const QString& path) : bytes(tests::readAllBytes(path))
    {
        auto o = pdf::cos::openWithRepair(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
        REQUIRE(o);
        REQUIRE(o.value().report.isEmpty());
        opened.emplace(std::move(o).value());
    }
    pdf::cos::XrefTable& table() { return opened->table; }
    CosObject object(long long number)
    {
        auto fetched = table().fetch(number);
        REQUIRE(fetched);
        return fetched.value().object;
    }
    CosObject page(int index)
    {
        auto walk = pdf::ops::PageOps::walk(table());
        REQUIRE(walk);
        return object(walk.value().pages.at(static_cast<std::size_t>(index)).number);
    }
    // The objects a page's /Annots lists.
    std::vector<long long> annots(int index)
    {
        std::vector<long long> out;
        CosObject list = page(index).get("Annots");
        if (list.isReference()) list = object(list.reference().number);
        for (const CosObject& item : list.items()) out.push_back(item.isReference() ? item.reference().number : -1);
        return out;
    }
    std::vector<pdf::ops::PageOps::ContentLayers::Decoration> decorations(int index)
    {
        return pdf::ops::PageOps::contentLayers(table(), page(index).get("Contents")).front;
    }
    CosObject form()
    {
        const CosObject& root = table().trailer().get("Root");
        CosObject acro = object(root.reference().number).get("AcroForm");
        return acro.isReference() ? object(acro.reference().number) : acro;
    }
    std::set<long long> references(const CosObject& array)
    {
        std::set<long long> out;
        for (const CosObject& item : array.items())
            if (item.isReference()) out.insert(item.reference().number);
        return out;
    }
};

// Kept for `check-qpdf.py` in the portable-asan job (guide A-44's qpdf half), beside the earlier stages' outputs.
void keep(const QString& path, const QString& name)
{
    const QString dir = QStringLiteral(RAWPAGE_WRITTEN_DIR);
    QDir().mkpath(dir);
    const QString target = QDir(dir).filePath(QStringLiteral("flatten-") + name + QStringLiteral(".pdf"));
    QFile::remove(target);
    CHECK(QFile::copy(path, target));   // a copy that fails is a file no judge reads (Stage 8 guide I-08)
}

std::set<long long> sorted(const std::vector<long long>& values)
{
    return std::set<long long>(values.begin(), values.end());
}

FlattenOptions comments(FlattenReading reading, bool removeHidden = false)
{
    FlattenOptions options;
    options.reading = reading;
    options.fields = false;
    options.removeHidden = removeHidden;
    options.hiddenByLayer = {core::AnnotationId::ofObject(21)};   // the label's layer-off annotation: what the view hides
    return options;
}

} // namespace

TEST_CASE("unit.flatten: who goes, who stays and what is said, as the reading says", "[flatten][A-41]")
{
    const QJsonObject label = labelOf("export-flatten-annots.json");
    std::map<long long, QJsonObject> byObject;
    for (const QJsonValue value : label.value(QStringLiteral("annots")).toArray())
        byObject.emplace(value.toObject().value(QStringLiteral("object")).toInteger(), value.toObject());

    for (const FlattenReading reading : {FlattenReading::Screen, FlattenReading::Print}) {
        for (const bool removeHidden : {false, true}) {
            INFO((reading == FlattenReading::Screen ? "screen" : "print") << (removeHidden ? ", removing hidden" : ""));
            auto session = tests::openCopy("export/flatten-annots.pdf");
            REQUIRE(session);
            auto command = std::make_unique<FlattenContentCommand>(comments(reading, removeHidden));
            FlattenContentCommand* flatten = command.get();
            REQUIRE(keyOf(session->journal->run(std::move(command))) == "ok");

            // What stays on page 1, by the label: a link; a shown one with no appearance; and -- unless asked to remove
            // hidden ones -- each that does not show in this reading.
            const char* shows = reading == FlattenReading::Screen ? "onScreen" : "printed";
            std::set<long long> stays;
            int baked = 0;
            for (const auto& [object, a] : byObject) {
                if (a.value(QStringLiteral("page")).toInt() != 0) continue;
                const QString name = a.value(QStringLiteral("name")).toString();
                const bool shown = a.value(QLatin1String(shows)).toBool();
                if (name == QLatin1String("link") || name == QLatin1String("no-appearance")) stays.insert(object);
                else if (name == QLatin1String("note-popup")) continue;   // goes with its note
                else if (shown) ++baked;
                else if (!removeHidden) stays.insert(object);
            }
            CHECK(sorted(listed(session->journal->document(), 0)) == stays);
            const core::FlattenReport& report = flatten->report();
            CHECK(report.repliesLost == 2);   // reply-1 and reply-2: their words leave the document
            CHECK(report.popups == 1);
            CHECK(report.links == 1);
            CHECK(report.leftNoAppearance == 1);
            CHECK(report.baked == baked + 12);   // + the three turned pages' four each
            CHECK(report.removedHidden == (removeHidden ? 3 : 0));

            // Saved and read back: the page lists exactly what stays, and draws one Flatten decoration.
            REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
            keep(session->path, QStringLiteral("annots-%1%2").arg(reading == FlattenReading::Screen ? "screen" : "print")
                                    .arg(removeHidden ? "-hidden" : ""));
            Saved saved(session->path);
            CHECK(sorted(saved.annots(0)) == stays);
            const auto decorations = saved.decorations(0);
            REQUIRE(decorations.size() == 1);
            CHECK(decorations.front().kind == core::DecorationKind::Flatten);
        }
    }

    SECTION("a page range: the pages outside it untouched")
    {
        auto session = tests::openCopy("export/flatten-annots.pdf");
        REQUIRE(session);
        const std::vector<long long> page0 = listed(session->journal->document(), 0);
        const std::vector<long long> page2 = listed(session->journal->document(), 2);
        FlattenOptions options = comments(FlattenReading::Screen);
        options.pages = {1};
        REQUIRE(keyOf(session->journal->run(std::make_unique<FlattenContentCommand>(options))) == "ok");
        CHECK(listed(session->journal->document(), 0) == page0);
        CHECK(listed(session->journal->document(), 2) == page2);
        CHECK(listed(session->journal->document(), 1).empty());
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        Saved saved(session->path);
        CHECK(saved.decorations(0).empty());
        CHECK(saved.decorations(1).size() == 1);
        CHECK(sorted(saved.annots(0)) == sorted(page0));
    }
    SECTION("an unsaved comment is baked from the appearance RawPage draws for it")
    {
        auto session = tests::openCopy("ordinary/text-a4.pdf");
        REQUIRE(session);
        core::Annotation highlight = core::newAnnotation(core::AnnotationSubtype::Highlight, 0, QStringLiteral("T6"), 1791504000);
        highlight.quadPoints = {72, 700, 300, 700, 72, 686, 300, 686};
        highlight.rect = *core::boundsOfPoints(highlight.quadPoints);
        highlight.color = {1, 1, 0};
        REQUIRE(keyOf(session->journal->run(std::make_unique<core::AddAnnotationCommand>(std::vector<core::Annotation>{highlight}))) == "ok");
        REQUIRE(keyOf(session->journal->run(std::make_unique<FlattenContentCommand>(comments(FlattenReading::Screen)))) == "ok");
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        Saved saved(session->path);
        CHECK(saved.annots(0).empty());
        REQUIRE(saved.decorations(0).size() == 1);
    }
    SECTION("nothing to flatten is refused by key, nothing changed")
    {
        auto session = tests::openCopy("ordinary/text-a4.pdf");
        REQUIRE(session);
        const QByteArray hash = session->journal->document().modelHash();
        CHECK(keyOf(session->journal->run(std::make_unique<FlattenContentCommand>(comments(FlattenReading::Screen)))) == "error.flatten.nothing");
        CHECK(session->journal->document().modelHash() == hash);
    }
}

TEST_CASE("unit.flatten: fields baked from their appearance, out of the form; one without refused by name", "[flatten][A-42]")
{
    const QJsonObject label = labelOf("export-flatten-fields.json");
    auto session = tests::openCopy("export/flatten-fields.pdf");
    REQUIRE(session);
    FlattenOptions options;
    options.comments = false;
    auto command = std::make_unique<FlattenContentCommand>(options);
    FlattenContentCommand* flatten = command.get();
    REQUIRE(keyOf(session->journal->run(std::move(command))) == "ok");
    const core::FlattenReport& report = flatten->report();
    std::set<long long> bakedWidgets;
    std::set<long long> stays;
    for (const QJsonValue value : label.value(QStringLiteral("fields")).toArray()) {
        const QJsonObject field = value.toObject();
        const long long widget = field.value(QStringLiteral("widget")).toInteger();
        if (field.value(QStringLiteral("flatten")).toString() == QLatin1String("bake")) bakedWidgets.insert(widget);
        else stays.insert(widget);
    }
    CHECK(report.fields == static_cast<int>(bakedWidgets.size()));
    CHECK(report.fieldsWithoutAppearance == std::vector<QString>{QStringLiteral("bare")});
    CHECK(report.leftSignatures == 1);
    CHECK(sorted(listed(session->journal->document(), 0)) == stays);

    REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
    keep(session->path, QStringLiteral("fields"));
    Saved saved(session->path);
    CHECK(sorted(saved.annots(0)) == stays);
    const CosObject form = saved.form();
    // Each field with an appearance out of `/Fields` -- the radio group with its two kids -- and out of `/CO`.
    const std::set<long long> fields = saved.references(form.get("Fields"));
    CHECK(fields == stays);
    CHECK(fields.count(label.value(QStringLiteral("radioParent")).toInteger()) == 0);
    CHECK(saved.references(form.get("CO")).empty());

    SECTION("undone after the save: every field and widget back")
    {
        Saved before(tests::corpusFile("export/flatten-fields.pdf"));
        REQUIRE(session->journal->undo());
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        Saved again(session->path);
        CHECK(again.references(again.form().get("Fields")) == before.references(before.form().get("Fields")));
        CHECK(again.references(again.form().get("CO")) == before.references(before.form().get("CO")));
        CHECK(again.annots(0) == before.annots(0));
        CHECK(again.decorations(0).empty());
    }
}

TEST_CASE("unit.flatten: a form whose /NeedAppearances is true is refused whole, by name", "[flatten][A-42]")
{
    auto session = tests::openCopy("export/flatten-need-appearances.pdf");
    REQUIRE(session);
    const QByteArray hash = session->journal->document().modelHash();
    const core::Status ran = session->journal->run(std::make_unique<FlattenContentCommand>(FlattenOptions{}));
    REQUIRE_FALSE(ran);
    CHECK(QString(ran.error().messageKey) == QStringLiteral("error.flatten.needAppearances"));
    CHECK(ran.error().context == QStringLiteral("name"));
    CHECK(session->journal->document().modelHash() == hash);
    auto delta = session->sink()->delta();
    REQUIRE(delta);
    CHECK(delta.value().isEmpty());
}

TEST_CASE("unit.flatten: FlattenContentCommand serializes, and refuses hostile lines", "[flatten][A-43][serialize:FlattenContentCommand]")
{
    FlattenOptions options;
    options.pages = {0, 3};
    options.reading = FlattenReading::Print;
    options.removeHidden = true;
    options.hiddenByLayer = {core::AnnotationId::ofObject(21), core::AnnotationId::ofCreated(QStringLiteral("nm-1"))};
    const FlattenContentCommand command(options, QStringLiteral("key-1"));
    auto back = core::CommandRegistry::deserialize(command.serialize());
    REQUIRE(back);
    const auto* again = dynamic_cast<const FlattenContentCommand*>(back.value().get());
    REQUIRE(again != nullptr);
    CHECK(again->options() == options);
    CHECK(again->key() == QStringLiteral("key-1"));
    for (const char* hostile : {R"({"type":"content.flatten","key":"k"})",
                                R"({"type":"content.flatten","key":"","options":{}})",
                                R"({"type":"content.flatten","key":"k","options":{"pages":[],"reading":"paper","comments":true,"fields":true,"removeHidden":false,"hiddenByLayer":[]}})",
                                R"({"type":"content.flatten","key":"k","options":{"pages":[-1],"reading":"screen","comments":true,"fields":true,"removeHidden":false,"hiddenByLayer":[]}})",
                                R"({"type":"content.flatten","key":"k","options":{"pages":[],"reading":"screen","comments":false,"fields":false,"removeHidden":false,"hiddenByLayer":[]}})",
                                R"({"type":"content.flatten","key":"k","options":{"pages":[],"reading":"screen","comments":true,"fields":true,"removeHidden":false,"hiddenByLayer":["nonsense"]}})"}) {
        INFO(hostile);
        CHECK_FALSE(core::CommandRegistry::deserialize(QJsonDocument::fromJson(hostile).object()));
    }
}

TEST_CASE("unit.flatten: undone, every annotation is back with its identity, thread and status; replayed, the same update", "[flatten][A-43][revert:FlattenContentCommand]")
{
    auto session = tests::openCopy("export/flatten-annots.pdf");
    REQUIRE(session);
    const QByteArray hash = session->journal->document().modelHash();
    const core::AnnotationStore before = session->journal->document().annotations();
    auto command = std::make_unique<FlattenContentCommand>(comments(FlattenReading::Screen));
    const QJsonObject line = command->serialize();
    REQUIRE(keyOf(session->journal->run(std::move(command))) == "ok");
    CHECK(session->journal->document().modelHash() != hash);

    // REPLAYED from its journal line on a fresh open: the same update, byte for byte.
    {
        auto replay = tests::openCopy("export/flatten-annots.pdf");
        REQUIRE(replay);
        auto parsed = core::CommandRegistry::deserialize(line);
        REQUIRE(parsed);
        REQUIRE(keyOf(replay->journal->run(std::move(parsed).value())) == "ok");
        auto a = pdf::ops::RevisionWriter::compose(*session->sink(), false);
        auto b = pdf::ops::RevisionWriter::compose(*replay->sink(), false);
        REQUIRE(a);
        REQUIRE(b);
        CHECK(tests::sha256(a.value().bytes) == tests::sha256(b.value().bytes));
    }

    REQUIRE(session->journal->undo());
    CHECK(session->journal->document().modelHash() == hash);
    auto delta = session->sink()->delta();
    REQUIRE(delta);
    CHECK(delta.value().isEmpty());
    // The note's thread: its two replies name it again, and its pop-up too.
    const core::AnnotationStore& store = session->journal->document().annotations();
    const auto note = store.find(core::AnnotationId::ofObject(25));
    const auto reply = store.find(core::AnnotationId::ofObject(28));
    REQUIRE(note);
    REQUIRE(reply);
    CHECK(store.at(*reply).inReplyTo == core::AnnotationId::ofObject(25));
    CHECK(store.at(*note).popup == before.at(*before.find(core::AnnotationId::ofObject(25))).popup);

    SECTION("recovered: a flatten, its undo and its redo journaled, the owner gone, replayed -- the same model and update")
    {
        auto live = tests::openCopy("export/flatten-annots.pdf");
        REQUIRE(live);
        QTemporaryDir root;
        REQUIRE(root.isValid());
        auto recovery = core::RecoveryJournal::open(root.path(), live->path, live->journal->document().id(), &live->durableFiles);
        REQUIRE(recovery->isRecoverable());
        live->journal->setRecorder(recovery.get());
        REQUIRE(keyOf(live->journal->run(std::make_unique<FlattenContentCommand>(comments(FlattenReading::Print, true)))) == "ok");
        REQUIRE(live->journal->undo());
        REQUIRE(live->journal->redo());
        const QByteArray expected = live->journal->document().modelHash();
        recovery.reset();   // dropped without discarding: what a kill leaves
        live->journal->setRecorder(nullptr);
        const auto candidates = core::RecoveryJournal::discover(root.path());
        REQUIRE(candidates.size() == 1);
        auto fresh = tests::openCopy("export/flatten-annots.pdf");
        REQUIRE(fresh);
        auto report = core::RecoveryJournal::replay(candidates.front().directory, *fresh->journal);
        REQUIRE(report);
        CHECK(report.value().stepsApplied == 3);
        CHECK(fresh->journal->document().modelHash() == expected);
        auto a = pdf::ops::RevisionWriter::compose(*live->sink(), false);
        auto b = pdf::ops::RevisionWriter::compose(*fresh->sink(), false);
        REQUIRE(a);
        REQUIRE(b);
        CHECK(tests::sha256(a.value().bytes) == tests::sha256(b.value().bytes));
    }
    SECTION("undone after a save: listed again on disk, the decoration gone")
    {
        Saved original(tests::corpusFile("export/flatten-annots.pdf"));
        REQUIRE(session->journal->redo());
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        REQUIRE(session->journal->undo());
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        Saved again(session->path);
        for (int page = 0; page < 4; ++page) {
            INFO("page " << page);
            CHECK(again.annots(page) == original.annots(page));
            CHECK(again.decorations(page).empty());
        }
    }
}
