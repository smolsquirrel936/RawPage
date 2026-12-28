// tst_formwrite -- Stage 9 T5, guide cases A-28 (the engine's half) and A-35's writing half
// (`Stage9-Forms-Testing-Guide.md` §5.5; decisions D9-1, D9-4 and D9-7).
//
//   * A-28: values set through `SetFieldValuesCommand`, saved through `SaveCoordinator` and the real `WinDurableFiles`,
//     reopened by the SHIPPED backend: its form agrees with PDFium's reading field by field (Stage 9 guide A-11's check),
//     and every value written is read back. `pypdf`'s and `qpdf --check`'s readings are by hand: with
//     `RAWPAGE_FORM_WRITE_DUMP` naming a folder, the case writes the saved file and the values written there (the guide's
//     §5.5 records the run).
//   * A-35: a value filled into `signed/approval-form.pdf` and saved, written to `RAWPAGE_A4_FORM_DIR` for
//     `render.a4_product.form.openssl` to hand to OpenSSL -- the flipped copies first (A4's check, `RunA4Product.cmake`).
//
// WHAT THIS DOES NOT COVER (convention 19). Nothing here types or shows: the editor is Stage 9 T6's, and the screen after
// a fill is the engine reloaded from the composed update -- the journal's show handler -- which the composition root
// installs and this file does not; a saved file reopened is what is read. The COS layer's account of what the update holds
// is `tests/unit/tst_formfill.cpp`'s. Acrobat's grading of a filled signed form is the walks'.

#include <catch2/catch_test_macros.hpp>

#include "WindowsFaces.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/FormCommands.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"
#include "core/doc/SaveCoordinator.h"
#include "pdf/DocumentBackendImpl.h"
#include "platform/win/WinDurableFiles.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>
#include <string>

using namespace rawpage;

