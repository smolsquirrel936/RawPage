// core/doc/FlattenTargets -- what a flatten is asked to bake, comments, form fields or both, and the token
// `documents/flattenTargets` stores. Stage 8, decision D8-33 (`Stage8-SaveExport-Plan.md` §3); declared 2026-12-14 after
// Stage 8 guide M-05 found the key in D8-33's list and in no table -- the Flatten dialog opened with both boxes ticked
// every time, whatever the person had last asked for.
//
// A HEADER OF ITS OWN for `core/doc/MergeBookmarks.h`'s reason: the settings table names this enum, and
// `SettingsSchema.h` is included by every settings reader -- `core/doc/Flatten.h` would bring the annotation model into
// all of them.
//
// `both` (the default, what the dialog offered before the key): comments and fields; `comments`; `fields`. NEITHER is not
// a value: a flatten asked for nothing is refused in the dialog (`error.flatten.nothingAsked`), so it is never
// remembered. What the key holds is the dialog's first ticks and nothing else -- the pages, the reading and *also remove
// hidden* are asked each time (D8-11), and the command carries what was chosen, never the key.

#ifndef RAWPAGE_CORE_DOC_FLATTENTARGETS_H
#define RAWPAGE_CORE_DOC_FLATTENTARGETS_H

#include <optional>
#include <string_view>

namespace rawpage::core {

enum class FlattenTargets { Both, Comments, Fields };

inline constexpr FlattenTargets kFlattenTargets[] = {FlattenTargets::Both, FlattenTargets::Comments, FlattenTargets::Fields};

inline constexpr std::string_view flattenTargetsName(FlattenTargets value) noexcept
{
    switch (value) {
    case FlattenTargets::Comments: return "comments";
    case FlattenTargets::Fields: return "fields";
    case FlattenTargets::Both: break;
    }
    return "both";
}

inline std::optional<FlattenTargets> flattenTargetsFromName(std::string_view name) noexcept
{
    for (const FlattenTargets value : kFlattenTargets) {
        if (flattenTargetsName(value) == name) return value;
    }
    return std::nullopt;
}

inline constexpr bool flattensComments(FlattenTargets value) noexcept { return value != FlattenTargets::Fields; }
inline constexpr bool flattensFields(FlattenTargets value) noexcept { return value != FlattenTargets::Comments; }

// The targets two ticks name; nothing ticked has none.
inline constexpr std::optional<FlattenTargets> flattenTargetsOf(bool comments, bool fields) noexcept
{
    if (comments && fields) return FlattenTargets::Both;
    if (comments) return FlattenTargets::Comments;
    if (fields) return FlattenTargets::Fields;
    return std::nullopt;
}

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_FLATTENTARGETS_H
