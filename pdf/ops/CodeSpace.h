// pdf/ops/CodeSpace -- how the strings a font shows divide into character codes. Stage 8 T3
// (`Stage8-SaveExport-Plan.md` D8-6; not in the plan's manifest, added with the file).
//
// A simple font's code is one byte. A composite font's is one to four, and which is said by its CMap's CODE SPACE
// RANGES (ISO 32000-1 9.7.6.2): two bytes always for `Identity-H`, one or two for a Shift-JIS one, by the first byte.
// `ContentWalker` needs no more of a CMap than that -- a code here is what the string says, and which glyph it picks is
// the subsetter's (T8). PDFium cannot be asked: its text API gives characters and no codes.
//
// THE PREDEFINED ONES are ISO 32000-1 Table 118's, by name. Their ranges were compared with the `begincodespacerange`
// blocks of Adobe's own CMap resources (github.com/adobe-type-tools/cmap-resources, read 2026-12-04) and are the same;
// the files are not carried here. WHAT HOLDS THEM: the cases over synthetic strings, and one corpus font (`UniGB-UCS2-H`
// and `-V`). No corpus file uses a mixed one.

#ifndef RAWPAGE_PDF_OPS_CODESPACE_H
#define RAWPAGE_PDF_OPS_CODESPACE_H

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rawpage::pdf::ops {

// A code as it was shown: <41> and <0041> are two.
struct CharCode {
    std::uint32_t value = 0;
    int bytes = 1;
    auto operator<=>(const CharCode&) const = default;
};

class CodeSpace {
public:
    // One byte a code: every font that is not composite.
    static CodeSpace simple();
    // A predefined CMap's, or nothing for a name that is none.
    static std::optional<CodeSpace> predefined(std::string_view name);
    // An embedded CMap's own ranges, added to those of the one it starts from (`usecmap`, /UseCMap).
    static CodeSpace fromProgram(std::string_view program, const CodeSpace* base);
    // The CMap a program names before `usecmap`; empty where it names none.
    static std::string usedBy(std::string_view program);

    // No range at all: the CMap said nothing that could be read. `next` then takes two bytes, as PDFium does.
    bool isEmpty() const noexcept { return ranges_.empty(); }

    // The code at `at`, which it moves past it; `at` must be inside `shown`. A byte sequence in no range is taken as
    // long as the shortest range its beginning fits (9.7.6.3), so what follows is still read where it starts. A string
    // that ends inside a code gives the bytes there are.
    CharCode next(std::string_view shown, std::size_t& at) const noexcept;

    // A CMap may list thousands; past this many it is not one a person made, and the rest are not read.
    static constexpr std::size_t kMaxRanges = 1024;

private:
    struct Range {
        int bytes = 1;
        std::uint32_t low = 0;    // each byte is between its own in `low` and in `high`
        std::uint32_t high = 0;
    };
    void add(int bytes, std::uint32_t low, std::uint32_t high);

    std::vector<Range> ranges_;
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_CODESPACE_H
