// A `core::IDocumentBackend` for the widget suite. Stage 2 T9.
//
// WHY A FAKE RATHER THAN THE REAL ONE, and it is not a convenience. `tests/ui` links
// `rawpage_core` and `rawpage_ui` and nothing else (D1-4); the real backend lives in
// `rawpage_pdfium`, which this target must not link for the same reason `tests/unit` must not.
// More importantly, **guide case A-47 is about the SHELL'S POLICY, not about PDFium**: the claim
// is that `openFiles()` asks the backend rather than the filename. A fake is what lets a case
// decide, precisely and without a real PDF, whether the shell consulted it at all.
//
// It records every path it was asked about, which is the half that makes the assertion possible:
// "the file was refused" and "the backend was never asked" look identical from outside, and only
// the second is the bug A-47 exists to catch.

#ifndef RAWPAGE_TESTS_UI_FAKEBACKEND_H
#define RAWPAGE_TESTS_UI_FAKEBACKEND_H

#include "core/doc/AnnotationStore.h"
#include "core/doc/Attachments.h"
#include "core/doc/Destinations.h"
#include "core/doc/Fdf.h"
#include "core/doc/FormModel.h"
#include "core/doc/LayerTree.h"
#include "core/doc/Metadata.h"
#include "core/doc/PageTransitions.h"
#include "core/doc/XfdfCodec.h"
#include "core/doc/Outline.h"
#include "core/doc/OutlineExchange.h"
#include "core/doc/OutlineGenerator.h"
#include "core/doc/TableOfContents.h"
#include "core/doc/TagTree.h"
#include "core/doc/CopiedPages.h"
#include "core/doc/HeaderFooter.h"
#include "core/backend.h"
#include "core/doc/Page.h"
#include "core/doc/PageTree.h"
#include "core/doc/DocumentId.h"
#include "core/doc/Permissions.h"
#include "core/doc/RepairReport.h"
#include "core/text/SearchUnit.h"

