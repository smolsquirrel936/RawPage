// pdf/ops/FieldAppearanceBuilder -- the appearance RawPage writes for a form field's widget. Stage 9 T4, decision D9-7
// (`Stage9-Forms-Plan.md` §3.2); guide cases A-18 … A-27 (`Stage9-Forms-Testing-Guide.md` §5.4).
//
// ===========================================================================================
// EVERY APPEARANCE RAWPAGE WRITES FOR A WIDGET IS ITS OWN (D9-7, D6-6 extended)
// ===========================================================================================
// A value with no appearance of its producer's own is drawn by each reader's generator, differently -- so a field
// RawPage changes gets an appearance built here, from the field (`core::FormField`) and its widget's look
// (`core::WidgetLook`: `/MK`, `/BS`, `/H`), never from the appearance the file had. What a reader that regenerates
// fields reads instead -- `/DA` and `/AcroForm /DR` -- is answered beside the streams (`FieldAppearances::da`,
// `resourceFonts`), and the caller writes it.
//
// THE FRAME. Each form's `/BBox` is the widget's rectangle UPRIGHT -- its width and height swapped at a quarter turn --
// and its `/Matrix` the `/MK /R` turn, counter-clockwise, exact at the quarter turns: a reader's Algorithm 8.1 then maps
// it onto `/Rect` (ISO 32000-1 §12.5.5), as a stamp's form is placed (`AppearanceStreamBuilder`). Behind every kind:
// `/MK /BG` filled and `/MK /BC` stroked `/BS /W` wide, in `/BS /S`'s style -- solid, dashed (`/BS /D`, else 3 on 3
// off), underline, beveled and inset (the two light and dark edges inside the border, as Acrobat draws them). No
// `/BC`: no border, and its width takes no room.
//
// TEXT -- a text field, and a combo box's value. Inside `/Tx BMC … EMC`, as ISO 32000-1 §12.7.3.3 asks of variable
// text so a regenerating reader replaces only that part, clipped to the border's inside. Set by `core::layoutTypedText`
// in `TypedFaces::Embedded` and written by `TypedTextWriter` -- a value in any script a face this machine lends covers
// is drawn, shaped and embedded as a subset (Stage 8c); one no face covers is refused by name
// (`error.edit.typedCharacterRefused`). A single line is centred on the frame's height and placed by `/Q`; a multiline
// field (`Ff` Multiline) is broken at the inside's width from its top, a line `kTypedLeading` ems apart; a comb (`Ff`
// Comb with `/MaxLen`, not multiline, password or file select) draws one grapheme cluster centred in each of
// `/MaxLen` cells, the cells divided in the border's colour. A single-line field's own line breaks are spaces.
//
// AUTO-SIZE (`/DA` size 0): the largest size, in tenths of a point from `kMinAutoSize` up, at which the text fits the
// inside -- every line within its width (a comb's cluster within its cell) and every line within its height -- found by
// binary search and CACHED by the text and the geometry it was searched for, so a second build of the same field does
// not search again (`autoSizeSearches`, guide A-21). `/DA` keeps its 0, so a regenerating reader sizes it too.
//
// `/DA`, D9-7: the face a value is drawn in names it -- `/Helv` when every character is in Windows-1252 (an empty value
// too), else the embedded face's resource (`RP` and its family, `core::embeddedFontResource`), or a predefined CJK
// collection's when this machine lends no faces -- its size and colour kept as they were. The resource it names is
// answered for `/AcroForm /DR` (`resourceFonts`): Helvetica as the appearance writes it; an embedded family as a font
// with NO font program -- a `Type0` over `Identity-H` naming the family -- so a reader that regenerates finds a family
// to substitute while the appearance itself carries the subset.
//
// A PASSWORD FIELD draws no text at all: its value is never written (D9-5), and an appearance of bullets would write
// its length.
//
// CHECK BOXES AND RADIO BUTTONS: `/N` holds two states, the widget's on state and `Off`. The on state draws the
// ZapfDingbats glyph `/MK /CA` names -- `4` check, `l` circle, `8` cross, `u` diamond, `n` square, `H` star (Features
// §6.3) -- centred by the glyph's own box (the AFM's), at `/DA`'s size or, at 0, the size whose box fills 80 % of the
// inside; `Off` draws the background and border alone. A radio button whose glyph is the circle is drawn round. `/AS`
// is the on state when the field's value names it, else `Off` -- so radio buttons *in unison*, which share an on state,
// switch together. The on state is the widget's `/AP /N` name that is not `Off`, else its `/AS`, else the field's
// `/Opt` entry for the widget, else `Yes` (a check box) or the widget's index (a radio button).
//
// A LIST BOX: its options from `/TI` down, one a line, as many as the inside holds whole, the chosen ones (`/I`, else
// the options whose export value `/V` holds) on a band of Acrobat's selection colour; `/DA` size 0 is 12 points.
//
// A PUSH BUTTON: its caption (`/MK /CA`) and its icon (`/MK /I`, a form XObject already in the file, placed by `/MK
// /IF`: proportionally by default, anamorphically for `/S /A`, never scaled for `/SW /N`, only down for `B`, only up for
// `S`, at `/IF /A`) arranged by `/MK /TP` -- caption only, icon only, caption below, above, right of, left of, or over
// the icon -- in `/N`. With *push* highlighting (`/H /P`) also `/R`, from `/MK /RC` and `/RI` (else the normal ones),
// and `/D`, from `/AC` and `/IX`, its background darkened and a beveled border drawn inset.
//
// WHAT IS NOT HERE: a signature field's appearance (Stage 9 T16, D9-32) -- refused, `error.pdf.appearanceUnsupported`;
// formatting a value for display (T8: the caller passes the display text); writing `/V`, `/DA` and `/DR` (T5's
// `FormFieldOps`); a check box's or radio button's `/D` states, which no reader needs to draw the value; a barcode
// field's symbol (T16, D9-33: until then its `/PMD` is not read and the field draws its value as text); a rich-text
// field's `/RV` (D9-12: filled and drawn as its plain `/V`).

