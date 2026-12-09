// core/doc/SpaceAudit -- implementation. Stage 8 T7, D8-13. The header says what each category holds.

#include "core/doc/SpaceAudit.h"

namespace rawpage::core {

std::string_view spaceCategoryName(SpaceCategory category) noexcept
{
    switch (category) {
    case SpaceCategory::Images: return "images";
    case SpaceCategory::Fonts: return "fonts";
    case SpaceCategory::PageContent: return "pageContent";
    case SpaceCategory::Annotations: return "annotations";
    case SpaceCategory::FormFields: return "formFields";
    case SpaceCategory::StructureTree: return "structure";
    case SpaceCategory::Navigation: return "navigation";
    case SpaceCategory::Metadata: return "metadata";
    case SpaceCategory::Attachments: return "attachments";
    case SpaceCategory::ColourProfiles: return "colourProfiles";
    case SpaceCategory::Thumbnails: return "thumbnails";
    case SpaceCategory::Scripts: return "scripts";
    case SpaceCategory::Other: return "other";
    case SpaceCategory::FileStructure: return "structureOfTheFile";
    case SpaceCategory::Superseded: return "superseded";
    case SpaceCategory::Unreachable: return "unreachable";
    }
    return "other";
}

qint64 SpaceAudit::total() const noexcept
{
    qint64 sum = 0;
    for (const qint64 value : bytes) sum += value;
    return sum;
}

} // namespace rawpage::core
