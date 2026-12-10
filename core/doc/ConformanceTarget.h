// core/doc/ConformanceTarget -- the five standards a document is checked against, and the token
// `documents/conformanceTarget` stores. Stage 8 T10, decisions D8-18 and D8-33 (`Stage8-SaveExport-Plan.md` §3.5, §3.9).
//
// A HEADER OF ITS OWN for `core/doc/PdfVersionTarget.h`'s reason: the settings table names this enum, and
// `SettingsSchema.h` is included by every settings reader.
//
// THE FIVE (Q4 ✅): PDF/A-1b, 2b and 3b (ISO 19005-1, -2, -3, level B: what a page looks like is kept), and PDF/X-1a
// and X-4 (ISO 15930-4 and -7). Level A and U, and every other PDF/X, are not targets (the plan's §11). The default
// is PDF/A-2b -- the newest part that admits what most documents use (transparency, object streams) and attaches
// only PDF/A -- an as-built choice of T10's, recorded in D8-18's row.

#ifndef RAWPAGE_CORE_DOC_CONFORMANCETARGET_H
#define RAWPAGE_CORE_DOC_CONFORMANCETARGET_H

#include <optional>
#include <string_view>

namespace rawpage::core {

enum class ConformanceTarget { PdfA1b, PdfA2b, PdfA3b, PdfX1a, PdfX4 };

inline constexpr ConformanceTarget kConformanceTargets[] = {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b,
                                                            ConformanceTarget::PdfA3b, ConformanceTarget::PdfX1a,
                                                            ConformanceTarget::PdfX4};
inline constexpr int kConformanceTargetCount = 5;

// The token a setting stores and a catalog key's last segment: `a1b`, `a2b`, `a3b`, `x1a`, `x4`.
inline constexpr std::string_view conformanceTargetName(ConformanceTarget target) noexcept
{
    switch (target) {
    case ConformanceTarget::PdfA1b: return "a1b";
    case ConformanceTarget::PdfA2b: return "a2b";
    case ConformanceTarget::PdfA3b: return "a3b";
    case ConformanceTarget::PdfX1a: return "x1a";
    case ConformanceTarget::PdfX4: return "x4";
    }
    return "a2b";
}

inline std::optional<ConformanceTarget> conformanceTargetFromName(std::string_view name) noexcept
{
    for (const ConformanceTarget target : kConformanceTargets) {
        if (conformanceTargetName(target) == name) return target;
    }
    return std::nullopt;
}

// The standard's own spelling, which no translation changes: `PDF/A-1b`.
inline constexpr std::string_view conformanceTargetTitle(ConformanceTarget target) noexcept
{
    switch (target) {
    case ConformanceTarget::PdfA1b: return "PDF/A-1b";
    case ConformanceTarget::PdfA2b: return "PDF/A-2b";
    case ConformanceTarget::PdfA3b: return "PDF/A-3b";
    case ConformanceTarget::PdfX1a: return "PDF/X-1a";
    case ConformanceTarget::PdfX4: return "PDF/X-4";
    }
    return "PDF/A-2b";
}

// One bit per target, for a rule's row in `pdf/ops/ConformanceRules.def`.
inline constexpr unsigned conformanceTargetBit(ConformanceTarget target) noexcept
{
    return 1u << static_cast<unsigned>(target);
}
inline constexpr unsigned kEveryConformanceTarget = (1u << kConformanceTargetCount) - 1u;

inline constexpr bool isPdfA(ConformanceTarget target) noexcept
{
    return target == ConformanceTarget::PdfA1b || target == ConformanceTarget::PdfA2b || target == ConformanceTarget::PdfA3b;
}

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_CONFORMANCETARGET_H
