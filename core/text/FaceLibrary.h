// core/text/FaceLibrary -- the faces typed and drawn text is set in, as BYTES. Stage 8c T2, decision D8c-3
// (`Stage8c-Scripts-Plan.md` §3.2).
//
// ---------------------------------------------------------------------------------------------
// THE HOST LENDS BYTES; THIS DECIDES WHAT THEY MAY BE USED FOR
// ---------------------------------------------------------------------------------------------
// `core/` names no platform font API. The composition root hands the library a SOURCE -- the backend's
// (`IDocumentBackend::fontSource`, the same path Stage 8 T11 embeds a missing font by), or in the portable suites a
// stand-in reading `tests/fonts/` -- and the library asks it for a family by name, EXACTLY (`FontFaceRequest::
// exactFamily`): a substitute the resolver would offer is no answer, because `ScriptFaces` walks its own list of
// families and must know when one is absent.
//
// What comes back is READ here, not trusted:
//   * its `cmap` -- format 12 (the whole of Unicode) preferred, else format 4 (the BMP) -- which is the only judge of
//     whether the face draws a character (D8c-3a: "each character is checked against the chosen face's own cmap");
//   * its `OS/2.fsType`: a face whose licence forbids what Stage 8c does with it -- embed a subset in a document
//     someone may go on editing -- is ABSENT. Restricted (bits 0-3 exactly 0x0002), no subsetting (0x0100) or bitmap
//     embedding only (0x0200) is refused; preview-and-print (0x0004), editable (0x0008) and installable (0) are not.
//     The rule is `pdf/ops/OptimizeOps`' for an embedded font's subset (Stage 8 T8), word for word: one face cannot be
//     usable to one writer and forbidden to another. A face with no `OS/2` table reads as installable, as there.
//   * `maxp.numGlyphs` and `head.unitsPerEm`, so a `cmap` naming a glyph past the face's end maps nothing.
//
// WHAT IS KEPT -- THE COVERAGE ALWAYS, THE BYTES ONLY FOR A FACE THAT DRAWS. The composition root builds one library
// for the process, and each family is asked of the source ONCE for its coverage (`face`), an absence included. The
// face's `cmap` and metrics are kept; its BYTES are dropped. They are asked again, once, and from then on kept, only
// when something is to be drawn in it (`bytes`). Measured at T2 (2026-12-24): a character no face draws -- an emoji --
// sends the walk of `ScriptFaces` through all fifteen families, the CJK collections among them tens of megabytes each;
// kept whole, one emoji typed would hold all of them for the life of the process. A face that draws is read twice in
// all; a face that was only consulted costs its `cmap` (about 8 bytes a character). Thread-safe: layout runs on the UI
// thread and the copy and export workers alike. A face is handed out as `shared_ptr<const Face>` and never changes.
//
// Pure and headless, like the rest of `core/text/`. No ICU here -- the script a character belongs to is
// `ScriptFaces`' question.

#ifndef RAWPAGE_CORE_TEXT_FACELIBRARY_H
#define RAWPAGE_CORE_TEXT_FACELIBRARY_H

#include "core/doc/Rewrite.h"   // EngineFontSource, FontFaceRequest

#include <QString>

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rawpage::core::text {

// Why a family has no face. `None` means it has one.
enum class FaceAbsence : std::uint8_t {
    None,
    NoSource,    // the library was given an empty source
    NotFound,    // the source has no face of that family (or only a substitute)
    NotAFace,    // the bytes are not an sfnt with a usable Unicode `cmap`
    Forbidden,   // `OS/2.fsType` forbids embedding a subset
};
const char* faceAbsenceName(FaceAbsence absence) noexcept;

// The fsType rule above, alone, so a case can hold it to `OptimizeOps`'.
bool fsTypePermitsSubsetEmbedding(unsigned fsType) noexcept;

class Face {
public:
    // The face these bytes are, or null with the reason in `why` (`NotAFace`, `Forbidden`). `family` is the name it
    // was asked for, kept for the log and for `ScriptFaces`' answer. The bytes are read, not kept.
    static std::shared_ptr<const Face> read(QString family, std::string_view bytes, FaceAbsence* why = nullptr);

    const QString& family() const noexcept { return family_; }
    std::size_t byteCount() const noexcept { return byteCount_; }
    unsigned fsType() const noexcept { return fsType_; }
    int unitsPerEm() const noexcept { return unitsPerEm_; }
    int glyphCount() const noexcept { return glyphCount_; }
    std::size_t mappedCount() const noexcept { return map_.size(); }
    // The cmap subtable read: 12 or 4.
    int cmapFormat() const noexcept { return cmapFormat_; }

    // The glyph `c` maps to; 0 (`.notdef`) when the face does not draw it.
    unsigned glyphFor(char32_t c) const noexcept;
    bool covers(char32_t c) const noexcept { return glyphFor(c) != 0; }

private:
    Face() = default;
    QString family_;
    std::size_t byteCount_ = 0;
    unsigned fsType_ = 0;
    int unitsPerEm_ = 0;
    int glyphCount_ = 0;
    int cmapFormat_ = 0;
    std::vector<std::pair<char32_t, std::uint16_t>> map_;   // sorted by character; glyph never 0
};

class FaceLibrary {
public:
    explicit FaceLibrary(EngineFontSource source);

    // The face of `family`, upright at weight 400, loaded on the first ask; null when absent (`absence` says why).
    std::shared_ptr<const Face> face(const QString& family);
    // Why `face(family)` is null; `None` when it is not. Asks the source if nothing has yet.
    FaceAbsence absence(const QString& family);
    // The face's bytes, to embed: asked of the source the first time and kept from then on. Null when the family has
    // no face (`face` null), or when the source answers differently from the first time (a font replaced meanwhile:
    // the coverage read would no longer describe the bytes).
    std::shared_ptr<const std::string> bytes(const QString& family);
    // How many times the source has been asked: once per family for its coverage, once more for a face that draws.
    int sourceCalls() const;

private:
    struct Entry {
        std::shared_ptr<const Face> face;
        FaceAbsence absence = FaceAbsence::None;
        std::shared_ptr<const std::string> bytes;   // null until `bytes` asks
    };
    Entry& entryLocked(const QString& family);
    Result<std::string> askLocked(const QString& family);

    EngineFontSource source_;
    mutable std::mutex mutex_;
    std::map<QString, Entry> entries_;
    int sourceCalls_ = 0;
};

} // namespace rawpage::core::text

#endif // RAWPAGE_CORE_TEXT_FACELIBRARY_H
