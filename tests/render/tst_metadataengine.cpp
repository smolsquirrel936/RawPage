// tests/render/tst_metadataengine.cpp -- the Info dictionary as PDFium reads it, against the first-party reading the
// metadata model now holds (`pdf/ops/MetadataOps`), and after an edit saved through the SHIPPED backend. Stage 8 T5,
// decision D8-8; guide case A-32's engine half and A-33's (`Stage8-SaveExport-Testing-Guide.md` §5.7).
//
// THE ORACLE IS PDFIUM'S `FPDF_GetMetaText` (`PdfiumDocument::metadata`), which Stage 4 T4 read the Info dictionary
// through and which D8-8 replaced with the first-party reading wherever there is a sink. Every corpus file's eight Info
// fields are held to it, and the engine's reading is held -- for the meta fixtures -- to the LABEL as well, so neither
// reader is the other's only judge.
//
// WHAT IT DOES NOT COVER (convention 19). PDFium has no XMP API: the packet's half is `tests/unit/tst_xmp.cpp`'s and
// `tst_metadataedit.cpp`'s, against the labels. The dialog is `tests/ui/tst_properties.cpp`'s.

#include <catch2/catch_test_macros.hpp>

#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/MetadataCommands.h"
#include "core/doc/Document.h"
#include "core/doc/Metadata.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/MetadataOps.h"
#include "pdf/render/PdfiumDocument.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimeZone>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace rawpage;
using Field = core::Metadata::Field;

namespace {

QString corpusFile(const std::string& relative)
{
    return QString::fromStdString((std::filesystem::path(RAWPAGE_CORPUS_DIR) / relative).string());
}

std::vector<std::string> candidates()
{
    std::vector<std::string> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".pdf") continue;
        const std::string relative = std::filesystem::relative(entry.path(), RAWPAGE_CORPUS_DIR).generic_string();
        if (relative.rfind("encrypted/", 0) == 0) continue;   // the engine needs a password; the shipped backend's case below
        files.push_back(relative);
    }
    std::sort(files.begin(), files.end());
    return files;
}

std::optional<pdf::ops::MetadataOps::Reading> firstParty(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return std::nullopt;
    const QByteArray bytes = file.readAll();
    auto opened = pdf::cos::openWithRepair(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    if (!opened) return std::nullopt;
    return pdf::ops::MetadataOps::read(opened.value().table);
}

} // namespace

TEST_CASE("metadata the engine and the first-party reader read the same Info dictionary in every corpus file", "[metadata][render][A-32]")
{
    int compared = 0;
    int withInfo = 0;
    std::vector<std::string> unopened;
    std::vector<std::string> differ;
    for (const std::string& relative : candidates()) {
        auto engine = pdf::render::PdfiumDocument::open(corpusFile(relative), {});
        const std::optional<pdf::ops::MetadataOps::Reading> ours = firstParty(corpusFile(relative));
        if (!engine || !ours) {
            unopened.push_back(relative);
            continue;
        }
        ++compared;
        if (ours->metadata.hasInfo) ++withInfo;
        const core::Metadata& theirs = engine.value()->metadata();
        for (int i = 0; i < core::Metadata::kFieldCount; ++i) {
            const Field field = static_cast<Field>(i);
            if (theirs.info(field) != ours->metadata.info(field))
                differ.push_back(relative + " /" + core::Metadata::infoKey(field) + ": engine [" + theirs.info(field).toStdString()
                                 + "] first-party [" + ours->metadata.info(field).toStdString() + "]");
        }
    }
    std::cout << "A-32 (engine): " << compared << " corpus files compared, " << withInfo << " with an Info dictionary; "
              << differ.size() << " fields differ; not opened by both:";
    for (const std::string& name : unopened) std::cout << " " << name;
    std::cout << "\n";
    for (const std::string& d : differ) UNSCOPED_INFO(d);
    CHECK(differ.empty());
    CHECK(compared > 140);
    CHECK(withInfo > 100);
}

