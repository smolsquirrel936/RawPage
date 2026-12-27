// The body of `fuzz_form_pipeline` -- Stage 9 T3, guide case A-16 (`Stage9-Forms-Testing-Guide.md` §5.3; D9-2,
// `Stage9-Forms-Plan.md` §3) -- in a header so the libFuzzer target and the replay in
// `tests/unit/tst_formpipeline.cpp` share exactly one copy, the arrangement `AnnotPipelineFuzzBody.h` documents.
//
// -------------------------------------------------------------------------------------------
// THE PIPELINE, AS FAR AS T3 BUILDS IT -- the READING half
// -------------------------------------------------------------------------------------------
// bytes -> `pdf/cos/` (through `MutationSinkImpl::open`, the backend's own walk) -> `pdf/ops/FormReader` ->
// `core::FormModel` -> its lookups, its digest, its own facts assessed, and `SearchEngine::fieldUnits`. The plan
// names later halves for the same target: T5's fill commands and T4's appearances join this body, not a new one.
//
// THE INVARIANTS, each one a defect the reader or the model could plausibly have:
//   * BOUNDED   -- at most `kMaxFields` fields; a walk that noted a bound is read-only by key, and one that noted none
//                  is not refused;
//   * IDENTITY  -- every field has an identity, no two share one, each round-trips through its text and `find`
//                  returns its own index;
//   * PAGES     -- one listing and one `/Tabs` per page the walk read; every listed widget exists, is on that page,
//                  and is listed exactly once, in ascending `/Annots` position; a widget on no page is listed nowhere;
//   * CALCULATE -- every `/CO` entry kept is a field of the model;
//   * NAMES     -- `findByName` finds a field of that name and `fieldsUnder` a name includes the field;
//   * DIGEST    -- the same reading twice digests the same, and a value changed through the commands' door does not;
//   * AGREEMENT -- where no two fields share a name and none is nameless, the model ASSESSES AS AGREEING with the
//                  facts it would state itself: `assess` refusing a reading against its own image is a comparison
//                  that refuses everything, which is the fault that would make every form read-only;
//   * SEARCH    -- every unit `fieldUnits` makes is a field's name or its value, on the widget's page, its locator a
//                  field's name; no password's value is ever one.
//
// WHAT IS NOT A FINDING: an input the sink cannot walk (`fuzz_cos_parser`'s ground), and a reading that disagrees with
// PDFium -- this body has no engine, and that comparison is A-11's over the corpus.

#ifndef RAWPAGE_TESTS_FUZZ_FORMPIPELINEFUZZBODY_H
#define RAWPAGE_TESTS_FUZZ_FORMPIPELINEFUZZBODY_H

