// The body of `fuzz_content_stream` -- Stage 8 T3, decision D8-32 (`Stage8-SaveExport-Plan.md` §3) -- in a header so the
// libFuzzer target and the replays in `tests/unit/` share exactly one copy, as `RoundtripFuzzBody.h` documents.
//
// bytes -> `pdf/cos/ContentStreamParser`, as a content stream -> `pdf/ops/ContentWalker`, as the content of a page whose
// RESOURCES ARE SYNTHETIC: fonts of every kind, a form, a pattern, a Type 3 font, a soft mask and an annotation whose own
// streams are halves of the same bytes, each able to draw the others. So the bytes reach the walk of every stream there
// is, and can make them draw one another in any order.
//
// THE INVARIANTS, each one a defect the two could plausibly have:
//   * ORDER     -- operators come one after the other, each begins at or after the end of the last, and every operand's
//                  span and an inline image's data lie inside its operator's. (An operator that gave nothing would hang.)
//   * OPERANDS  -- a usable operator has what it takes; none has more than `kMaxOperands` twice over.
//   * TWICE     -- reading the same bytes again gives the same operators and the same notes.
//   * FINITE    -- every size the walker gives is finite and not negative.
//   * AGREED    -- a code counted on the page is a code of its font, and the other way about; every image was drawn.
//   * BOUNDED   -- the notes and the placements are at most what the walker says they may be.

#ifndef RAWPAGE_TESTS_FUZZ_CONTENTSTREAMFUZZBODY_H
#define RAWPAGE_TESTS_FUZZ_CONTENTSTREAMFUZZBODY_H

#include "pdf/cos/ContentStreamParser.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/ops/ContentWalker.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace rawpage::fuzz {

struct ContentVerdict {
    bool ok = true;
    std::size_t operators = 0;
    std::size_t codes = 0;
    std::string failure;
};

// Reads `source` whole. Returns the failure, or an empty string; `digest` gets what was read, to compare two readings.
inline std::string contentOperators(std::string_view source, std::size_t* count, std::string* digest)
{
    using namespace pdf::cos;
    ContentStreamParser parser(source);
    std::size_t end = 0;
    while (const std::optional<ContentOperator> op = parser.next()) {
        ++*count;
        if (op->length == 0) return "an operator of no bytes";
        if (op->offset < end) return "an operator that begins before the last one ended";
        end = op->offset + op->length;
        if (end > source.size()) return "an operator that ends past the stream";
        if (op->operands.size() > 2 * ContentStreamParser::kMaxOperands && op->op != ContentOp::InlineImage) return "more operands than are kept";
        for (const CosObject& operand : op->operands) {
            const CosSpan& span = operand.span();
            if (!span.valid || span.offset < op->offset || span.offset + span.length > end) return "an operand outside its operator";
        }
        if (op->op == ContentOp::InlineImage) {
            if (op->usable && (op->dataOffset < op->offset || op->dataOffset + op->dataLength > end)) return "an inline image's data outside it";
            if (op->operands.size() % 2 != 0) return "an inline image's key with no value";
        }
        if (op->op == ContentOp::TextMatrix && op->usable && op->operands.size() != 6) return "a usable Tm without its six numbers";
        *digest += std::to_string(static_cast<int>(op->op)) + ',' + std::to_string(op->offset) + ',' + std::to_string(op->operands.size()) + ';';
    }
    if (parser.next()) return "an operator after the end";
    if (parser.notes().size() > ContentStreamParser::kMaxNotes || parser.notes().size() > parser.noteCount()) return "notes past their bound";
    *digest += std::to_string(parser.noteCount());
    return {};
}

