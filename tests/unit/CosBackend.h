// tests/unit/CosBackend.h -- an `IDocumentBackend` built on the FIRST-PARTY reader only, for the headless
// suite. Stage 3 T4 (inside tst_document), shared from T5.
//
// WHY IT EXISTS: `rawpage_tests` may not link the engine (D2-2), and the journal, the commands and the
// reversibility property all need a hydrated `Document` and a REAL `pdf/ops/MutationSinkImpl` -- a
// recording fake sink would make "apply then revert leaves an empty delta" a property of the fake.
//
// WHAT IT IS NOT, and every suite using it says so at its assertion (convention 19): the ENGINE's page
// tree. Its tree is built from `pdf/ops/PageOps`' walk over the same bytes, so it agrees with the sink
// by construction; whether PDFium agrees is `tests/render/tst_pageopsengine.cpp` and
// `tst_backendedit.cpp`.
//
// `plantReading()` makes the next `open()` assess its permissions as if the first-party reader had
// found the document encrypted or unmappable -- how a headless case obtains a document the pre-flight
// refuses (guide case A-40) without an encrypted file the first-party reader cannot open at all.

#ifndef RAWPAGE_TESTS_UNIT_COSBACKEND_H
#define RAWPAGE_TESTS_UNIT_COSBACKEND_H

#include "core/doc/AnnotationStore.h"
#include "core/doc/Attachments.h"
#include "core/doc/Fdf.h"
#include "core/doc/FormModel.h"
#include "pdf/ops/AttachmentFiles.h"
#include "pdf/ops/FdfCodec.h"
#include "pdf/ops/FormReader.h"
#include "pdf/ops/EmbeddedFileReader.h"
#include "pdf/ops/AnnotationReader.h"
#include "core/doc/Destinations.h"
#include "core/doc/LayerTree.h"
#include "core/doc/Metadata.h"
#include "core/doc/PageTransitions.h"
#include "core/doc/Outline.h"
#include "core/backend.h"
#include "core/doc/DocumentId.h"
#include "core/doc/PageTree.h"
#include "core/doc/Permissions.h"
#include "core/doc/RepairReport.h"
#include "pdf/ops/MutationSinkImpl.h"
#include "pdf/ops/OutlineFiles.h"
#include "pdf/ops/OutlineReader.h"
#include "core/doc/OutlineGenerator.h"
#include "pdf/ops/ObjectGraphCopier.h"
#include "pdf/ops/PageStamp.h"
#include "pdf/ops/DocumentAssembler.h"
#include "pdf/ops/DocumentRewriter.h"
#include "pdf/ops/ExportOps.h"
#include "pdf/ops/ImageWriter.h"
#include "pdf/ops/DocumentMerger.h"
#include "pdf/ops/LayerOps.h"
#include "pdf/ops/StructureOps.h"
#include "pdf/ops/RevisionWriter.h"
#include "pdf/ops/SignatureFields.h"
#include "pdf/cos/XrefRepair.h"

#include <QFile>
#include <QFileInfo>

#include <map>
#include <memory>
#include <optional>

namespace rawpage::tests {

class CosBackend final : public core::IDocumentBackend {
public:
    void plantReading(core::CosReading reading) { planted_ = reading; }
    // Stage 6 T3: the next `open()` assesses its annotations as if the ENGINE had read one entry fewer on
    // page `page` -- how a headless case obtains a page D6-3 makes read-only, with no engine linked.
    void plantAnnotationDisagreement(int page) { plantedDisagreement_ = page; }
    // Stage 7 T11: the next `open()` reads its outline as if the ENGINE had read it differently -- refused by
    // `error.outline.readingsDisagree`, the items kept -- how a headless case obtains a read-only outline.
    void plantOutlineDisagreement() { plantedOutline_ = true; }
    // Stage 7 T12: the same for the named destinations -- refused by `error.destination.readingsDisagree`, the entries kept.
    void plantDestinationDisagreement() { plantedDestinations_ = true; }

    std::array<bool, core::kBackendInterfaceCount> implementedInterfaces() const override
    {
        std::array<bool, core::kBackendInterfaceCount> implemented{};
        implemented[static_cast<std::size_t>(core::BackendInterface::DocumentBackend)] = true;
        implemented[static_cast<std::size_t>(core::BackendInterface::Mutation)] = true;
        return implemented;
    }

    core::Result<core::DocumentHandle> open(const QString& path, const core::PasswordCallback& password) override
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return core::Error{core::ErrorCode::NotFound, QLatin1String("error.open.notFound"), path};
        return openFrom(file.readAll(), path, password, false);
    }