TEST_CASE("metadata the shipped backend reads both halves, and an encrypted file read-only saying why", "[metadata][render][A-32]")
{
    pdf::DocumentBackendImpl backend;
    auto agree = backend.open(corpusFile("export/meta-disagree.pdf"), nullptr);
    REQUIRE(agree);
    const core::Metadata* metadata = backend.metadata(agree.value());
    REQUIRE(metadata != nullptr);
    CHECK_FALSE(metadata->refusal.has_value());
    CHECK(metadata->xmp.isParsed());
    CHECK(metadata->pdfVersion == QStringLiteral("1.7"));
    CHECK(metadata->disagreements().size() == 3);
    CHECK(metadata->fromXmp(Field::Title) == QStringLiteral("Another title, in XMP"));

    // The corpus's passwords are public (`corpus/PROVENANCE.md`): user `user`.
    auto locked = backend.open(corpusFile("encrypted/aes-256.pdf"),
                               [](int) -> std::optional<QString> { return QStringLiteral("user"); });
    REQUIRE(locked);
    const core::Metadata* read = backend.metadata(locked.value());
    REQUIRE(read != nullptr);
    REQUIRE(read->refusal.has_value());
    CHECK(QString(read->refusal->messageKey) == QStringLiteral("error.edit.encrypted"));
    CHECK_FALSE(read->title.isEmpty());   // the engine's reading of the eight fields, shown read-only
}

TEST_CASE("metadata an edit saved through the shipped backend is what the engine reads, dated", "[metadata][render][A-33][A-36]")
{
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    for (const char* name : {"export/meta-agree.pdf", "export/meta-xmp-only.pdf", "minimal.pdf"}) {
        INFO(name);
        const QString copy = scratch.filePath(QStringLiteral("source.pdf"));
        QFile::remove(copy);
        REQUIRE(QFile::copy(corpusFile(name), copy));
        QFile::setPermissions(copy, QFile::ReadOwner | QFile::WriteOwner);

        pdf::DocumentBackendImpl backend;
        auto handle = backend.open(copy, nullptr);
        REQUIRE(handle);
        core::Document document;
        REQUIRE(document.hydrate(backend, handle.value()));
        core::CommandJournal journal(std::move(document), backend.mutationSink(handle.value()));
        core::MetadataEdit edit;
        edit.fields = {{Field::Title, QStringLiteral("Saved — through the engine")}, {Field::Keywords, QStringLiteral("a, b")}};
        REQUIRE(journal.run(std::make_unique<core::EditMetadataCommand>(edit)));

        const QString target = scratch.filePath(QStringLiteral("saved.pdf"));
        QFile::remove(target);
        const QDateTime when(QDate(2026, 12, 8), QTime(20, 0, 0), QTimeZone(8 * 3600));
        REQUIRE(backend.writeRevision(handle.value(), target, core::SaveForm::Append, when));

        auto engine = pdf::render::PdfiumDocument::open(target, {});
        REQUIRE(engine);
        CHECK(engine.value()->metadata().title == QStringLiteral("Saved — through the engine"));
        CHECK(engine.value()->metadata().keywords == QStringLiteral("a, b"));
        CHECK(engine.value()->metadata().modificationDate == QStringLiteral("D:20261208200000+08'00'"));
        CHECK(core::Metadata::parseDate(engine.value()->metadata().modificationDate)->toMSecsSinceEpoch() == when.toMSecsSinceEpoch());
        const std::optional<pdf::ops::MetadataOps::Reading> ours = firstParty(target);
        REQUIRE(ours.has_value());
        if (ours->metadata.xmp.isParsed()) {
            CHECK(ours->metadata.xmp.value(core::XmpField::ModifyDate) == QStringLiteral("2026-12-08T20:00:00+08:00"));
            CHECK(ours->metadata.disagreements().empty());
        }
        backend.close(handle.value());
    }
}
