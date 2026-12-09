// The body of `fuzz_rewrite` -- Stage 8 T4, decision D8-32 (`Stage8-SaveExport-Plan.md` §3.9) -- in a header so the
// libFuzzer target and the replay in `tests/unit/tst_rewriter.cpp` share exactly one copy, as `AssemblyFuzzBody.h` does.
//
// THE PIPELINE, AS T4 BUILDS IT: bytes -> `pdf/cos/` (`openWithRepair`) -> `pdf/ops/DocumentRewriter::make` -- its one
// pass, D8-35's signature values, then `FullWriter` with its options or `Linearizer` -- five ways: as Stage 7's rewrite,
// packed and renumbered, at version 1.4, linearized, and linearized and packed. T7 and T8 add their passes to the same
// body (D8-32: "every pass of D8-3 except the engine's"). **Stage 8 T7 adds two ways**: the *Smallest* profile with every
// discard, packed; and the *Standard* profile alone -- the images resampled and recompressed, the clean-up -- with no
// engine, so a JBIG2 image is left (`OptimizeOps`); and an AUDIT invariant below.
//
// THE INVARIANTS, each a defect the writers could plausibly have:
//   * REFUSAL -- a copy refused is refused by a reader's or a writer's own key (`error.pdf.*`), never by the
//                linearizer's layout check (`error.pdf.linearizeLayout`, which only a defect of its own reaches);
//   * VERIFY  -- every copy made is one `DocumentRewriter::verify` accepts: it opens with no repair through its own
//                structures, it is packed and linearized as reported, it reaches exactly what it was given, renumbered,
//                each object the same value for value, page for page;
//   * CLEAN   -- and reopened, the copy needs no repair and has the page count the pipeline reported.
//   * AUDIT   -- (Stage 8 T7, D8-13) the space audit's categories sum to the input's size, and to each copy's.
//
// WHAT IS NOT A FINDING: an input the reader cannot open, or one a writer refuses by key -- no root, a damaged page tree.
//
// TWO BOUNDS, AND THE SECOND IS THE ONE THAT BOUNDS THE WORK (Stage 8 guide I-18). The body's cost is linear in the
// objects the reader finds, not in the input's bytes: an object stream packs them, and every one of the five ways writes,
// reopens, walks and compares each of them. `annots-900.pdf` is 682 KB holding 10,824 objects, and each way writes ~3.5 MB.
// Through this body in `x64-release` it took 2.2 s; the same generator at 100, 225, 450 and 900 pages measured each verify
// at 21, 58, 107 and 216 ms. Under the soak's ASan, UBSan and coverage that file took 26 s against libFuzzer's 30 s
// `-timeout`, and a mutation forcing a repair took 36 s -- the first soak's failure (run 47645584252). So an input whose
// table holds more than `kFuzzMaxRewriteObjects` is skipped: `text-900.pdf` and `pages-900.pdf` (1,848) still run.
// The replay in `tests/unit/tst_rewriter.cpp` passes `kNoObjectBound` and runs every corpus file whole.

#ifndef RAWPAGE_TESTS_FUZZ_REWRITEFUZZBODY_H
#define RAWPAGE_TESTS_FUZZ_REWRITEFUZZBODY_H

#include "core/doc/Rewrite.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/DocumentRewriter.h"
#include "pdf/ops/PageOps.h"
#include "pdf/ops/SpaceAudit.h"

#include <QString>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rawpage::fuzz {

struct RewriteVerdict {
    bool ok = true;
    std::string failure;
    int copies = 0;   // copies made and verified -- what the replay counts, so a corpus that reaches nothing shows
    bool skipped = false;   // over a bound: not run at all
};

