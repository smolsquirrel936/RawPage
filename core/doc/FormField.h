// core/doc/FormField -- one form field as the domain holds it. Stage 9 T3, decision D9-2 (`Stage9-Forms-Plan.md` §3.1).
//
// ===========================================================================================
// WHAT A FIELD IS HERE
// ===========================================================================================
// A TERMINAL field of the catalog's `/AcroForm /Fields` tree (ISO 32000-1 §12.7.3.1): the node that carries a value
// and whose `/Kids`, when it has any, are its widgets. A non-terminal node -- `person` above `person.first` -- is a
// name and a place inherited attributes come from; it is not a field of its own here, and its name is reached through
// `FormModel::fieldsUnder`. Every attribute ISO 32000-1 Table 220 calls inheritable (`/FT`, `/Ff`, `/V`, `/DV`) and
// the variable-text ones of §12.7.3.3 (`/DA`, `/Q`) and `/MaxLen` and `/Opt` are RESOLVED at read -- what the field
// means, not where the file wrote it -- and `inherited` names the keys that came from an ancestor, so an edit that
// starts from the dictionary on disk (D9-3) knows which keys the field's own dictionary does not hold.
//
// IDENTITY IS NOT THE NAME (D9-2). A rename changes the name; a command names the field by `FieldId`, which is the
// field's object number when it was read, its place in its parent when it is a direct object (as AnnotationId's
// `Direct`), and -- when RawPage made it (Stage 9 T13) -- the identifier written as its first widget's `/NM`.
//
// WHAT IS NOT HERE: appearances -- built by `pdf/ops/FieldAppearanceBuilder` (T4) from what `WidgetLook` holds -- XFA (T18, `core/forms/XfaPacket`), the
// dependency graph (T8). The rich-text value `/RV` and a field's `/Lock` and `/SV` are carried in the file and
// preserved by D9-3's rule; nothing models them yet.
//
// PURE: QtCore and std only, no engine -- `tst_formfield`.

#ifndef RAWPAGE_CORE_DOC_FORMFIELD_H
#define RAWPAGE_CORE_DOC_FORMFIELD_H

#include "core/Geometry.h"

#include <QLatin1String>
#include <QString>
#include <QStringList>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace rawpage::core {

// The field's kind, from `/FT` and the button and choice flags. THE VALUES ARE PDFIUM'S `FPDF_FORMFIELD_*` -- the
// engine's reading is compared with this one (`FormModel::assess`), and `pdf/render` asserts the equality, so a
// renumbering here is a compile error there rather than a silent disagreement.
enum class FieldType : std::uint8_t {
    Unknown = 0,
    PushButton = 1,
    CheckBox = 2,
    RadioButton = 3,
    ComboBox = 4,
    ListBox = 5,
    Text = 6,
    Signature = 7,
};

// `/Ff` bits, ISO 32000-1 Tables 221, 226, 228 and 230. Bit n of the standard is `1 << (n - 1)`.
namespace FieldFlag {
inline constexpr std::uint32_t ReadOnly = 1u << 0;
inline constexpr std::uint32_t Required = 1u << 1;
inline constexpr std::uint32_t NoExport = 1u << 2;
inline constexpr std::uint32_t Multiline = 1u << 12;
inline constexpr std::uint32_t Password = 1u << 13;
inline constexpr std::uint32_t NoToggleToOff = 1u << 14;
inline constexpr std::uint32_t Radio = 1u << 15;
inline constexpr std::uint32_t Pushbutton = 1u << 16;
inline constexpr std::uint32_t Combo = 1u << 17;
inline constexpr std::uint32_t Edit = 1u << 18;
inline constexpr std::uint32_t Sort = 1u << 19;
inline constexpr std::uint32_t FileSelect = 1u << 20;
inline constexpr std::uint32_t MultiSelect = 1u << 21;
inline constexpr std::uint32_t DoNotSpellCheck = 1u << 22;
inline constexpr std::uint32_t DoNotScroll = 1u << 23;
inline constexpr std::uint32_t Comb = 1u << 24;
inline constexpr std::uint32_t RichText = 1u << 25;          // a text field's
inline constexpr std::uint32_t RadiosInUnison = 1u << 25;    // a radio group's: the same bit
inline constexpr std::uint32_t CommitOnSelChange = 1u << 26;
} // namespace FieldFlag

