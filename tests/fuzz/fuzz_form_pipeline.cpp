// fuzz_form_pipeline -- Stage 9 T3, guide case A-16 (`Stage9-Forms-Testing-Guide.md` §5.3; D9-2): bytes through the
// backend's first-party walk, `pdf/ops/FormReader` and `core::FormModel`, under the invariants
// `tests/fuzz/FormPipelineFuzzBody.h` states. Linux CI only (`portable-fuzz`, and the ten-minute soak);
// `tests/unit/tst_formpipeline.cpp` replays the same body on every `ctest` run.
//
//     ./bin/fuzz_form_pipeline fuzz-work/form corpus/forms corpus/malformed -max_total_time=60

#include "tests/fuzz/FormPipelineFuzzBody.h"

#include <cstdio>
#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const rawpage::fuzz::FormVerdict verdict = rawpage::fuzz::formPipelineFuzzOnce(data, size);
    if (!verdict.ok) {
        // abort(), as the parser target explains: libFuzzer records an input only if the process dies.
        std::fprintf(stderr, "form pipeline invariant violated: %s\n", verdict.failure.c_str());
        std::abort();
    }
    return 0;
}