// A document of one page that draws `bytes`. Object 3 is the page.
inline std::string contentDocument(std::string_view bytes)
{
    const std::string_view first = bytes.substr(0, bytes.size() / 2);
    const std::string_view second = bytes.substr(bytes.size() / 2);
    const std::string resources = "<< /Font << /F1 6 0 R /F2 7 0 R /F3 8 0 R /F4 << /Type /Font /Subtype /TrueType >> >>"
                                  " /XObject << /X1 9 0 R /X2 10 0 R /X3 11 0 R >> /Pattern << /P1 12 0 R /P2 13 0 R >>"
                                  " /ExtGState << /G1 14 0 R /G2 << /BM /Darken /ca 0.5 /Font [ 8 0 R 9 ] >> >>"
                                  " /ColorSpace << /C1 [ /Indexed /DeviceRGB 1 <000000FFFFFF> ] /C2 [ /Separation /Spot /DeviceCMYK 15 0 R ]"
                                  " /C3 [ /Pattern /C2 ] /C4 /C4 /DefaultGray /C1 >> /Shading << /S1 << /ShadingType 2 /ColorSpace /C2 >> >> >>";
    const auto stream = [](const std::string& dictionary, std::string_view data) {
        return "<< " + dictionary + " /Length " + std::to_string(data.size()) + " >>\nstream\n" + std::string(data) + "\nendstream";
    };
    const std::vector<std::string> objects{
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [ 3 0 R ] /Count 1 /Resources 5 0 R >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 612 792 ] /Contents 4 0 R /Annots [ << /Type /Annot /Subtype /Stamp /Rect [ 9 9 99 50 ]"
        " /AP << /N << /On 9 0 R /Off 10 0 R >> >> >> ] >>",
        stream("", bytes),
        resources,
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
        "<< /Type /Font /Subtype /Type0 /BaseFont /A /Encoding 16 0 R /DescendantFonts [ << /Subtype /CIDFontType2 >> ] >>",
        "<< /Type /Font /Subtype /Type3 /FontMatrix [ 0.01 0 0 0.01 0 0 ] /FontBBox [ 0 0 99 99 ] /CharProcs << /a 9 0 R /b 10 0 R >>"
        " /Encoding << /Differences [ 65 /a /b /a ] >> >>",
        stream("/Type /XObject /Subtype /Form /BBox [ 0 0 90 40 ] /Matrix [ 1 0.5 0 2 3 4 ] /Resources 5 0 R", first),
        stream("/Type /XObject /Subtype /Form /BBox [ 0 0 9 4 ] /Group << /S /Transparency >>", second),
        stream("/Type /XObject /Subtype /Image /Width 2 /Height 1 /ColorSpace /C1 /BitsPerComponent 8 /SMask 11 0 R", "ab"),
        stream("/PatternType 1 /PaintType 1 /TilingType 1 /BBox [ 0 0 7 5 ] /XStep 7 /YStep 5 /Resources 5 0 R", second),
        stream("/PatternType 1 /PaintType 2 /TilingType 1 /BBox [ 0 0 3 9 ] /XStep 3 /YStep 9 /Matrix [ 0 2 -2 0 0 0 ]", first),
        "<< /SMask << /S /Luminosity /G 10 0 R >> /CA 0.2 >>",
        "<< /FunctionType 2 /Domain [ 0 1 ] /C0 [ 0 0 0 0 ] /C1 [ 1 0 0 0 ] /N 1 >>",
        stream("/Type /CMap /UseCMap /90ms-RKSJ-H", second),
    };
    std::string out = "%PDF-1.7\n";
    std::vector<std::size_t> offsets;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        offsets.push_back(out.size());
        out += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const std::size_t xref = out.size();
    out += "xref\n0 " + std::to_string(objects.size() + 1) + "\n0000000000 65535 f \n";
    for (const std::size_t offset : offsets) {
        char line[32];
        std::snprintf(line, sizeof line, "%010zu 00000 n \n", offset);
        out += line;
    }
    return out + "trailer\n<< /Size " + std::to_string(objects.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
}

inline ContentVerdict contentStreamFuzzOnce(const std::uint8_t* data, std::size_t size)
{
    using namespace pdf::ops;
    ContentVerdict verdict;
    const auto fail = [&verdict](std::string why) {
        verdict.ok = false;
        verdict.failure = std::move(why);
        return verdict;
    };
    // libFuzzer's default is a megabyte, and four streams of it that draw each other are work enough at a tenth.
    const std::string_view bytes(reinterpret_cast<const char*>(data), data == nullptr ? 0 : std::min<std::size_t>(size, 100'000));

    std::string once, twice;
    std::size_t again = 0;
    if (std::string failure = contentOperators(bytes, &verdict.operators, &once); !failure.empty()) return fail(std::move(failure));
    if (std::string failure = contentOperators(bytes, &again, &twice); !failure.empty() || once != twice) return fail("a second reading that differs");

    const std::string document = contentDocument(bytes);
    auto table = pdf::cos::XrefTable::load(document);
    if (!table) return fail("the synthetic document did not open");   // ours, not the bytes'
    ContentWalker walker(table.value());
    walker.page(3, 0);
    const ContentUse& use = walker.use();
    const PageUse& page = use.pages.at(0);

    if (page.notes.size() > ContentWalker::kMaxNotes) return fail("walk notes past their bound");
    const auto sound = [](double value) { return std::isfinite(value) && value >= 0.0; };
    if (!sound(page.cellWidth) || !sound(page.cellHeight)) return fail("a pattern cell of no size");
    for (const auto& [key, image] : use.images) {
        if (image.drawn <= 0 || image.placements.empty()) return fail("an image that was not drawn");
        if (image.placements.size() > ContentWalker::kMaxPlacements) return fail("placements past their bound");
        if (!sound(image.widest) || !sound(image.tallest)) return fail("an image of no size");
    }
    std::map<UseKey, std::set<CharCode>> counted;
    for (const auto& [key, codes] : page.shown) {
        for (const auto& [code, count] : codes) {
            if (count.inContent < 0 || count.elsewhere < 0 || count.inContent + count.elsewhere == 0) return fail("a code shown no times");
            if (code.bytes < 1 || code.bytes > 4) return fail("a code of no length");
            counted[key].insert(code);
            ++verdict.codes;
        }
    }
    for (const auto& [key, font] : use.fonts) {
        if (font.codes != counted[key]) return fail("a font's codes are not the page's");
    }
    return verdict;
}

} // namespace rawpage::fuzz

#endif // RAWPAGE_TESTS_FUZZ_CONTENTSTREAMFUZZBODY_H
