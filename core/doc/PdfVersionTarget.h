// core/doc/PdfVersionTarget -- the PDF version a copy is written as, and the token `documents/targetPdfVersion` stores.
// Stage 8 T9, decisions D8-4 and D8-33 (`Stage8-SaveExport-Plan.md` §3).
//
// A HEADER OF ITS OWN for `core/doc/SaveMode.h`'s reason: the settings table names this enum, and `SettingsSchema.h` is
// included by every settings reader -- `core/doc/Rewrite.h` would bring the space audit into all of them.
//
// `document` (the default): the document's own header. `1.4` ... `1.7`: that version, CLAIMED ONLY WHEN TRUE -- a
// document using something later keeps its own header and the copy's report names what needs more (D8-4,
// `rewrite.versionNeeds`); 1.4 has no object streams, so packing is withheld and said (`rewrite.packingWithheld`).

#ifndef RAWPAGE_CORE_DOC_PDFVERSIONTARGET_H
#define RAWPAGE_CORE_DOC_PDFVERSIONTARGET_H

#include <optional>
#include <string_view>

namespace rawpage::core {

enum class PdfVersionTarget { Document, V14, V15, V16, V17 };

inline constexpr PdfVersionTarget kPdfVersionTargets[] = {PdfVersionTarget::Document, PdfVersionTarget::V14,
                                                          PdfVersionTarget::V15, PdfVersionTarget::V16, PdfVersionTarget::V17};

inline constexpr std::string_view pdfVersionTargetName(PdfVersionTarget value) noexcept
{
    switch (value) {
    case PdfVersionTarget::V14: return "1.4";
    case PdfVersionTarget::V15: return "1.5";
    case PdfVersionTarget::V16: return "1.6";
    case PdfVersionTarget::V17: return "1.7";
    case PdfVersionTarget::Document: break;
    }
    return "document";
}

inline std::optional<PdfVersionTarget> pdfVersionTargetFromName(std::string_view name) noexcept
{
    for (const PdfVersionTarget value : kPdfVersionTargets) {
        if (pdfVersionTargetName(value) == name) return value;
    }
    return std::nullopt;
}

// `core::RewriteOptions::version`'s number: 0 for the document's own, else 14 ... 17.
inline constexpr int pdfVersionNumber(PdfVersionTarget value) noexcept
{
    switch (value) {
    case PdfVersionTarget::V14: return 14;
    case PdfVersionTarget::V15: return 15;
    case PdfVersionTarget::V16: return 16;
    case PdfVersionTarget::V17: return 17;
    case PdfVersionTarget::Document: break;
    }
    return 0;
}

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_PDFVERSIONTARGET_H
