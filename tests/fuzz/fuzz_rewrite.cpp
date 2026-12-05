// fuzz_rewrite -- Stage 8 T4, decision D8-32 (`Stage8-SaveExport-Plan.md` §3.9): bytes as a whole file, copied by
// `pdf/ops/DocumentRewriter` five ways -- packed, renumbered, at 1.4, linearized -- and each copy re-read and verified,
// under the invariants `tests/fuzz/RewriteFuzzBody.h` states. Linux CI only (`portable-fuzz`, and the ten-minute soak);
// `tests/unit/tst_rewriter.cpp` replays the same body over the corpus on every `ctest` run.
//
//     ./bin/fuzz_rewrite fuzz-work/rewrite corpus/ordinary corpus/malformed corpus/signed -max_total_time=60

#include "tests/fuzz/RewriteFuzzBody.h"

#include <cstdio>
#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const rawpage::fuzz::RewriteVerdict verdict = rawpage::fuzz::rewriteFuzzOnce(data, size);
    if (!verdict.ok) {
        // abort(), as the parser target explains: libFuzzer records an input only if the process dies.
        std::fprintf(stderr, "rewrite invariant violated: %s\n", verdict.failure.c_str());
        std::abort();
    }
    return 0;
}
