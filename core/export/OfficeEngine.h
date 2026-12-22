// core/export/OfficeEngine -- which engine writes a Word or RTF export, and the token `convertFrom/officeEngine` stores.
// Stage 8 T15 (`Stage8-SaveExport-Plan.md` D8-27, D8-33; guide A-88, A-89).
//
// `firstParty`: RawPage's own writers (`DocxWriter`, `RtfWriter`) over the flow document. `officeBridge`: the installed
// Word's own conversion of the PDF, driven by `platform::IOfficeBridge` -- a choice the dialog DISABLES where Word is not
// installed. The DEFAULT is the measured one: guide §3.2's rule applied to both engines' figures (A-89).
//
// A HEADER OF ITS OWN for `core/doc/FlattenTargets.h`'s reason: the settings table names this enum, and `SettingsSchema.h`
// is included by every settings reader.

#ifndef RAWPAGE_CORE_EXPORT_OFFICEENGINE_H
#define RAWPAGE_CORE_EXPORT_OFFICEENGINE_H

#include <optional>
#include <string_view>

namespace rawpage::core {

enum class OfficeEngine { FirstParty, OfficeBridge };

inline constexpr OfficeEngine kOfficeEngines[] = {OfficeEngine::FirstParty, OfficeEngine::OfficeBridge};

inline constexpr std::string_view officeEngineName(OfficeEngine value) noexcept
{
    return value == OfficeEngine::OfficeBridge ? "officeBridge" : "firstParty";
}

inline std::optional<OfficeEngine> officeEngineFromName(std::string_view name) noexcept
{
    for (const OfficeEngine value : kOfficeEngines)
        if (officeEngineName(value) == name) return value;
    return std::nullopt;
}

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_OFFICEENGINE_H