// Larger inputs are skipped: one input is a bounded amount of work, and the corpus's largest files are the replay's.
inline constexpr std::size_t kFuzzMaxRewriteInput = 1u << 20;
// The bound on the work itself -- the header's TWO BOUNDS. 2,048: the densest file known (`annots-900.pdf`, ~2.4 ms an
// object under the soak's instrumentation) would take about 5 s here, 7 s repaired, a quarter of the 30 s `-timeout`.
inline constexpr std::size_t kFuzzMaxRewriteObjects = 2048;
inline constexpr std::size_t kNoObjectBound = static_cast<std::size_t>(-1);
// How many ways each input is copied -- what a case expects `copies` to be of an input every way accepts. Five at T4,
// seven from T7 (its header).
inline constexpr int kRewriteWays = 7;

inline RewriteVerdict rewriteFuzzOnce(const std::uint8_t* data, std::size_t size, std::size_t maxObjects = kFuzzMaxRewriteObjects)
{
    RewriteVerdict verdict;
    if (size > kFuzzMaxRewriteInput) {
        verdict.skipped = true;
        return verdict;
    }
    const std::string input(reinterpret_cast<const char*>(data), size);
    if (maxObjects != kNoObjectBound) {
        auto counted = pdf::cos::openWithRepair(input);
        if (counted && counted.value().table.entries().size() > maxObjects) {
            verdict.skipped = true;
            return verdict;
        }
    }
    if (const core::SpaceAudit audit = pdf::ops::SpaceAuditor::read(input); audit.total() != static_cast<qint64>(size)) {
        verdict.ok = false;
        verdict.failure = "AUDIT: the input's categories sum to " + std::to_string(audit.total());
        return verdict;
    }
    core::RewriteOptions smallest{true, false, false, 0};
    smallest.optimize = core::OptimizeOptions::smallest();
    smallest.optimize.discard = core::kDiscardAll;
    core::RewriteOptions standard;
    standard.optimize = core::OptimizeOptions::standard();
    const std::vector<core::RewriteOptions> ways{
        {}, {true, true, false, 0}, {false, false, false, 14}, {false, false, true, 0}, {true, false, true, 0}, smallest, standard,
    };
    for (const core::RewriteOptions& options : ways) {
        auto made = pdf::ops::DocumentRewriter::make(input, options);
        if (!made) {
            const QString key(made.error().messageKey);
            if (!key.startsWith(QStringLiteral("error.pdf.")) || key == QStringLiteral("error.pdf.linearizeLayout")) {
                verdict.ok = false;
                verdict.failure = "REFUSAL: " + key.toStdString() + " " + made.error().context.toStdString();
                return verdict;
            }
            continue;
        }
        if (core::Status verified = pdf::ops::DocumentRewriter::verify(made.value().file.bytes, made.value(), options); !verified) {
            verdict.ok = false;
            verdict.failure = "VERIFY: " + QString(verified.error().messageKey).toStdString() + " "
                              + verified.error().context.toStdString() + " (packed " + std::to_string(options.objectStreams)
                              + ", linearized " + std::to_string(options.linearize) + ", version "
                              + std::to_string(options.version) + ")";
            return verdict;
        }
        auto reopened = pdf::cos::openWithRepair(made.value().file.bytes);
        if (!reopened || !reopened.value().usedOriginalXref || reopened.value().report.requiresSaveAs()) {
            verdict.ok = false;
            verdict.failure = "CLEAN: the copy needs a repair";
            return verdict;
        }
        auto walk = pdf::ops::PageOps::walk(reopened.value().table);
        if (walk ? static_cast<int>(walk.value().pages.size()) != made.value().report.pages : made.value().report.pages != 0) {
            verdict.ok = false;
            verdict.failure = "CLEAN: the copy's page count is not the one reported";
            return verdict;
        }
        if (const core::SpaceAudit audit = pdf::ops::SpaceAuditor::read(made.value().file.bytes);
            audit.total() != static_cast<qint64>(made.value().file.bytes.size())) {
            verdict.ok = false;
            verdict.failure = "AUDIT: a copy's categories do not sum to its size";
            return verdict;
        }
        ++verdict.copies;
    }
    return verdict;
}

} // namespace rawpage::fuzz

#endif // RAWPAGE_TESTS_FUZZ_REWRITEFUZZBODY_H
