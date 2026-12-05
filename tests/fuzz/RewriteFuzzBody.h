// The body of `fuzz_rewrite` -- Stage 8 T4, decision D8-32 (`Stage8-SaveExport-Plan.md` §3.9) -- in a header so the
// libFuzzer target and the replay in `tests/unit/tst_rewriter.cpp` share exactly one copy, as `AssemblyFuzzBody.h` does.
//
// THE PIPELINE, AS T4 BUILDS IT: bytes -> `pdf/cos/` (`openWithRepair`) -> `pdf/ops/DocumentRewriter::make` -- its one
// pass, D8-35's signature values, then `FullWriter` with its options or `Linearizer` -- five ways: as Stage 7's rewrite,
// packed and renumbered, at version 1.4, linearized, and linearized and packed. T7 and T8 add their passes to the same
// body (D8-32: "every pass of D8-3 except the engine's").
//
// THE INVARIANTS, each a defect the writers could plausibly have:
//   * REFUSAL -- a copy refused is refused by a reader's or a writer's own key (`error.pdf.*`), never by the
//                linearizer's layout check (`error.pdf.linearizeLayout`, which only a defect of its own reaches);
//   * VERIFY  -- every copy made is one `DocumentRewriter::verify` accepts: it opens with no repair through its own
//                structures, it is packed and linearized as reported, it reaches exactly what it was given, renumbered,
//                each object the same value for value, page for page;
//   * CLEAN   -- and reopened, the copy needs no repair and has the page count the pipeline reported.
//
// WHAT IS NOT A FINDING: an input the reader cannot open, or one a writer refuses by key -- no root, a damaged page tree.

#ifndef RAWPAGE_TESTS_FUZZ_REWRITEFUZZBODY_H
#define RAWPAGE_TESTS_FUZZ_REWRITEFUZZBODY_H

#include "core/doc/Rewrite.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/DocumentRewriter.h"
#include "pdf/ops/PageOps.h"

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
};

// Larger inputs are skipped: one input is a bounded amount of work, and the corpus's largest files are the replay's.
inline constexpr std::size_t kFuzzMaxRewriteInput = 1u << 20;

inline RewriteVerdict rewriteFuzzOnce(const std::uint8_t* data, std::size_t size)
{
    RewriteVerdict verdict;
    if (size > kFuzzMaxRewriteInput) return verdict;
    const std::string input(reinterpret_cast<const char*>(data), size);
    const std::vector<core::RewriteOptions> ways{
        {}, {true, true, false, 0}, {false, false, false, 14}, {false, false, true, 0}, {true, false, true, 0},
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
        ++verdict.copies;
    }
    return verdict;
}

} // namespace rawpage::fuzz

#endif // RAWPAGE_TESTS_FUZZ_REWRITEFUZZBODY_H