#include <QDateTime>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QString>
#include <QStringList>

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace rawpage::uitest {

// Stage 3 T10: a sink that accepts every rotation and records the last one per page. What it wrote is
// `tests/unit`'s and `tests/render`'s to judge; the widget suite needs a document it may edit.
class FakeSink final : public core::MutationSink {
public:
    core::Status setPageRotation(int pageIndex, int degrees) override
    {
        rotations[pageIndex] = ((degrees % 360) + 360) % 360;
        ++calls;
        return {};
    }
    // Stage 6 T3: accepted and counted, as a rotation is. What the real sink writes is `tests/unit`'s.
    core::Status insertAnnotations(const std::vector<core::AnnotationPlacement>& at,
                                   const std::vector<core::Annotation>&) override
    {
        annotationInserts += static_cast<int>(at.size());
        ++calls;
        return {};
    }
    core::Status removeAnnotations(const std::vector<core::AnnotationPlacement>& at) override
    {
        annotationRemovals += static_cast<int>(at.size());
        ++calls;
        return {};
    }
    // Stage 6 T5: an edit, accepted and counted -- the last one kept, for a case that asks what it was.
    core::Status replaceAnnotations(const std::vector<core::Annotation>&, const std::vector<core::Annotation>& after) override
    {
        annotationEdits += static_cast<int>(after.size());
        lastEdit = after;
        ++calls;
        return {};
    }
    // Stage 6 T11: the attachment intents, accepted and counted -- the keys kept, for a case that asks.
    core::Status insertAttachments(const std::vector<core::DocumentAttachment>& files) override
    {
        for (const core::DocumentAttachment& file : files) attachmentInserts.push_back(file.key);
        ++calls;
        return {};
    }
    core::Status removeAttachments(const std::vector<QString>& keys) override
    {
        for (const QString& key : keys) attachmentRemovals.push_back(key);
        ++calls;
        return {};
    }
    // Stage 7 T2: the page intents, accepted and counted. A duplicate's labels are empty, as a document with
    // no /PageLabels gives them.
    core::Result<core::PageCommandReport> reorderPages(const core::PageMap&) override
    {
        ++pageCommands;
        ++calls;
        return core::PageCommandReport{};
    }
    core::Result<core::PageCommandReport> removePages(const std::vector<int>&, const QString&) override
    {
        ++pageCommands;
        ++calls;
        return core::PageCommandReport{};
    }
    core::Status restorePages(const std::vector<int>&, const QString&) override
    {
        ++pageCommands;
        ++calls;
        return {};
    }
    core::Result<core::DuplicatedPages> duplicatePages(const std::vector<int>& pages, const QString&,
                                                       const std::vector<std::vector<core::AnnotationCopy>>&) override
    {
        ++pageCommands;
        ++calls;
        core::DuplicatedPages out;
        out.labels.resize(pages.size());
        return out;
    }
    // Stage 7 T5: an insert or a replace of `insertedCount` letter-size pages with no annotation, counted.
    // S7 T8: a payload `FakeAssemblySource::copy` made says how many pages it holds, and those are inserted.
    core::Result<core::InsertedPages> insertPages(int at, const QString&, const QByteArray& graph) override
    {
        ++pageCommands;
        ++calls;
        insertedGraphs.push_back(graph);
        insertedAt.push_back(at);
        const QByteArray marker("%PDF-1.7 fake pages ");
        if (graph.startsWith(marker)) {
            const int held = graph.mid(marker.size()).split(' ').value(0).toInt();
            if (held > 0) {
                const int kept = insertedCount;
                insertedCount = held;
                core::InsertedPages out = insertedPages();
                insertedCount = kept;
                return out;
            }
        }
        return insertedPages();
    }
    std::vector<QByteArray> insertedGraphs;
    std::vector<int> insertedAt;   // where each insert landed, as the document counted before it
    core::Result<core::InsertedPages> replacePages(const std::vector<int>&, const QString&, const QByteArray&) override
    {
        ++pageCommands;
        ++calls;
        return insertedPages();
    }
    core::Status restoreReplacedPages(const std::vector<int>&, const QString&) override
    {
        ++pageCommands;
        ++calls;
        return {};
    }
    // Stage 7 T9: boxes, wrappers, labels and thumbnails, accepted and recorded -- the last of each, by page, for a case
    // that asks; a label command answers every page's label as its number in the style asked, a crude stand-in that
    // keeps a page's label a string a person could read.
    core::Status setPageBoxes(const std::vector<int>& pages, const std::vector<core::PageBoxes>& boxes, const QString& key) override
    {
        ++pageCommands;
        ++calls;
        std::vector<std::pair<int, std::optional<core::PageBoxes>>> before;
        for (std::size_t i = 0; i < pages.size(); ++i) {
            const auto found = pageBoxes.find(pages[i]);
            before.emplace_back(pages[i], found == pageBoxes.end() ? std::nullopt : std::optional<core::PageBoxes>(found->second));
            pageBoxes.insert_or_assign(pages[i], boxes[i]);
        }
        boxStash.insert_or_assign(key, std::move(before));
        return {};
    }
    core::Status restorePageBoxes(const std::vector<int>&, const QString& key) override
    {
        ++pageCommands;
        ++calls;
        const auto found = boxStash.find(key);
        if (found == boxStash.end()) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.command.malformed"), QString()};
        for (const auto& [page, boxes] : found->second) {
            if (boxes) pageBoxes.insert_or_assign(page, *boxes);
            else pageBoxes.erase(page);
        }
        boxStash.erase(found);
        return {};
    }
    core::Status wrapPageContents(const std::vector<int>& pages, const std::vector<core::PageContentWrap>&, const QString&) override
    {
        ++pageCommands;
        ++calls;
        wrapped += static_cast<int>(pages.size());
        return {};
    }
    core::Status unwrapPageContents(const std::vector<int>& pages, const QString&) override
    {
        ++pageCommands;
        ++calls;
        wrapped -= static_cast<int>(pages.size());
        return {};
    }
    // Stage 7 T14: each key's pages and kind, as the real sink keeps them by mark -- so a remove finds what an apply added.
    core::Status addPageDecorations(const std::vector<int>& pages, const std::vector<core::PageDecoration>& decorations,
                                    const QString& key) override
    {
        ++calls;
        if (decorations.size() != pages.size() || decorationPages.count(key) != 0)
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.command.malformed"), QString()};
        decorationPages.emplace(key, pages);
        decorationKinds.emplace(key, decorations.empty() ? core::DecorationKind::HeaderFooter : decorations.front().kind);
        if (!decorations.empty() && decorations.front().watermark) decorationSpecs.insert_or_assign(key, decorations.front().watermark->spec);
        lastDecorations = decorations;
        return {};
    }
    // S7 T15: what `IDocumentBackend::decorations` lists -- each key of the kind, its pages and the spec it recorded.
    std::map<QString, QJsonObject> decorationSpecs;
    std::vector<core::DecorationEntry> listDecorations(core::DecorationKind kind) const
    {
        std::vector<core::DecorationEntry> out;
        for (const auto& [id, pages] : decorationPages) {
            if (decorationKinds.at(id) != kind) continue;
            const auto spec = decorationSpecs.find(id);
            out.push_back(core::DecorationEntry{id, kind, pages, spec != decorationSpecs.end() ? spec->second : QJsonObject()});
        }
        return out;
    }
    core::Status removePageDecorations(const std::vector<int>&, const QString& key) override
    {
        ++calls;
        if (decorationPages.erase(key) == 0)
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.command.malformed"), QString()};
        decorationKinds.erase(key);
        return {};
    }
    core::Result<std::vector<int>> takeDecorations(core::DecorationKind kind, const QString& key, const std::vector<QString>& only) override
    {
        ++calls;
        std::set<int> pages;
        std::map<QString, std::vector<int>> taken;
        for (auto it = decorationPages.begin(); it != decorationPages.end();) {
            if (decorationKinds.at(it->first) != kind
                || (!only.empty() && std::find(only.begin(), only.end(), it->first) == only.end())) {
                ++it;
                continue;
            }
            pages.insert(it->second.begin(), it->second.end());
            taken.emplace(it->first, it->second);
            decorationKinds.erase(it->first);
            it = decorationPages.erase(it);
        }
        if (!taken.empty()) decorationStash.emplace(key, std::pair{kind, std::move(taken)});
        return std::vector<int>(pages.begin(), pages.end());
    }
    core::Status restoreDecorations(const QString& key) override
    {
        ++calls;
        const auto found = decorationStash.find(key);
        if (found == decorationStash.end())
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.command.malformed"), QString()};
        for (const auto& [id, pages] : found->second.second) {
            decorationPages.emplace(id, pages);
            decorationKinds.emplace(id, found->second.first);
        }
        decorationStash.erase(found);
        return {};
    }
    core::Result<std::vector<QString>> setPageLabels(const std::vector<int>& pages, const std::vector<core::PageLabelSpec>& labels,
                                                     const QString& key) override
    {
        ++pageCommands;
        ++calls;
        labelStash.insert_or_assign(key, shownLabels);
        if (shownLabels.size() < static_cast<std::size_t>(labelPageCount)) shownLabels.resize(static_cast<std::size_t>(labelPageCount));
        if (!pages.empty() && shownLabels.size() <= static_cast<std::size_t>(pages.back()))
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.pdf.pageOutOfRange"), QString()};
        for (std::size_t i = 0; i < pages.size(); ++i)
            shownLabels[static_cast<std::size_t>(pages[i])] = labels[i].prefix + QString::number(labels[i].value);
        return shownLabels;
    }
    core::Result<std::vector<QString>> restorePageLabels(const QString& key) override
    {
        ++pageCommands;
        ++calls;
        const auto found = labelStash.find(key);
        if (found == labelStash.end()) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.command.malformed"), QString()};
        shownLabels = found->second;
        labelStash.erase(found);
        std::vector<QString> out = shownLabels;
        out.resize(static_cast<std::size_t>(labelPageCount));
        return out;
    }
    core::Status setPageThumbnails(const std::vector<int>& pages, const std::vector<core::PageThumbnail>& thumbnails, const QString&) override
    {
        ++pageCommands;
        ++calls;
        for (std::size_t i = 0; i < pages.size(); ++i) thumbnailsSet.insert_or_assign(pages[i], thumbnails[i]);
        return {};
    }
    core::Status restorePageThumbnails(const std::vector<int>& pages, const QString&) override
    {
        ++pageCommands;
        ++calls;
        for (const int page : pages) thumbnailsSet.erase(page);
        return {};
    }
    // Stage 7 T11: the outline as last handed -- what a case reads back -- and how many times; `refuseOutline` refuses.
    core::Status setOutline(const core::Outline& outline) override
    {
        ++calls;
        ++outlineCommands;
        if (refuseOutline) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.test.unexpected"), QString()};
        outlineSet = outline;
        return {};
    }
    core::Outline outlineSet;
    int outlineCommands = 0;
    bool refuseOutline = false;
    // Stage 7 T12: the named destinations as last handed, and how many times.
    core::Status setDestinations(const core::Destinations& destinations) override
    {
        ++calls;
        ++destinationCommands;
        destinationsSet = destinations;
        return {};
    }
    core::Destinations destinationsSet;
    int destinationCommands = 0;
    // Stage 7 T17: the layers as last handed, and how many times; `refuseLayers` refuses as a sink would.
    core::Status setLayers(const core::LayerTree& layers) override
    {
        ++calls;
        ++layerCommands;
        if (refuseLayers) return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.layer.notWritten"), QString()};
        layersSet = layers;
        return {};
    }
    core::LayerTree layersSet;
    int layerCommands = 0;
    // Stage 7 T18: the tag tree as last handed, and how many times; `refuseStructure` refuses as a sink would.
    core::Status setStructure(const core::TagTree& tags) override
    {
        ++calls;
        ++structureCommands;
        if (refuseStructure) return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.tag.notWritten"), QString()};
        structureSet = tags;
        return {};
    }
    core::TagTree structureSet;
    int structureCommands = 0;
    bool refuseStructure = false;
    // Stage 8 T5: the metadata as last handed, and how many times; `refuseMetadata` refuses as a sink would.
    core::Status setMetadata(const core::Metadata& metadata) override
    {
        ++calls;
        ++metadataCommands;
        if (refuseMetadata) return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.metadata.notWritten"), QString()};
        metadataSet = metadata;
        return {};
    }
    core::Metadata metadataSet;
    int metadataCommands = 0;
    bool refuseMetadata = false;
    // Stage 9 T5: the fields as last handed, and how many times; `refuseFields` refuses as a sink would.
    core::Status setFieldValues(const std::vector<core::FormField>& fields) override
    {
        ++calls;
        ++fieldCommands;
        if (refuseFields) return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.form.notWritten"), QString()};
        fieldsSet = fields;
        return {};
    }
    std::vector<core::FormField> fieldsSet;
    int fieldCommands = 0;
    bool refuseFields = false;
    // Stage 9 T9: the open action as last handed.
    core::Status setFormClearsOnOpen(bool clear) override
    {
        ++calls;
        if (refuseFields) return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.form.notWritten"), QString()};
        clearsOnOpen = clear;
        return {};
    }
    std::optional<bool> clearsOnOpen;
    bool refuseLayers = false;
    std::map<int, core::PageBoxes> pageBoxes;
    std::map<QString, std::vector<std::pair<int, std::optional<core::PageBoxes>>>> boxStash;
    int wrapped = 0;
    // Stage 7 T14.
    std::map<QString, std::vector<int>> decorationPages;
    std::map<QString, core::DecorationKind> decorationKinds;
    std::map<QString, std::pair<core::DecorationKind, std::map<QString, std::vector<int>>>> decorationStash;
    std::vector<core::PageDecoration> lastDecorations;
    std::vector<QString> shownLabels;
    std::map<QString, std::vector<QString>> labelStash;
    int labelPageCount = 0;   // the document's page count, for a label command's answer
    std::map<int, core::PageThumbnail> thumbnailsSet;
    core::InsertedPages insertedPages() const
    {
        core::InsertedPages out;
        for (int i = 0; i < insertedCount; ++i) {
            out.pages.emplace_back(i, core::PdfRect{core::PdfPoint{0.0, 0.0}, core::PdfSize{612.0, 792.0}});
            out.listings.emplace_back();
        }
        return out;
    }
    int insertedCount = 1;
    int pageCommands = 0;
    std::vector<QString> attachmentInserts;
    std::vector<QString> attachmentRemovals;
    std::map<int, int> rotations;
    int annotationInserts = 0;
    int annotationRemovals = 0;
    int annotationEdits = 0;
    std::vector<core::Annotation> lastEdit;
    int calls = 0;
};

class FakeBackend final : public core::IDocumentBackend {
public:
    // STAGE 3 T10 -- EDITING. Off by default, which keeps every Stage 2 case's document read-only exactly
    // as before. On, a document is assessed as the first-party reader would assess `editableReading`
    // (`Read` edits; `Encrypted` refuses by key, as the shipped backend refuses the encrypted corpus),
    // takes its identity from the file on disk, and saves by writing the opened bytes plus a marker line.
    bool editable = false;
    core::CosReading editableReading = core::CosReading::Read;
    bool failWrites = false;     // a save's write step fails by key -- `IoFailure`, THE PLACE (Save-As is offered)
    bool failVerify = false;     // the composed bytes fail their own re-read -- `Corrupted`, OUR BYTES (refused)
    int writes = 0;
    std::vector<core::SaveForm> writtenForms; // S7 T6: each `writeRevision`'s form, in order (named so S9 T3)
    std::vector<std::optional<QDateTime>> dates;   // S8 T5: and the date each was handed
    std::map<std::uint64_t, int> signatures;  // S7 T6: what `signatureCount` answers, by handle; 0 when absent
    int signatureCount(core::DocumentHandle handle) const override
    {
        const auto found = signatures.find(handle.id);
        return found == signatures.end() ? 0 : found->second;
    }
    int adoptions = 0;
    bool failShows = false;      // S6 T4: `showEdits` refuses
    std::vector<std::vector<core::DocumentHandle>> shows;   // S6 T4: every `showEdits`, document first

    // What to answer for a given path. The default opens everything, so a harness that does not
    // care about opening writes nothing; a case that does sets this.
    std::function<bool(const QString&)> accepts = [](const QString&) { return true; };

    // What a refusal says, for a case that needs a particular one -- a cancelled prompt must not
    // raise the could-not-open banner that a damaged file must (Stage 2 issue I-32).
    core::ErrorCode refusalCode = core::ErrorCode::ParseFailure;
    const char* refusalKey = "error.open.notPdf";

    // Every path `open()` was asked about, in order.
    QStringList asked;

    // Called at the top of `open()`, before anything is decided -- which is the moment the REAL
    // backend would invoke the password callback and put a modal prompt on screen. A case that
    // needs to know the state of the window at that moment sets it (Stage 2 issue I-30).
    std::function<void(const QString&)> onOpen;
    int closes = 0;

    // How many A4 pages an accepted document has. Zero gives a document with a real handle and no
    // pages -- a state the viewer must survive, and one the SHIPPED backend never hands over: it
    // refuses a document with no readable page (Stage 2 issue I-31). This comment used to say no
    // real PDF reaches it; `corpus/malformed/objstm-corrupt.pdf` did, for as long as nothing refused.
    int pagesPerDocument = 3;

    // S4 T12. Page index -> logical label, applied at `open()`. A document with roman front matter
    // has two page 1s, and this is how a widget case gets one without an engine.
    std::map<int, QString> pageLabels;

    // S4 I-11. Page index -> MediaBox, applied at `open()`; a page with no entry is A4 portrait. A
    // document of MIXED sizes is what `corpus/ordinary/mixed-page-sizes.pdf` is, and what a fit that
    // measures the wrong page gets wrong -- a uniform document gives every page the same zoom.
    std::map<int, core::PdfRect> pageBoxes;

    std::array<bool, core::kBackendInterfaceCount> implementedInterfaces() const override
    {
        // The shape the shipped backend reports after Stage 2, so a widget written against this
        // fake cannot come to depend on capabilities the real one does not have.
        return {true, true, false, false, false, false, false};
    }

    core::Result<core::DocumentHandle> open(const QString& path,
                                            const core::PasswordCallback&) override
    {
        const std::lock_guard<std::recursive_mutex> state(stateMutex);
        asked << path;
        if (onOpen) onOpen(path);
        if (!accepts(path)) {
            // The FILE NAME as context, as `PdfiumDocument` gives it -- not the path.
            return core::Error{refusalCode, QLatin1String(refusalKey), QFileInfo(path).fileName()};
        }
        const core::DocumentHandle handle{static_cast<std::uint64_t>(asked.size())};

        std::vector<core::Page> built;
        built.reserve(static_cast<std::size_t>(pagesPerDocument));
        for (int i = 0; i < pagesPerDocument; ++i) {
            const auto sized = pageBoxes.find(i);
            built.emplace_back(i, sized != pageBoxes.end()
                                      ? sized->second
                                      : core::PdfRect{core::PdfPoint{0.0, 0.0},
                                                      core::PdfSize{595.276, 841.89}});
            // S4 T12: `/PageLabels`, for the cases about the page box and the status bar. Empty is
            // the ordinary state and is what every case that does not set one gets -- the same
            // shape a document with no `/PageLabels` has, which is most of them.
            const auto labelled = pageLabels.find(i);
            if (labelled != pageLabels.end()) built.back().setLabel(labelled->second);
        }
        trees[handle.id] = std::make_unique<core::PageTree>(std::move(built));
        pathOf[handle.id] = path;
        if (editable) {
            auto entry = std::make_unique<EditState>();
            std::vector<core::CosPageFacts> facts;
            for (const core::Page& page : trees[handle.id]->pages())
                facts.push_back(core::CosPageFacts{static_cast<int>(page.rotation()), page.mediaBox().size});
            entry->permissions = core::Permissions::assess(*trees[handle.id], editableReading, facts);
            entry->sourcePath = path;
            entry->id = identityOf(path);
            edits[handle.id] = std::move(entry);
        }

        return handle;
    }

    core::Status close(core::DocumentHandle handle) override
    {
        const std::lock_guard<std::recursive_mutex> state(stateMutex);
        ++closes;
        trees.erase(handle.id);
        edits.erase(handle.id);
        listedStores_.erase(handle.id);
        return {};
    }

    // A REAL `PageTree`, because the viewer's whole job is arithmetic over one -- a null here would
    // make every layout case assert that nothing was laid out. A4 at 595.276 x 841.89 points, which
    // is what `corpus/ordinary/` is generated at.
    const core::PageTree* pages(core::DocumentHandle handle) const override
    {
        const std::lock_guard<std::recursive_mutex> state(stateMutex);
        const auto found = trees.find(handle.id);
        return found == trees.end() ? nullptr : found->second.get();
    }

    // A REAL, EMPTY report by default -- which is the state "this file needed no repair", and is
    // what makes "opening a clean file shows no bar" assertable. A case that wants the banner
    // fills `repairs` in, and one that wants a backend with no report at all clears it.
    const core::RepairReport* repairReport(core::DocumentHandle handle) const override
    {
        const std::lock_guard<std::recursive_mutex> state(stateMutex);
        return trees.count(handle.id) != 0 ? &repairs : nullptr;
    }

    core::RepairReport repairs;

    // Null for both unless `editable` (Stage 3 T10). A null permissions pointer hydrates to "not assessed",
    // which refuses editing -- the safe reading for a fake whose pages come from nowhere.
    // Stage 8 T12 (D8-25): what a document permits a reader, by handle -- an encrypted file's `/P`. A handle named here
    // answers a read-only assessment (`error.edit.encrypted`, as the real backend's) carrying these rights.
    std::map<std::uint64_t, core::DocumentRights> rightsOf;
    const core::Permissions* permissions(core::DocumentHandle handle) const override
    {
        const std::lock_guard<std::recursive_mutex> state(stateMutex);
        if (const auto rights = rightsOf.find(handle.id); rights != rightsOf.end()) {
            core::Permissions& held = readOnlyPermissions_[handle.id];
            held = core::Permissions::readOnly("error.edit.encrypted");
            held.setRights(rights->second);
            return &held;
        }
        const auto found = edits.find(handle.id);
        return found == edits.end() ? nullptr : &found->second->permissions;
    }

    // Stage 8 T12 (D8-22): a picture writer that RECORDS -- the real encoders are `tst_imagewriter`'s and the render
    // suite's to judge. Each file written is a few bytes naming its pages' sizes, put in place at `finish` and not
    // before, refused where it exists unless asked, exactly as `pdf/ops/ImageWriter`'s contract says. `failWriteAt`:
    // the n-th file made (1-based) refuses its first rows, `error.export.writeFailed`.
    struct WrittenPicture {
        QString path;
        core::ImageEncoding encoding;
        std::vector<std::pair<int, int>> pages;   // width, height
    };
    std::vector<WrittenPicture> picturesWritten;
    int picturesMade = 0;
    int failWriteAt = 0;
    class FakePictureWriter final : public core::ImageFileWriter {
    public:
        FakePictureWriter(FakeBackend& owner, QString path, core::ImageEncoding encoding, bool overwrite, bool failing)
            : owner_(owner), path_(std::move(path)), encoding_(encoding), overwrite_(overwrite), failing_(failing) {}
        core::Status beginPage(int width, int height) override
        {
            if (!pages_.empty() && encoding_.format != core::ImageFormat::Tiff)
                return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.export.onePage"), path_};
            pages_.emplace_back(width, height);
            rows_ = 0;
            return {};
        }
        core::Status writeRows(const core::RasterImage& rows) override
        {
            if (failing_) return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), path_};
            if (pages_.empty() || rows.width != pages_.back().first) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.export.badRows")};
            rows_ += rows.height;
            return {};
        }
        core::Status endPage() override
        {
            if (pages_.empty() || rows_ != pages_.back().second) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.export.badRows")};
            return {};
        }
        core::Result<qint64> finish() override
        {
            if (QFileInfo::exists(path_) && !overwrite_) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.exists"), path_};
            QSaveFile file(path_);
            QByteArray bytes = "fake picture";
            for (const auto& [w, h] : pages_) bytes += ' ' + QByteArray::number(w) + 'x' + QByteArray::number(h);
            if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
                return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.export.writeFailed"), path_};
            finished_ = true;
            owner_.picturesWritten.push_back(WrittenPicture{path_, encoding_, pages_});
            return static_cast<qint64>(bytes.size());
        }
        void abandon() override { finished_ = true; }

    private:
        FakeBackend& owner_;
        QString path_;
        core::ImageEncoding encoding_;
        bool overwrite_ = false;
        bool failing_ = false;
        bool finished_ = false;
        int rows_ = 0;
        std::vector<std::pair<int, int>> pages_;
    };
    core::Result<std::unique_ptr<core::ImageFileWriter>> imageFileWriter(const QString& path, const core::ImageEncoding& encoding,
                                                                         bool overwrite) override
    {
        if (!overwrite && QFileInfo::exists(path))
            return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.exists"), QFileInfo(path).fileName()};
        ++picturesMade;
        return std::unique_ptr<core::ImageFileWriter>(new FakePictureWriter(*this, path, encoding, overwrite, picturesMade == failWriteAt));
    }

    // S8 T14: a text, HTML or RTF export RECORDED, nothing written -- its path, its bytes and its pictures' names.
    // `flowWriteFails` refuses by that key; a path in `flowExisting` is there already.
    struct FlowWrite {
        QString path;
        core::FlowFiles files;
        bool overwrite = false;
    };
    std::vector<FlowWrite> flowWrites;
    const char* flowWriteFails = nullptr;   // a key of static storage, as `core::Error` holds one
    std::set<QString> flowExisting;
    core::Result<qint64> writeFlowFiles(const core::FlowFiles& files, const QString& path, bool overwrite) override
    {
        if (flowWriteFails != nullptr) return core::Error{core::ErrorCode::IoFailure, QLatin1String(flowWriteFails), path};
        if (!overwrite && flowExisting.count(path) != 0U)
            return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.exists"), QFileInfo(path).fileName()};
        flowWrites.push_back(FlowWrite{path, files, overwrite});
        return static_cast<qint64>(files.main.size());
    }
    // S8 T15: no copy is written -- the conversion is asked with made-up scratch names, and what it answered recorded.
    // `converted` names each target put, as `flowWrites` does for the first-party writers.
    std::vector<QString> converted;
    core::Result<qint64> convertThroughOffice(core::RewriteSource&, const core::OfficeConversion& convert, const QString& path,
                                              bool overwrite) override
    {
        if (!overwrite && flowExisting.count(path) != 0U)
            return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.export.exists"), QFileInfo(path).fileName()};
        const core::Result<QString> made = convert(QStringLiteral("scratch/document.pdf"),
                                                   QStringLiteral("scratch/document.") + QFileInfo(path).suffix());
        if (!made) return made.error();
        converted.push_back(path);
        return qint64{1234};
    }
    const core::DocumentId* documentId(core::DocumentHandle handle) const override
    {
        const std::lock_guard<std::recursive_mutex> state(stateMutex);
        const auto found = edits.find(handle.id);
        return found == edits.end() ? nullptr : &found->second->id;
    }
    // S4 T4 (D4-3, D4-4). This double reads no file, so it carries EMPTY models rather than null:
    // null means *not a handle of mine*, and empty means *this document has none*, which is the
    // distinction `core/backend.h` asks callers to make. A case that needs an outline fills these.
    const core::Outline* outline(core::DocumentHandle) const override
    {
        ++outlineReads;
        return &outline_;
    }
    const core::Destinations* destinations(core::DocumentHandle) const override
    {
        ++destinationReads;
        return &destinations_;
    }
    // S7 T17: the layers a case fills (`layers_`), and every view a window asked to be drawn, by handle.
    const core::LayerTree* layers(core::DocumentHandle) const override { return &layers_; }
    core::Status showLayers(core::DocumentHandle document, const std::vector<core::LayerId>& hidden) override
    {
        if (failLayerViews) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.layer.viewNotShown"), QString()};
        layerViews.emplace_back(document, hidden);
        return {};
    }
    // S8 guide I-01: what a case says the view last handed hides.
    std::vector<core::AnnotationPlacement> annotationsOffScreen(core::DocumentHandle) const override { return offScreen; }
    std::vector<core::AnnotationPlacement> offScreen;
    std::vector<std::pair<core::DocumentHandle, std::vector<core::LayerId>>> layerViews;
    bool failLayerViews = false;
    // S5 T9: a file NAME may carry its own Info (`metadataByName`) -- the folder search's filter cases need
    // documents that differ; every other file answers `metadata_`, as before.
    const core::Metadata* metadata(core::DocumentHandle handle) const override
    {
        const std::lock_guard<std::recursive_mutex> state(stateMutex);
        const auto path = pathOf.find(handle.id);
        if (path != pathOf.end()) {
            const auto named = metadataByName.find(QFileInfo(path->second).fileName());
            if (named != metadataByName.end()) return &named->second;
        }
        return &metadata_;
    }
    std::map<QString, core::Metadata> metadataByName;
    std::map<std::uint64_t, QString> pathOf;
    // S5 T9: `open()` runs on the render worker for a folder search's staged open while the widget thread
    // reads `pages()` and the rest -- so the maps they share are read and written under this.
    mutable std::recursive_mutex stateMutex;

    // S4 T10 (D4-12). PUBLIC and settable, unlike the three above, because the presentation
    // cases drive a document that asks for a per-page transition and this fake is where that
    // request comes from -- there is no engine here to read a real `/Trans` from.
    const core::PageTransitions* pageTransitions(core::DocumentHandle) const override
    {
        return &transitions_;
    }
    core::PageTransitions& transitions() noexcept { return transitions_; }

    // S6 T2 (D6-3): an EMPTY store that was read -- this fake has no file to read annotations from,
    // and *read, and there are none* is what its documents are. Public and settable as the
    // transitions are, for the cases from T5 that need a document with comments.
    //
    // S7 T8: A PAGE COMMAND MAPS THE STORE'S LISTINGS WITH THE TREE'S (`applyPageMapToModel`), and a store read with no
    // page refuses a map over twelve. So where no case set a store of its own, each document is answered a store
    // read as EMPTY ON EVERY PAGE -- one empty listing per page -- which is what a file with no annotations reads as.
    const core::AnnotationStore* annotations(core::DocumentHandle handle) const override
    {
        if (annotations_.pageCount() == 0) {
            const auto tree = trees.find(handle.id);
            if (tree != trees.end() && tree->second && tree->second->count() > 0) {
                std::unique_ptr<core::AnnotationStore>& listed = listedStores_[handle.id];
                if (!listed) {
                    core::AnnotationStore::Reading reading;
                    reading.pages.resize(static_cast<std::size_t>(tree->second->count()));
                    listed = std::make_unique<core::AnnotationStore>(core::AnnotationStore::fromReading(std::move(reading)));
                }
                return listed.get();
            }
        }
        return &annotations_;
    }
    core::AnnotationStore annotations_ = core::AnnotationStore::fromReading({});
    mutable std::map<std::uint64_t, std::unique_ptr<core::AnnotationStore>> listedStores_;
    mutable std::map<std::uint64_t, core::Permissions> readOnlyPermissions_;   // S8 T12: `rightsOf`'s answers

    // S6 T11 (D6-17): the document-level files every document of this fake has -- none, read -- and the bytes
    // `attachmentData` hands out, by key (a document file) or by annotation id string (`obj:12`, `nm:...`).
    // PUBLIC and settable, as the store is. `extractAttachment` WRITES the bytes (`tests/` may write), so a case
    // can read what an open or an extract put on disk; every write is recorded.
    const core::Attachments* attachments(core::DocumentHandle) const override { return &attachments_; }
    core::Attachments attachments_ = core::Attachments::fromReading({});
    std::map<QString, QByteArray> attachmentBytes;
    QStringList extracted;
    core::Result<QByteArray> attachmentData(core::DocumentHandle, const core::AttachmentRef& attachment) override
    {
        const QString name = attachment.kind == core::AttachmentRef::Kind::Document ? attachment.key
                                                                                   : attachment.annotation.toString();
        const auto found = attachmentBytes.find(name);
        if (found == attachmentBytes.end())
            return core::Error{core::ErrorCode::NotFound, QLatin1String("error.attachment.unknown"), name};
        return found->second;
    }
    // S6 T14 (D6-18): the samples `soundSamples` hands out, by annotation id string -- settable, as the bytes above.
    std::map<QString, QByteArray> soundBytes;
    core::Result<QByteArray> soundSamples(core::DocumentHandle, const core::AnnotationId& annotation) override
    {
        const auto found = soundBytes.find(annotation.toString());
        if (found == soundBytes.end())
            return core::Error{core::ErrorCode::NotFound, QLatin1String("error.sound.noData"), annotation.toString()};
        return found->second;
    }
    core::Status extractAttachment(core::DocumentHandle handle, const core::AttachmentRef& attachment, const QString& path,
                                   bool overwrite) override
    {
        core::Result<QByteArray> bytes = attachmentData(handle, attachment);
        if (!bytes) return bytes.error();
        if (QFileInfo::exists(path) && !overwrite)
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.attachment.exists"), path};
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes.value()) != bytes.value().size() || !file.commit())
            return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.attachment.writeFailed"), path};
        extracted << path;
        return {};
    }
    // S6 T13 (D6-20): an exchange READ is XFDF only (`core/doc/XfdfCodec` -- an FDF needs `pdf/`, which this target
    // does not link); a WRITE is recorded, the exchange kept as it was handed over, and XFDF written to the path (an
    // FDF asked for is written as XFDF too: what the real backend writes is `tests/unit`'s to judge). Writability is
    // `writable`'s, everything by default.
    QStringList exchangesRead;
    struct WrittenExchange {
        QString path;
        core::ExchangeFormat format;
        core::Fdf exchange;
    };
    std::vector<WrittenExchange> exchangesWritten;
    std::function<core::Status(const core::Annotation&)> writable;
    core::Result<core::Fdf> readAnnotationExchange(const QString& path) override
    {
        exchangesRead << path;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.exchange.unreadable"), path};
        return core::XfdfCodec::read(file.readAll());
    }
    core::Status writeAnnotationExchange(core::DocumentHandle, const core::Fdf& exchange, core::ExchangeFormat format,
                                         const QString& path, bool overwrite) override
    {
        if (QFileInfo::exists(path) && !overwrite)
            return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.exchange.exists"), path};
        QSaveFile file(path);
        const QByteArray bytes = core::XfdfCodec::write(exchange);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
            return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.exchange.writeFailed"), path};
        exchangesWritten.push_back(WrittenExchange{path, format, exchange});
        return {};
    }
    core::Status annotationWritable(const core::Annotation& annotation) const override
    {
        return writable ? writable(annotation) : core::Status{};
    }
    // S7 T8: a file's pages as the fake payload `FakeSink::insertPages` reads back -- every file `filePages` pages long,
    // a path that does not exist refused as the shipped backend refuses it. Each copy is recorded.
    int filePages = 4;
    std::vector<std::pair<QString, std::vector<int>>> fileCopies;
    core::Result<core::CopiedPages> copyPages(const QString& path, const std::vector<int>& pages) override
    {
        if (!QFileInfo::exists(path)) return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.open.notFound"), path};
        fileCopies.emplace_back(path, pages);
        core::CopiedPages out;
        out.graph = QByteArray("%PDF-1.7 fake pages ") + QByteArray::number(static_cast<int>(pages.size())) + " of a file";
        out.pageCount = static_cast<int>(pages.size());
        return out;
    }
    core::Result<int> filePageCount(const QString& path) override
    {
        if (!QFileInfo::exists(path)) return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.open.notFound"), path};
        return filePages;
    }
    // S7 T8: blank pages as the same fake payload, each size asked for recorded (guide A-45's widget half).
    std::vector<core::PdfSize> blankSizes;
    core::Result<core::CopiedPages> blankPages(core::PdfSize size, int count) override
    {
        blankSizes.push_back(size);
        core::CopiedPages out;
        out.graph = QByteArray("%PDF-1.7 fake pages ") + QByteArray::number(count) + " blank";
        out.pageCount = count;
        return out;
    }
    // S7 T15: an image as a page -- the fake payload, each image's size recorded (the clipboard's paste).
    std::vector<std::pair<int, int>> imagePages;
    core::Result<core::CopiedPages> imagePage(const core::StampImage& image) override
    {
        imagePages.emplace_back(image.width, image.height);
        core::CopiedPages out;
        out.graph = QByteArray("%PDF-1.7 fake pages 1 image");
        out.pageCount = 1;
        return out;
    }
    // S7 T15: what the fake sink holds of `kind`.
    core::Result<std::vector<core::DecorationEntry>> decorations(core::DocumentHandle handle, core::DecorationKind kind) override
    {
        const FakeSink* sink = sinkFor(handle);
        if (sink == nullptr) return std::vector<core::DecorationEntry>{};
        return sink->listDecorations(kind);
    }
    // S7 T13: a page as a stamp -- the fake payload, `stampSize` points, each page asked for recorded; a path that does
    // not exist refused as `copyPages` refuses it.
    core::PdfSize stampSize{300.0, 150.0};
    std::vector<std::pair<QString, int>> stampPages;
    core::Result<core::StampPage> stampPage(const QString& path, int page) override
    {
        if (!QFileInfo::exists(path)) return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.open.notFound"), path};
        if (page < 0 || page >= filePages) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.pdf.pageOutOfRange"), QString::number(page)};
        stampPages.emplace_back(path, page);
        return core::StampPage{QByteArray("%PDF-1.7 fake stamp page ") + QByteArray::number(page), stampSize.width, stampSize.height};
    }

    // S7 T7: a snapshot that RECORDS what it was asked -- `assembled`, each page set made in memory, and `writes`, each
    // folder and its outputs -- and writes NOTHING: what the assembler builds, and what reaches the disk, is
    // `tests/unit/tst_assembler.cpp`'s and `tests/render/tst_assemblerengine.cpp`'s to judge; the widget suite needs
    // the commands and the tab. `assembleFails` / `writeFails` refuse by the key given.
    struct AssemblyWrite {
        QString folder;
        std::vector<core::AssemblyOutput> outputs;
    };
    std::vector<std::vector<int>> assembled;
    std::vector<std::vector<int>> copied;   // S7 T8: each `AssemblySource::copy`'s pages
    std::vector<core::ImpositionSpec> imposed;          // S7 T16: each `AssemblySource::impose`'s spec
    std::vector<core::ImpositionText> impositionTexts;  // ... and its words
    std::vector<core::ReportSpec> reports;              // S8 T17: each `AssemblySource::report`'s spec
    std::vector<AssemblyWrite> assemblyWrites;
    const char* assembleFails = nullptr;   // a catalog key, or null
    const char* writeFails = nullptr;
    class FakeAssemblySource final : public core::AssemblySource {
    public:
        FakeAssemblySource(FakeBackend& backend, int pages) : backend_(backend), pages_(pages) {}
        int pageCount() const override { return pages_; }
        core::Result<core::AssembledDocument> assemble(const std::vector<int>& pages) override
        {
            backend_.assembled.push_back(pages);
            if (backend_.assembleFails) return core::Error{core::ErrorCode::Corrupted, QLatin1String(backend_.assembleFails), QString()};
            core::AssembledDocument out;
            out.bytes = QByteArray("%PDF-1.7 fake assembly of ") + QByteArray::number(static_cast<int>(pages.size())) + " page(s)";
            out.pageCount = static_cast<int>(pages.size());
            return out;
        }
        // S7 T8: the payload a paste or a drop inserts -- `FakeSink::insertPages` reads its count back.
        core::Result<core::CopiedPages> copy(const std::vector<int>& pages) override
        {
            backend_.copied.push_back(pages);
            if (backend_.assembleFails) return core::Error{core::ErrorCode::Corrupted, QLatin1String(backend_.assembleFails), QString()};
            core::CopiedPages out;
            out.graph = QByteArray("%PDF-1.7 fake pages ") + QByteArray::number(static_cast<int>(pages.size())) + " of handle";
            out.pageCount = static_cast<int>(pages.size());
            return out;
        }
        // S7 T16: an imposition RECORDED, its plan the real one over Letter pages -- what is drawn is `tst_impositionops`'.
        core::Result<core::ImposedDocument> impose(const core::ImpositionSpec& spec, const core::ImpositionText& text) override
        {
            backend_.imposed.push_back(spec);
            backend_.impositionTexts.push_back(text);
            if (backend_.assembleFails) return core::Error{core::ErrorCode::Corrupted, QLatin1String(backend_.assembleFails), QString()};
            auto plan = core::planImposition(spec, std::vector<core::PdfSize>(static_cast<std::size_t>(pages_), core::PdfSize{612, 792}));
            if (!plan) return plan.error();
            core::ImposedDocument out;
            out.pageCount = static_cast<int>(plan.value().sides.size());
            out.bytes = QByteArray("%PDF-1.7 fake imposition of ") + QByteArray::number(out.pageCount) + " side(s)";
            out.sheets = plan.value().sheets;
            out.sourcePages = pages_;
            out.blanks = plan.value().pagesPadded - pages_;
            out.plan = std::move(plan).value();
            return out;
        }
        // S8 T17: a report RECORDED, its sheets counted -- what is drawn is `tst_summaryreport`'s.
        core::Result<core::ReportDocument> report(const core::ReportSpec& spec) override
        {
            backend_.reports.push_back(spec);
            if (backend_.assembleFails) return core::Error{core::ErrorCode::Corrupted, QLatin1String(backend_.assembleFails), QString()};
            core::ReportDocument out;
            out.pageCount = static_cast<int>(spec.sheets.size());
            out.bytes = QByteArray("%PDF-1.7 fake report of ") + QByteArray::number(out.pageCount) + " sheet(s)";
            return out;
        }
        core::Result<std::vector<core::WrittenDocument>> write(const std::vector<core::AssemblyOutput>& outputs, const QString& folder) override
        {
            backend_.assemblyWrites.push_back(AssemblyWrite{folder, outputs});
            if (backend_.writeFails) return core::Error{core::ErrorCode::IoFailure, QLatin1String(backend_.writeFails), folder};
            std::vector<core::WrittenDocument> written;
            for (const core::AssemblyOutput& output : outputs)
                written.push_back(core::WrittenDocument{QDir(folder).filePath(output.fileName), static_cast<int>(output.pages.size()), 0, {}});
            return written;
        }

    private:
        FakeBackend& backend_;
        int pages_ = 0;
    };
    core::Result<std::unique_ptr<core::AssemblySource>> assemblySource(core::DocumentHandle handle) override
    {
        const core::PageTree* tree = pages(handle);
        if (tree == nullptr) return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.backend.unknownDocument")};
        return std::unique_ptr<core::AssemblySource>(new FakeAssemblySource(*this, tree->count()));
    }

    // S8 T4: no copy -- the rewriter is `tst_rewriter`'s and `tst_copyengine`'s; a surface that makes one is T9's.
    core::Result<std::unique_ptr<core::RewriteSource>> rewriteSource(core::DocumentHandle, const core::CopyStamp&) override
    {
        return core::notImplementedError(core::BackendInterface::DocumentBackend, "rewriteSource");
    }

    // S7 T10: a merge that RECORDS what it was asked and reads nothing -- what the merger builds is `tst_merge`'s and
    // `tst_mergeengine`'s to judge. `mergeReport` is what it answers (its page count one per input page asked, or
    // `filePages`); `mergeFails` refuses by the key given. Called from the runner's thread, so it touches nothing else.
    std::vector<std::pair<std::vector<core::MergeInput>, core::MergeOptions>> merges;
    core::MergeReport mergeReport;
    const char* mergeFails = nullptr;
    int mergeStepMs = 0;   // how long each step takes -- a merge slow enough to cancel, or to watch the UI thread through
    std::atomic<int> mergeStepsRun{0};   // the steps the last merge ran before it stopped
    core::Result<core::MergedDocument> mergeFiles(const std::vector<core::MergeInput>& inputs, const core::MergeOptions& options,
                                                  const core::MergeProgress& progress) override
    {
        merges.emplace_back(inputs, options);
        const int total = static_cast<int>(inputs.size()) + 2;
        mergeStepsRun = 0;
        for (int done = 0; done < total; ++done) {
            if (progress && !progress(done, total)) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.merge.cancelled")};
            if (mergeStepMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(mergeStepMs));
            ++mergeStepsRun;
        }
        if (mergeFails) return core::Error{core::ErrorCode::Corrupted, QLatin1String(mergeFails), QString()};
        core::MergedDocument out;
        out.report = mergeReport;
        if (out.report.inputsMerged == 0) out.report.inputsMerged = static_cast<int>(inputs.size());
        if (out.report.pageCount == 0) {
            for (const core::MergeInput& input : inputs) out.report.pageCount += input.pages.empty() ? filePages : static_cast<int>(input.pages.size());
        }
        out.bytes = QByteArray("%PDF-1.7 fake merge of ") + QByteArray::number(static_cast<int>(inputs.size())) + " file(s)";
        return out;
    }

    // Stage 7 T11: what a case plants -- each page's structure headings, a bookmark file's items (or its refusal), and
    // what a contents page was asked for; the files themselves are recorded, not written.
    std::map<int, std::vector<core::HeadingLine>> structureHeadingsByPage;
    std::optional<core::Result<std::vector<core::OutlineItem>>> outlineFileItems;
    std::vector<std::pair<QString, core::OutlineFormat>> outlineFilesWritten;
    std::vector<std::vector<core::OutlineItem>> outlineItemsWritten;
    std::vector<core::TableOfContents> contentsAskedFor;
    // Since Stage 7 T18 the window hands the tree's headings for the page; they are recorded, and the planted lines answer
    // whatever was asked -- the engine's reading of their text is `tests/render/tst_outlinegenerate.cpp`'s.
    core::Status structureHeadings(core::DocumentHandle, int page, const std::vector<core::TagHeading>& headings,
                                   std::vector<core::HeadingLine>& into) override
    {
        const std::lock_guard<std::mutex> guard(headingsMutex_);
        headingsAskedFor[page] = headings;
        if (const auto found = structureHeadingsByPage.find(page); found != structureHeadingsByPage.end()) into = found->second;
        return {};
    }
    std::map<int, std::vector<core::TagHeading>> headingsAskedFor;
    // Stage 7 T18: the tag tree a case fills (`tags_`), each page's marked-content boxes, and every export asked for.
    const core::TagTree* tags(core::DocumentHandle) const override { return &tags_; }
    // Stage 9 T3: the form a case sets (`formModel`): an empty, editable one unless it does. `writtenForms` is
    // Stage 7 T6's record of each revision's save form.
    const core::FormModel* forms(core::DocumentHandle) const override { return &formModel; }
    core::FormModel formModel = core::FormModel::fromReading({});
    core::Status markedContentBoxes(core::DocumentHandle, int page, std::vector<core::MarkedContentBox>& into) override
    {
        const std::lock_guard<std::mutex> guard(headingsMutex_);
        ++markedContentReads;
        if (const auto found = markedContentByPage.find(page); found != markedContentByPage.end()) into = found->second;
        return {};
    }
    core::Status writeTagExport(const core::TagTree& tree, core::TagExportFormat format, const QString& path, bool) override
    {
        tagExports.push_back({path, format});
        tagExportBytes.push_back(core::exportTags(tree, format));
        return {};
    }
    core::TagTree tags_;   // assessed, untagged and empty unless a case fills it
    std::map<int, std::vector<core::MarkedContentBox>> markedContentByPage;
    int markedContentReads = 0;
    std::vector<std::pair<QString, core::TagExportFormat>> tagExports;
    std::vector<QByteArray> tagExportBytes;
    std::mutex headingsMutex_;   // the engine-thread readers above run on the render worker
    core::Result<std::vector<core::OutlineItem>> readOutlineExchange(const QString&, int, const QString&) override
    {
        if (outlineFileItems) return *outlineFileItems;
        return core::Error{core::ErrorCode::NotFound, QLatin1String("error.outline.importUnreadable"), QString()};
    }
    core::Status writeOutlineExchange(const std::vector<core::OutlineItem>& items, core::OutlineFormat format, const QString& path,
                                      bool) override
    {
        outlineFilesWritten.emplace_back(path, format);
        outlineItemsWritten.push_back(items);
        return {};
    }
    core::Result<core::CopiedPages> tableOfContents(const core::TableOfContents& toc) override
    {
        contentsAskedFor.push_back(toc);
        core::CopiedPages out;
        out.graph = QByteArray("%PDF-1.7 fake contents");
        out.pageCount = 1;
        return out;
    }

    // `openBytes` opens as `open()` does, under the name, read-only: the bytes are recorded, not read.
    QList<QByteArray> openedBytes;
    QList<core::BytesOrigin> openedOrigins;   // S7 T7
    core::Result<core::DocumentHandle> openBytes(const QByteArray& bytes, const QString& name,
                                                 const core::PasswordCallback& password, core::BytesOrigin origin) override
    {
        openedBytes << bytes;
        openedOrigins << origin;
        const bool wasEditable = editable;
        editable = false;
        core::Result<core::DocumentHandle> handle = open(name, password);
        editable = wasEditable;
        return handle;
    }

    // S4 T12 (D4-14). PUBLIC and settable for the same reason as the transitions above: there is no
    // engine here to union any objects, and the fit cases need a document whose content box is a
    // KNOWN rectangle strictly inside its CropBox so that Fit Visible and Fit Page can be told
    // apart by their zooms (guide case A-68's widget half).
    //
    // A page with no entry answers `NotFound`, which is the empty-page answer the real backend
    // gives and the one `core/render/FitPolicy` falls back to the CropBox for -- so the fallback is
    // reachable from here as well, which is what makes its control a case rather than a claim.
    core::Result<core::PdfRect> contentBox(core::DocumentHandle handle, int pageIndex) override
    {
        const std::lock_guard<std::recursive_mutex> state(stateMutex);
        ++contentBoxReads;
        if (trees.find(handle.id) == trees.end()) {
            return core::Error{core::ErrorCode::InvalidArgument,
                               QLatin1String("error.backend.badHandle")};
        }
        const auto found = contentBoxes_.find(pageIndex);
        if (found == contentBoxes_.end()) {
            return core::Error{core::ErrorCode::NotFound,
                               QLatin1String("error.backend.noPageContent")};
        }
        return found->second;
    }

    // S5 T9. THE STAGED OPEN, in one ENGINE piece: `beginOpen` remembers, the one `continueOpen` is
    // `open()` -- so a folder search over this fake runs an engine task per file, and `openThreads`
    // says which thread it ran on (the render worker, never the UI thread, guide A-88).
    struct PendingOpen {
        QString path;
        core::PasswordCallback password;
    };
    std::map<core::OpeningId, PendingOpen> openings;
    core::OpeningId nextOpening = 1;
    std::mutex openMutex;
    std::vector<std::thread::id> openThreads;
    int abandoned = 0;

    core::Result<core::OpenProgress> beginOpen(const QString& path, const core::PasswordCallback& password) override
    {
        const std::lock_guard<std::mutex> lock(openMutex);
        const core::OpeningId id = nextOpening++;
        openings[id] = PendingOpen{path, password};
        core::OpenProgress progress;
        progress.opening = id;
        progress.nextNeedsEngine = true;
        return progress;
    }
    core::Result<core::OpenProgress> continueOpen(core::OpeningId id) override
    {
        PendingOpen pending;
        {
            const std::lock_guard<std::mutex> lock(openMutex);
            const auto found = openings.find(id);
            if (found == openings.end())
                return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.backend.badHandle")};
            pending = found->second;
            openings.erase(found);
            openThreads.push_back(std::this_thread::get_id());
        }
        // ON THE RENDER WORKER: `open()` takes `stateMutex`, as every accessor the widget thread calls does.
        const core::Result<core::DocumentHandle> opened = open(pending.path, pending.password);
        if (!opened) return opened.error();
        core::OpenProgress progress;
        progress.opening = id;
        progress.done = true;
        progress.handle = opened.value();
        return progress;
    }
    void abandonOpen(core::OpeningId id) override
    {
        const std::lock_guard<std::mutex> lock(openMutex);
        if (openings.erase(id) != 0) ++abandoned;
    }

    // S5 T8 (D5-12). The search units every document of this fake answers, by part -- a page index,
    // `kOutlinePart` or `kAttachmentsPart`; a part with no entry is an empty success, as the shipped reader
    // answers a page with no annotation. CALLED ON THE ENGINE THREAD, so the count is atomic and the units
    // are set before a case searches.
    std::map<int, std::vector<core::text::SearchUnit>> unitParts;
    std::atomic<int> searchUnitCalls{0};

    // The handle is not looked up: `trees` is the UI thread's, and this runs on the engine's.
    core::Status searchUnits(core::DocumentHandle, int part, std::vector<core::text::SearchUnit>& into) override
    {
        ++searchUnitCalls;
        const auto found = unitParts.find(part);
        into = found == unitParts.end() ? std::vector<core::text::SearchUnit>{} : found->second;
        return {};
    }

    // S6 T12: a page's paths, as a case sets them -- the segments of `pagePaths[page]`, or none. Counted, so a case
    // can say the second request asked nothing (guide A-91).
    std::map<int, std::vector<core::PathSegment>> pagePaths;
    std::atomic<int> geometryCalls{0};
    core::Status pageGeometry(core::DocumentHandle, int pageIndex, core::PageGeometry& into) override
    {
        ++geometryCalls;
        const auto found = pagePaths.find(pageIndex);
        into = core::PageGeometry(pageIndex, found == pagePaths.end() ? std::vector<core::PathSegment>{} : found->second);
        return {};
    }

    void setContentBox(int pageIndex, core::PdfRect box) { contentBoxes_[pageIndex] = box; }
    void clearContentBoxes() { contentBoxes_.clear(); }

    // How many times a caller asked. Guide case A-67's *asking twice calls the engine once* is the
    // BACKEND's claim and is asserted against the real one; this counter is what lets a widget case
    // say how often the widget asked, which is a different question and worth its own number.
    mutable int contentBoxReads = 0;

    // Keyed by PAGE INDEX and not by handle: every case that sets one drives a single document, and
    // a second key would be two things to get right in a fixture whose whole job is to be obvious.
    std::map<int, core::PdfRect> contentBoxes_;

    // S4 T6: how many times a caller ASKED for each model. Guide case A-30 claims the readers are
    // hydrated once at open and that showing a pane re-reads nothing; the `pdf/render/` half of
    // that is met by construction (the `FPDF_DOCUMENT` never leaves that directory), and this
    // counter is what lets the WIDGET half be asserted rather than argued -- a pane that rebuilt
    // its tree on every show would be visible here as a growing number. `mutable` because the
    // accessors are const by interface, which is itself the point: fetching a model is a read of
    // something already in memory.
    mutable int outlineReads = 0;
    mutable int destinationReads = 0;

    core::Outline outline_;
    core::Destinations destinations_;
    core::LayerTree layers_;   // S7 T17: assessed and empty unless a case fills it
    core::Metadata metadata_;
    core::PageTransitions transitions_;


    // Stage 3 T10: the opened file's bytes plus a line naming the save, so a saved file differs from the one
    // before it -- enough for `SaveCoordinator`'s identity check and for the chrome's dirty marker.
    // S7 T6: the form asked for is recorded, and a rewrite writes the same bytes -- this backend has no COS to rewrite.
    core::Status writeRevision(core::DocumentHandle handle, const QString& temporaryPath, core::SaveForm form,
                               const std::optional<QDateTime>& modified = std::nullopt) override
    {
        writtenForms.push_back(form);
        dates.push_back(modified);   // S8 T5
        const auto found = edits.find(handle.id);
        if (found == edits.end() || !found->second->permissions.canEditPages())
            return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.save.notEditable"), QString()};
        if (failWrites)
            return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.save.writeFailed"), temporaryPath};
        // What `pdf/ops/RevisionWriter` returns when the file it wrote does not read back as the document
        // it composed: no other path would take those bytes either, so this one is never a Save-As offer.
        if (failVerify)
            return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.save.verifyFailed"),
                               QStringLiteral("pages")};
        QFile source(found->second->sourcePath);
        QByteArray bytes = source.open(QIODevice::ReadOnly) ? source.readAll() : QByteArray();
        bytes += "\n% saved revision " + QByteArray::number(++writes) + "\n";
        QFile out(temporaryPath);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(bytes) != bytes.size())
            return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.save.writeFailed"), temporaryPath};
        return {};
    }
    core::Status adoptRevision(core::DocumentHandle handle, const QString& path) override
    {
        const auto found = edits.find(handle.id);
        if (found == edits.end())
            return core::Error{core::ErrorCode::NotFound, QLatin1String("error.open.notFound"), path};
        found->second->sourcePath = path;
        found->second->id = identityOf(path);
        repairs = core::RepairReport{};          // a saved file needs no repair
        ++adoptions;
        return {};
    }

    // S6 T4 (D6-2): no engine to reload -- every call is recorded, as `[document, viewers...]`, so a case
    // can see who asked to be shown what; `failShows` refuses as a compose that fails verify would.
    core::Status showEdits(core::DocumentHandle document, const std::vector<core::DocumentHandle>& viewers) override
    {
        if (failShows)
            return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.edit.notShown"),
                               QStringLiteral("error.save.verifyFailed")};
        std::vector<core::DocumentHandle> call{document};
        call.insert(call.end(), viewers.begin(), viewers.end());
        shows.push_back(std::move(call));
        return {};
    }
    // S7 T4: this backend verifies nothing, so nothing is ever pending.
    core::Status settleEdits(core::DocumentHandle) override { return {}; }
    void setEditsSettled(core::DocumentHandle, std::function<void()>) override {}

    core::IPageRasterizer* rasterizer(core::DocumentHandle) override { return nullptr; }
    core::ITextExtractor* textExtractor(core::DocumentHandle) override { return nullptr; }
    core::MutationSink* mutationSink(core::DocumentHandle handle) override
    {
        const auto found = edits.find(handle.id);
        return found != edits.end() && found->second->permissions.canEditPages() ? &found->second->sink : nullptr;
    }
    FakeSink* sinkFor(core::DocumentHandle handle)
    {
        const auto found = edits.find(handle.id);
        return found == edits.end() ? nullptr : &found->second->sink;
    }
    core::ISigner* signer(core::DocumentHandle) override { return nullptr; }
    core::IOcrEngine* ocrEngine() override { return nullptr; }
    core::IIndexer* indexer() override { return nullptr; }

private:
    struct EditState {
        core::Permissions permissions;
        core::DocumentId id;
        FakeSink sink;
        QString sourcePath;
    };
    static core::DocumentId identityOf(const QString& path)
    {
        QFile file(path);
        const QByteArray bytes = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("fake");
        return core::DocumentId::of(path, QFileInfo(path).lastModified().toMSecsSinceEpoch(), bytes);
    }
    std::map<std::uint64_t, std::unique_ptr<EditState>> edits;
    // `mutable` because `pages()` is const and `open()` is not: the map is the fake's storage, and
    // the constness belongs to the interface rather than to this object's bookkeeping.
    mutable std::map<std::uint64_t, std::unique_ptr<core::PageTree>> trees;
};

} // namespace rawpage::uitest

#endif // RAWPAGE_TESTS_UI_FAKEBACKEND_H
