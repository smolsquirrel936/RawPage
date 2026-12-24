// fuzz_text_shaper -- Stage 8c T3, decision D8c-4 (`Stage8c-Scripts-Plan.md` §3.3): bytes as text, ordered, itemized,
// shaped and broken into lines by `core/text/TextShaper` over `tests/fonts/`' faces, under the invariants
// `tests/fuzz/TextShaperFuzzBody.h` states. Linux CI only (`portable-fuzz`, and the ten-minute soak);
// `tests/unit/tst_textshaper.cpp` replays the same body on every `ctest` run.
//
//     ./bin/fuzz_text_shaper fuzz-work/shaper tests/unicode/shaper-seeds -max_total_time=60

#include "tests/fuzz/TextShaperFuzzBody.h"

#include <cstdio>
#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const rawpage::fuzz::TextShaperVerdict verdict = rawpage::fuzz::textShaperFuzzOnce(data, size);
    if (!verdict.ok) {
        // abort(), as the parser target explains: libFuzzer records an input only if the process dies.
        std::fprintf(stderr, "text shaper invariant violated: %s\n", verdict.failure.c_str());
        std::abort();
    }
    return 0;
}
