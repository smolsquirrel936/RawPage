// core/doc/FormModel -- the document's form as the domain holds it. Stage 9 T3, decision D9-2 (`Stage9-Forms-Plan.md`
// §3.1); T8 adds the dependency graph.
//
// ===========================================================================================
// ONE MODEL, READ FIRST-PARTY, HELD TO THE ENGINE
// ===========================================================================================
// `pdf/ops/FormReader` hydrates it from `/AcroForm` through `pdf/cos/`, because editing needs what PDFium's API does
// not give: each field's object, its dictionary as written, its actions and the form's `/CO`. PDFium stays the
// renderer, and it is THE CHECK: `assess` holds the two readings to each other widget by widget -- the full name, the
// type, the value, the flags and the widget count, read through `FPDFAnnot_GetFormField*` -- and a form they read
// differently is READ-ONLY for filling and design, with the reason (`status()`; D6-3's shape). A disagreement means one
// of the two readers is wrong about what the person will fill, and RawPage cannot tell which.
//
// WHY THE COMPARISON IS HERE: which facts must agree is a domain rule, and `core/` owns domain rules (convention 11).
// The backend supplies the engine's facts; `tst_formmodel` plants each disagreement with no engine linked.
//
// ===========================================================================================
// WHAT A DOCUMENT WITH NO FIRST-PARTY READING HAS
// ===========================================================================================
// An encrypted document (D2-6) or one whose page tree the first-party walk could not follow has no reading: its model
// is built FROM THE ENGINE'S FACTS (`fromEngine`) -- each field's name, type, value and flags, so it is listed and
// searched -- and is read-only, saying why. No field of it has an object, a dictionary or an action.
//
// ===========================================================================================
// BOUNDED
// ===========================================================================================
// A `/Kids` loop ends (each node once); the walk stops past `kMaxFields` fields and below `kMaxDepth` levels and SAYS
// SO (`notes()`), and a form read only up to a bound is read-only: a field the walk never reached cannot be told from
// one that does not exist. `kMaxDepth` is PDFium's own (`CPDF_InteractiveForm`'s recursion limit), so the two readers
// stop at the same level.

#ifndef RAWPAGE_CORE_DOC_FORMMODEL_H
#define RAWPAGE_CORE_DOC_FORMMODEL_H

#include "core/Result.h"
#include "core/doc/FormField.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

namespace rawpage::core {

class TagTree;

// One widget the engine read as a field's, where a page's `/Annots` lists it -- what `assess` compares.
struct FormFieldFact {
    int page = -1;
    int position = -1;        // its index in that page's /Annots
    QString name;             // FPDFAnnot_GetFormFieldName: empty when the engine knows no field for it
    FieldType type = FieldType::Unknown;
    QString value;            // FPDFAnnot_GetFormFieldValue
    std::uint32_t flags = 0;  // FPDFAnnot_GetFormFieldFlags
    int widgets = 0;          // FPDFAnnot_GetFormControlCount
    bool operator==(const FormFieldFact&) const = default;
};

// What the first-party walk met and did not take as it is. Every one is reported, because what a reader skipped is
// what someone will later ask about.
enum class FormNoteKind : std::uint8_t {
    FieldsNotArray,       // /AcroForm /Fields is not an array: no field is read
    NodeNotDictionary,    // an entry of /Fields or /Kids that is not a dictionary
    NodeVisitedTwice,     // a node reached a second time -- a /Kids loop, or one node under two parents
    DepthLimit,           // a node below kMaxDepth levels -- its subtree is not read
    FieldLimit,           // past kMaxFields fields -- the rest are not read
    DuplicateName,        // two fields with one full name: the engine reads them as one
    WidgetOnNoPage,       // a widget no page's /Annots lists
    CalculationNotField,  // a /CO entry that is not a field the walk read
};

struct FormNote {
    FormNoteKind kind = FormNoteKind::NodeNotDictionary;
    long long object = -1;   // the node concerned, where it is an indirect object
    bool operator==(const FormNote&) const = default;
};

// A document-level script (Stage 9 T7, D9-16): a /Names /JavaScript entry by its name, or the JavaScript /OpenAction.
struct DocumentScript {
    QString name;
    QString script;
    bool operator==(const DocumentScript&) const = default;
};

// A widget by its field's index in `fields()` and its own in that field's `widgets`.
struct WidgetRef {
    std::size_t field = 0;
    std::size_t widget = 0;
    bool operator==(const WidgetRef&) const = default;
};

class FormModel {
public:
    static constexpr int kMaxFields = 100000;
    static constexpr int kMaxDepth = 32;

