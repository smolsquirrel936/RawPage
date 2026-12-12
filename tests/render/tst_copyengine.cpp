// tst_copyengine -- Stage 8 T4 (`Stage8-SaveExport-Plan.md` §6, D8-2 ... D8-5, D8-35): the ENGINE half of a copy. Guide
// cases A-24's pixels and models, A-26's header as PDFium reads it, A-30's encrypted and signed halves
// (`Stage8-SaveExport-Testing-Guide.md` §3.3, §5.6).
//
// THE ORACLE IS THE SOURCE AS PDFium DRAWS IT. Every corpus file the shipped backend opens is copied through
// `IDocumentBackend::rewriteSource` four ways -- packed, renumbered, linearized, and all three together -- and each copy,
// reopened in a fresh engine, must draw every page of the source with 0 differing pixels at 72 and 144 dpi, comments
// and fields drawn: the same engine drawing the same objects under other numbers must agree exactly. The source is
// drawn as it was opened, unedited, so a copy of a damaged file is held to what PDFium made of the damage (Stage 7 guide
// I-13's oracle). And what the backend reads of each -- the outline, the named destinations, the metadata, the
// attachments, the layers and every annotation -- must read as the source's, object numbers aside.
//
// WHAT IT DOES NOT COVER (convention 19), each named in the printed result:
//   * At 144 dpi, a file of more than 200 pages is drawn at every ninth page, the rest at 72 dpi only (A-122's bound).
//   * A copy of a document with unsaved edits: the source here is a file. The snapshot's composition is the save's own
//     (`RevisionWriter::compose`), held by Stage 7's A-122; the copy of an edited document is `unit.rewriter`'s.
//   * The hint tables, which no engine of ours reads -- `qpdf --check-linearization` over `written/` (A-27).

#include <catch2/catch_test_macros.hpp>

#include "TextOracle.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/Document.h"
#include "core/doc/Annotation.h"
#include "core/doc/Attachments.h"
#include "core/doc/Destinations.h"
#include "core/doc/LayerTree.h"
#include "core/doc/Metadata.h"
#include "core/doc/Outline.h"
#include "core/render/RenderRequest.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/MetadataOps.h"
#include "pdf/ops/MutationSinkImpl.h"
#include "pdf/ops/RevisionWriter.h"
#include "pdf/render/FontResolverBridge.h"
#include "pdf/render/PdfiumDocument.h"
#include "platform/win/WinFontResolver.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTimeZone>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace rawpage;
using rawpage::test_oracle::corpusPath;

