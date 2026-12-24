// pdf/ops/DocumentRewriter -- every COPY is made by this ONE pipeline. Stage 8 T4, decision D8-3
// (`Stage8-SaveExport-Plan.md` §3.1), with D8-2's copies, D8-4's options, D8-5's linearization and D8-35's refusals.
// Built at T4 with no optimizing pass; each later pass is its task's (T7 images and discards, T8 fonts, T11 the
// conformance repairs), added to the list below, and states what it changed as entries of the one report.
//
// -------------------------------------------------------------------------------------------
// THE PIPELINE, IN ORDER -- `make`, then `Source::write`
// -------------------------------------------------------------------------------------------
//   0. **The source**: the open document as a save would compose it, whole, in memory (the backend's snapshot,
//      `core::RewriteSource`) -- for a repaired document, D3-6's complete section, so it is copied from its repaired
//      reading. An encrypted one is refused here (D2-6): the first-party reader cannot read it.
//   1. **The passes**, in order, each over the document as the one before left it. Each change is an object REPLACED in
//      one `ObjectDelta`, composed onto the source as a complete section, so the writer reads one plain file. T4's
//      one pass is D8-35's: **a signature's VALUE is not carried into a copy** -- the copy's bytes are not the bytes it
//      signed, so it would be a broken signature -- and every signed field loses its `/V`, the catalog its `/Perms`,
//      each named in the report. The empty fields stay: a place to sign is not a signature.
//      **Stage 8 T7's passes** follow it, as a second complete section, when `RewriteOptions::optimize` asks for any:
//      the discards, the images and the clean-up of `pdf/ops/OptimizeOps` (D8-14, D8-16), each stated in the report.
//      The verify below holds the copy to what the passes LEFT, as it holds it to what the signature pass left.
//   2. **The writer**: `pdf/cos/FullWriter` with the options, or `pdf/cos/Linearizer`.
//   3. **The file**: written to the temporary path under a name nothing holds -- a file there already is refused,
//      never replaced -- and READ BACK FROM IT.
//   4. **The verify**, of what was read back (`verify`): it opens through its own cross-reference structures with no
//      repair; its header is the one planned; it is packed exactly as reported and linearized when asked, its
//      `/Linearized` dictionary stating its own length and page count -- and when not asked, no reader takes it for
//      linearized (its first object is no such dictionary, Annex F's test, not a search for the word: Stage 8 guide
//      I-19); it has the page count of what the writer was
//      given; what its trailer reaches is exactly what that reached, renumbered, each object the same value for value
//      (`Linearizer`'s adjusted pages read every inheritable attribute as before); and the report's claims hold in
//      the bytes -- no signature value where it says it removed them, the target header where it says it wrote one.
// A failure at any step -- a cancel between them included -- removes the file and answers by key.
//
// **A CONFORMING COPY** (Stage 8 T11, D8-19, `RewriteOptions::conformance`): step 1 asks T8's pass to embed the fonts a
// page draws and T7's to write every LZW stream with Flate, then adds D8-12's pages (`FlattenOps::flattenTransparentPages`,
// PDF/A-1b) and `ConformanceRepair::run`, each a complete section; step 2 writes no object stream for 1b or X-1a. Then
// `make` CHECKS THE WRITTEN FILE (`ConformanceChecker`): anything left but the identification's absence, and the copy is
// returned claiming nothing, with what is left (`RewriteReport::conformance`). Else `makeOnce` runs again over that file
// with the claim alone (`ConformanceRepair::identify`) -- the claim the LAST thing written -- and that file is checked:
// it conforms and claims, and is returned claimed; or the first is. The verify adds no check of the claim: `make` checked
// those very bytes, and the verify holds every object to what the writer was given.
//
// **THE ESTIMATE IS THE RESULT** (Stage 8 T9, D8-17): `Source::build` runs steps 1, 2 and 4 with no file -- the verify
// reads the bytes the writer made -- and `Source::put` later writes THOSE bytes and reads them back, refusing a file that
// is not them byte for byte. So the size an optimizer shows is the size of the file a save of it leaves, by
// construction, and the verify that accepted the bytes is the verify of the file.
//
// WHAT IT DOES NOT DO: replace the target. That is `core/doc/CopyRunner`'s, through `platform::IDurableFiles`, as a
// save's is (D3-4): `pdf/ops/` names no platform (§5.1).
//
// THE TEST SEAMS. `setWriteFaultForTesting` corrupts the written bytes after they are made and before they are written,
// so a case can watch the verify refuse a file on disk (guide A-29). `setOpenedObserverForTesting` is called with the path
// once a copy's file is OPEN AND EMPTY -- in `Source::write` and `Source::put`, before a byte goes in -- so a kill harness
// can hold the one instant at which a file written in place would be under its name and not whole (guide A-110: the
// bytes go in one call, and without a hold a random kill never lands there). Process-wide, empty in the product, and
// every case that sets one clears it.
//
// PORTABLE, in `rawpage_ops`: no engine and no platform -- the whole pipeline runs under `portable-asan`, and
// `fuzz_rewrite` drives `make` and `verify` (D8-32).

#ifndef RAWPAGE_PDF_OPS_DOCUMENTREWRITER_H
#define RAWPAGE_PDF_OPS_DOCUMENTREWRITER_H

#include "core/Result.h"
#include "core/doc/Rewrite.h"
#include "pdf/cos/FullWriter.h"