namespace {

namespace fs = std::filesystem;

QString corpusPath(const char* relative)
{
    return QString::fromStdString((fs::path(RAWPAGE_CORPUS_DIR) / relative).string());
}

QByteArray readAll(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

struct Session {
    QString path;
    QByteArray openedBytes;
    pdf::DocumentBackendImpl backend;
    platform::win::WinDurableFiles durable;
    core::DocumentHandle handle;
    std::unique_ptr<core::CommandJournal> journal;
    std::unique_ptr<core::SaveCoordinator> coordinator;
};

// A copy of `source` at `target`, opened by the shipped backend and ready to edit and save.
std::unique_ptr<Session> openCopy(const QString& source, const QString& target)
{
    if (QFile::exists(target)) {
        QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        REQUIRE(QFile::remove(target));
    }
    REQUIRE(QFile::copy(source, target));
    QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    auto session = std::make_unique<Session>();
    session->path = target;
    session->openedBytes = readAll(target);
    auto handle = session->backend.open(target, nullptr);
    REQUIRE(handle);
    session->handle = handle.value();
    core::Document document;
    REQUIRE(document.hydrate(session->backend, session->handle));
    session->journal = std::make_unique<core::CommandJournal>(std::move(document), session->backend.mutationSink(session->handle));
    session->coordinator = std::make_unique<core::SaveCoordinator>(session->backend, &session->durable);
    return session;
}

const core::FormField& fieldIn(const core::FormModel& forms, const QString& name)
{
    const auto& fields = forms.fields();
    const auto found = std::find_if(fields.begin(), fields.end(), [&name](const core::FormField& f) { return f.name == name; });
    REQUIRE(found != fields.end());
    return *found;
}

// What the shipped backend reads of the file at `path`, held to PDFium's reading (A-11's check).
struct Reopened {
    pdf::DocumentBackendImpl backend;
    core::DocumentHandle handle;
    const core::FormModel* forms = nullptr;
};

std::unique_ptr<Reopened> reopen(const QString& path)
{
    auto reopened = std::make_unique<Reopened>();
    auto handle = reopened->backend.open(path, nullptr);
    REQUIRE(handle);
    reopened->handle = handle.value();
    reopened->forms = reopened->backend.forms(reopened->handle);
    REQUIRE(reopened->forms != nullptr);
    const core::Status agreed = reopened->forms->status();
    INFO((agreed ? std::string() : agreed.error().context.toStdString()));
    REQUIRE(agreed);
    return reopened;
}

void dumpTo(const QString& file, const QByteArray& bytes)
{
    const QString folder = qEnvironmentVariable("RAWPAGE_FORM_WRITE_DUMP");
    if (folder.isEmpty()) return;
    QDir().mkpath(folder);
    QFile out(folder + QLatin1Char('/') + file);
    REQUIRE(out.open(QIODevice::WriteOnly));
    out.write(bytes);
}

core::FieldValue text(const QString& value)
{
    return core::FieldValue{core::ValueForm::Text, {value}};
}

} // namespace

// ============================================================================================================
// A-28 -- values saved incrementally, read back by PDFium through the shipped backend
// ============================================================================================================

TEST_CASE("form write values saved incrementally are read back by the engine", "[render][formwrite][A-28]")
{
    tests::LentWindowsFaces lent;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    auto session = openCopy(corpusPath("forms/every-type.pdf"), dir.filePath(QStringLiteral("every-type.pdf")));
    const core::Document& document = session->journal->document();
    const core::FormModel& forms = document.forms();
    // One of each kind a person fills: a text in two scripts, a check box on, a radio moved, a combo, a list's two.
    const std::map<QString, core::FieldValue> values = {
        {QStringLiteral("name"), text(QStringLiteral("Grace Hopper — Ünïcode 中文"))},
        {QStringLiteral("notes"), text(QStringLiteral("first line\rsecond line"))},
        {QStringLiteral("check-circle"), core::FieldValue{core::ValueForm::Name, {QStringLiteral("Yes")}}},
        {QStringLiteral("check-check"), core::FieldValue{core::ValueForm::Name, {QStringLiteral("Off")}}},
        {QStringLiteral("choice"), core::FieldValue{core::ValueForm::Name, {QStringLiteral("C")}}},
        {QStringLiteral("fruit"), text(QStringLiteral("apple"))},
        {QStringLiteral("tags"), core::FieldValue{core::ValueForm::List, {fieldIn(forms, QStringLiteral("tags")).options.front().exportValue,
                                                                         fieldIn(forms, QStringLiteral("tags")).options.back().exportValue}}},
    };
    std::vector<core::FieldValueChange> changes;
    for (const auto& [name, value] : values) {
        core::FieldValueChange change;
        change.id = fieldIn(forms, name).id;
        change.value = value;
        changes.push_back(change);
    }
    const core::Status ran = session->journal->run(std::make_unique<core::SetFieldValuesCommand>(changes));
    INFO((ran ? std::string() : std::string(ran.error().messageKey.data()) + " " + ran.error().context.toStdString()));
    REQUIRE(ran);
    auto saved = session->coordinator->save(*session->journal, session->path);
    INFO((saved ? std::string() : std::string(saved.error().messageKey.data()) + " " + saved.error().context.toStdString()));
    REQUIRE(saved);
    const QByteArray bytes = readAll(session->path);
    CHECK(bytes.startsWith(session->openedBytes));
    CHECK(bytes.size() > session->openedBytes.size());
    dumpTo(QStringLiteral("every-type-filled.pdf"), bytes);
    {
        QJsonObject written;
        for (const auto& [name, value] : values) written.insert(name, QJsonArray::fromStringList(value.items));
        dumpTo(QStringLiteral("every-type-filled.values.json"), QJsonDocument(written).toJson());
    }

    // THE ENGINE AGREES, and reads each value written; each button's /AS a state its /N holds.
    auto reopened = reopen(session->path);
    for (const auto& [name, value] : values) {
        INFO(name.toStdString());
        const core::FormField& field = fieldIn(*reopened->forms, name);
        CHECK(field.value.items == value.items);
        for (const core::FieldWidget& widget : field.widgets) {
            CHECK(widget.appearance);
            if (field.type == core::FieldType::CheckBox || field.type == core::FieldType::RadioButton)
                CHECK(widget.states.contains(widget.state));
        }
    }
    // A field nobody filled reads as it did.
    CHECK(fieldIn(*reopened->forms, QStringLiteral("right")).value == fieldIn(forms, QStringLiteral("right")).value);

    // Undone and saved again: each field as the file had it, by the engine's reading too.
    REQUIRE(session->journal->undo());
    REQUIRE(session->coordinator->save(*session->journal, session->path));
    auto undone = reopen(session->path);
    for (const auto& [name, value] : values) {
        INFO(name.toStdString());
        CHECK(fieldIn(*undone->forms, name).value == fieldIn(forms, name).value);
    }
}

// ============================================================================================================
// A-35 -- the writing half: OpenSSL judges the file in render.a4_product.form.openssl
// ============================================================================================================

TEST_CASE("A4 product saves a field value into the signed form", "[render][formwrite][a4][A-35]")
{
    tests::LentWindowsFaces lent;
    const QString outDir = QStringLiteral(RAWPAGE_A4_FORM_DIR);
    REQUIRE(QDir().mkpath(outDir));
    const QString target = QDir(outDir).filePath(QStringLiteral("approval-form.pdf"));
    auto session = openCopy(corpusPath("signed/approval-form.pdf"), target);
    const core::FormField reviewer = fieldIn(session->journal->document().forms(), QStringLiteral("Reviewer"));
    core::FieldValueChange change;
    change.id = reviewer.id;
    change.value = text(QStringLiteral("R. Ünder, 2026-12-28"));
    REQUIRE(session->journal->run(std::make_unique<core::SetFieldValuesCommand>(std::vector<core::FieldValueChange>{change})));
    auto result = session->coordinator->save(*session->journal, target);
    INFO("save error: " << (result ? std::string() : std::string(result.error().messageKey.data())));
    REQUIRE(result);
    const QByteArray onDisk = readAll(target);   // FROM THE PATH
    CHECK(onDisk.startsWith(session->openedBytes));
    CHECK(onDisk.size() > session->openedBytes.size());
    auto reopened = reopen(target);
    CHECK(fieldIn(*reopened->forms, QStringLiteral("Reviewer")).value.first() == QStringLiteral("R. Ünder, 2026-12-28"));
}
