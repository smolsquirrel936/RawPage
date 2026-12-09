// core/doc/SpaceAudit -- where a file's bytes are: every byte given to exactly one category, the categories summing to
// the file's size. Stage 8 T7, decision D8-13 (`Stage8-SaveExport-Plan.md` §3.4); read by `pdf/ops/SpaceAudit`, which
// says how each object is placed, and shown by T9's optimizer beside what a copy would weigh.
//
// THE CATEGORIES, IN D8-13'S ORDER -- the order an object two of them reach is given to the first of. The decision's last
// category, *superseded and unreachable*, is two here, as `corpus/labels/export-dead-weight.json` writes them: an earlier
// revision's object and an object no trailer reaches are different news to a person deciding what a copy would save.
//
// Pure: QtCore and the standard library -- `rawpage_tests`, under `portable-asan` too.

#ifndef RAWPAGE_CORE_DOC_SPACEAUDIT_H
#define RAWPAGE_CORE_DOC_SPACEAUDIT_H

#include <QtGlobal>

#include <array>
#include <cstddef>
#include <string_view>
#include <vector>

namespace rawpage::core {

enum class SpaceCategory : int {
    Images,           // image XObjects, their masks and alternates
    Fonts,            // font dictionaries and everything they own: descriptors, programs, widths, encodings
    PageContent,      // what a page draws: its content streams and resources, forms, patterns, shadings
    Annotations,      // comments and links, their appearances
    FormFields,       // `/AcroForm`, fields and widgets, their appearances
    StructureTree,    // `/StructTreeRoot` and what it owns
    Navigation,       // bookmarks, named destinations, page labels, article threads
    Metadata,         // the Info dictionary and every `/Metadata` stream
    Attachments,      // embedded files and their specifications
    ColourProfiles,   // ICC profiles: an `/ICCBased` array and its stream, an output intent's profile
    Thumbnails,       // `/Thumb`
    Scripts,          // JavaScript: actions, name tree, `/JS` streams
    Other,            // everything else the trailer reaches: the catalog, the page tree, layers, ...
    FileStructure,    // every byte that is no object: the header, cross-reference sections and streams, trailers,
                      // the space between; and a linearization dictionary and its hint stream
    Superseded,       // an object an earlier revision defined and a later one replaced or freed
    Unreachable,      // an object the file defines that its trailer does not reach
};
inline constexpr int kSpaceCategories = 16;

// The label's spelling (`corpus/labels/export-dead-weight.json`). Not a catalog key: what a person reads is T9's dialog's.
std::string_view spaceCategoryName(SpaceCategory category) noexcept;

// One object's bytes: from its `N G obj` to the line end after `endobj`; or, inside an object stream, its share of
// that stream's bytes -- the stream's whole length divided among the objects it holds by their decoded lengths.
struct SpacedObject {
    long long number = 0;
    qint64 offset = 0;        // where its bytes start; for a packed object, its object stream's
    qint64 length = 0;
    long long inStream = -1;  // the object stream it is packed in, or -1
    SpaceCategory category = SpaceCategory::Other;
};

struct SpaceAudit {
    qint64 size = 0;                                   // the file's length; `bytes` sums to it
    std::array<qint64, kSpaceCategories> bytes{};
    std::vector<SpacedObject> objects;                 // in the file's order
    bool opened = true;                                // false: no object could be read, every byte is structure

    qint64 of(SpaceCategory category) const noexcept { return bytes[static_cast<std::size_t>(category)]; }
    qint64 total() const noexcept;
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_SPACEAUDIT_H