    // S6 T11 (D6-17): `open()` over bytes, as the shipped backend does it -- no path, read-only, its sink kept so a
    // Save As writes it unchanged.
    core::Result<core::DocumentHandle> openBytes(const QByteArray& bytes, const QString& name,
                                                 const core::PasswordCallback& password, core::BytesOrigin origin) override
    {
        return openFrom(bytes, name, password, true, origin);
    }

    core::Result<core::DocumentHandle> openFrom(const QByteArray& bytes, const QString& path, const core::PasswordCallback&,
                                                bool fromBytes, core::BytesOrigin origin = core::BytesOrigin::Attachment)
    {
        auto entry = std::make_unique<Entry>();
        entry->bytes = bytes;
        auto sink = pdf::ops::MutationSinkImpl::open(
            std::string_view(entry->bytes.constData(), static_cast<std::size_t>(entry->bytes.size())));
        if (!sink)
            return sink.error();

        std::vector<core::Page> pages;
        std::vector<core::CosPageFacts> facts;
        int index = 0;
        for (const auto& walked : sink.value()->pages().pages) {
            core::PdfRect box{core::PdfPoint{0.0, 0.0}, core::PdfSize{612.0, 792.0}};
            if (walked.mediaBox) {
                const auto& b = *walked.mediaBox;
                box = core::PdfRect{core::PdfPoint{b[0], b[1]}, core::PdfSize{b[2] - b[0], b[3] - b[1]}};
            }
            core::Page page(index++, box);
            page.setRotation(walked.effectiveRotate());
            pages.push_back(page);
            facts.push_back(core::CosPageFacts{walked.effectiveRotate(), box.size});
        }
        entry->tree = core::PageTree(std::move(pages));
        // The first-party reader's repair report, as the shipped backend's PdfiumDocument produces it
        // (Stage 3 T8): a repaired file's first save must be a Save-As here too.
        if (auto opened = pdf::cos::openWithRepair(std::string_view(entry->bytes.constData(), static_cast<std::size_t>(entry->bytes.size()))))
            entry->repair = opened.value().report;
        entry->permissions = core::Permissions::assess(
            entry->tree, planted_.value_or(core::CosReading::Read), facts);
        planted_.reset();
        // S7 T2: as the shipped backend -- a page tree the walk noted anything about keeps its order.
        if (!sink.value()->pages().notes.empty())
            entry->permissions.setPageTreeDamaged(sink.value()->pages().notes.front().objectNumber);
        entry->id = fromBytes ? core::DocumentId::of(QString(), 0, entry->bytes)
                              : core::DocumentId::of(path, QFileInfo(path).lastModified().toMSecsSinceEpoch(), entry->bytes);   // the real time: SaveCoordinator compares it (T8)
        // S6 T11: the document-level files, off the same walk as the shipped backend's.
        entry->attachments = core::Attachments::fromReading(pdf::ops::EmbeddedFileReader::attachments(sink.value()->table()));
        // S6 T2 (D6-3): the annotations, from the same first-party walk as the shipped backend's.
        // There is no engine here, so no per-page agreement is assessed -- that half is
        // `tests/render/tst_annotreader.cpp`'s, where both readers are.
        entry->annotations = core::AnnotationStore::fromReading(
            pdf::ops::AnnotationReader::read(sink.value()->table(), sink.value()->pages()));
        if (plantedDisagreement_) {
            std::vector<std::vector<core::AnnotationFact>> engine = entry->annotations.listingFacts();
            const auto page = static_cast<std::size_t>(*plantedDisagreement_);
            if (page < engine.size() && !engine[page].empty()) engine[page].pop_back();
            else if (page < engine.size()) engine[page].push_back(core::AnnotationFact{});
            entry->permissions.assessAnnotations(engine, entry->annotations.listingFacts());
            plantedDisagreement_.reset();
        }
        // S7 T11 (D7-10): the outline, first-party, as the shipped backend reads it -- placed by this walk. There is no
        // engine here, so no agreement is assessed: that half is `tests/render/tst_outlinereader.cpp`'s (guide A-75).
        {
            const pdf::ops::ReferenceRepair::Ledger none;
            const pdf::ops::ReferenceRepair::View view(sink.value()->table(), none);
            pdf::ops::OutlineReader::Reading reading = pdf::ops::OutlineReader::read(view);
            std::map<long long, int> indexOf;
            for (std::size_t i = 0; i < sink.value()->pages().pages.size(); ++i)
                indexOf.emplace(sink.value()->pages().pages[i].number, static_cast<int>(i));
            pdf::ops::OutlineReader::resolve(reading, indexOf);
            entry->outline = std::move(reading.outline);
            if (reading.truncated)
                entry->outline.setStatus(core::Error{core::ErrorCode::PermissionDenied, QLatin1String("error.outline.readingsDisagree"),
                                                     QStringLiteral("truncated")});
            if (plantedOutline_)
                entry->outline.setStatus(core::Error{core::ErrorCode::PermissionDenied, QLatin1String("error.outline.readingsDisagree"),
                                                     QStringLiteral("planted")});
            plantedOutline_ = false;
            // S7 T12 (D7-10): the named destinations likewise, first-party, placed by the same walk -- no engine, so no
            // agreement (`tests/render/tst_destinations.cpp`'s half).
            const pdf::ops::DestinationReader::Reading destinations = pdf::ops::DestinationReader::read(view);
            entry->destinations = pdf::ops::DestinationReader::model(destinations, indexOf);
            if (destinations.truncated || plantedDestinations_)
                entry->destinations.setStatus(core::Error{core::ErrorCode::PermissionDenied,
                                                          QLatin1String("error.destination.readingsDisagree"),
                                                          QStringLiteral("planted")});
            plantedDestinations_ = false;
            // S7 T17 (D7-9): the layers, first-party -- the only reading there is.
            entry->layers = pdf::ops::LayerOps::read(sink.value()->table());
            // S7 T18 (D7-48): the tag tree, first-party -- the shipped backend's reading.
            entry->tags = pdf::ops::StructureOps::read(sink.value()->table());
            // S9 T3 (D9-2): the form, first-party. No engine here, so nothing to hold it to: `assess` is the shipped
            // backend's and `tst_formmodel`'s.
            entry->forms = core::FormModel::fromReading(pdf::ops::FormReader::read(sink.value()->table(), sink.value()->pages()));
            // S8 T5 (D8-8): the metadata, first-party -- the shipped backend's reading.
            entry->metadata = sink.value()->diskMetadata().metadata;
            entry->metadata.refusal.reset();
        }
        if (fromBytes)
            entry->permissions = core::Permissions::readOnly(origin == core::BytesOrigin::Assembly ? "error.edit.unsavedAssembly"
                                                                                               : "error.edit.attachmentCopy");
        if (entry->permissions.canEditPages() || fromBytes)
            entry->sink = std::move(sink).value();

        const core::DocumentHandle handle{next_++};
        entries_.emplace(handle.id, std::move(entry));
        return handle;
    }