// `ft` is `/FT` as resolved (`Tx`, `Btn`, `Ch`, `Sig`); empty or anything else is Unknown.
FieldType fieldTypeOf(const QString& ft, std::uint32_t flags) noexcept;
// `text`, `checkbox`, `radio`, `combo`, `list`, `pushbutton`, `signature`, `unknown` -- the words the corpus labels
// use (`corpus/labels/forms-*.json`) and a log line prints. Not user-facing.
QLatin1String fieldTypeName(FieldType type) noexcept;

struct FieldId {
    enum class Kind : std::uint8_t { Object, Direct, Created };

    Kind kind = Kind::Object;
    long long object = -1;   // Object: the field's own number. Direct: the object whose /Kids (or the /Fields array's
                             // document, 0) holds it ...
    int position = -1;       // ... Direct: and its index there
    QString nm;              // Created

    static FieldId ofObject(long long number);
    static FieldId ofDirect(long long holder, int position);
    static FieldId ofCreated(const QString& nm);

    bool isValid() const noexcept;
    bool operator==(const FieldId&) const = default;
    bool operator<(const FieldId& other) const;
    // `obj:12`, `direct:7:2`, `nm:<nm>` -- stable text for a journal line and a log.
    QString toString() const;
    static std::optional<FieldId> fromString(const QString& text);
};

// One action a trigger runs. `type` is `/S` as written (`JavaScript`, `GoTo`, `ResetForm` ...); `script` is a
// JavaScript action's `/JS`, decoded from a text string or a stream; `chained` counts the `/Next` actions after it
// (what each does is D9-20's, at T9). Which trigger runs it is the key it is held under.
struct FieldAction {
    QString type;
    QString script;
    int chained = 0;
    bool operator==(const FieldAction&) const = default;
};
// Keyed by the trigger's `/AA` key as written -- `K`, `F`, `V`, `C` on a field; `E`, `X`, `D`, `U`, `Fo`, `Bl`,
// `PO`, `PC`, `PV`, `PI` on a widget -- and `A` for a widget's activation action.
using FieldActions = std::map<QString, FieldAction>;

// One entry of a choice field's `/Opt`: an export value and the text shown. A plain string entry is both.
struct FieldOption {
    QString exportValue;
    QString display;
    bool operator==(const FieldOption&) const = default;
};