#include <QByteArray>
#include <QString>

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace rawpage::pdf::ops {

class DocumentRewriter {
public:
    // The pipeline's steps, as `core::RewriteProgress` counts them: passes, writer, file, verify.
    static constexpr int kSteps = 4;

    struct Made {
        std::string prepared;        // the document after the passes: what the writer was given
        cos::FullRewrite file;       // what the writer wrote, and what it did
        core::RewriteReport report;
        QString producer;            // Stage 8 guide I-35: the producer the copy was given (`make`), empty for none
        bool producerPacket = false; // and whether its packet was written to say so (`MetadataOps::produce`)
    };

    // Steps 1 and 2, in memory. `progress` is asked before each (0 and 1 of `kSteps`); false: `error.rewrite.cancelled`.
    // Stage 8 T7: `engine` decodes what only the engine can (JBIG2, D8-14); T8: and answers a face for a font the file
    // does not carry (D8-15). Either empty: what it would have served is left and listed.
    // Stage 8 guide I-35 (D8-9): `producer`, the copy's `/Producer` and `pdf:Producer` (`MetadataOps::produce`), written
    // FIRST -- before the passes, so a copy that discards the metadata (D8-16) discards it too, and a conforming copy's
    // repair writes its packet from an Info dictionary that already says it. Empty: the source's, as written.
    static core::Result<Made> make(std::string_view source, const core::RewriteOptions& options,
                                   const core::RewriteProgress& progress = {}, const core::RewriteEngine& engine = {},
                                   const QString& producer = QString());

    // Step 4: `written` against what `made` planned (the header). Pure.
    static core::Status verify(std::string_view written, const Made& made, const core::RewriteOptions& options);

    class Source final : public core::RewriteSource {
    public:
        // `bytes`, a whole file. Refused: what the reader cannot open; an encrypted file (`error.pdf.encrypted`).
        // `engine`: the backend's JBIG2 decoder (Stage 8 T7) and face source (T8), empty where there is no engine.
        // Stage 8 guide I-23: HELD AS GIVEN -- a `QByteArray` is shared with whoever else holds it (the backend's
        // buffer of the open file), never copied; the snapshot is a reference count, not a second document.
        // Stage 8 guide I-35: `producer`, what every copy this source writes or builds says made it (`make`); empty, none.
        static core::Result<std::unique_ptr<Source>> open(QByteArray bytes, core::RewriteEngine engine = {},
                                                          QString producer = QString());
        static core::Result<std::unique_ptr<Source>> open(std::string bytes, core::RewriteEngine engine = {},
                                                          QString producer = QString());

        int pageCount() const override { return pages_; }
        int signatureCount() const override { return signatures_; }
        core::Result<core::RewriteReport> write(const core::RewriteOptions& options, const QString& temporaryPath,
                                                const core::RewriteProgress& progress) override;
        // Stage 8 T9 (D8-17): steps 1, 2 and 4 in memory -- the test seam's fault applied before the verify, as `write`
        // applies it before the file -- and the audit of the bytes; then those bytes to a file, read back and compared.
        core::Result<core::BuiltCopy> build(const core::RewriteOptions& options, const core::RewriteProgress& progress) override;
        core::Result<core::RewriteReport> put(const core::BuiltCopy& copy, const QString& temporaryPath) override;
        // Stage 8 T7 (D8-13): this source as a save would write it, and as a plain copy would.
        core::Result<Audits> audit() override;
        // Stage 8 T10 (D8-18): this source as a save would write it, checked against the five targets.
        core::Result<core::ConformanceReports> checkConformance() override;
        // Stage 8 T12 (D8-23): this source as a save would write it, its own images exported (`ExportOps`).
        core::Result<core::EmbeddedImagesReport> exportImages(const core::EmbeddedImagesRequest& request,
                                                              const core::EmbeddedImagesProgress& progress) override;
        // Stage 8 T14 (D8-26): this source as a save would write it, the pictures its pages draw (`ExportOps`).
        core::Result<core::FlowPictures> flowPictures(const std::vector<int>& pages) override;
        // Stage 8 T16 (D8-27): this source as a save would write it, each page drawn without its text (`ExportOps`).
        core::Result<core::FlowPictures> pageBackdrops(const std::vector<int>& pages, int dpi) override;
        // Stage 8 guide I-62: this source as a save would write it, regions of its pages drawn as pictures (`ExportOps`).
        core::Result<core::FlowPictures> pageRegions(const std::vector<core::FlowRegion>& regions, int dpi) override;

    private:
        Source() = default;
        std::string_view view() const { return {bytes_.constData(), static_cast<std::size_t>(bytes_.size())}; }
        QByteArray bytes_;
        core::RewriteEngine engine_;
        QString producer_;
        int pages_ = 0;
        int signatures_ = 0;
    };

    using WriteFault = std::function<void(std::string& bytes)>;
    static void setWriteFaultForTesting(WriteFault fault);
    using OpenedObserver = std::function<void(const QString& path)>;
    static void setOpenedObserverForTesting(OpenedObserver observer);

private:
    // One pass of steps 1 and 2. `identifying`: the second, over a conforming copy already written and checked, whose
    // only pass is the claim (Stage 8 T11, `make` says the order).
    static core::Result<Made> makeOnce(std::string_view source, const core::RewriteOptions& options,
                                       const core::RewriteProgress& progress, const core::RewriteEngine& engine, bool identifying,
                                       const QString& producer);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_DOCUMENTREWRITER_H
