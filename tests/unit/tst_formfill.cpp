// tests/unit/tst_formfill.cpp -- the write path of a form: `SetFieldValuesCommand` through the SHIPPED sink and
// `SaveCoordinator`, saved and read back by the first-party reader. Stage 9 T5, decisions D9-1, D9-3, D9-4, D9-5 and
// D9-12; guide cases A-28 (the COS half), A-29, A-31 (the command's and the sink's walls), A-34 (one step), A-36
// (`Stage9-Forms-Testing-Guide.md` §5.5).
//
// THE ORACLES. Each `forms/*.pdf` is held to its LABEL (`corpus/labels/forms-*.json`) by `tst_formreader.cpp`; here a
// saved file is read back by `FormReader` through `tests::CosBackend`, and the objects a save writes are
// `RevisionWriter::compose`'s own list, with the date the coordinator would write left out.
//
// WHAT IT DOES NOT COVER (convention 19). PDFium's and pypdf's reading of a filled field are
// `tests/render/tst_formwrite.cpp`'s (A-28's other half); a killed session's recovery is `tst_recoverykill.cpp`'s
// (A-30); a signature after a fill is `render.a4_product.form.openssl`'s (A-35); every command over the corpus is
// `tst_reversibility.cpp`'s (A-32). Nothing here types: the editor and the overlay are Stage 9 T6's, so A-31's
// "bullets on screen" and A-36's status bar are not here, and A-34's cascade -- the calculation that changes the four
// other fields -- is Stage 9 T8's: this file gives the command the five values a cascade would.

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "core/cmd/CommandRegistry.h"
#include "core/cmd/commands/FormCommands.h"
#include "core/doc/FormModel.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/RevisionWriter.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::FieldValue;
using core::FieldValueChange;
using core::SetFieldValuesCommand;
using core::ValueForm;

