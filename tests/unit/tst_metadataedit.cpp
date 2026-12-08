// tests/unit/tst_metadataedit.cpp -- the metadata model, `EditMetadataCommand` and the modification date, through the
// SHIPPED sink and `SaveCoordinator`, saved and read back. Stage 8 T5, decisions D8-8 and D8-9; guide cases A-32 (the
// model's half), A-33, A-34 (in a saved file), A-35, A-36 and A-39 (an edit of a hostile packet)
// (`Stage8-SaveExport-Testing-Guide.md` §5.7).
//
// THE ORACLES. Each `export/meta-*.pdf` is held to its LABEL (`corpus/labels/export-meta-*.json`): the Info dictionary's
// object, the packet's object and SHA-256, every field of both halves, the custom keys and which fields disagree. A
// saved file is read back by `MetadataOps::read` -- held to those labels by `tst_xmp.cpp` and by the first case here --
// and by the COS layer for which objects the update holds. The clock is `tests::fixedSaveClock()` (2026-12-08 12:00 UTC).
//
// WHAT IT DOES NOT COVER (convention 19). PDFium's reading of the Info dictionary after an edit is
// `tests/render/tst_metadataengine.cpp`'s; the dialog is `tests/ui/tst_metadatadialog.cpp`'s; a signed file's ranges after a
// dated save are `a4_product`'s, judged by OpenSSL.

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "core/cmd/CommandRegistry.h"
#include "core/cmd/commands/MetadataCommands.h"
#include "core/doc/Metadata.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/MetadataOps.h"
#include "pdf/ops/RevisionWriter.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::EditMetadataCommand;
using core::Metadata;
using core::MetadataEdit;
using core::XmpField;
using Field = core::Metadata::Field;

