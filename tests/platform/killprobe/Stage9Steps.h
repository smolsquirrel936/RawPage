// tests/platform/killprobe/Stage9Steps -- Stage 9's write path in the kill rotation: `rawpage_killprobe stage9` runs one
// step at a time, and `tst_recoverykill` runs them again to know what any number of them left. Stage 9 guide case A-30
// (`Stage9-Forms-Testing-Guide.md` §5.5), Stage 9 T5.
//
// DETERMINISTIC BY CONSTRUCTION, as `Stage8Steps.h` is: every value is a function of the step's number alone, so step k
// built in the probe and step k built in the harness are the same command. Fields are found by NAME in the document the
// step is built for, so the step names the same field in both.
//
// THE CYCLE, three steps over `forms/invoice.pdf`, with c = (k - 1) % 3 and r = ((k - 1) / 3) % 3 + 1 the row:
//   c == 0   one text field: qty<r> set to k % 9 + 1 -- what a person's commit is
//   c == 1   five fields at once: price<r>, line<r>, subtotal, tax and total -- what a commit and its cascade are (Stage 9
//            T8's calculation, given here as the values it would give: the replay must write them, never compute them)
//   c == 2   the date field, with a display text unlike its value -- what a formatted field is (D9-4)
// Every value differs from the one before it, so the cycle runs forever without a refusal.

#ifndef RAWPAGE_TESTS_PLATFORM_KILLPROBE_STAGE9STEPS_H
#define RAWPAGE_TESTS_PLATFORM_KILLPROBE_STAGE9STEPS_H

#include "core/cmd/Command.h"
#include "core/cmd/commands/FormCommands.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"

#include <QString>

#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

namespace rawpage::tests::killsteps {

inline constexpr int kStage9Cycle = 3;
inline constexpr const char* kStage9Fixture = "forms/invoice.pdf";

inline std::optional<core::FieldId> stage9Field(const core::Document& document, const QString& name)
{
    const auto& fields = document.forms().fields();
    const auto found = std::find_if(fields.begin(), fields.end(), [&name](const core::FormField& f) { return f.name == name; });
    if (found == fields.end()) return std::nullopt;
    return found->id;
}

// Step `k` (1-based) of the cycle, for `document`; null when the document has not the invoice's fields.
inline std::unique_ptr<core::Command> stage9Step(int k, const core::Document& document)
{
    const int row = ((k - 1) / kStage9Cycle) % 3 + 1;
    std::vector<core::FieldValueChange> changes;
    const auto set = [&](const QString& name, const QString& value, std::optional<QString> display = std::nullopt) {
        const std::optional<core::FieldId> id = stage9Field(document, name);
        if (!id) return false;
        core::FieldValueChange change;
        change.id = *id;
        change.value = core::FieldValue{core::ValueForm::Text, {value}};
        change.display = std::move(display);
        changes.push_back(std::move(change));
        return true;
    };
    bool found = true;
    switch ((k - 1) % kStage9Cycle) {
    case 0:
        found = set(QStringLiteral("qty%1").arg(row), QString::number(k % 9 + 1));
        break;
    case 1: {
        const double price = 10.0 + k * 0.25;
        found = set(QStringLiteral("price%1").arg(row), QString::number(price)) && set(QStringLiteral("line%1").arg(row), QString::number(price * 2))
                && set(QStringLiteral("subtotal"), QString::number(price * 3)) && set(QStringLiteral("tax"), QString::number(price * 0.3))
                && set(QStringLiteral("total"), QString::number(price * 3.3));
        break;
    }
    default:
        found = set(QStringLiteral("date"), QStringLiteral("2026-12-%1").arg(k % 28 + 1, 2, 10, QLatin1Char('0')),
                    QStringLiteral("%1 December 2026").arg(k % 28 + 1));
        break;
    }
    if (!found) return nullptr;
    return std::make_unique<core::SetFieldValuesCommand>(std::move(changes));
}

} // namespace rawpage::tests::killsteps

#endif // RAWPAGE_TESTS_PLATFORM_KILLPROBE_STAGE9STEPS_H