#include "core/doc/FormModel.h"
#include "core/text/SearchEngine.h"
#include "pdf/ops/FormReader.h"
#include "pdf/ops/MutationSinkImpl.h"

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rawpage::fuzz {

struct FormVerdict {
    bool ok = true;
    bool read = false;          // the sink walked a page tree, so the reader ran
    std::size_t fields = 0;
    std::size_t widgets = 0;
    std::string failure;
};

// The facts PDFium would state about `model`, were it to read the form exactly as the model does: one per listed
// widget. What `assess` must agree with.
inline std::vector<core::FormFieldFact> selfFacts(const core::FormModel& model)
{
    std::vector<core::FormFieldFact> out;
    for (int page = 0; page < model.pageCount(); ++page) {
        for (const core::WidgetRef& ref : model.widgetsOn(page)) {
            const core::FormField& field = model.fields()[ref.field];
            const core::FieldWidget& widget = field.widgets[ref.widget];
            out.push_back(core::FormFieldFact{page, widget.position, field.name, field.type,
                                              field.comparableValue().value_or(QString()), field.flags,
                                              static_cast<int>(field.widgets.size())});
        }
    }
    return out;
}

// The invariants over one reading; `pages` is how many pages the walk read. Returns the failure, or nothing.
inline std::optional<std::string> checkFormReading(const core::FormModel::Reading& reading, std::size_t pages)
{
    // BOUNDED
    if (reading.fields.size() > static_cast<std::size_t>(core::FormModel::kMaxFields)) return std::string("fields past the bound");
    bool bounded = false;
    bool duplicated = false;
    for (const core::FormNote& note : reading.notes) {
        bounded = bounded || note.kind == core::FormNoteKind::DepthLimit || note.kind == core::FormNoteKind::FieldLimit;
        duplicated = duplicated || note.kind == core::FormNoteKind::DuplicateName;
    }
    const core::FormModel model = core::FormModel::fromReading(reading);
    if (bounded && (model.status() || model.status().error().messageKey != QLatin1String("error.form.truncated")))
        return std::string("a truncated form that is not read-only by key");
    if (!bounded && !model.status()) return std::string("a whole reading refused");

    // IDENTITY and NAMES
    std::set<core::FieldId> ids;
    std::set<QString> names;
    bool nameless = false;
    for (std::size_t index = 0; index < model.fields().size(); ++index) {
        const core::FormField& field = model.fields()[index];
        if (!field.id.isValid()) return std::string("a field with no identity");
        if (!ids.insert(field.id).second) return std::string("two fields with one identity");
        if (core::FieldId::fromString(field.id.toString()) != field.id) return std::string("an identity whose text does not read back");
        if (model.find(field.id) != index) return std::string("find does not return the field's own index");
        if (!names.insert(field.name).second && !duplicated) return std::string("two fields with one name and no note");
        nameless = nameless || field.name.isEmpty();
        const std::optional<std::size_t> named = model.findByName(field.name);
        if (!named || model.fields()[*named].name != field.name) return std::string("findByName misses a field");
        if (!field.name.isEmpty()) {
            const std::vector<std::size_t> under = model.fieldsUnder(field.name);
            bool self = false;
            for (const std::size_t at : under) self = self || at == index;
            if (!self) return std::string("fieldsUnder a name leaves out its own field");
        }
        (void)field.comparableValue();
        if (field.isPassword() && !field.searchableValue().isEmpty()) return std::string("a password's value is searchable");
    }

    // PAGES
    if (reading.pages.size() != pages || reading.tabs.size() != pages) return std::string("not one listing and one /Tabs per page");
    std::set<std::pair<std::size_t, std::size_t>> listed;
    std::size_t widgets = 0;
    for (std::size_t page = 0; page < pages; ++page) {
        int last = -1;
        for (const core::WidgetRef& ref : reading.pages[page]) {
            if (ref.field >= reading.fields.size() || ref.widget >= reading.fields[ref.field].widgets.size())
                return std::string("a listing that names no widget");
            const core::FieldWidget& widget = reading.fields[ref.field].widgets[ref.widget];
            if (widget.page != static_cast<int>(page)) return std::string("a widget listed by a page it is not on");
            if (widget.position <= last) return std::string("a page's widgets out of /Annots order");
            last = widget.position;
            if (!listed.emplace(ref.field, ref.widget).second) return std::string("a widget listed twice");
        }
    }
    for (std::size_t index = 0; index < reading.fields.size(); ++index) {
        for (std::size_t w = 0; w < reading.fields[index].widgets.size(); ++w) {
            ++widgets;
            const bool onPage = reading.fields[index].widgets[w].page >= 0;
            if (onPage != (listed.count({index, w}) != 0)) return std::string("a widget on a page and not listed, or on none and listed");
        }
    }

    // CALCULATE
    for (const core::FieldId& id : reading.calculationOrder) {
        if (!model.find(id)) return std::string("a calculation entry that is no field");
    }

    // DIGEST
    const QByteArray digest = model.digest();
    if (core::FormModel::fromReading(reading).digest() != digest) return std::string("one reading, two digests");
    if (!model.fields().empty()) {
        core::FormModel changed = model;
        core::FormField* field = changed.mutableField(model.fields().front().id);
        if (field == nullptr) return std::string("mutableField misses a field find has");
        field->value = core::FieldValue{core::ValueForm::Text, {field->value.first() + QStringLiteral("\u2022")}};
        if (changed.digest() == digest) return std::string("a value changed and the digest did not");
    }

    // AGREEMENT
    if (!duplicated && !nameless && !model.assess(selfFacts(model))) return std::string("a reading that disagrees with its own facts");

    // SEARCH
    if (const auto units = core::text::SearchEngine::fieldUnits(model)) {
        for (const auto& [page, part] : *units) {
            if (part->part != core::text::SearchEngine::kStoreFieldsPart) return std::string("a field part that is not the model's");
            for (const core::text::SearchUnit& unit : part->units) {
                if (unit.page != page || unit.contentClass != core::text::ContentClass::Fields) return std::string("a field unit misplaced");
                const std::optional<std::size_t> owner = model.findByName(unit.locator);
                if (!owner) return std::string("a field unit whose locator names no field");
                const core::FormField& field = model.fields()[*owner];
                if (unit.field == core::text::SearchUnit::Field::FieldValue && field.isPassword() && !duplicated)
                    return std::string("a password's value searched");
            }
        }
    } else if (model.hasForm()) {
        return std::string("a form with no field units");
    }
    (void)widgets;
    return std::nullopt;
}

inline FormVerdict formPipelineFuzzOnce(const std::uint8_t* data, std::size_t size)
{
    FormVerdict verdict;
    auto sink = pdf::ops::MutationSinkImpl::open(std::string_view(reinterpret_cast<const char*>(data), size));
    if (!sink) return verdict;
    const core::FormModel::Reading reading = pdf::ops::FormReader::read(sink.value()->table(), sink.value()->pages());
    verdict.read = true;
    verdict.fields = reading.fields.size();
    for (const core::FormField& field : reading.fields) verdict.widgets += field.widgets.size();
    if (const std::optional<std::string> failed = checkFormReading(reading, sink.value()->pages().pages.size())) {
        verdict.ok = false;
        verdict.failure = *failed;
    }
    return verdict;
}

} // namespace rawpage::fuzz

#endif // RAWPAGE_TESTS_FUZZ_FORMPIPELINEFUZZBODY_H