namespace {

std::string digestOf(core::IDocumentBackend& backend, core::DocumentHandle handle, int page, double scale)
{
    const core::Page* entry = backend.pages(handle)->at(page);
    REQUIRE(entry != nullptr);
    const core::PdfSize size = entry->displaySize();
    core::render::RenderRequest request;
    request.document = handle;
    request.pageIndex = page;
    request.deviceScale = scale;
    request.revision = core::Revision::initial();
    request.flags = core::render::RenderFlags::Annotations;
    request.tile = core::render::TileRect{0, 0, std::max(1, static_cast<int>(std::ceil(size.width * scale))),
                                          std::max(1, static_cast<int>(std::ceil(size.height * scale)))};
    core::IPageRasterizer* rasterizer = backend.rasterizer(handle);
    REQUIRE(rasterizer != nullptr);
    auto image = rasterizer->raster(request);
    REQUIRE(image);
    QByteArray bytes;
    bytes.append(QByteArray::number(image.value().width)).append('x').append(QByteArray::number(image.value().height)).append(':');
    for (int row = 0; row < image.value().height; ++row)
        bytes.append(image.value().pixels.constData() + static_cast<qsizetype>(row) * image.value().bytesPerLine, image.value().width * 4);
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
}

std::vector<std::string> drawEvery(core::IDocumentBackend& backend, core::DocumentHandle handle, int& renders)
{
    std::vector<std::string> out;
    const int count = backend.pages(handle)->count();
    for (int page = 0; page < count; ++page) {
        for (const double scale : {1.0, 2.0}) {
            if (scale == 2.0 && count > 200 && page % 9 != 0) continue;
            ++renders;
            out.push_back(digestOf(backend, handle, page, scale));
        }
    }
    return out;
}

std::string keyOf(const core::Error& error)
{
    return QString(error.messageKey).toStdString() + (error.context.isEmpty() ? "" : " " + error.context.toStdString());
}

void outlineText(const std::vector<core::OutlineItem>& items, int depth, std::ostringstream& out)
{
    for (const core::OutlineItem& item : items) {
        const core::Destination& d = item.destination;
        out << depth << '|' << item.title.toStdString() << '|' << d.pageIndex << '|' << static_cast<int>(d.fit) << '|'
            << item.italic << item.bold << item.openByDefault << '\n';
        outlineText(item.children, depth + 1, out);
    }
}

// What the backend read of a document, every object number left out -- the models a copy must keep (§3.3's third row).
std::string modelsOf(core::IDocumentBackend& backend, core::DocumentHandle handle)
{
    std::ostringstream out;
    if (const core::Outline* outline = backend.outline(handle)) outlineText(outline->roots(), 0, out);
    out << "#dests\n";
    if (const core::Destinations* named = backend.destinations(handle)) {
        for (const core::NamedDestination& entry : named->all())
            out << entry.name.toStdString() << '|' << entry.destination.pageIndex << '|' << static_cast<int>(entry.destination.fit) << '\n';
    }
    out << "#meta\n";
    if (const core::Metadata* meta = backend.metadata(handle)) {
        out << meta->title.toStdString() << '|' << meta->author.toStdString() << '|' << meta->subject.toStdString() << '|'
            << meta->keywords.toStdString() << '|' << meta->creator.toStdString() << '|' << meta->producer.toStdString() << '|'
            << meta->creationDate.toStdString() << '\n';
    }
    out << "#attachments\n";
    if (const core::Attachments* files = backend.attachments(handle))
        for (const core::DocumentAttachment& file : files->files()) out << file.key.toStdString() << '\n';
    out << "#layers\n";
    if (const core::LayerTree* layers = backend.layers(handle))
        for (const core::Layer& layer : layers->layers()) out << layer.name.toStdString() << '|' << layer.defaultOn << '|' << layer.locked << '\n';
    out << "#annotations\n";
    if (const core::AnnotationStore* store = backend.annotations(handle)) {
        for (const core::Annotation& a : store->all()) {
            out << a.page << '|' << static_cast<int>(a.subtype) << '|' << a.nm.toStdString() << '|' << a.contents.toStdString() << '|'
                << a.author.toStdString() << '|';
            out << a.rect.left() << ',' << a.rect.bottom() << ',' << a.rect.size.width << ',' << a.rect.size.height;
            out << '\n';
        }
    }
    return out.str();
}

// The first line two readings differ in, both sides, for a failure that names what moved.
std::string firstDifference(const std::string& a, const std::string& b)
{
    std::istringstream left(a);
    std::istringstream right(b);
    std::string x;
    std::string y;
    while (true) {
        const bool moreA = static_cast<bool>(std::getline(left, x));
        const bool moreB = static_cast<bool>(std::getline(right, y));
        if (!moreA && !moreB) return "(none)";
        if (!moreA) x = "(end)";
        if (!moreB) y = "(end)";
        if (x != y || !moreA || !moreB) return "source [" + x.substr(0, 160) + "] copy [" + y.substr(0, 160) + "]";
    }
}

std::vector<std::string> candidates()
{
    std::vector<std::string> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".pdf") continue;
        const std::string relative = std::filesystem::relative(entry.path(), RAWPAGE_CORPUS_DIR).generic_string();
        if (relative.rfind("encrypted/", 0) == 0) continue;   // refused: the case below
        files.push_back(relative);
    }
    std::sort(files.begin(), files.end());
    return files;
}

struct Way {
    const char* name;
    core::RewriteOptions options;
};

} // namespace

// ==========================================================================================
// A-24 -- every page of every copy, and what the backend reads of it, against the source
// ==========================================================================================