// A push button's icon (`/MK /I`, `/RI`, `/IX`): the form XObject's object and the geometry it is placed by -- its
// `/BBox` and `/Matrix` -- read at open so an appearance can be built without the file (T4).
struct WidgetIcon {
    long long object = -1;   // -1: none
    std::array<double, 4> bbox{0.0, 0.0, 0.0, 0.0};
    std::array<double, 6> matrix{1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
    bool operator==(const WidgetIcon&) const = default;
    bool isValid() const noexcept { return object >= 0; }
};

// HOW A WIDGET LOOKS, as its dictionary says (Stage 9 T4, D9-7): what an appearance RawPage builds is drawn from.
// ISO 32000-1 Table 189 (`/MK`), Table 188 (`/H`), Table 166 (`/BS`) and Table 247 (`/IF`).
struct WidgetLook {
    int rotation = 0;                 // /MK /R, a multiple of 90 in 0 ... 270; anything else is 0
    std::vector<double> border;       // /MK /BC: 1, 3 or 4 components; empty: no border drawn
    std::vector<double> background;   // /MK /BG: likewise; empty: none filled
    QString caption;                  // /MK /CA: a push button's normal caption, a check box's or radio's glyph code
    QString rolloverCaption;          // /MK /RC
    QString downCaption;              // /MK /AC
    WidgetIcon icon, rolloverIcon, downIcon;   // /MK /I, /RI, /IX
    int layout = 0;                   // /MK /TP, 0 ... 6
    QString iconScale;                // /MK /IF /SW: A (the default), B, S, N; empty when not written
    bool iconProportional = true;     // /MK /IF /S: P (the default) or A
    std::array<double, 2> iconAlign{0.5, 0.5};   // /MK /IF /A
    double borderWidth = 1.0;         // /BS /W, else /Border's third number, else 1
    QString borderStyle;              // /BS /S: S, D, B, I or U; empty when not written (solid)
    std::vector<double> dash;         // /BS /D
    QString highlight;                // /H: N, I, O, P, T; empty when not written (I)
    QString da;                       // the widget's own /DA when its dictionary is not the field's; else empty
    bool operator==(const WidgetLook&) const = default;
};

// One widget of a field: where it is drawn and what it holds of its own.
struct FieldWidget {
    long long object = -1;     // its object number; -1 when it is a direct object inside its field's /Kids
    int page = -1;             // the page whose /Annots lists it first; -1 when no page lists it
    int position = -1;         // its index in that page's /Annots
    PdfRect rect;              // normalized; zero when absent or not four finite numbers
    bool hasRect = false;
    QString state;             // /AS, a button's appearance state
    QStringList states;        // the names of its /AP /N appearances, as written: a button's on state and Off
    std::uint32_t annotationFlags = 0;   // /F
    bool appearance = false;   // carries /AP
    QString nm;                // /NM
    FieldActions actions;      // its own /AA, and /A
    WidgetLook look;           // T4: what its appearance is drawn from
    bool operator==(const FieldWidget&) const = default;
};

// What `/V` (and `/DV`) held, as a reader must tell them apart: absent; a text string or a text stream; an array of
// them (a multi-select list); a name (a button's state); or anything else -- a signature's dictionary.
enum class ValueForm : std::uint8_t { Absent, Text, List, Name, Other };

struct FieldValue {
    ValueForm form = ValueForm::Absent;
    QStringList items;   // Text and Name: one; List: each in order; Absent and Other: none
    bool operator==(const FieldValue&) const = default;

    bool isAbsent() const noexcept { return form == ValueForm::Absent; }
    // The one value a single-valued reader states: the first item, or empty.
    QString first() const { return items.isEmpty() ? QString() : items.front(); }
};

struct FormField {
    FieldId id;
    QString name;                      // the full name: every ancestor's /T and its own, joined by dots
    QString partialName;               // its own /T, as written; empty when it has none
    QString ft;                        // /FT resolved; empty when no ancestor says
    FieldType type = FieldType::Unknown;
    std::uint32_t flags = 0;           // /Ff resolved
    FieldValue value;                  // /V resolved
    FieldValue defaultValue;           // /DV resolved
    std::optional<int> maxLen;         // /MaxLen resolved
    int quadding = 0;                  // /Q resolved, else the form's
    QString da;                        // /DA resolved, else the form's; empty when neither says
    QString tooltip;                   // /TU
    QString mappingName;               // /TM
    std::vector<FieldOption> options;  // /Opt resolved
    std::vector<int> selected;         // /I: a list's chosen indices, as written
    int topIndex = 0;                  // /TI: a list's first visible option (T4); 0 when absent or not an integer
    std::vector<FieldWidget> widgets;  // in /Kids order; the field itself when it is merged with its one widget
    FieldActions actions;              // the field's own triggers: K, F, V, C of its /AA
    QStringList inherited;             // the keys resolved from an ancestor, of FT, Ff, V, DV, DA, Q, MaxLen, Opt
    // T5 (D9-4): the text RawPage last drew for the value -- what a `SetFieldValuesCommand` recorded. Nullopt while the
    // widgets show the FILE'S OWN appearance, which is what every field is read as: an undo back to it writes the
    // field's dictionaries as the file had them, never a redrawing (`pdf/ops/FormFieldOps`).
    std::optional<QString> display;

    bool operator==(const FormField&) const = default;

