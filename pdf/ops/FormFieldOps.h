// pdf/ops/FormFieldOps -- a form field's dictionaries as a value makes them. Stage 9 T5, the value half (`Stage9-Forms-Plan.md`
// D9-3, D9-4, D9-5, D9-7, D9-12); T13 … T18 add fields created, edited, deleted and ordered.
//
// ===========================================================================================
// WHAT A VALUE OWNS (D9-3)
// ===========================================================================================
// An edit changes what it models and keeps everything else, byte for byte. A value owns these keys and no others:
//   * on the FIELD's dictionary -- `/V`; a list box's `/I`; `/RV`, removed whenever RawPage writes a value (D9-12: a
//     plain `/V` beside a stale `/RV` makes readers disagree about the value); and `/DA`, naming the face the
//     appearance is drawn in (D9-7);
//   * on each WIDGET's -- `/AP`, `/AS`, and its own `/DA` where it has one (the field's is the one written).
// A field merged with its one widget is one dictionary with both sets. Every other key -- an action, a producer's
// private dictionary, `/MK`, `/Rect` -- is the dictionary's as it stands.
//
// THE FILE'S OWN, PUT BACK (D9-4): a field whose display is none shows its producer's appearance, so an undo writes
// each of those keys AS THE FILE HAD THEM before RawPage first wrote the field (`restored`) -- not a redrawing.
//
// `/AcroForm /DR /Font` GAINS every resource a written `/DA` names that it does not hold (`withResourceFonts`), where it
// is: into the font dictionary's own object, else the resources', else the form's, else the catalog -- never moving
// one. An entry already there is left as it is.
//
// A PASSWORD FIELD's value is never written (D9-5): `valued` refuses to write a value onto one.
//
// ===========================================================================================
// WHAT A PROPERTY OWNS (Stage 9 T9, D9-4)
// ===========================================================================================
// What a script or a Hide action sets of a field (`core::FieldProperties`) owns these keys: on the FIELD's dictionary
// `/Ff`, `/MaxLen` and `/Opt`; on each WIDGET's `/F`, and `/MK`'s `/BG` and `/BC` (every other entry of `/MK` kept).
// Its size and text colour are `/DA`'s, which a value already owns. A key is written only where the model's fact
// DIFFERS from the file's as last read (`withProperties`): one the model holds as the file does is left as the
// dictionary has it -- so an undo back to the file's own writes nothing of its own, and a save of the unchanged keeps
// their bytes. `/Ff` and `/MaxLen` are written on the field itself; one inherited from a node above is not changed
// there, so a removed `/MaxLen` an ancestor still holds is that ancestor's again.

#ifndef RAWPAGE_PDF_OPS_FORMFIELDOPS_H
#define RAWPAGE_PDF_OPS_FORMFIELDOPS_H

#include "core/Result.h"
#include "core/doc/FormField.h"
#include "pdf/cos/CosObject.h"
#include "pdf/cos/XrefTable.h"

#include <QString>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace rawpage::pdf::ops {

class FormFieldOps {
public:
    // The keys a value owns, on a field and on a widget (the header).
    static const std::vector<std::string>& fieldKeys();
    static const std::vector<std::string>& widgetKeys();

    // `/V` as written for `value`: a text string, an array of them, a name. Nothing for an absent value or another
    // kind -- the key is then removed.
    static std::optional<cos::CosObject> valueObject(const core::FieldValue& value);

    // `dictionary`, a field's, carrying `field`'s value: `/V`, a list box's `/I` (its chosen indices; none chosen, none
    // written), `/RV` removed, and `/DA` set to `da` when `da` is not empty. Every other key kept, in place.
    // `error.form.passwordNotStored` for a password field (D9-5).
    static core::Result<cos::CosObject> valued(const cos::CosObject& dictionary, const core::FormField& field, const QString& da);

    // `dictionary` with each of `keys` as `from` holds it: written where `from` has it, removed where it has not.
    static cos::CosObject restored(const cos::CosObject& dictionary, const cos::CosObject& from, const std::vector<std::string>& keys);

    // THE FORM'S `/DR /Font` with `fonts` added where missing: the dictionaries to write, by object number -- empty when
    // every entry is there. `current` answers an object as it stands in this compose (nothing for one the file lacks);
    // `root` is the trailer's `/Root` reference. `error.form.noForm` when the catalog has no `/AcroForm` dictionary.
    using Lookup = std::function<std::optional<cos::CosObject>(long long)>;
    static core::Result<std::map<long long, cos::CosObject>> withResourceFonts(const cos::CosObject& root, const Lookup& current,
                                                                              const std::vector<cos::CosObject::Entry>& fonts);

    // T9 (D9-4): `dictionary`, the object `number` of `field` (the field's, a widget's, or both when merged), with each
    // property key written where `field` differs from `disk`, the same field as the file was last read (the header).
    // `current` resolves an indirect `/MK`, which is then written in place.
    static cos::CosObject withProperties(const cos::CosObject& dictionary, long long number, const core::FormField& field,
                                         const core::FormField& disk, const Lookup& current);
    // Whether `field` holds every property `disk` does -- the keys above, read as the model reads them.
    static bool sameProperties(const core::FormField& field, const core::FormField& disk);

    // What a written field must read back as -- `RevisionWriter`'s verify and `adopt`'s.
    struct Expected {
        long long field = -1;
        std::optional<cos::CosObject> value;                                     // `/V`, or none
        std::vector<std::pair<long long, std::optional<cos::CosObject>>> states;  // each widget's `/AS`, or none
    };
    static core::Status reconcile(cos::XrefTable& written, const std::vector<Expected>& expected);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_FORMFIELDOPS_H
