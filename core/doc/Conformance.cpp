// core/doc/Conformance -- implementation. Stage 8 T10, D8-18. The header says what a report holds.

#include "core/doc/Conformance.h"

namespace rawpage::core {

long long ConformanceReport::count(const QString& rule) const
{
    long long n = 0;
    for (const ConformanceViolation& violation : violations) {
        if (violation.rule == rule) ++n;
    }
    if (const auto found = omitted.find(rule); found != omitted.end()) n += found->second;
    return n;
}

const ConformanceReport* ConformanceReports::of(ConformanceTarget target) const noexcept
{
    for (const ConformanceReport& report : reports) {
        if (report.target == target) return &report;
    }
    return nullptr;
}

} // namespace rawpage::core