    bool isReadOnly() const noexcept { return (flags & FieldFlag::ReadOnly) != 0; }
    bool isRequired() const noexcept { return (flags & FieldFlag::Required) != 0; }
    bool isNoExport() const noexcept { return (flags & FieldFlag::NoExport) != 0; }
    bool isPassword() const noexcept { return type == FieldType::Text && (flags & FieldFlag::Password) != 0; }

    // THE VALUE AS THE ENGINE WOULD STATE IT, FROM WHAT THIS READING HOLDS -- what `FormModel::assess` compares with
    // `FPDFAnnot_GetFormFieldValue` (D9-2). PDFium's rule, applied to RawPage's own facts:
    //   * a check box or a radio group: `/V` -- `Off` when absent -- and, where the field has an `/Opt`, the entry at the
    //     index of the widget whose on state `/V` names. PDFium states this one from the WIDGETS (the first whose `/AS`
    //     is its on state), so the comparison holds `/V` to what is drawn: a file whose `/V` says one thing and whose
    //     widgets show another is the disagreement the comparison exists for (guide A-12's plant). NOTHING TO COMPARE --
    //     nullopt -- where a widget has no appearance dictionary naming an on state: PDFium then reads it as off
    //     whatever the file says (`forms/needappearances.pdf`), and the other four facts are still compared;
    //   * anything else: `/V` -- a text, a text stream, or an array's first item -- and, for every kind but text, `/DV`
    //     the same way where `/V` is absent; a dictionary (a signature) is empty.
    std::optional<QString> comparableValue() const;
    // What a search finds of the field's value (D9-26): every item, joined by a line break; a password's never.
    QString searchableValue() const;

    // THE TEXT THE VALUE SHOWS, UNFORMATTED (T8 formats): a text field's value -- a password's nothing -- a combo box's
    // option whose export value is the value (its display text), else the value; empty for the other kinds. T4's rule,
    // moved here at T5 so a command records the text the appearance draws (`pdf/ops/FieldAppearanceBuilder` calls it).
    QString displayText() const;
    // THE ON STATE of widget `index` of a check box or a radio button: its `/AP /N` name that is not `Off`, else its
    // `/AS`, else the field's `/Opt` entry for the widget, else `Yes` (a check box) or the widget's index (a radio
    // button). T4's rule, moved here at T5: the model's `/AS` after a value is set and the appearance's must agree.
    QString onState(int index) const;
};

// `field` holding `value` (T5, D9-4) -- everything a value decides, as a reader of the written file will read it: the
// value; a list box's chosen indices (`/I`), the options whose export value it holds, in option order; and each
// widget of a check box or a radio button, its `/AS` -- its on state when the value names it, else `Off` -- and the two
// states RawPage draws for it (`onState`, then `Off`). Every widget is marked as carrying an appearance. Nothing else
// changes, and `display` is the caller's.
FormField withValue(FormField field, FieldValue value);

// ---- WHAT A PERSON'S FILL MEANS (Stage 9 T6) -------------------------------------------------------------------------
// One rule for the overlay and for any caller with no widget -- the batch path (flow K) builds the same
// `SetFieldValuesCommand` from the same gesture (guide A-46). Each returns the value; `SetFieldValuesCommand::fits` is
// still what decides whether the field may hold it.
//
// Text typed into a text field, or into (or chosen from) a combo box: the text -- and, for a combo box, the EXPORT value
// of the option whose display text it is, as Acrobat writes a choice; a text no option shows is kept as typed (an
// editable combo box's own entry; a fixed one's is refused by `fits`).
FieldValue typedValue(const FormField& field, const QString& text);
// Widget `index` of a check box or a radio button pressed (a click, or `Space`): a check box turns on in that widget's
// state, or off if it was on; a radio button turns on in its state -- and pressing the one already on turns the group
// OFF unless the field says NoToggleToOff (ISO 32000-1 Table 227), which most radio groups do.
FieldValue toggledValue(const FormField& field, int index);
// A list box's chosen options, by index into `/Opt` -- their export values in option order; an index past the options
// is ignored. One choice is a text, several a list, none an empty list.
FieldValue chosenValue(const FormField& field, std::vector<int> indices);

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_FORMFIELD_H
