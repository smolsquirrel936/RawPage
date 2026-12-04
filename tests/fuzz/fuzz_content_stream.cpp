// fuzz_content_stream -- Stage 8 T3, decision D8-32 (`Stage8-SaveExport-Plan.md` §3): bytes as a content stream, through
// `pdf/cos/ContentStreamParser` and `pdf/ops/ContentWalker`, under the invariants `tests/fuzz/ContentStreamFuzzBody.h`
// states. Linux CI only (`portable-fuzz`, and the ten-minute soak); `tests/unit/tst_contentstream.cpp` replays the same
// body over the corpus's own content streams on every `ctest` run.
//
//     ./bin/fuzz_content_stream fuzz-work/content corpus/export corpus/malformed -max_total_time=60

#include "tests/fuzz/ContentStreamFuzzBody.h"

#include <cstdio>
#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const rawpage::fuzz::ContentVerdict verdict = rawpage::fuzz::contentStreamFuzzOnce(data, size);
    if (!verdict.ok) {
        // abort(), as the parser target explains: libFuzzer records an input only if the process dies.
        std::fprintf(stderr, "content stream invariant violated: %s\n", verdict.failure.c_str());
        std::abort();
    }
    return 0;
}