#ifndef RAWPAGE_PDF_OPS_FIELDAPPEARANCEBUILDER_H
#define RAWPAGE_PDF_OPS_FIELDAPPEARANCEBUILDER_H

#include "core/Result.h"
#include "core/doc/FormField.h"
#include "core/doc/TypedText.h"
#include "pdf/cos/CosObject.h"
#include "pdf/ops/AppearanceStreamBuilder.h"

#include <QString>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rawpage::pdf::ops {

struct FieldAppearances {
    std::optional<Appearance> normal;                          // `/AP /N` as one stream: a text, a choice, a push button
    std::vector<std::pair<std::string, Appearance>> states;    // `/AP /N`'s states: a check box's or radio's, on then Off
    std::optional<Appearance> rollover;                        // `/AP /R`: a push button with `/H /P`
    std::optional<Appearance> down;                            // `/AP /D`: likewise
    QString state;                                             // `/AS`: a check box's or radio's; empty for the rest
    QString da;                                                // the `/DA` to write
    std::vector<cos::CosObject::Entry> resourceFonts;          // the `/AcroForm /DR /Font` entries `da` needs
    double size = 0.0;                                         // the size the text or glyph was drawn at
};

struct FieldAppearanceOptions {
    // The Han preference for a CJK run when `/DA` names no CJK face -- the host's input language (convention 11).
    core::TypedFont han = core::TypedFont::Simplified;
};

class FieldAppearanceBuilder {
public:
    static constexpr double kMinAutoSize = 2.0;   // points
    static constexpr double kListAutoSize = 12.0;

    // Whether this build draws a field of `type`: every kind but a signature and an unknown one.
    static bool draws(core::FieldType type) noexcept;

    // The text `field` shows, UNFORMATTED (T8 formats): a text field's value -- a password's nothing -- a combo box's
    // option whose export value is the value (its display text), else the value; empty for the other kinds.
    static QString displayText(const core::FormField& field);

    // The appearances of `field`'s widget `widget`, showing `display` (a text field's and a combo box's; the other kinds
    // read the field's value), the objects their forms refer to handed to `objects`. `error.pdf.appearanceUnsupported`
    // for a kind this build does not draw, `error.pdf.appearanceGeometry` for a widget with no usable rectangle or a
    // colour of no device space, `error.edit.typedCharacterRefused` for a character no face covers.
    static core::Result<FieldAppearances> build(const core::FormField& field, int widget, const QString& display,
                                                AppearanceObjects& objects, const FieldAppearanceOptions& options = {});

    // The widget dictionary `widget` with `built`'s appearances as its `/AP` -- each stream written through `objects`
    // under `key` and its slot -- and `/AS` when `built` has a state; every other key as it was (D9-3).
    static cos::CosObject applied(const cos::CosObject& widget, const FieldAppearances& built, AppearanceObjects& objects,
                                  const std::string& key);

    // AUTO-SIZE's cache (the header): how many searches have run since the process began, and a way to empty it.
    static long long autoSizeSearches() noexcept;
    static void clearAutoSizeCache();
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_FIELDAPPEARANCEBUILDER_H