TEST_CASE("render.copy every page of every copy draws as its source, packed, renumbered, linearized and all three",
          "[render][copy][A-24]")
{
    platform::win::WinFontResolver resolver;
    REQUIRE(pdf::render::FontResolverBridge::install(resolver));
    struct Uninstall { ~Uninstall() { pdf::render::FontResolverBridge::uninstall(); } } uninstall;
    const std::vector<Way> ways{
        {"packed", {true, false, false, 0}},
        {"renumbered", {false, true, false, 0}},
        {"linearized", {false, false, true, 0}},
        {"together", {true, true, true, 0}},
    };
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    int files = 0;
    int copies = 0;
    int renders = 0;
    std::vector<std::string> refused;
    std::vector<std::string> failures;
    for (const std::string& relative : candidates()) {
        pdf::DocumentBackendImpl backend;
        auto source = backend.open(corpusPath(relative), nullptr);
        if (!source) {
            refused.push_back(relative + " (does not open)");
            continue;
        }
        auto snapshot = backend.rewriteSource(source.value());
        if (!snapshot) {
            refused.push_back(relative + " (" + keyOf(snapshot.error()) + ")");
            continue;
        }
        ++files;
        const std::vector<std::string> drawn = drawEvery(backend, source.value(), renders);
        const std::string models = modelsOf(backend, source.value());
        for (const Way& way : ways) {
            const QString path = scratch.filePath(QStringLiteral("copy-%1-%2.pdf").arg(files).arg(QLatin1String(way.name)));
            auto written = snapshot.value()->write(way.options, path, {});
            if (!written) {
                failures.push_back(relative + " " + way.name + ": refused " + keyOf(written.error()));
                continue;
            }
            ++copies;
            pdf::DocumentBackendImpl copyBackend;
            auto copy = copyBackend.open(path, nullptr);
            if (!copy) {
                failures.push_back(relative + " " + way.name + ": the copy does not open");
                continue;
            }
            if (copyBackend.repairReport(copy.value())->requiresSaveAs())
                failures.push_back(relative + " " + way.name + ": the copy needs a repair");
            if (copyBackend.pages(copy.value())->count() != backend.pages(source.value())->count()) {
                failures.push_back(relative + " " + way.name + ": page count");
                continue;
            }
            const std::vector<std::string> again = drawEvery(copyBackend, copy.value(), renders);
            for (std::size_t i = 0; i < drawn.size(); ++i) {
                if (drawn[i] != again[i]) {
                    failures.push_back(relative + " " + way.name + ": render " + std::to_string(i) + " differs");
                    break;
                }
            }
            if (const std::string read = modelsOf(copyBackend, copy.value()); read != models)
                failures.push_back(relative + " " + way.name + ": what the backend reads differs -- " + firstDifference(models, read));
            QFile::remove(path);
        }
    }
    std::cout << "render.copy: " << files << " files, " << copies << " copies, " << renders << " renders, " << failures.size()
              << " differ or refused; not copied:";
    for (const std::string& n : refused) std::cout << " " << n;
    std::cout << "\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(files > 140);
}

// ==========================================================================================
// A-26 -- the header written is the header PDFium reads
// ==========================================================================================

TEST_CASE("render.copy a version written is the one PDFium reads, and one not written leaves the file's own",
          "[render][copy][A-26]")
{
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    int checked = 0;
    std::vector<std::string> failures;
    for (const std::string& relative : candidates()) {
        pdf::DocumentBackendImpl backend;
        auto source = backend.open(corpusPath(relative), nullptr);
        if (!source) continue;
        auto snapshot = backend.rewriteSource(source.value());
        if (!snapshot) continue;
        for (const int version : {14, 15, 16, 17}) {
            const QString path = scratch.filePath(QStringLiteral("v%1.pdf").arg(version));
            auto written = snapshot.value()->write({false, false, false, version}, path, {});
            if (!written) {
                failures.push_back(relative + " " + std::to_string(version) + ": refused " + keyOf(written.error()));
                continue;
            }
            auto engine = pdf::render::PdfiumDocument::open(path, nullptr);
            REQUIRE(engine);
            auto version2 = engine.value()->fileVersion();
            REQUIRE(version2);
            const int read = version2.value();
            const QString header = written.value().header;
            const int claimed = header.mid(5, 1).toInt() * 10 + header.mid(7, 1).toInt();
            if (read != claimed) failures.push_back(relative + " " + std::to_string(version) + ": PDFium reads " + std::to_string(read));
            if (written.value().versionWritten && claimed != version) failures.push_back(relative + ": written, but not as asked");
            ++checked;
            QFile::remove(path);
        }
    }
    std::cout << "render.copy versions: " << checked << " copies read back, " << failures.size() << " failures\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(checked > 500);
}

