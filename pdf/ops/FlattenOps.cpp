// pdf/ops/FlattenOps -- implementation. Stage 8 T6. The header says the matrix's rule and the fields'.

#include "pdf/ops/FlattenOps.h"

#include "pdf/cos/ContentStreamBuilder.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/FlateFilter.h"
#include "pdf/ops/ContentWalker.h"
#include "pdf/ops/OptimizeOps.h"
#include "pdf/ops/PageOps.h"
#include "pdf/ops/AnnotationOps.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <set>
#include <vector>

namespace rawpage::pdf::ops {
namespace {

using cos::CosObject;

std::optional<std::array<double, 4>> numbers4(const CosObject& value)
{
    if (!value.isArray() || value.items().size() != 4) return std::nullopt;
    std::array<double, 4> out{};
    for (std::size_t i = 0; i < 4; ++i) {
        if (!value.items()[i].isNumber()) return std::nullopt;
        out[i] = value.items()[i].numberValue();
        if (!std::isfinite(out[i])) return std::nullopt;
    }
    return out;
}

} // namespace

std::optional<FlattenOps::FormGeometry> FlattenOps::geometryOf(const CosObject& form)
{
    if (!form.isDictionary()) return std::nullopt;
    const std::optional<std::array<double, 4>> box = numbers4(form.get("BBox"));
    if (!box) return std::nullopt;
    FormGeometry out;
    out.bbox = *box;
    const CosObject& matrix = form.get("Matrix");
    if (matrix.isArray() && matrix.items().size() == 6) {
        for (std::size_t i = 0; i < 6; ++i) {
            if (!matrix.items()[i].isNumber() || !std::isfinite(matrix.items()[i].numberValue())) return std::nullopt;
            out.matrix[i] = matrix.items()[i].numberValue();
        }
    }
    return out;
}

std::optional<std::array<double, 6>> FlattenOps::placement(const FormGeometry& form, const core::PdfRect& rect)
{
    const auto& m = form.matrix;
    if (std::fabs(m[0] * m[3] - m[1] * m[2]) < 1e-12) return std::nullopt;   // not invertible: draws nothing
    // The box's corners through `/Matrix`, and their bounding box.
    const double xs[2] = {std::min(form.bbox[0], form.bbox[2]), std::max(form.bbox[0], form.bbox[2])};
    const double ys[2] = {std::min(form.bbox[1], form.bbox[3]), std::max(form.bbox[1], form.bbox[3])};
    double left = 0, right = 0, bottom = 0, top = 0;
    bool first = true;
    for (const double x : xs) {
        for (const double y : ys) {
            const double tx = m[0] * x + m[2] * y + m[4];
            const double ty = m[1] * x + m[3] * y + m[5];
            if (first) {
                left = right = tx;
                bottom = top = ty;
                first = false;
            } else {
                left = std::min(left, tx);
                right = std::max(right, tx);
                bottom = std::min(bottom, ty);
                top = std::max(top, ty);
            }
        }
    }
    const double width = right - left;
    const double height = top - bottom;
    if (width <= 0.0 || height <= 0.0 || rect.size.width <= 0.0 || rect.size.height <= 0.0) return std::nullopt;
    const double sx = rect.size.width / width;
    const double sy = rect.size.height / height;
    return std::array<double, 6>{sx, 0.0, 0.0, sy, rect.left() - left * sx, rect.bottom() - bottom * sy};
}

namespace {

std::string precise(double value)
{
    if (std::fabs(value) < 5e-10) return "0";
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.9f", value);
    std::string text(buffer);
    while (!text.empty() && text.back() == '0') text.pop_back();
    if (!text.empty() && text.back() == '.') text.pop_back();
    return text;
}

std::string concat(const std::array<double, 6>& m)
{
    std::string out;
    for (const double v : m) out += precise(v) + ' ';
    return out + "cm ";
}

} // namespace

std::string FlattenOps::drawing(const std::string& resource, const std::array<double, 6>& a,
                                const std::optional<std::array<double, 6>>& upright)
{
    std::string out = "q ";
    if (upright) out += concat(*upright);
    return out + concat(a) + "/" + resource + " Do Q\n";
}

std::optional<std::array<double, 6>> FlattenOps::upright(const core::PdfRect& rect, int rotation)
{
    const int quarters = ((rotation % 360) + 360) % 360 / 90;
    if (quarters == 0) return std::nullopt;
    // Counter-clockwise by the page's turn, about (left, top): the page turns it clockwise again on the way to the eye.
    static const double cosines[4] = {1, 0, -1, 0};
    static const double sines[4] = {0, 1, 0, -1};
    const double c = cosines[quarters];
    const double s = sines[quarters];
    const double x = rect.left();
    const double y = rect.top();
    return std::array<double, 6>{c, s, -s, c, x - c * x + s * y, y - s * x - c * y};
}

std::string FlattenOps::resourceName(int index)
{
    return "RawPageFl" + std::to_string(index);
}

std::map<long long, CosObject> FlattenOps::withoutFields(const std::map<long long, CosObject>& ledger, long long holder,
                                                         const std::set<long long>& baked)
{
    std::map<long long, CosObject> out = ledger;
    const auto holderAt = ledger.find(holder);
    if (holderAt == ledger.end()) return out;
    const bool direct = !holderAt->second.has("Fields") && holderAt->second.get("AcroForm").isDictionary();
    const CosObject form = direct ? holderAt->second.get("AcroForm") : holderAt->second;

    std::set<long long> dropped;
    std::set<long long> visiting;
    // Whether the field at `number` stays -- writing it with fewer kids where some went.
    std::function<bool(long long, int)> keep = [&](long long number, int depth) -> bool {
        if (baked.count(number) != 0) {
            dropped.insert(number);
            return false;
        }
        const auto node = ledger.find(number);
        if (node == ledger.end() || depth > 64 || !visiting.insert(number).second) return true;
        const CosObject& kids = node->second.get("Kids");
        if (!kids.isArray()) return true;
        std::vector<CosObject> left;
        for (const CosObject& kid : kids.items()) {
            if (!kid.isReference() || keep(kid.reference().number, depth + 1)) left.push_back(kid);
        }
        if (left.size() == kids.items().size()) return true;
        if (left.empty()) {
            dropped.insert(number);
            return false;
        }
        out[number] = AnnotationOps::withEntry(node->second, "Kids", CosObject::makeArray(std::move(left)));
        return true;
    };

    CosObject newForm = form;
    const CosObject& fields = form.get("Fields");
    if (fields.isArray()) {
        std::vector<CosObject> left;
        for (const CosObject& field : fields.items()) {
            if (!field.isReference() || keep(field.reference().number, 0)) left.push_back(field);
        }
        if (left.size() != fields.items().size()) newForm = AnnotationOps::withEntry(newForm, "Fields", CosObject::makeArray(std::move(left)));
    }
    const CosObject& order = form.get("CO");
    if (order.isArray()) {
        std::vector<CosObject> left;
        for (const CosObject& field : order.items()) {
            if (!field.isReference() || dropped.count(field.reference().number) == 0) left.push_back(field);
        }
        if (left.size() != order.items().size()) newForm = AnnotationOps::withEntry(newForm, "CO", CosObject::makeArray(std::move(left)));
    }
    out[holder] = direct ? AnnotationOps::withEntry(holderAt->second, "AcroForm", newForm) : newForm;
    return out;
}

namespace {

std::string number(double value)
{
    if (!std::isfinite(value)) value = 0.0;
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.4f", value);
    std::string out(buffer);
    while (!out.empty() && out.back() == '0') out.pop_back();
    if (!out.empty() && out.back() == '.') out.pop_back();
    if (out == "-0") out = "0";
    return out.empty() ? std::string("0") : out;
}

std::string hex4(unsigned value)
{
    char buffer[8];
    std::snprintf(buffer, sizeof buffer, "%04X", value & 0xFFFFu);
    return buffer;
}

// A character as UTF-16 hex, as a `/ToUnicode` CMap writes it.
std::string utf16(char32_t c)
{
    if (c < 0x10000) return hex4(static_cast<unsigned>(c));
    const char32_t v = c - 0x10000;
    return hex4(0xD800u + static_cast<unsigned>(v >> 10)) + hex4(0xDC00u + static_cast<unsigned>(v & 0x3FF));
}

std::string toUnicode(const std::map<char32_t, unsigned>& cids)
{
    std::string out = "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n"
                      "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
                      "/CMapName /Adobe-Identity-UCS def\n/CMapType 2 def\n"
                      "1 begincodespacerange\n<0000> <FFFF>\nendcodespacerange\n";
    std::vector<std::pair<unsigned, char32_t>> byCid;
    for (const auto& [c, cid] : cids) byCid.emplace_back(cid, c);
    std::sort(byCid.begin(), byCid.end());
    for (std::size_t at = 0; at < byCid.size(); at += 100) {
        const std::size_t n = std::min<std::size_t>(100, byCid.size() - at);
        out += std::to_string(n) + " beginbfchar\n";
        for (std::size_t i = at; i < at + n; ++i) out += "<" + hex4(byCid[i].first) + "> <" + utf16(byCid[i].second) + ">\n";
        out += "endbfchar\n";
    }
    out += "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
    return out;
}

// Every object an annotation's appearance on `page` reaches -- what makes a page transparent that flattening the page
// itself would not touch.
std::set<long long> appearanceReach(cos::XrefTable& table, const CosObject& page)
{
    std::set<long long> out;
    std::deque<long long> queue;
    const auto push = [&queue](const CosObject& value, auto& self, int depth) -> void {
        if (depth > 16) return;
        if (value.isReference()) queue.push_back(value.reference().number);
        else if (value.isArray())
            for (const CosObject& item : value.items()) self(item, self, depth + 1);
        else if (value.isDictionary())
            for (const CosObject::Entry& entry : value.entries()) self(entry.value, self, depth + 1);
    };
    CosObject annots = page.get("Annots");
    if (annots.isReference()) {
        auto fetched = table.fetch(annots.reference().number);
        annots = fetched ? fetched.value().object : CosObject::makeNull();
    }
    for (const CosObject& item : annots.items()) {
        CosObject annotation = item;
        if (item.isReference()) {
            auto fetched = table.fetch(item.reference().number);
            if (!fetched) continue;
            annotation = fetched.value().object;
        }
        if (const CosObject* appearance = annotation.find("AP")) push(*appearance, push, 0);
    }
    while (!queue.empty() && out.size() < 20000) {
        const long long number = queue.front();
        queue.pop_front();
        if (!out.insert(number).second) continue;
        auto fetched = table.fetch(number);
        if (!fetched) continue;
        for (const CosObject::Entry& entry : fetched.value().object.entries()) {
            if (entry.key == "Parent" || entry.key == "P") continue;
            push(entry.value, push, 0);
        }
        if (fetched.value().object.isArray()) push(fetched.value().object, push, 0);
    }
    return out;
}

} // namespace

core::Status FlattenOps::flattenTransparentPages(cos::XrefTable& table, std::string_view file, const core::RewriteEngine& engine, int dpi,
                                                 cos::ObjectDelta& delta, std::vector<core::RewriteEntry>& entries,
                                                 const std::function<bool()>& stop)
{
    const core::Error cancelled{core::ErrorCode::Cancelled, QLatin1String("error.rewrite.cancelled"), QString()};
    auto walk = PageOps::walk(table);
    if (!walk) return core::Status{};
    auto contents = ContentWalker::document(table);
    if (!contents) return core::Status{};
    delta.reserveNumbersThrough(cos::IncrementalWriter::largestReference(table));
    std::optional<std::string> whole;   // the document, handed to the renderer: made once
    const auto note = [&entries](const char* key, long long object, QString context) {
        entries.push_back({QLatin1String(key), object, std::move(context)});
    };
    for (const auto& [index, use] : contents.value().pages) {
        if ((use.transparency & ~static_cast<unsigned>(PageGrouped)) == 0) continue;
        auto fetched = table.fetch(use.object);
        if (!fetched || !fetched.value().object.isDictionary()) continue;
        CosObject page = fetched.value().object;
        page.clearSpansRecursively();
        // Transparency an annotation's appearance alone brings: the walk reads a page's content before its appearances, so
        // the first object of each kind is the content's wherever the content has one.
        const std::set<long long> reach = appearanceReach(table, page);
        bool drawnByPage = false;
        for (const auto& [kind, object] : use.transparencyAt)
            drawnByPage = drawnByPage || (kind != static_cast<unsigned>(PageGrouped) && reach.count(object) == 0);
        if (!drawnByPage) continue;
        const QString pageNumber = QString::number(index + 1);
        if (!engine.pages) {
            note("conformance.pageNotFlattened", use.object, pageNumber + QStringLiteral(" none"));
            continue;
        }
        if (stop && stop()) return cancelled;
        if (!whole) whole.emplace(file);
        auto drawn = engine.pages(*whole, index, dpi, stop);
        if (!drawn) {
            if (drawn.error().code == core::ErrorCode::Cancelled) return drawn.error();
            note("conformance.pageNotFlattened", use.object, pageNumber + QStringLiteral(" refused"));
            continue;
        }
        const core::EnginePage& picture = drawn.value();
        auto image = OptimizeOps::rgbImage(picture.rgb, picture.width, picture.height, 90);
        if (!image) {
            note("conformance.pageNotFlattened", use.object, pageNumber + QStringLiteral(" refused"));
            continue;
        }
        const long long imageNumber = delta.add(std::move(image->first), std::move(image->second));

        // The text, invisible, where it was.
        std::string content = "q\n" + number(picture.box.size.width) + " 0 0 " + number(picture.box.size.height) + " "
                              + number(picture.box.origin.x) + " " + number(picture.box.origin.y) + " cm\n/RawPageFlat Do\nQ\n";
        std::map<char32_t, unsigned> cids;
        std::string text;
        int characters = 0;
        for (const core::text::TextChar& c : picture.text.chars()) {
            if ((c.flags & static_cast<std::uint8_t>(core::text::CharFlag::Unmapped)) != 0) continue;
            const bool generated = (c.flags & static_cast<std::uint8_t>(core::text::CharFlag::Generated)) != 0;
            if (generated && c.codepoint != U' ') continue;
            if (c.codepoint < 0x20 || c.codepoint == core::text::kReplacementCharacter) continue;
            const double size = c.fontSize > 0.0 ? c.fontSize : c.box.size.height;
            if (!(size > 0.0) || !std::isfinite(size)) continue;
            const double cs = std::cos(c.angle);
            const double sn = std::sin(c.angle);
            double advance = std::fabs(cs) >= 0.7 ? c.box.size.width / std::fabs(cs) : c.box.size.height / std::fabs(sn);
            if (!(advance > 0.0) || !std::isfinite(advance)) {
                if (generated) continue;
                advance = size * 0.5;
            }
            const auto [at, fresh] = cids.emplace(c.codepoint, static_cast<unsigned>(cids.size() + 1));
            (void)fresh;
            if (at->second > 0xFFFF) break;
            const core::PdfPoint origin = generated ? core::PdfPoint{c.box.origin.x, c.box.origin.y} : c.origin;
            text += number(advance * cs) + " " + number(advance * sn) + " " + number(-size * sn) + " " + number(size * cs) + " "
                    + number(origin.x) + " " + number(origin.y) + " Tm <" + hex4(at->second) + "> Tj\n";
            ++characters;
        }
        CosObject resources = CosObject::makeDictionary({{"XObject", CosObject::makeDictionary({{"RawPageFlat", CosObject::makeReference(imageNumber, 0)}})}});
        if (characters > 0) {
            content += "BT\n3 Tr\n/RawPageText 1 Tf\n" + text + "ET\n";
            const long long descriptor = delta.add(CosObject::makeDictionary(
                {{"Type", CosObject::makeName("FontDescriptor")}, {"FontName", CosObject::makeName("RawPageInvisibleText")},
                 {"Flags", CosObject::makeInteger(4)},
                 {"FontBBox", CosObject::makeArray({CosObject::makeInteger(0), CosObject::makeInteger(-200), CosObject::makeInteger(1000), CosObject::makeInteger(800)})},
                 {"ItalicAngle", CosObject::makeInteger(0)}, {"Ascent", CosObject::makeInteger(800)}, {"Descent", CosObject::makeInteger(-200)},
                 {"CapHeight", CosObject::makeInteger(700)}, {"StemV", CosObject::makeInteger(80)}}));
            const long long cidFont = delta.add(CosObject::makeDictionary(
                {{"Type", CosObject::makeName("Font")}, {"Subtype", CosObject::makeName("CIDFontType2")},
                 {"BaseFont", CosObject::makeName("RawPageInvisibleText")},
                 {"CIDSystemInfo", CosObject::makeDictionary({{"Registry", CosObject::makeString("Adobe")}, {"Ordering", CosObject::makeString("Identity")},
                                                              {"Supplement", CosObject::makeInteger(0)}})},
                 {"FontDescriptor", CosObject::makeReference(descriptor, 0)}, {"DW", CosObject::makeInteger(1000)},
                 {"CIDToGIDMap", CosObject::makeName("Identity")}}));
            const std::string cmap = toUnicode(cids);
            std::optional<std::string> cmapData;
            CosObject cmapStream = CosObject::makeStream(std::vector<CosObject::Entry>{}, cos::CosStreamData{});
            if (auto flated = cos::filters::flateEncode(cmap)) {
                cmapStream.insert("Filter", CosObject::makeName("FlateDecode"));
                cmapData = std::string(flated.value().begin(), flated.value().end());
            } else {
                cmapData = cmap;
            }
            const long long unicode = delta.add(std::move(cmapStream), std::move(cmapData));
            const long long font = delta.add(CosObject::makeDictionary(
                {{"Type", CosObject::makeName("Font")}, {"Subtype", CosObject::makeName("Type0")},
                 {"BaseFont", CosObject::makeName("RawPageInvisibleText")}, {"Encoding", CosObject::makeName("Identity-H")},
                 {"DescendantFonts", CosObject::makeArray({CosObject::makeReference(cidFont, 0)})},
                 {"ToUnicode", CosObject::makeReference(unicode, 0)}}));
            resources.insert("Font", CosObject::makeDictionary({{"RawPageText", CosObject::makeReference(font, 0)}}));
        }
        CosObject stream = CosObject::makeStream(std::vector<CosObject::Entry>{}, cos::CosStreamData{});
        std::string data = content;
        if (auto flated = cos::filters::flateEncode(content)) {
            stream.insert("Filter", CosObject::makeName("FlateDecode"));
            data.assign(flated.value().begin(), flated.value().end());
        }
        const long long contentNumber = delta.add(std::move(stream), std::move(data));
        std::vector<CosObject::Entry> kept;
        for (const CosObject::Entry& entry : page.entries())
            if (entry.key != "Contents" && entry.key != "Resources" && entry.key != "Group") kept.push_back(entry);
        CosObject next = CosObject::makeDictionary(std::move(kept));
        next.insert("Resources", std::move(resources));
        next.insert("Contents", CosObject::makeReference(contentNumber, 0));
        delta.replace(use.object, std::move(next));
        note("conformance.pageFlattened", use.object, QStringLiteral("%1 %2 %3").arg(pageNumber).arg(dpi).arg(characters));
    }
    return core::Status{};
}

} // namespace rawpage::pdf::ops
