// tests/render/WindowsFaces.h -- THIS MACHINE'S FACES lent to typed text for as long as one lives, as the composition root
// lends them (`app/CompositionRoot.cpp`), and PDFium's font bridge for the rest. Stage 8c T6, shared from T7.
//
// A case that holds none draws as Stage 6 did -- D6-7's faces, every other character refused or replaced (D8c-4 (g)) --
// which is what the Stage 6 to 8 cases in these files still grade. One at a time; it uninstalls on the way out.
//
// What it does NOT cover (convention 19): the composition root's own lending (`tests/composition`), and Linux, which has
// none of these faces (`tests/support/TestFaces.h` lends the stand-ins there).

#ifndef RAWPAGE_TESTS_RENDER_WINDOWSFACES_H
#define RAWPAGE_TESTS_RENDER_WINDOWSFACES_H

#include <catch2/catch_test_macros.hpp>

#include "core/doc/TypedText.h"
#include "core/text/FaceLibrary.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/render/FontResolverBridge.h"
#include "platform/win/WinFontResolver.h"

namespace rawpage::tests {

struct LentWindowsFaces {
    platform::win::WinFontResolver resolver;
    pdf::DocumentBackendImpl backend;
    core::text::FaceLibrary faces{backend.fontSource()};
    LentWindowsFaces()
    {
        REQUIRE(pdf::render::FontResolverBridge::install(resolver));
        core::setTypedTextFaces(&faces);
    }
    ~LentWindowsFaces()
    {
        core::setTypedTextFaces(nullptr);
        pdf::render::FontResolverBridge::uninstall();
    }
    LentWindowsFaces(const LentWindowsFaces&) = delete;
    LentWindowsFaces& operator=(const LentWindowsFaces&) = delete;
};

} // namespace rawpage::tests

#endif