namespace {

template <typename T>
std::string keyOf(const core::Result<T>& result)
{
    return result ? std::string("ok") : QString(result.error().messageKey).toStdString();
}

const core::FormField& fieldNamed(const core::Document& document, const char* name)
{
    const auto& fields = document.forms().fields();
    const auto found = std::find_if(fields.begin(), fields.end(),
                                    [name](const core::FormField& f) { return f.name == QLatin1String(name); });
    REQUIRE(found != fields.end());
    return *found;
}

FieldValueChange change(const core::Document& document, const char* name, FieldValue value,
                        std::optional<QString> display = std::nullopt)
{
    FieldValueChange c;
    c.id = fieldNamed(document, name).id;
    c.value = std::move(value);
    c.display = std::move(display);
    return c;
}

FieldValue text(const QString& value)
{
    return FieldValue{ValueForm::Text, {value}};
}

std::unique_ptr<SetFieldValuesCommand> setting(std::vector<FieldValueChange> changes)
{
    return std::make_unique<SetFieldValuesCommand>(std::move(changes));
}

// The objects the next save of `session` would write, no date among them.
std::vector<long long> objectsASaveWrites(tests::SaveSession& session)
{
    auto composed = pdf::ops::RevisionWriter::compose(*session.sink(), false);
    REQUIRE(composed);
    return composed.value().objectsWritten;
}

// The form a fresh open of the file at `path` reads.
core::FormModel formAt(const QString& path)
{
    tests::CosBackend backend;
    auto handle = backend.open(path, nullptr);
    REQUIRE(handle);
    const core::FormModel* forms = backend.forms(handle.value());
    REQUIRE(forms != nullptr);
    REQUIRE(forms->status());
    return *forms;
}

const core::FormField& fieldIn(const core::FormModel& forms, const char* name)
{
    const auto& fields = forms.fields();
    const auto found = std::find_if(fields.begin(), fields.end(),
                                    [name](const core::FormField& f) { return f.name == QLatin1String(name); });
    REQUIRE(found != fields.end());
    return *found;
}

// One object of the file at `path`, as written.
pdf::cos::CosObject objectAt(const QString& path, long long number)
{
    const QByteArray bytes = tests::readAllBytes(path);
    auto opened = pdf::cos::openWithRepair(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    REQUIRE(opened);
    auto fetched = opened.value().table.fetch(number);
    REQUIRE(fetched);
    return fetched.value().object;
}

} // namespace

// ==========================================================================================
// A-28 (the COS half) -- a value saved incrementally: the original the prefix, the field and its appearance appended
// ==========================================================================================

TEST_CASE("unit.formfill: a value saved incrementally appends the field and its appearance and nothing else", "[forms][T5][A-28]")
{
    auto session = tests::openCopy("forms/every-type.pdf");
    REQUIRE(session);
    session->coordinator->setClock(tests::undatedSaveClock);
    const core::Document& document = session->journal->document();
    const long long name = fieldNamed(document, "name").id.object;
    const long long box = fieldNamed(document, "check-circle").id.object;
    const long long fruit = fieldNamed(document, "fruit").id.object;
    REQUIRE(keyOf(session->journal->run(setting({change(document, "name", text(QStringLiteral("Grace Hopper — Ünïcode"))),
                                                 change(document, "check-circle", FieldValue{ValueForm::Name, {QStringLiteral("Yes")}}),
                                                 change(document, "fruit", text(QStringLiteral("apple")))})))
            == "ok");
    CHECK(fieldNamed(document, "name").value.first() == QStringLiteral("Grace Hopper — Ünïcode"));

    // The objects the update holds: the three fields (each its own widget) and new objects -- no page, no other field.
    const long long size = session->sink()->table().largestObjectNumber() + 1;
    std::set<long long> existing;
    for (const long long n : objectsASaveWrites(*session))
        if (n < size) existing.insert(n);
    CHECK(existing == std::set<long long>{name, box, fruit});

    REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
    const QByteArray saved = tests::readAllBytes(session->path);
    CHECK(tests::sha256(saved.left(session->openedBytes.size())) == tests::sha256(session->openedBytes));

    const core::FormModel reread = formAt(session->path);
    CHECK(fieldIn(reread, "name").value.first() == QStringLiteral("Grace Hopper — Ünïcode"));
    CHECK(fieldIn(reread, "check-circle").value.first() == QStringLiteral("Yes"));
    CHECK(fieldIn(reread, "check-circle").widgets.front().state == QStringLiteral("Yes"));
    CHECK(fieldIn(reread, "fruit").value.first() == QStringLiteral("apple"));
    // Each the one widget's own appearance, RawPage's: an /AP /N that is a stream of the update.
    const pdf::cos::CosObject written = objectAt(session->path, name);
    REQUIRE(written.find("AP") != nullptr);
    CHECK(written.find("AP")->find("N") != nullptr);
    CHECK(written.find("RV") == nullptr);
    // A save took the values as the disk's: nothing left to write.
    auto delta = session->sink()->delta();
    REQUIRE(delta);
    CHECK(delta.value().isEmpty());
}

// ==========================================================================================
// A-29 -- revert exactly, before and after a save; the composed appearance built once
// ==========================================================================================

TEST_CASE("unit.formfill: SetFieldValuesCommand reverts exactly before a save and after one", "[forms][T5][A-29][revert:SetFieldValuesCommand]")
{
    auto session = tests::openCopy("forms/every-type.pdf");
    REQUIRE(session);
    session->coordinator->setClock(tests::undatedSaveClock);
    const core::Document& document = session->journal->document();
    const QByteArray hash = document.modelHash();
    const long long name = fieldNamed(document, "name").id.object;
    const pdf::cos::CosObject original = objectAt(session->path, name);

    REQUIRE(keyOf(session->journal->run(setting({change(document, "name", text(QStringLiteral("Typed")))})))
            == "ok");
    CHECK(document.modelHash() != hash);
    CHECK(fieldNamed(document, "name").display == QStringLiteral("Typed"));

    // The appearance is built ONCE: a second compose of the same unsaved update replays the first build.
    const long long made = session->sink()->fieldBuildsMade();
    REQUIRE(session->sink()->delta());
    REQUIRE(session->sink()->delta());
    CHECK(session->sink()->fieldBuildsMade() - made <= 1);
    CHECK(session->sink()->fieldBuildsReused() >= 1);

    // Undone before a save: the model as it was, and nothing to write.
    REQUIRE(session->journal->undo());
    CHECK(document.modelHash() == hash);
    auto delta = session->sink()->delta();
    REQUIRE(delta);
    CHECK(delta.value().isEmpty());

    SECTION("undone after a save: the field's own dictionary written back")
    {
        REQUIRE(session->journal->redo());
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        CHECK(fieldIn(formAt(session->path), "name").value.first() == QStringLiteral("Typed"));
        REQUIRE(session->journal->undo());
        CHECK(document.modelHash() == hash);
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        CHECK(fieldIn(formAt(session->path), "name").value.first() == QStringLiteral("Ada Lovelace"));
        // Every key a value owns as the file had it: the same /V, the same /AP (its stream the original's object).
        const pdf::cos::CosObject restored = objectAt(session->path, name);
        for (const char* key : {"V", "AP", "DA", "AS", "RV", "I"}) {
            INFO(key);
            const pdf::cos::CosObject* was = original.find(key);
            const pdf::cos::CosObject* now = restored.find(key);
            REQUIRE((was == nullptr) == (now == nullptr));
            if (was != nullptr) CHECK(pdf::cos::serializeObject(*was) == pdf::cos::serializeObject(*now));
        }
        // And done again after that: the text drawn again.
        REQUIRE(session->journal->redo());
        REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
        CHECK(fieldIn(formAt(session->path), "name").value.first() == QStringLiteral("Typed"));
    }
}

TEST_CASE("unit.formfill: SetFieldValuesCommand refuses what it cannot fill and changes nothing", "[forms][T5][A-29]")
{
    auto session = tests::openCopy("forms/every-type.pdf");
    REQUIRE(session);
    const core::Document& document = session->journal->document();
    const QByteArray hash = document.modelHash();
    const auto refusedBy = [&](std::vector<FieldValueChange> changes) {
        const std::string key = keyOf(session->journal->run(setting(std::move(changes))));
        CHECK(document.modelHash() == hash);
        CHECK_FALSE(session->journal->canUndo());
        return key;
    };
    FieldValueChange nowhere;
    nowhere.id = core::FieldId::ofObject(9999);
    nowhere.value = text(QStringLiteral("x"));
    CHECK(refusedBy({nowhere}) == "error.form.noField");
    CHECK(refusedBy({change(document, "name", text(QStringLiteral("a"))), change(document, "name", text(QStringLiteral("b")))})
          == "error.form.fieldTwice");
    CHECK(refusedBy({change(document, "sig", text(QStringLiteral("x")))}) == "error.form.fieldNotFillable");
    CHECK(refusedBy({change(document, "label-only", text(QStringLiteral("x")))}) == "error.form.fieldNotFillable");
    CHECK(refusedBy({change(document, "check-check", FieldValue{ValueForm::Name, {QStringLiteral("Maybe")}})})
          == "error.form.badValue");
    CHECK(refusedBy({change(document, "fruit", FieldValue{ValueForm::List, {QStringLiteral("pear"), QStringLiteral("apple")}})})
          == "error.form.badValue");
    CHECK(refusedBy({change(document, "fruit", text(QStringLiteral("durian")))}) == "error.form.badValue");
    const core::FormField& maxlen = fieldNamed(document, "comb");
    REQUIRE(maxlen.maxLen.has_value());
    CHECK(refusedBy({change(document, "comb", text(QString(*maxlen.maxLen + 1, QLatin1Char('x'))))}) == "error.form.badValue");
    // Recorded from another value than the field holds: a replayed line that no longer applies.
    FieldValueChange moved = change(document, "name", text(QStringLiteral("x")));
    moved.before = FieldValueChange::Before{text(QStringLiteral("not what it holds")), std::nullopt};
    CHECK(refusedBy({moved}) == "error.form.valueMoved");
    // Refused as a whole: one good field beside a bad one changes neither.
    CHECK(refusedBy({change(document, "name", text(QStringLiteral("fine"))), nowhere}) == "error.form.noField");
    auto delta = session->sink()->delta();
    REQUIRE(delta);
    CHECK(delta.value().isEmpty());
}

TEST_CASE("unit.formfill: a hostile journal line is refused by Result", "[forms][T5][A-29][serialize:SetFieldValuesCommand]")
{
    const QJsonObject good{{"type", "form.setValues"},
                           {"fields", QJsonArray{QJsonObject{{"id", "obj:7"},
                                                             {"value", QJsonObject{{"form", "text"}, {"items", QJsonArray{"x"}}}}}}}};
    auto back = core::CommandRegistry::deserialize(good);
    INFO(QJsonDocument(good).toJson(QJsonDocument::Compact).toStdString());
    REQUIRE(back);
    CHECK(QJsonDocument(back.value()->serialize()).toJson(QJsonDocument::Compact)
          == QJsonDocument(good).toJson(QJsonDocument::Compact));
    const auto with = [&good](const char* key, const QJsonValue& value) {
        QJsonObject field = good.value(QStringLiteral("fields")).toArray().first().toObject();
        if (value.isUndefined()) field.remove(QLatin1String(key));
        else field.insert(QLatin1String(key), value);
        QJsonObject json = good;
        json.insert(QStringLiteral("fields"), QJsonArray{field});
        return json;
    };
    const std::vector<QJsonObject> hostile = {
        QJsonObject{{"type", "form.setValues"}},
        QJsonObject{{"type", "form.setValues"}, {"fields", QJsonArray{}}},
        QJsonObject{{"type", "form.setValues"}, {"fields", "x"}},
        with("id", QJsonValue::Undefined),
        with("id", "obj:-3"),
        with("id", "seven"),
        with("id", QJsonObject{{"object", 7}}),
        with("value", QJsonValue::Undefined),
        with("value", QJsonObject{{"form", "nonsense"}, {"items", QJsonArray{}}}),
        with("value", QJsonObject{{"form", "text"}, {"items", QJsonArray{1, 2}}}),
        with("value", QJsonObject{{"form", "text"}, {"items", QJsonArray{QString(SetFieldValuesCommand::kMaxText + 1, QLatin1Char('x'))}}}),
        with("display", 12),
        with("before", "x"),
        with("unknown", true),
    };
    for (const QJsonObject& json : hostile) {
        INFO(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString());
        CHECK_FALSE(core::CommandRegistry::deserialize(json));
    }
}

// ==========================================================================================
// A-31 (the command's and the sink's walls) -- a password is never handed on
// ==========================================================================================

TEST_CASE("unit.formfill: a password field is refused by the command and by the sink", "[forms][T5][A-31]")
{
    auto session = tests::openCopy("forms/every-type.pdf");
    REQUIRE(session);
    const core::Document& document = session->journal->document();
    const core::FormField& secret = fieldNamed(document, "secret");
    REQUIRE(secret.isPassword());
    const QByteArray hash = document.modelHash();
    const QString typed = QStringLiteral("hunter2-never-written");

    // The command's own wall, asked directly: through the journal the sink's would answer with the same key.
    CHECK(keyOf(SetFieldValuesCommand::fits(secret, text(typed))) == "error.form.passwordNotStored");
    CHECK(keyOf(session->journal->run(setting({change(document, "secret", text(typed))}))) == "error.form.passwordNotStored");
    CHECK(document.modelHash() == hash);
    CHECK_FALSE(session->journal->canUndo());
    // A journal line carrying one -- a hand-made one, since no command serializes it -- is refused when replayed.
    auto line = core::CommandRegistry::deserialize(SetFieldValuesCommand({change(document, "secret", text(typed))}).serialize());
    REQUIRE(line);
    CHECK(keyOf(session->journal->run(std::move(line).value())) == "error.form.passwordNotStored");
    // The sink's own wall, for a caller that never went through the command.
    core::FormField handed = core::withValue(secret, text(typed));
    handed.display = typed;
    CHECK(keyOf(session->sink()->setFieldValues({handed})) == "error.form.passwordNotStored");
    auto delta = session->sink()->delta();
    REQUIRE(delta);
    CHECK(delta.value().isEmpty());
    // Nothing to save, so no byte of it can reach the file.
    CHECK(keyOf(session->coordinator->save(*session->journal, session->path)) == "error.save.nothingToSave");
    CHECK(tests::sha256(tests::readAllBytes(session->path)) == tests::sha256(session->openedBytes));
}

// ==========================================================================================
// A-34 (the one-step half) -- five fields set by one command are one undo
// ==========================================================================================

TEST_CASE("unit.formfill: five fields set by one command are one undo", "[forms][T5][A-34]")
{
    auto session = tests::openCopy("forms/invoice.pdf");
    REQUIRE(session);
    const core::Document& document = session->journal->document();
    const QByteArray hash = document.modelHash();
    // What a quantity's commit and its calculation give (Stage 9 T8's cascade): qty1 3, so line1, subtotal, tax, total.
    REQUIRE(keyOf(session->journal->run(setting({change(document, "qty1", text(QStringLiteral("3"))),
                                                 change(document, "line1", text(QStringLiteral("37.5"))),
                                                 change(document, "subtotal", text(QStringLiteral("77.5"))),
                                                 change(document, "tax", text(QStringLiteral("7.75"))),
                                                 change(document, "total", text(QStringLiteral("85.25")))})))
            == "ok");
    CHECK(fieldNamed(document, "total").value.first() == QStringLiteral("85.25"));
    REQUIRE(session->journal->undo());
    CHECK(document.modelHash() == hash);
    CHECK_FALSE(session->journal->canUndo());
    for (const char* name : {"qty1", "line1", "subtotal", "tax", "total"}) {
        INFO(name);
        CHECK(fieldNamed(document, name).display == std::nullopt);
    }
    auto delta = session->sink()->delta();
    REQUIRE(delta);
    CHECK(delta.value().isEmpty());
}

// ==========================================================================================
// A-36 -- a rich-text field filled plainly: /V written, /RV gone
// ==========================================================================================

TEST_CASE("unit.formfill: a rich-text field filled plainly loses its rich value", "[forms][T5][A-36]")
{
    auto session = tests::openCopy("forms/every-type.pdf");
    REQUIRE(session);
    session->coordinator->setClock(tests::undatedSaveClock);
    const core::Document& document = session->journal->document();
    const long long rich = fieldNamed(document, "rich").id.object;
    REQUIRE(objectAt(session->path, rich).find("RV") != nullptr);
    auto command = setting({change(document, "rich", text(QStringLiteral("plain now")))});
    SetFieldValuesCommand* held = command.get();
    REQUIRE(keyOf(session->journal->run(std::move(command))) == "ok");
    CHECK(held->richTextDropped() == 1);
    REQUIRE(keyOf(session->coordinator->save(*session->journal, session->path)) == "ok");
    const pdf::cos::CosObject written = objectAt(session->path, rich);
    CHECK(written.find("RV") == nullptr);
    CHECK(fieldIn(formAt(session->path), "rich").value.first() == QStringLiteral("plain now"));
}