// ==========================================================================================
// A-30 -- encrypted: refused by key; signed: no value carried, and none PDFium reads
// ==========================================================================================

TEST_CASE("render.copy an encrypted document is refused by key and a signed one is copied with no signature value",
          "[render][copy][A-30]")
{
    for (const char* name : {"encrypted/rc4-40.pdf", "encrypted/aes-256.pdf", "encrypted/owner-empty-user.pdf"}) {
        INFO(name);
        pdf::DocumentBackendImpl backend;
        // The corpus's public user password (`corpus/PROVENANCE.md`); the empty-user file opens without one.
        auto source = backend.open(corpusPath(name), [](int attempt) -> std::optional<QString> {
            return attempt == 1 ? std::optional<QString>(QStringLiteral("user")) : std::nullopt;
        });
        REQUIRE(source);
        auto snapshot = backend.rewriteSource(source.value());
        REQUIRE_FALSE(snapshot);
        CHECK(QString(snapshot.error().messageKey) == QStringLiteral("error.pdf.encrypted"));
    }
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    for (const char* name : {"signed/approval.pdf", "signed/approval-then-update.pdf", "signed/approval-xrefstream.pdf",
                             "signed/certified-nochanges.pdf"}) {
        INFO(name);
        pdf::DocumentBackendImpl backend;
        auto source = backend.open(corpusPath(name), nullptr);
        REQUIRE(source);
        const int signatures = backend.signatureCount(source.value());
        CHECK(signatures > 0);
        auto snapshot = backend.rewriteSource(source.value());
        REQUIRE(snapshot);
        CHECK(snapshot.value()->signatureCount() == signatures);
        const QString path = scratch.filePath(QStringLiteral("signed-copy.pdf"));
        QFile::remove(path);
        auto written = snapshot.value()->write({true, true, false, 0}, path, {});
        REQUIRE(written);
        int removed = 0;
        for (const core::RewriteEntry& entry : written.value().entries)
            if (entry.key == QStringLiteral("rewrite.signatureRemoved")) ++removed;
        CHECK(removed == signatures);
        CHECK(written.value().signaturesRemoved == signatures);
        pdf::DocumentBackendImpl copyBackend;
        auto copy = copyBackend.open(path, nullptr);
        REQUIRE(copy);
        CHECK(copyBackend.signatureCount(copy.value()) == 0);
        // PDFium's reading: no signature it lists holds a value -- and, its control, the source's are read as signed.
        auto copied = pdf::render::PdfiumDocument::open(path, nullptr);
        auto original = pdf::render::PdfiumDocument::open(corpusPath(name), nullptr);
        REQUIRE(copied);
        REQUIRE(original);
        CHECK(copied.value()->signatureValues().value() == 0);
        CHECK(original.value()->signatureValues().value() == signatures);
    }
}

// ==========================================================================================
// A-135 -- the SHIPPED backend's half of I-35 (Stage 8 guide I-35; A-134 is the runner's, over the unit suite's backend)
// ==========================================================================================
// `DocumentBackendImpl::rewriteSource` composes the stamp's date into the snapshot through the sink a save uses, and
// hands the source its producer: dated beside an unsaved edit, not without one, and the tab's own composes after it carry
// no date. Read first-party (`MetadataOps::read`) and, for the producer, through PDFium's own reading of the copy.

