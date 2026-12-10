// core/doc/Conformance -- what a conformance check answers: every violation with its rule, its object and its page, and
// what was NOT checked. Stage 8 T10, decision D8-18 (`Stage8-SaveExport-Plan.md` §3.5; guide A-61 ... A-64). Made by
// `pdf/ops/ConformanceChecker`, whose rule table (`pdf/ops/ConformanceRules.def`) says what each rule reads; shown by
// `ui/dialogs/ConformanceReportDialog`; T11's conforming copy checks its own result with it before it claims anything.
//
// A VIOLATION IS ACTIONABLE OR IT IS NOT REPORTED (D8-18, the roadmap: *"This file is not PDF/A" without a location is
// not actionable*). Each names:
//   * its RULE -- a stable id, the row of the table, and the clause of the standard the target is (`clause`);
//   * its OBJECT -- the object at fault, by number in the document as a save would write it (the numbering every
//     identity in the session uses), or -1 for the file itself: its header, its trailer, what follows its end;
//   * its PAGE -- the first page, in order, whose dictionary reaches that object through anything but another page or
//     the page tree; -1 (*document*) where none does -- the catalog, the document information, an output intent;
//   * its BOX -- for an annotation, its `/Rect`; for an image, where it is first drawn -- in the page's own space, which
//     the report dialog shows; empty where the fault has no place on a page;
//   * its CONTEXT -- the argument of the rule's catalog message: a font's name, an action's type, an Info key.
// One violation per rule and object: a font not embedded is reported once, at the first page that shows it.
//
// WHAT IS NOT CHECKED IS SAID, NEVER IMPLIED BY SILENCE (D8-18): `notChecked` lists, for the target, each requirement of
// the standard the checker does not read -- cross-reference syntax, implementation limits, an ICC profile's own
// validity -- from the table's `UNCHECKED` rows. A report with no violation is therefore *"none of the rules we check
// is broken"*, and the dialog says exactly that.
//
// Pure: QtCore and the standard library -- `rawpage_tests`, under `portable-asan` too.

#ifndef RAWPAGE_CORE_DOC_CONFORMANCE_H
#define RAWPAGE_CORE_DOC_CONFORMANCE_H

#include "core/doc/ConformanceTarget.h"
#include "core/Geometry.h"

#include <QString>

#include <map>
#include <optional>
#include <vector>

namespace rawpage::core {

struct ConformanceViolation {
    QString rule;                     // the table's id: `fontNotEmbedded`
    QString key;                      // its catalog key: `conformance.rule.fontNotEmbedded`
    QString clause;                   // for this target: `ISO 19005-2 6.2.11.4.1`
    long long object = -1;            // -1: the file itself
    int page = -1;                    // -1: the document
    std::optional<PdfRect> box;       // on `page`, in its own space
    QString context;                  // the key's argument; may be empty
};

struct ConformanceUnchecked {
    QString id;
    QString key;                      // `conformance.unchecked.<id>`
    QString clause;
};

struct ConformanceReport {
    ConformanceTarget target = ConformanceTarget::PdfA2b;
    bool claimed = false;                       // the file says it is this target (its identification reads so)
    bool repaired = false;                      // the file was read only by reconstructing its cross-references
    std::vector<ConformanceViolation> violations;   // in page order, the document's first, then the table's order
    std::map<QString, long long> omitted;       // rule id -> violations past `kMaxPerRule`, not listed
    std::vector<ConformanceUnchecked> notChecked;

    static constexpr std::size_t kMaxPerRule = 200;

    bool conforms() const noexcept { return violations.empty() && omitted.empty(); }
    // Violations of `rule`, listed and omitted.
    long long count(const QString& rule) const;
};

// The five reports of one check, in `kConformanceTargets`' order -- one read and one walk serves all five.
struct ConformanceReports {
    std::vector<ConformanceReport> reports;
    const ConformanceReport* of(ConformanceTarget target) const noexcept;
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_CONFORMANCE_H