namespace {

const std::vector<std::string> kFixtures = {"info-only", "xmp-only", "agree", "disagree", "unknown-schema",
                                            "custom-info", "malformed", "entity"};

const char* labelName(Field field)
{
    switch (field) {
    case Field::Title: return "title";
    case Field::Author: return "author";
    case Field::Subject: return "subject";
    case Field::Keywords: return "keywords";
    case Field::Creator: return "creator";
    case Field::Producer: return "producer";
    case Field::Created: return "creationDate";
    case Field::Modified: return "modificationDate";
    }
    return "";
}

QJsonObject labelOf(const std::string& name)
{
    QFile file(tests::corpusFile("labels/export-meta-" + name + ".json"));
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QJsonDocument::fromJson(file.readAll()).object();
}

pdf::ops::MetadataOps::Reading readingAt(const QString& path)
{
    const QByteArray bytes = tests::readAllBytes(path);
    auto opened = pdf::cos::openWithRepair(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    REQUIRE(opened);
    REQUIRE(opened.value().report.isEmpty());
    return pdf::ops::MetadataOps::read(opened.value().table);
}

template <typename T>
std::string keyOf(const core::Result<T>& result)
{
    return result ? std::string("ok") : QString(result.error().messageKey).toStdString();
}

// The objects the next save of `session` would write, its date set as the coordinator's.
std::vector<long long> objectsASaveWrites(tests::SaveSession& session)
{
    session.sink()->setModified(tests::fixedSaveClock());
    auto composed = pdf::ops::RevisionWriter::compose(*session.sink(), false);
    session.sink()->setModified(std::nullopt);
    REQUIRE(composed);
    return composed.value().objectsWritten;
}

MetadataEdit titleAndAuthor()
{
    MetadataEdit edit;
    edit.fields = {{Field::Title, QStringLiteral("Édité — a new title")}, {Field::Author, QStringLiteral("Zoë Ndlovu")}};
    return edit;
}

const QString kDate = QStringLiteral("D:20261208120000Z");
const QString kXmpDate = QStringLiteral("2026-12-08T12:00:00Z");

} // namespace

TEST_CASE("unit.metadata: every fixture reads both halves as labelled, and a disagreement is shown with neither chosen", "[metadata][A-32]")
{
    for (const std::string& name : kFixtures) {
        INFO("meta-" << name);
        const QJsonObject label = labelOf(name);
        auto session = tests::openCopy("export/meta-" + name + ".pdf");
        REQUIRE(session);
        const Metadata* metadata = session->backend.metadata(session->handle);
        REQUIRE(metadata != nullptr);
        CHECK_FALSE(metadata->refusal.has_value());
        // The model is the backend's reading, copied at hydration.
        CHECK(session->journal->document().metadata().digest() == metadata->digest());

        const QJsonValue info = label.value(QStringLiteral("info"));
        CHECK(metadata->hasInfo == !info.isNull());
        for (int i = 0; i < Metadata::kFieldCount; ++i) {
            const Field field = static_cast<Field>(i);
            INFO(labelName(field));
            CHECK(metadata->info(field).toStdString()
                  == info.toObject().value(QLatin1String(labelName(field))).toString().toStdString());
            const QJsonValue xmp = label.value(QStringLiteral("xmp")).toObject().value(QLatin1String(labelName(field)));
            if (xmp.isUndefined()) CHECK_FALSE(metadata->fromXmp(field).has_value());
            else CHECK(metadata->fromXmp(field).value_or(QStringLiteral("(none)")).toStdString() == xmp.toString().toStdString());
        }
        std::vector<core::InfoEntry> custom;
        const QJsonObject customLabel = label.value(QStringLiteral("customInfo")).toObject();
        for (const core::InfoEntry& entry : metadata->custom) {
            INFO("custom " << entry.key.toStdString());
            CHECK(customLabel.value(entry.key).toString() == entry.value);
        }
        CHECK(static_cast<int>(metadata->custom.size()) == customLabel.size());

        std::set<std::string> disagree;
        for (const Field field : metadata->disagreements()) disagree.insert(labelName(field));
        std::set<std::string> want;
        for (const QJsonValue value : label.value(QStringLiteral("disagree")).toArray()) want.insert(value.toString().toStdString());
        CHECK(disagree == want);
        // NEITHER CHOSEN: the Info half is the Info dictionary's, the XMP half the packet's, each as written.
        if (name == "disagree") {
            CHECK(metadata->title == QStringLiteral("Métadonnées"));
            CHECK(metadata->fromXmp(Field::Title) == QStringLiteral("Another title, in XMP"));
        }
    }
}

TEST_CASE("unit.metadata: an edit writes both halves, and the update holds them and nothing else", "[metadata][A-33]")
{
    for (const std::string& name : kFixtures) {
        INFO("meta-" << name);
        const QJsonObject label = labelOf(name);
        auto session = tests::openCopy("export/meta-" + name + ".pdf");
        REQUIRE(session);
        REQUIRE(keyOf(session->journal->run(std::make_unique<EditMetadataCommand>(titleAndAuthor()))) == "ok");

        const bool parsed = !label.value(QStringLiteral("packetSha256")).isNull() && !label.value(QStringLiteral("malformed")).toBool();
        std::vector<long long> written = objectsASaveWrites(*session);
        std::set<long long> got(written.begin(), written.end());
        std::set<long long> want;
        if (!label.value(QStringLiteral("infoObject")).isNull()) want.insert(label.value(QStringLiteral("infoObject")).toInteger());
        if (parsed) want.insert(label.value(QStringLiteral("metadataObject")).toInteger());
        if (label.value(QStringLiteral("infoObject")).isNull()) {
            // A new Info dictionary, numbered above everything the file has: exactly one more object.
            REQUIRE(got.size() == want.size() + 1);
            for (const long long number : want) CHECK(got.count(number) == 1);
        } else {
            CHECK(got == want);
        }

        auto saved = session->coordinator->save(*session->journal, session->path);
        REQUIRE(saved);
        // Kept for a reader that is not ours: Python's XML parser reads each packet (the guide's A-33 step).
        {
            const QString dir = QStringLiteral(RAWPAGE_WRITTEN_DIR);
            QDir().mkpath(dir);
            const QString kept = QDir(dir).filePath(QStringLiteral("metadata-edited-%1.pdf").arg(QString::fromStdString(name)));
            QFile::remove(kept);
            CHECK(QFile::copy(session->path, kept));
        }
        const pdf::ops::MetadataOps::Reading back = readingAt(session->path);
        CHECK(back.metadata.title == QStringLiteral("Édité — a new title"));
        CHECK(back.metadata.author == QStringLiteral("Zoë Ndlovu"));
        CHECK(back.metadata.modificationDate == kDate);
        // The fields the edit did not name are as they were.
        if (!label.value(QStringLiteral("info")).isNull())
            CHECK(back.metadata.subject == label.value(QStringLiteral("info")).toObject().value(QStringLiteral("subject")).toString());
        if (parsed) {
            REQUIRE(back.metadata.xmp.isParsed());
            CHECK(back.metadata.xmp.value(XmpField::Title) == QStringLiteral("Édité — a new title"));
            CHECK(back.metadata.xmp.value(XmpField::Author) == QStringLiteral("Zoë Ndlovu"));
            CHECK(back.metadata.xmp.value(XmpField::ModifyDate) == kXmpDate);
            CHECK(back.metadata.xmp.value(XmpField::MetadataDate) == kXmpDate);
            CHECK(back.metadata.disagreements().empty());   // they agree afterwards
        } else if (label.value(QStringLiteral("packetSha256")).isNull()) {
            CHECK(back.metadata.xmp.isAbsent());             // a file without XMP gains none
            CHECK(back.packetNumber < 0);
        } else {
            // Malformed or hostile: never rewritten by an edit (A-39).
            CHECK(tests::sha256(back.metadata.xmp.bytes()) == label.value(QStringLiteral("packetSha256")).toString().toStdString());
        }
        // The model after the save is the file's, dated.
        CHECK(session->journal->document().metadata().modificationDate == kDate);
        CHECK_FALSE(session->journal->isDirty());
    }
}

TEST_CASE("unit.metadata: what nobody here understands survives an edit and a save, byte for byte", "[metadata][A-34]")
{
    SECTION("the packet's unknown schema: outside the title's and the two dates' spans, every byte as it was")
    {
        auto session = tests::openCopy("export/meta-unknown-schema.pdf");
        REQUIRE(session);
        const core::XmpPacket before = session->backend.metadata(session->handle)->xmp;
        REQUIRE(before.isParsed());
        MetadataEdit edit;
        edit.fields = {{Field::Title, QStringLiteral("Okapi census")}};
        REQUIRE(keyOf(session->journal->run(std::make_unique<EditMetadataCommand>(edit))) == "ok");
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        const QByteArray after = readingAt(session->path).metadata.xmp.bytes();

        std::vector<std::pair<std::pair<qsizetype, qsizetype>, QByteArray>> spans = {
            {*before.valueSpan(XmpField::Title), QByteArray("Okapi census")},
            {*before.valueSpan(XmpField::ModifyDate), kXmpDate.toUtf8()},
            {*before.valueSpan(XmpField::MetadataDate), kXmpDate.toUtf8()},
        };
        std::sort(spans.begin(), spans.end(), [](const auto& a, const auto& b) { return a.first.first > b.first.first; });
        QByteArray expected = before.bytes();
        for (const auto& [span, value] : spans) expected.replace(span.first, span.second - span.first, value);
        CHECK(after == expected);
        for (const QJsonValue survive : labelOf("unknown-schema").value(QStringLiteral("mustSurvive")).toArray())
            CHECK(after.contains(survive.toString().toUtf8()));
    }
    SECTION("custom Info keys: kept through an edit of the title, then changed, removed and added")
    {
        auto session = tests::openCopy("export/meta-custom-info.pdf");
        REQUIRE(session);
        const std::vector<core::InfoEntry> before = session->backend.metadata(session->handle)->custom;
        REQUIRE(before.size() == 3);
        MetadataEdit title;
        title.fields = {{Field::Title, QStringLiteral("Records")}};
        REQUIRE(keyOf(session->journal->run(std::make_unique<EditMetadataCommand>(title))) == "ok");
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        CHECK(readingAt(session->path).metadata.custom == before);

        MetadataEdit custom;
        custom.custom = std::vector<core::InfoEntry>{{QStringLiteral("Référence"), QStringLiteral("é-18")},
                                                    {QStringLiteral("Department"), QStringLiteral("Records")},
                                                    {QStringLiteral("Ünïcode key"), QStringLiteral("値")}};
        REQUIRE(keyOf(session->journal->run(std::make_unique<EditMetadataCommand>(custom))) == "ok");
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        const std::vector<core::InfoEntry> got = readingAt(session->path).metadata.custom;
        // The file's order for the keys it had, then the new one; `Case number` gone.
        const std::vector<core::InfoEntry> want{{QStringLiteral("Department"), QStringLiteral("Records")},
                                                {QStringLiteral("Référence"), QStringLiteral("é-18")},
                                                {QStringLiteral("Ünïcode key"), QStringLiteral("値")}};
        CHECK(got == want);
    }
}

TEST_CASE("unit.metadata: EditMetadataCommand serializes any Unicode and refuses hostile lines", "[metadata][A-35][serialize:EditMetadataCommand]")
{
    MetadataEdit edit;
    edit.fields = {{Field::Title, QStringLiteral("中文 — 😀 \"quoted\" \\ back")}, {Field::Keywords, QString()}};
    edit.custom = std::vector<core::InfoEntry>{{QStringLiteral("Clé"), QStringLiteral("välue")}};
    edit.packet = QByteArray("<x/>\x00\xff", 6);
    const EditMetadataCommand command(edit);
    const QJsonObject json = command.serialize();
    auto back = core::CommandRegistry::deserialize(json);
    REQUIRE(back);
    const auto* again = dynamic_cast<const EditMetadataCommand*>(back.value().get());
    REQUIRE(again != nullptr);
    CHECK(again->edit().fields.size() == 2);
    CHECK(std::find(again->edit().fields.begin(), again->edit().fields.end(), edit.fields.front()) != again->edit().fields.end());
    CHECK(again->edit().custom == edit.custom);
    CHECK(again->edit().packet == edit.packet);
    CHECK(QJsonDocument(again->serialize()).toJson() == QJsonDocument(json).toJson());

    for (const char* hostile : {R"({"type":"metadata.edit"})", R"({"type":"metadata.edit","fields":{}})",
                                R"({"type":"metadata.edit","fields":{"modificationDate":"D:2026"}})",
                                R"({"type":"metadata.edit","fields":{"title":3}})",
                                R"({"type":"metadata.edit","fields":{},"custom":[{"key":1}]})",
                                R"({"type":"metadata.edit","fields":{},"packet":"!!not base64!!"})",
                                R"({"type":"metadata.other","fields":{"title":"x"}})"}) {
        INFO(hostile);
        CHECK_FALSE(core::CommandRegistry::deserialize(QJsonDocument::fromJson(hostile).object()));
    }
}

TEST_CASE("unit.metadata: EditMetadataCommand refuses what it cannot write, and reverts exactly", "[metadata][A-35][revert:EditMetadataCommand]")
{
    auto session = tests::openCopy("export/meta-agree.pdf");
    REQUIRE(session);
    const QByteArray hash = session->journal->document().modelHash();

    // Refused by key, nothing changed.
    const auto refusedBy = [&](MetadataEdit edit) {
        const std::string key = keyOf(session->journal->run(std::make_unique<EditMetadataCommand>(std::move(edit))));
        CHECK(session->journal->document().modelHash() == hash);
        return key;
    };
    MetadataEdit date;
    date.fields = {{Field::Modified, QStringLiteral("D:2020")}};
    CHECK(refusedBy(date) == "error.metadata.fieldNotEditable");
    MetadataEdit garbage;
    garbage.packet = QByteArray("<not xmp");
    CHECK(refusedBy(garbage) == "error.metadata.packetInvalid");
    MetadataEdit standard;
    standard.custom = std::vector<core::InfoEntry>{{QStringLiteral("Title"), QStringLiteral("x")}};
    CHECK(refusedBy(standard) == "error.metadata.standardKey");
    MetadataEdit twice;
    twice.custom = std::vector<core::InfoEntry>{{QStringLiteral("K"), QStringLiteral("1")}, {QStringLiteral("K"), QStringLiteral("2")}};
    CHECK(refusedBy(twice) == "error.metadata.keyTwice");
    MetadataEdit control;
    control.fields = {{Field::Title, QStringLiteral("tab\tok, bell\anot")}};
    CHECK(refusedBy(control) == "error.metadata.invalidText");

    // Applied, then undone: the model and the sink as they were -- the delta empty.
    REQUIRE(keyOf(session->journal->run(std::make_unique<EditMetadataCommand>(titleAndAuthor()))) == "ok");
    CHECK(session->journal->document().modelHash() != hash);
    CHECK(session->journal->document().metadata().fromXmp(Field::Title) == QStringLiteral("Édité — a new title"));
    REQUIRE(session->journal->undo());
    CHECK(session->journal->document().modelHash() == hash);
    auto delta = session->sink()->delta();
    REQUIRE(delta);
    CHECK(delta.value().isEmpty());
    REQUIRE(session->journal->redo());
    CHECK(session->journal->document().metadata().title == QStringLiteral("Édité — a new title"));

    SECTION("undone after a save: the title written back, the date written again")
    {
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        REQUIRE(session->journal->undo());
        session->coordinator->setClock([] { return QDateTime(QDate(2026, 12, 9), QTime(9, 0), QTimeZone::utc()); });
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        const pdf::ops::MetadataOps::Reading back = readingAt(session->path);
        CHECK(back.metadata.title == QStringLiteral("Métadonnées"));
        CHECK(back.metadata.xmp.value(XmpField::Title) == QStringLiteral("Métadonnées"));
        CHECK(back.metadata.modificationDate == QStringLiteral("D:20261209090000Z"));
        CHECK(back.metadata.xmp.value(XmpField::ModifyDate) == QStringLiteral("2026-12-09T09:00:00Z"));
    }
    SECTION("a packet typed as text, its fields then written over it")
    {
        const core::XmpPacket xmp = session->journal->document().metadata().xmp;
        auto typed = xmp.withValues({{XmpField::Keywords, QStringLiteral("typed")}});
        REQUIRE(typed);
        MetadataEdit edit;
        edit.packet = typed.value();
        edit.fields = {{Field::Subject, QStringLiteral("Both")}};
        REQUIRE(keyOf(session->journal->run(std::make_unique<EditMetadataCommand>(edit))) == "ok");
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        const pdf::ops::MetadataOps::Reading back = readingAt(session->path);
        CHECK(back.metadata.xmp.value(XmpField::Keywords) == QStringLiteral("typed"));
        CHECK(back.metadata.xmp.value(XmpField::Subject) == QStringLiteral("Both"));
        CHECK(back.metadata.subject == QStringLiteral("Both"));
        CHECK(back.metadata.keywords == QStringLiteral("corpus, metadata"));   // typed into the packet only
    }
}

TEST_CASE("unit.metadata: a packet typed for a document that has none is refused", "[metadata][A-35]")
{
    auto session = tests::openCopy("export/meta-info-only.pdf");
    REQUIRE(session);
    MetadataEdit edit;
    edit.packet = tests::readAllBytes(tests::corpusFile("export/meta-agree.pdf")).left(10);
    CHECK(keyOf(session->journal->run(std::make_unique<EditMetadataCommand>(edit))) == "error.metadata.noPacket");
}

TEST_CASE("unit.metadata: a save writes its date beside a change, and never instead of one", "[metadata][A-36]")
{
    SECTION("beside a rotation: both halves where there is a packet, the Info dictionary alone where there is not")
    {
        for (const std::string& name : {std::string("agree"), std::string("info-only"), std::string("xmp-only")}) {
            INFO(name);
            const QJsonObject label = labelOf(name);
            auto session = tests::openCopy("export/meta-" + name + ".pdf");
            REQUIRE(session);
            REQUIRE(keyOf(session->rotate(0)) == "ok");
            const std::vector<long long> written = objectsASaveWrites(*session);
            REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
            const pdf::ops::MetadataOps::Reading back = readingAt(session->path);
            CHECK(back.metadata.modificationDate == kDate);
            CHECK(back.metadata.creationDate == label.value(QStringLiteral("info")).toObject().value(QStringLiteral("creationDate")).toString());
            CHECK(back.metadata.producer == label.value(QStringLiteral("info")).toObject().value(QStringLiteral("producer")).toString());
            if (label.value(QStringLiteral("packetSha256")).isNull()) {
                CHECK(back.metadata.xmp.isAbsent());
            } else {
                CHECK(back.metadata.xmp.value(XmpField::ModifyDate) == kXmpDate);
                CHECK(back.metadata.xmp.value(XmpField::MetadataDate) == kXmpDate);
                CHECK(back.metadata.xmp.value(XmpField::CreateDate) == QStringLiteral("2026-08-31T00:00:00Z"));
                CHECK(std::count(written.begin(), written.end(), label.value(QStringLiteral("metadataObject")).toInteger()) == 1);
            }
            if (name == "xmp-only") {
                // A new Info dictionary holding the date alone.
                CHECK(back.metadata.hasInfo);
                CHECK(back.metadata.title.isEmpty());
                CHECK(back.metadata.custom.empty());
            }
        }
    }
    SECTION("a document with neither gets an Info dictionary holding the date, and no packet")
    {
        auto session = tests::openCopy("minimal.pdf");
        REQUIRE(session);
        REQUIRE_FALSE(session->backend.metadata(session->handle)->hasInfo);
        REQUIRE(keyOf(session->rotate(0)) == "ok");
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        const pdf::ops::MetadataOps::Reading back = readingAt(session->path);
        CHECK(back.metadata.hasInfo);
        CHECK(back.metadata.modificationDate == kDate);
        CHECK(back.metadata.xmp.isAbsent());
    }
    SECTION("nothing changed: refused, nothing written; a change undone, or changed back: the file as it was")
    {
        auto session = tests::openCopy("export/meta-agree.pdf");
        REQUIRE(session);
        CHECK(keyOf(session->coordinator->save(*session->journal, session->path)) == "error.save.nothingToSave");
        REQUIRE(keyOf(session->rotate(0)) == "ok");
        REQUIRE(session->journal->undo());
        CHECK(keyOf(session->coordinator->save(*session->journal, session->path)) == "error.save.nothingToSave");
        // Changed and changed back: two commands, the journal dirty, and still nothing to write -- not even the date.
        REQUIRE(keyOf(session->rotate(0, 90)) == "ok");
        REQUIRE(keyOf(session->rotate(0, 270)) == "ok");
        REQUIRE(session->journal->isDirty());
        CHECK(objectsASaveWrites(*session).empty());
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        CHECK(tests::readAllBytes(session->path) == session->openedBytes);
    }
    SECTION("Save As and Save a Copy date what they write beside a change; a Save As of nothing changed is not dated")
    {
        auto session = tests::openCopy("export/meta-agree.pdf");
        REQUIRE(session);
        const QString copy = session->directory.filePath(QStringLiteral("copy.pdf"));
        REQUIRE(keyOf(session->coordinator->saveACopy(*session->journal, copy)) == "ok");
        CHECK(readingAt(copy).metadata.modificationDate == QStringLiteral("D:20260831000000Z"));
        REQUIRE(keyOf(session->rotate(0)) == "ok");
        const QString copied = session->directory.filePath(QStringLiteral("copied.pdf"));
        REQUIRE(keyOf(session->coordinator->saveACopy(*session->journal, copied)) == "ok");
        CHECK(readingAt(copied).metadata.modificationDate == kDate);
        CHECK(readingAt(copied).metadata.xmp.value(XmpField::ModifyDate) == kXmpDate);
        CHECK(session->journal->isDirty());   // a copy leaves the tab as it was
        const QString as = session->directory.filePath(QStringLiteral("as.pdf"));
        REQUIRE(keyOf(session->coordinator->saveAs(*session->journal, as)) == "ok");
        CHECK(readingAt(as).metadata.modificationDate == kDate);
        CHECK(session->journal->document().metadata().modificationDate == kDate);
        CHECK(session->backend.lastModified() == tests::fixedSaveClock());
    }
}

TEST_CASE("unit.metadata: a malformed or hostile packet is never rewritten, and its Info half is", "[metadata][A-39]")
{
    for (const std::string& name : {std::string("malformed"), std::string("entity")}) {
        INFO(name);
        auto session = tests::openCopy("export/meta-" + name + ".pdf");
        REQUIRE(session);
        const QByteArray packet = session->backend.metadata(session->handle)->xmp.bytes();
        MetadataEdit typed;
        typed.packet = QByteArray("<still not xmp");
        CHECK(keyOf(session->journal->run(std::make_unique<EditMetadataCommand>(typed))) == "error.metadata.packetInvalid");
        REQUIRE(keyOf(session->journal->run(std::make_unique<EditMetadataCommand>(titleAndAuthor()))) == "ok");
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        const pdf::ops::MetadataOps::Reading back = readingAt(session->path);
        CHECK(back.metadata.xmp.bytes() == packet);
        CHECK(back.metadata.title == QStringLiteral("Édité — a new title"));
    }
}