TEST_CASE("render.copy the shipped backend dates a copy beside an unsaved edit only and names its producer",
          "[render][copy][A-135][S8-I-35]")
{
    QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    const QString path = scratch.filePath(QStringLiteral("source.pdf"));
    REQUIRE(QFile::copy(corpusPath("export/meta-disagree.pdf"), path));
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    const QDateTime when(QDate(2026, 12, 12), QTime(16, 0, 0), QTimeZone(8 * 3600));
    const core::CopyStamp stamp{when, QStringLiteral("RawPage A-135")};

    pdf::DocumentBackendImpl backend;
    auto handle = backend.open(path, nullptr);
    REQUIRE(handle);
    REQUIRE(backend.mutationSink(handle.value()) != nullptr);
    const QString fileDate = backend.metadata(handle.value())->modificationDate;
    core::Document document;
    REQUIRE(document.hydrate(backend, handle.value()));
    core::CommandJournal journal(std::move(document), backend.mutationSink(handle.value()));

    struct Read {
        QString producer;
        QString modDate;
        std::optional<QString> xmpModify;
        QString engineProducer;
    };
    const auto copyNow = [&](const char* name) {
        auto snapshot = backend.rewriteSource(handle.value(), stamp);
        REQUIRE(snapshot);
        const QString target = scratch.filePath(QString::fromLatin1(name));
        auto written = snapshot.value()->write(core::RewriteOptions{true, true, true, 0}, target, {});
        REQUIRE(written);
        const QByteArray bytes = [&target] {
            QFile file(target);
            REQUIRE(file.open(QIODevice::ReadOnly));
            return file.readAll();
        }();
        const std::string view(bytes.constData(), static_cast<std::size_t>(bytes.size()));
        auto opened = pdf::cos::openWithRepair(view);
        REQUIRE(opened);
        const pdf::ops::MetadataOps::Reading reading = pdf::ops::MetadataOps::read(opened.value().table);
        // And PDFium's reading of the same file -- the engine every other surface reads it through.
        auto engine = pdf::render::PdfiumDocument::open(target, nullptr);
        REQUIRE(engine);
        return Read{reading.metadata.producer, reading.metadata.modificationDate,
                    reading.metadata.xmp.value(core::XmpField::ModifyDate), engine.value()->metadata().producer};
    };

    // Unchanged: its producer, and the file's date.
    const Read unchanged = copyNow("unchanged.pdf");
    CHECK(unchanged.producer == stamp.producer);
    CHECK(unchanged.engineProducer == stamp.producer);
    CHECK(unchanged.modDate == fileDate);

    // An unsaved edit: the stamp's date, both halves.
    REQUIRE(journal.run(std::make_unique<core::RotatePageCommand>(0, 90)));
    const Read edited = copyNow("edited.pdf");
    CHECK(edited.producer == stamp.producer);
    CHECK(edited.modDate == core::Metadata::pdfDate(when));
    CHECK(edited.xmpModify == std::optional<QString>(core::Metadata::xmpDate(when)));

    // The copy's date was for that compose only. What the backend composes next WITHOUT setting one -- an extract's
    // snapshot (`assemblySource`), the screen's update -- is composed here through the very sink, the edit still in it,
    // and carries the file's date: a date left on the sink would show here and nowhere else (control P6).
    {
        auto* sink = dynamic_cast<pdf::ops::MutationSinkImpl*>(backend.mutationSink(handle.value()));
        REQUIRE(sink != nullptr);
        auto composed = pdf::ops::RevisionWriter::compose(*sink, false);
        REQUIRE(composed);
        const std::string view(composed.value().bytes.constData(), static_cast<std::size_t>(composed.value().bytes.size()));
        auto opened = pdf::cos::openWithRepair(view);
        REQUIRE(opened);
        CHECK(pdf::ops::MetadataOps::read(opened.value().table).metadata.modificationDate == fileDate);
    }
    // And a snapshot taken with no stamp, the edit still in it, carries none either.
    auto plain = backend.rewriteSource(handle.value());
    REQUIRE(plain);
    const QString target = scratch.filePath(QStringLiteral("plain.pdf"));
    REQUIRE(plain.value()->write(core::RewriteOptions{}, target, {}));
    pdf::DocumentBackendImpl reader;
    auto opened = reader.open(target, nullptr);
    REQUIRE(opened);
    CHECK(reader.metadata(opened.value())->modificationDate == fileDate);
    CHECK(reader.metadata(opened.value())->producer != stamp.producer);
}
