// fuzz_field_script -- Stage 9 T7, guide case A-54 (`Stage9-Forms-Testing-Guide.md` §5.7; D9-13, D9-14, D9-15): a form's
// script through the host, inside its budgets, under the invariants `tests/fuzz/FieldScriptFuzzBody.h` states. Linux CI
// only (`portable-fuzz`, and the ten-minute soak); `tests/unit/tst_fieldscript.cpp` replays the same body on every
// `ctest` run.
//
//     ./bin/fuzz_field_script fuzz-work/script tests/fuzz/seeds/field-script -max_total_time=60

#include "tests/fuzz/FieldScriptFuzzBody.h"

#include <cstdio>
#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const rawpage::fuzz::FieldScriptVerdict verdict = rawpage::fuzz::fieldScriptFuzzOnce(data, size);
    if (!verdict.ok) {
        // abort(), as the parser target explains: libFuzzer records an input only if the process dies.
        std::fprintf(stderr, "field script invariant violated: %s\n", verdict.failure.c_str());
        std::abort();
    }
    return 0;
}