    struct Reading {
        bool present = false;                       // the catalog has an /AcroForm dictionary
        std::vector<FormField> fields;              // terminal fields, depth first in /Fields order
        std::vector<FieldId> calculationOrder;      // /CO, each entry a field the walk read
        std::vector<QString> tabs;                  // one per page: its /Tabs name (R, C, S, A, W), empty when absent
        std::vector<std::vector<WidgetRef>> pages;  // one per page: its field widgets, in /Annots order
        bool needAppearances = false;
        bool hasXfa = false;                        // /XFA present (what it holds is T18's)
        int sigFlags = 0;
        QString da;                                 // the form's /DA
        int quadding = 0;                           // the form's /Q
        QStringList resourceFonts;                  // /DR /Font's resource names, as written
        std::vector<FormNote> notes;
        // Stage 9 T7 (D9-16): the catalog's /Names /JavaScript, in name order, then a JavaScript /OpenAction (named
        // "OpenAction") -- what runs at open, before any field event. Read whether or not there is an /AcroForm.
        std::vector<DocumentScript> documentScripts;
        // Stage 9 T9 (D9-20): the catalog's /OpenAction when it is an ACTION (a destination array is not), with its
        // /Next chain -- what *clear the form when the document opens* is written as: a ResetForm first.
        std::optional<FieldAction> openAction;
    };

    // Unread: refused as not assessed, like a default `Permissions`.
    FormModel();
    // A walk's reading. Editable unless the walk stopped at a bound; `assess` decides the rest.
    static FormModel fromReading(Reading reading);
    // No first-party reading -- the document is encrypted (D2-6) or has no page map. `status()` is `why`. The fields
    // are the engine's (`facts`), one per name, listed and searched and never edited.
    static FormModel fromEngine(const std::vector<FormFieldFact>& facts, int pageCount, Error why);

    // May the form be filled or designed? Success, or why not.
    Status status() const;
    // Read-only from now on, the fields kept: the two readings disagree (D9-2), or the document is read-only.
    void refuse(Error why);

    // D9-2: do the engine's facts and this reading agree, widget by widget? Success, or the first difference as
    // `error.form.readingsDisagree` with what differs in its context. Pure: the caller refuses.
    Status assess(const std::vector<FormFieldFact>& engine) const;

    bool hasForm() const noexcept { return present_ || !fields_.empty(); }
    const std::vector<FormField>& fields() const noexcept { return fields_; }
    std::optional<std::size_t> find(const FieldId& id) const;
    std::optional<std::size_t> findByName(const QString& fullName) const;
    // Every field at or under `name` -- `address` names `address.street` and `address.city`; never `addressee`.
    std::vector<std::size_t> fieldsUnder(const QString& name) const;
    std::vector<std::size_t> requiredFields() const;

    const std::vector<FieldId>& calculationOrder() const noexcept { return calculationOrder_; }
    const std::vector<DocumentScript>& documentScripts() const noexcept { return documentScripts_; }
    // T9 (D9-20): the document's open action, and whether it clears the form -- a ResetForm first, of every field or
    // of those it names. `setOpenAction` is `SetFormOpenActionCommand`'s, as `mutableField` is the value command's.
    const std::optional<FieldAction>& openAction() const noexcept { return openAction_; }
    bool clearsOnOpen() const noexcept { return openAction_ && openAction_->type == QLatin1String("ResetForm"); }
    void setOpenAction(std::optional<FieldAction> action) { openAction_ = std::move(action); }
    int pageCount() const noexcept { return static_cast<int>(tabs_.size()); }
    QString tabs(int page) const;
    const std::vector<WidgetRef>& widgetsOn(int page) const;