    core::Status close(core::DocumentHandle handle) override
    {
        entries_.erase(handle.id);
        return {};
    }

    // S6 T11 (D6-17): the shipped backend's arrangement -- the sink's reading of the document as it stands, else a
    // table loaded for the call -- and the extract through `pdf/ops/AttachmentFiles`, the same write.
    const core::Attachments* attachments(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry ? &entry->attachments : nullptr;
    }
    core::Result<QByteArray> attachmentData(core::DocumentHandle handle, const core::AttachmentRef& attachment) override
    {
        auto* entry = findMutable(handle);
        if (entry == nullptr)
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.backend.unknownDocument"), QString()};
        if (entry->sink) return entry->sink->attachmentData(attachment);
        auto opened = pdf::cos::openWithRepair(std::string_view(entry->bytes.constData(), static_cast<std::size_t>(entry->bytes.size())));
        if (!opened) return opened.error();
        return pdf::ops::AttachmentFiles::read(opened.value().table, attachment);
    }
    core::Status extractAttachment(core::DocumentHandle handle, const core::AttachmentRef& attachment, const QString& path,
                                   bool overwrite) override
    {
        core::Result<QByteArray> bytes = attachmentData(handle, attachment);
        if (!bytes) return bytes.error();
        return pdf::ops::AttachmentFiles::write(bytes.value(), path, overwrite);
    }
    // S6 T14 (D6-18): the shipped backend's arrangement -- the sink's samples, the document as it stands now.
    core::Result<QByteArray> soundSamples(core::DocumentHandle handle, const core::AnnotationId& annotation) override
    {
        auto* entry = findMutable(handle);
        if (entry == nullptr)
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.backend.unknownDocument"), QString()};
        if (!entry->sink) return core::Error{core::ErrorCode::NotFound, QLatin1String("error.sound.noData"), annotation.toString()};
        return entry->sink->soundSamples(annotation);
    }
    // S6 T13 (D6-20): the shipped backend's arrangement -- `pdf/ops/FdfCodec` both ways, the bytes of an export's
    // FileAttachments from `attachmentData`, and the sink's own question for writability.
    core::Result<core::Fdf> readAnnotationExchange(const QString& path) override
    {
        return pdf::ops::FdfCodec::readFile(path);
    }
    core::Status writeAnnotationExchange(core::DocumentHandle handle, const core::Fdf& exchange, core::ExchangeFormat format,
                                         const QString& path, bool overwrite) override
    {
        core::Fdf carried = exchange;
        const core::Status filled = pdf::ops::FdfCodec::carryFiles(carried, [this, handle](const core::AnnotationId& id) {
            return attachmentData(handle, core::AttachmentRef::ofAnnotation(id));
        });
        if (!filled) return filled;
        const core::Status heard = pdf::ops::FdfCodec::carrySounds(carried, [this, handle](const core::AnnotationId& id) {
            return soundSamples(handle, id);
        });
        if (!heard) return heard;
        return pdf::ops::FdfCodec::writeFile(carried, format, path, overwrite);
    }
    core::Status annotationWritable(const core::Annotation& annotation) const override
    {
        return pdf::ops::MutationSinkImpl::canCreate(annotation);
    }
    // Stage 7 T5: the shipped backend's copy, over the file read here.
    core::Result<core::CopiedPages> copyPages(const QString& path, const std::vector<int>& pages) override
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.open.notFound"), path};
        const QByteArray bytes = file.readAll();
        return pdf::ops::ObjectGraphCopier::copyFile(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())),
                                                     pages);
    }
    core::Result<int> filePageCount(const QString& path) override
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.open.notFound"), path};
        const QByteArray bytes = file.readAll();
        return pdf::ops::ObjectGraphCopier::countFile(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    }
    core::Result<core::CopiedPages> blankPages(core::PdfSize size, int count) override
    {
        return pdf::ops::ObjectGraphCopier::blankPages(size, count);
    }
    // Stage 7 T15: the shipped backend's image page, and its sink's list.
    core::Result<core::CopiedPages> imagePage(const core::StampImage& image) override
    {
        return pdf::ops::ObjectGraphCopier::imagePage(image);
    }
    core::Result<std::vector<core::DecorationEntry>> decorations(core::DocumentHandle handle, core::DecorationKind kind) override
    {
        auto* entry = find(handle);
        if (entry == nullptr) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.backend.unknownDocument")};
        if (!entry->sink) return std::vector<core::DecorationEntry>{};
        return entry->sink->listDecorations(kind);
    }
    // Stage 7 T13: the shipped backend's path -- the copy, then the stamp's reading of it.
    core::Result<core::StampPage> stampPage(const QString& path, int page) override
    {
        auto copied = copyPages(path, {page});
        if (!copied) return copied.error();
        return pdf::ops::PageStamp::fromPayload(copied.value().graph);
    }
    // Stage 7 T7: the shipped backend's snapshot -- the sink's composed file, or the bytes opened -- through the same
    // assembler.
    core::Result<std::unique_ptr<core::AssemblySource>> assemblySource(core::DocumentHandle handle) override
    {
        auto* entry = find(handle);
        if (entry == nullptr) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.backend.unknownDocument")};
        QByteArray whole = entry->bytes;
        if (entry->sink) {
            auto composed = pdf::ops::RevisionWriter::compose(*entry->sink, entry->repair.requiresSaveAs());
            if (!composed) return composed.error();
            whole = composed.value().bytes;
        }
        auto source = pdf::ops::DocumentAssembler::Source::open(std::string(whole.constData(), static_cast<std::size_t>(whole.size())));
        if (!source) return source.error();
        return std::unique_ptr<core::AssemblySource>(std::move(source).value());
    }
    // Stage 8 T4: the shipped backend's copy source -- its refusal of readings that disagree, the sink's composed file or
    // the bytes opened, and the same rewriter.
    // Stage 8 T12: the shipped encoders.
    core::Result<std::unique_ptr<core::ImageFileWriter>> imageFileWriter(const QString& path, const core::ImageEncoding& encoding,
                                                                         bool overwrite) override
    {
        return pdf::ops::ImageWriter::open(path, encoding, overwrite);
    }
    core::Result<qint64> writeFlowFiles(const core::FlowFiles& files, const QString& path, bool overwrite) override
    {
        return pdf::ops::ExportOps::writeFlowFiles(files, path, overwrite);
    }
    core::Result<qint64> convertThroughOffice(core::RewriteSource& source, const core::OfficeConversion& convert, const QString& path,
                                              bool overwrite) override
    {
        return pdf::ops::ExportOps::convertThroughOffice(source, convert, path, overwrite);
    }
    // Stage 8 guide I-35: and its stamp -- the date composed beside the unsaved update, the producer handed to the source.
    core::Result<std::unique_ptr<core::RewriteSource>> rewriteSource(core::DocumentHandle handle, const core::CopyStamp& stamp = {}) override
    {
        auto* entry = find(handle);
        if (entry == nullptr) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.backend.unknownDocument")};
        if (entry->permissions.readingsDisagree())
            return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.rewrite.readingsDisagree"),
                               QLatin1String(entry->permissions.refusalKey())};
        QByteArray whole = entry->bytes;
        if (entry->sink) {
            entry->sink->setModified(stamp.modified);
            auto composed = pdf::ops::RevisionWriter::compose(*entry->sink, entry->repair.requiresSaveAs());
            entry->sink->setModified(std::nullopt);
            if (!composed) return composed.error();
            whole = composed.value().bytes;
        }
        auto source = pdf::ops::DocumentRewriter::Source::open(std::string(whole.constData(), static_cast<std::size_t>(whole.size())),
                                                              {}, stamp.producer);
        if (!source) return source.error();
        return std::unique_ptr<core::RewriteSource>(std::move(source).value());
    }
    // Stage 7 T10: the shipped backend's merge.
    core::Result<core::MergedDocument> mergeFiles(const std::vector<core::MergeInput>& inputs, const core::MergeOptions& options,
                                                  const core::MergeProgress& progress) override
    {
        return pdf::ops::DocumentMerger::mergeFiles(inputs, options, progress);
    }
    // Stage 7 T11: no engine, so no structure tree is read here (that is `tests/render/tst_outlinegenerate.cpp`'s); the
    // bookmark files and the contents page are the shipped backend's own code.
    core::Status structureHeadings(core::DocumentHandle, int, const std::vector<core::TagHeading>&, std::vector<core::HeadingLine>&) override
    {
        return core::notImplementedError(core::BackendInterface::DocumentBackend, "structureHeadings");
    }
    core::Result<std::vector<core::OutlineItem>> readOutlineExchange(const QString& path, int pageCount, const QString& key) override
    {
        return pdf::ops::OutlineFiles::read(path, pageCount, key);
    }
    core::Status writeOutlineExchange(const std::vector<core::OutlineItem>& items, core::OutlineFormat format, const QString& path,
                                      bool overwrite) override
    {
        return pdf::ops::OutlineFiles::write(items, format, path, overwrite);
    }
    core::Result<core::CopiedPages> tableOfContents(const core::TableOfContents& toc) override
    {
        return pdf::ops::ObjectGraphCopier::tableOfContents(toc);
    }
    const core::PageTree* pages(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry ? &entry->tree : nullptr;
    }
    const core::RepairReport* repairReport(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry ? &entry->repair : nullptr;
    }
    const core::Permissions* permissions(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry ? &entry->permissions : nullptr;
    }
    const core::DocumentId* documentId(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry ? &entry->id : nullptr;
    }
    // Stage 7 guide I-11: as the shipped backend does it.
    core::Status assumeIdentity(core::DocumentHandle handle, const core::DocumentId& identity) override
    {
        auto* entry = findMutable(handle);
        if (entry == nullptr) return core::Error{core::ErrorCode::NotFound, QLatin1String("error.open.notFound"), identity.path};
        entry->id = identity;
        return core::Status{};
    }
    // S4 T4 (D4-3, D4-4). This double reads no file, so it carries EMPTY models rather than null:
    // null means *not a handle of mine*, and empty means *this document has none*, which is the
    // distinction `core/backend.h` asks callers to make. A case that needs an outline fills these.
    // S7 T11: a document this double opened carries its first-party outline; any other handle the empty one.
    const core::Outline* outline(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry ? &entry->outline : &outline_;
    }
    // S7 T12: and its first-party named destinations.
    const core::Destinations* destinations(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry ? &entry->destinations : &destinations_;
    }
    // S8 T5: the shipped backend's arrangement -- the disk's metadata, read at open and again at every adopt.
    const core::Metadata* metadata(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry != nullptr ? &entry->metadata : nullptr;
    }
    // S7 T17: the layers as read at open; and a view composed as the shipped backend composes it -- over the newest
    // revision and the last update shown -- with no engine to hand it to. `shownView()` is that section.
    // S7 T18: the tag tree as read at open; no engine, so no marked content is measured here (that is
    // `tests/render/tst_tagsengine.cpp`'s); the export is the shipped backend's own code.
    const core::TagTree* tags(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry ? &entry->tags : nullptr;
    }
    // S9 T3: the form as read at open.
    const core::FormModel* forms(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry ? &entry->forms : nullptr;
    }
    core::Status markedContentBoxes(core::DocumentHandle, int, std::vector<core::MarkedContentBox>&) override
    {
        return core::notImplementedError(core::BackendInterface::DocumentBackend, "markedContentBoxes");
    }
    core::Status writeTagExport(const core::TagTree& tree, core::TagExportFormat format, const QString& path, bool overwrite) override
    {
        return pdf::ops::StructureOps::writeExport(tree, format, path, overwrite);
    }
    const core::LayerTree* layers(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry ? &entry->layers : nullptr;
    }
    core::Status showLayers(core::DocumentHandle handle, const std::vector<core::LayerId>& hidden) override
    {
        auto* entry = findMutable(handle);
        if (entry == nullptr)
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.backend.unknownDocument"), QString()};
        std::vector<long long> numbers;
        for (const core::LayerId& id : hidden) {
            if (!id.isCreated()) numbers.push_back(id.object);
            else if (entry->sink) {
                if (const std::optional<long long> number = entry->sink->layerNumber(id)) numbers.push_back(*number);
            }
        }
        std::string composed(entry->bytes.constData(), static_cast<std::size_t>(entry->bytes.size()));
        composed.append(entry->shown.constData(), static_cast<std::size_t>(entry->shown.size()));
        auto view = pdf::ops::LayerOps::viewSection(composed, numbers, true, entry->shown.isEmpty());
        if (!view) return view.error();
        entry->view = std::move(view.value().bytes);
        entry->offScreen = std::move(view.value().offScreen);
        ++layerViews_;
        return {};
    }
    // S8 guide I-01: of the view `showLayers` composed -- never of the file's own, which no engine here draws.
    std::vector<core::AnnotationPlacement> annotationsOffScreen(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry ? entry->offScreen : std::vector<core::AnnotationPlacement>{};
    }
    QByteArray shownView(core::DocumentHandle handle) const
    {
        const auto* entry = find(handle);
        return entry ? entry->view : QByteArray();
    }
    int layerViews() const noexcept { return layerViews_; }

    // S4 T10 (D4-12): empty, which is the ordinary answer -- almost no document carries one.
    const core::PageTransitions* pageTransitions(core::DocumentHandle) const override
    {
        return &transitions_;
    }

    const core::AnnotationStore* annotations(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry ? &entry->annotations : nullptr;
    }

    // S4 T12 (D4-14): this fake has no engine and therefore no objects to bound. An explicit
    // not-implemented, never an empty rectangle -- `core/backend.h`'s rule, and the difference
    // between *this build does not do that* and *the page is blank*, which `FitPolicy` treats
    // differently only because the two are distinguishable here.
    core::Result<core::PdfRect> contentBox(core::DocumentHandle, int) override
    {
        return core::notImplementedError(core::BackendInterface::DocumentBackend, "contentBox");
    }
    // S5 T9: no staged open -- this fake opens in one call, and nothing that drives pieces uses it.
    core::Result<core::OpenProgress> beginOpen(const QString&, const core::PasswordCallback&) override
    {
        return core::notImplementedError(core::BackendInterface::DocumentBackend, "beginOpen");
    }
    core::Result<core::OpenProgress> continueOpen(core::OpeningId) override
    {
        return core::notImplementedError(core::BackendInterface::DocumentBackend, "continueOpen");
    }
    void abandonOpen(core::OpeningId) override {}
    // S5 T8 (D5-12): no engine, so no annotations or attachments to read -- said, never an empty list.
    core::Status searchUnits(core::DocumentHandle, int, std::vector<core::text::SearchUnit>&) override
    {
        return core::notImplementedError(core::BackendInterface::DocumentBackend, "searchUnits");
    }
    core::Status pageGeometry(core::DocumentHandle, int, core::PageGeometry&) override
    {
        return core::notImplementedError(core::BackendInterface::DocumentBackend, "pageGeometry");
    }

    core::Outline outline_;
    core::Destinations destinations_;
    int layerViews_ = 0;   // S7 T17
    core::PageTransitions transitions_;


    // Stage 3 T8: the same `pdf/ops/RevisionWriter` the shipped backend calls, so a round trip through
    // this backend exercises the real write, re-read and adopt -- everything but the engine.
    // S7 T6: and the rewrite, as the shipped backend makes it -- the composed file kept for the adopt (D7-29).
    core::Status writeRevision(core::DocumentHandle handle, const QString& temporaryPath, core::SaveForm form,
                               const std::optional<QDateTime>& modified = std::nullopt) override
    {
        if (failWrite_)
            return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.save.writeFailed"), temporaryPath};
        auto* entry = findMutable(handle);
        if (entry == nullptr || !entry->sink)
            return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.save.notEditable"), QString()};
        entry->rewrittenFrom.reset();
        lastForm_ = form;
        lastModified_ = modified;
        // S8 T5 (D8-9): the shipped backend's arrangement -- this save's date, for this compose only.
        entry->sink->setModified(modified);
        struct Undated {
            pdf::ops::MutationSinkImpl& sink;
            ~Undated() { sink.setModified(std::nullopt); }
        } undated{*entry->sink};
        if (form == core::SaveForm::Append)
            return pdf::ops::RevisionWriter::write(*entry->sink, entry->repair.requiresSaveAs(), temporaryPath);
        std::string before;
        if (core::Status rewritten = pdf::ops::RevisionWriter::rewrite(*entry->sink, entry->repair.requiresSaveAs(),
                                                                       temporaryPath, before); !rewritten)
            return rewritten;
        entry->rewrittenFrom = std::move(before);
        return core::Status{};
    }
    int signatureCount(core::DocumentHandle handle) const override
    {
        const auto* entry = find(handle);
        return entry != nullptr && entry->sink ? pdf::ops::SignatureFields::count(entry->sink->table()) : 0;
    }
    std::optional<core::SaveForm> lastSaveForm() const { return lastForm_; }
    // S8 T5: the date the last `writeRevision` was handed.
    std::optional<QDateTime> lastModified() const { return lastModified_; }

    core::Status adoptRevision(core::DocumentHandle handle, const QString& path) override
    {
        if (failAdopt_)
            return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.save.adoptFailed"), path};
        auto* entry = findMutable(handle);
        if (entry == nullptr || !entry->sink)
            return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.save.notEditable"), QString()};
        std::optional<std::string> before = std::move(entry->rewrittenFrom);
        entry->rewrittenFrom.reset();
        auto adopted = before ? pdf::ops::RevisionWriter::adoptRewrite(*entry->sink, path, std::move(*before))
                              : pdf::ops::RevisionWriter::adopt(*entry->sink, path);
        if (!adopted)
            return adopted.error();
        entry->bytes = std::move(adopted.value().bytes);
        entry->repair = adopted.value().report;
        entry->id = core::DocumentId::of(path, QFileInfo(path).lastModified().toMSecsSinceEpoch(), entry->bytes);
        entry->metadata = entry->sink->diskMetadata().metadata;   // S8 T5: as the save wrote it
        ++adoptions_;
        return core::Status{};
    }

    // Stage 6 T4 (D6-2): the shipped backend's compose and verify -- `pdf/ops/RevisionWriter`, the same
    // calls -- with no engine to hand the result to. What WOULD be drawn is kept: `shownUpdate()` is the
    // update after the newest revision on disk, so a headless case can compare it with what Save writes.
    core::Status showEdits(core::DocumentHandle handle, const std::vector<core::DocumentHandle>&) override
    {
        auto* entry = findMutable(handle);
        if (entry == nullptr)
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.backend.unknownDocument"), QString()};
        ++shows_;
        if (!entry->sink) {
            entry->shown = QByteArray();
            return {};
        }
        const auto notShown = [](const core::Error& error) {
            return core::Error{error.code, QLatin1String("error.edit.notShown"), QString(error.messageKey)};
        };
        // S7 T4: the shipped backend's split -- the update composed here, the verify of it against the seam as it
        // stands now -- with the verify run at once, or (`deferVerifies`) only when `settleEdits` asks, which is the
        // shipped backend's order with no thread: the headless way to reach a refusal that comes after the run.
        auto composed = pdf::ops::RevisionWriter::composeUpdate(*entry->sink, entry->repair.requiresSaveAs());
        if (!composed) return notShown(composed.error());
        auto verify = [sink = entry->sink.get(), update = composed.value().update,
                       fault = pdf::ops::RevisionWriter::composeFault()] {
            return pdf::ops::RevisionWriter::verifyUpdate(sink->bytes(), update, *sink, fault);
        };
        if (deferVerifies_) {
            entry->pending = std::move(verify);
            entry->pendingUpdate = composed.value().update;
            return {};
        }
        if (const core::Status verified = verify(); !verified)
            return notShown(verified.error());
        entry->shown = composed.value().update;
        return {};
    }
    core::Status settleEdits(core::DocumentHandle handle) override
    {
        auto* entry = findMutable(handle);
        if (entry == nullptr || !entry->pending) return {};
        ++settles_;
        const core::Status verified = entry->pending();
        entry->pending = {};
        if (!verified)
            return core::Error{verified.error().code, QLatin1String("error.edit.notShown"), QString(verified.error().messageKey)};
        entry->shown = entry->pendingUpdate;
        return {};
    }
    void setEditsSettled(core::DocumentHandle, std::function<void()>) override {}
    // S7 T4: whether a verify waits for `settleEdits` -- and whether one does now.
    void deferVerifies(bool defer) { deferVerifies_ = defer; }
    bool verifyPending(core::DocumentHandle handle) const
    {
        const auto* entry = find(handle);
        return entry != nullptr && static_cast<bool>(entry->pending);
    }
    int settles() const { return settles_; }
    QByteArray shownUpdate(core::DocumentHandle handle) const
    {
        const auto* entry = find(handle);
        return entry ? entry->shown : QByteArray();
    }
    int shows() const { return shows_; }

    // Test seams for `tst_savecoordinator`: make the next write or adopt fail, as a backend can.
    void failNextWrites(bool fail) { failWrite_ = fail; }
    void failNextAdopts(bool fail) { failAdopt_ = fail; }
    int adoptions() const { return adoptions_; }

    core::MutationSink* mutationSink(core::DocumentHandle handle) override
    {
        return sinkFor(handle);
    }
    // The concrete sink, for a case that inspects its delta.
    pdf::ops::MutationSinkImpl* sinkFor(core::DocumentHandle handle)
    {
        const auto found = entries_.find(handle.id);
        return found == entries_.end() ? nullptr : found->second->sink.get();
    }

    core::IPageRasterizer* rasterizer(core::DocumentHandle) override { return nullptr; }
    core::ITextExtractor* textExtractor(core::DocumentHandle) override { return nullptr; }
    core::ISigner* signer(core::DocumentHandle) override { return nullptr; }
    core::IOcrEngine* ocrEngine() override { return nullptr; }
    core::IIndexer* indexer() override { return nullptr; }

