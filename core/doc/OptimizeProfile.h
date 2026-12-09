// core/doc/OptimizeProfile -- what an optimizer PROFILE holds, the three built in, a person's own as JSON, and which one
// `documents/optimizeProfile` names. Stage 8 T9, decision D8-17 (`Stage8-SaveExport-Plan.md` §3.4).
//
// -------------------------------------------------------------------------------------------
// WHAT A PROFILE IS, AND WHAT IT IS NOT
// -------------------------------------------------------------------------------------------
// The passes a copy runs (`core::OptimizeOptions`: images, fonts, discards, clean-up) and how its objects are packed
// (object streams, renumbering). NOT the version it claims or whether it is linearized: those are a person's
// preference for EVERY copy, `documents/targetPdfVersion` and `documents/linearizeOnSave` (D8-33), which the optimizer
// dialog offers beside the profile and *Reduce Size* reads as they are. And never embedding a font the file does not
// carry, which is a conforming copy's (T11, D8-15(b)): no profile can ask for it.
//
// THREE BUILT IN, `core::OptimizeOptions::lossless()`, `standard()` and `smallest()`, each packed and renumbered -- both
// lossless, and the smaller file. A PERSON'S OWN are `core::ProfileStore`'s `Optimize` kind: the spec this header's
// `profileToJson` writes, kept and listed by name, and read back by `profileFromJson`, which refuses what it cannot
// read (`error.optimize.badProfile`, naming the field) rather than reading part of it -- a profile from a later version
// that a field went missing from would write a different copy with no word.
//
// `documents/optimizeProfile` NAMES ONE: `:lossless`, `:standard` or `:smallest` a built-in -- a person's profile may
// not take a name starting with `:` (`ProfileStore` refuses it for this kind) -- and anything else a person's, by its
// name. A name no profile carries any more, or one that does not read, is not an error: *Reduce Size* uses *Standard*
// and says so (`ResolvedProfile::fellBack`), as the other profile keys ignore a name that is gone.
//
// Pure: QtCore and the standard library -- `tst_optimizeprofile` in `rawpage_tests`, under `portable-asan` too.

#ifndef RAWPAGE_CORE_DOC_OPTIMIZEPROFILE_H
#define RAWPAGE_CORE_DOC_OPTIMIZEPROFILE_H

#include "core/Result.h"
#include "core/doc/PdfVersionTarget.h"
#include "core/doc/Rewrite.h"

#include <QJsonObject>
#include <QString>

#include <optional>
#include <string_view>

namespace rawpage::core {

class ProfileStore;

struct OptimizeProfile {
    OptimizeOptions optimize;
    bool objectStreams = true;   // packed into object streams (withheld, and said, under a 1.4 target)
    bool renumber = true;        // numbered from 1 in page order

    bool operator==(const OptimizeProfile&) const = default;
};

enum class BuiltInProfile { Lossless, Standard, Smallest };
inline constexpr BuiltInProfile kBuiltInProfiles[] = {BuiltInProfile::Lossless, BuiltInProfile::Standard,
                                                      BuiltInProfile::Smallest};

// `lossless`, `standard`, `smallest`: the catalog's `optimize.profile.<name>` and, after a `:`, the setting's value.
std::string_view builtInProfileName(BuiltInProfile profile) noexcept;
OptimizeProfile builtInProfile(BuiltInProfile profile);

// `documents/optimizeProfile`'s value for a built-in, `:standard`; and back.
QString builtInProfileSetting(BuiltInProfile profile);
std::optional<BuiltInProfile> builtInFromSetting(const QString& setting);
// A name a person's profile may not take: one starting with `:`.
bool isReservedProfileName(const QString& name);

// D8-16's boxes by name, as a profile's JSON spells them: `formFields`, `scripts`, `thumbnails`, `alternateImages`,
// `links`, `comments`, `bookmarks`, `metadata`, `attachments`, `privateData`, `structureTree`. Empty for no single flag.
std::string_view discardName(Discard flag) noexcept;
inline constexpr Discard kDiscards[] = {DiscardFormFields, DiscardScripts,   DiscardThumbnails,  DiscardAlternateImages,
                                        DiscardLinks,      DiscardComments,  DiscardBookmarks,   DiscardMetadata,
                                        DiscardAttachments, DiscardPrivateData, DiscardStructureTree};

// The bounds a profile's numbers are read inside (and the dialog's fields offer).
inline constexpr double kMaxProfilePpi = 2400.0;
inline constexpr double kMinProfilePpi = 9.0;

QJsonObject profileToJson(const OptimizeProfile& profile);
// `error.optimize.badProfile` naming the field that is missing, mistyped, out of range or unknown.
Result<OptimizeProfile> profileFromJson(const QJsonObject& json);

struct ResolvedProfile {
    OptimizeProfile profile;
    QString name;            // what the setting named
    bool fellBack = false;   // a name no profile carries, or one that does not read: *Standard* instead
};
// The profile `setting` names: a built-in, or `store`'s (null: none of a person's).
ResolvedProfile resolveProfile(const QString& setting, const ProfileStore* store);

// The copy a profile asks for, at a target version, linearized or not.
RewriteOptions copyOptions(const OptimizeProfile& profile, PdfVersionTarget version, bool linearize);

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_OPTIMIZEPROFILE_H