    bool needAppearances() const noexcept { return needAppearances_; }
    bool hasXfa() const noexcept { return hasXfa_; }
    int sigFlags() const noexcept { return sigFlags_; }
    const QString& da() const noexcept { return da_; }
    int quadding() const noexcept { return quadding_; }
    const QStringList& resourceFonts() const noexcept { return resourceFonts_; }
    const std::vector<FormNote>& notes() const noexcept { return notes_; }
    // The walk stopped at a bound (FieldLimit or DepthLimit).
    bool truncated() const noexcept;

    // ---- Tab order (Stage 9 T6, D9-9) -------------------------------------------------------------------------------
    // The object numbers the structure tree's `/OBJR` kids name on `page`, in its reading order (depth first) -- what
    // `/Tabs /S` follows. A pure function of the tree, so the caller hands it to `tabOrder` without this model naming it.
    using StructureOrder = std::function<std::vector<long long>(int page)>;
    static std::vector<long long> structureOrder(const TagTree& tags, int page);

    // EVERY field widget of `page` in the order Tab visits it, the ones it skips included, by the page's `/Tabs`:
    //   * `R` -- ROWS: the topmost widget left starts a row, and every widget whose vertical centre lies inside that
    //     widget's height joins it; a row is read left to right, and rows top to bottom. A band rather than an exact
    //     top, because a real form's row is rarely level to the point (PDFium's own iterator bands the same way);
    //   * `C` -- COLUMNS: the same with the axes exchanged, a column read top to bottom, columns left to right;
    //   * `S` -- THE STRUCTURE: the widgets `structure` names, in its order, then any it does not, in `/Annots` order;
    //   * anything else, or none -- `/Annots` order (ISO 32000-2's `A` and `W`, and Acrobat's manual order).
    // In page space, unrotated: a page shown turned is tabbed as it was written. A widget with no rectangle follows
    // the ones that have one, in `/Annots` order.
    std::vector<WidgetRef> tabOrder(int page, const StructureOrder& structure = {}) const;

    // Whether Tab stops at `ref`: a field a person fills or presses (text, check box, radio button, combo, list, push
    // button -- not a signature, whose signing is Stage 11's, nor a field of no known kind), NOT READ-ONLY, and its
    // widget not hidden (`/F` Hidden or NoView). A form that may not be filled (`status()`) has no stop.
    bool isTabStop(const WidgetRef& ref) const;

    // The stop after `from` (forward) or before it. With no `from`, the first stop at or after `startPage` (or the
    // last at or before it, backward). `acrossPages` (`forms/tabAcrossPages`): on, the next page's stops follow the
    // last of this one, WRAPPING at the end of the document; off, Tab stays inside `from`'s page and STOPS at its last
    // stop (and Shift+Tab at its first) -- nullopt. Nullopt too when there is no stop at all.
    std::optional<WidgetRef> nextTabStop(std::optional<WidgetRef> from, int startPage, bool forward, bool acrossPages,
                                         const StructureOrder& structure = {}) const;

    // A FIELD TO CHANGE -- for a command's `apply()` and `revert()`, which the journal hands a mutable `Document`
    // (D3-10): `SetFieldValuesCommand` since Stage 9 T5, and tests reaching a name through it, each saying so where it
    // does (convention 19). Null for an id the model does not hold.
    FormField* mutableField(const FieldId& id);

    // A SHA-256 of every modelled fact and of whether the form may be changed, for `Document::modelHash`.
    QByteArray digest() const;

private:
    bool present_ = false;
    std::vector<FormField> fields_;
    std::vector<FieldId> calculationOrder_;
    std::vector<DocumentScript> documentScripts_;
    std::optional<FieldAction> openAction_;
    std::vector<QString> tabs_;
    std::vector<std::vector<WidgetRef>> pages_;
    bool needAppearances_ = false;
    bool hasXfa_ = false;
    int sigFlags_ = 0;
    QString da_;
    int quadding_ = 0;
    QStringList resourceFonts_;
    std::vector<FormNote> notes_;
    std::optional<Error> refusal_;
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_FORMMODEL_H