private:
    static core::Metadata refusedMetadata()
    {
        core::Metadata metadata;
        metadata.refusal = core::Error{core::ErrorCode::PermissionDenied, QLatin1String("error.edit.encrypted"), QString()};
        return metadata;
    }
    struct Entry {
        core::AnnotationStore annotations;     // S6 T2
        core::Attachments attachments;         // S6 T11
        core::Outline outline;                 // S7 T11
        core::Destinations destinations;       // S7 T12
        core::Metadata metadata = refusedMetadata();       // S8 T5
        core::TagTree tags = core::TagTree::refused(
            core::Error{core::ErrorCode::PermissionDenied, QLatin1String("error.edit.encrypted"), QString()});   // S7 T18
        core::FormModel forms = core::FormModel::fromEngine(
            {}, 0, core::Error{core::ErrorCode::PermissionDenied, QLatin1String("error.edit.encrypted"), QString()});   // S9 T3
        core::LayerTree layers = core::LayerTree::refused(
            core::Error{core::ErrorCode::PermissionDenied, QLatin1String("error.edit.encrypted"), QString()});   // S7 T17
        QByteArray view;                       // S7 T17: the view section the last `showLayers` composed
        std::vector<core::AnnotationPlacement> offScreen;   // S8 guide I-01: and what it hides
        QByteArray bytes;
        core::PageTree tree;
        core::RepairReport repair;
        core::Permissions permissions;
        core::DocumentId id;
        std::unique_ptr<pdf::ops::MutationSinkImpl> sink;
        std::optional<std::string> rewrittenFrom;   // S7 T6: until the adopt
        QByteArray shown;                      // S6 T4: the update the last `showEdits` composed
        std::function<core::Status()> pending; // S7 T4: a verify `settleEdits` has not run yet
        QByteArray pendingUpdate;              // ... and the update it would show
    };
    Entry* findMutable(core::DocumentHandle handle)
    {
        const auto found = entries_.find(handle.id);
        return found == entries_.end() ? nullptr : found->second.get();
    }
    const Entry* find(core::DocumentHandle handle) const
    {
        const auto found = entries_.find(handle.id);
        return found == entries_.end() ? nullptr : found->second.get();
    }
    std::map<std::uint64_t, std::unique_ptr<Entry>> entries_;
    std::uint64_t next_ = 1;
    std::optional<core::CosReading> planted_;
    std::optional<int> plantedDisagreement_;
    bool plantedOutline_ = false;
    bool plantedDestinations_ = false;
    bool failWrite_ = false;
    std::optional<core::SaveForm> lastForm_;   // S7 T6: what the last `writeRevision` was asked for
    std::optional<QDateTime> lastModified_;    // S8 T5: and the date it was handed
    bool failAdopt_ = false;
    int adoptions_ = 0;
    int shows_ = 0;
    int settles_ = 0;
    bool deferVerifies_ = false;
};

} // namespace rawpage::tests

#endif // RAWPAGE_TESTS_UNIT_COSBACKEND_H
