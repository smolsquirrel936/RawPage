// pdf/ops/ReportBuilder -- implementation. Stage 8 T17 (D8-29). The header says what is copied, what is drawn, in which
// order, and what is refused.

#include "pdf/ops/ReportBuilder.h"

#include "core/doc/TypedText.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/ops/AnnotationOps.h"
#include "pdf/ops/AppearanceStreamBuilder.h"
#include "pdf/ops/DocumentAssembler.h"
#include "pdf/ops/FlattenOps.h"
#include "pdf/ops/ObjectGraphCopier.h"
#include "pdf/ops/OutlineOps.h"
#include "pdf/ops/PageOps.h"
#include "pdf/ops/PageStamp.h"

#include <QString>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace rawpage::pdf::ops {
namespace {

using cos::CosObject;

core::Error badSpec(const QString& what)
{
    return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.report.badSpec"), what};
}

core::Error pageError(int page, const QString& what)
{
    return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.report.pageUnsupported"), QStringLiteral("%1:%2").arg(page + 1).arg(what)};
}

// A number as content writes it: at most five decimals, no trailing zeros.
std::string num(double value)
{
    if (!std::isfinite(value) || std::fabs(value) < 5e-6) return "0";
    char buffer[40];
    std::snprintf(buffer, sizeof buffer, "%.5f", value);
    std::string out(buffer);
    while (!out.empty() && out.back() == '0') out.pop_back();
    if (!out.empty() && out.back() == '.') out.pop_back();
    return out;
}

std::string rect(const core::PdfRect& r)
{
    return num(r.left()) + ' ' + num(r.bottom()) + ' ' + num(r.size.width) + ' ' + num(r.size.height) + " re";
}

std::string colour(const core::ReportColour& c)
{
    return num(c[0]) + ' ' + num(c[1]) + ' ' + num(c[2]);
}

std::string matrix(const std::array<double, 6>& m)
{
    return num(m[0]) + ' ' + num(m[1]) + ' ' + num(m[2]) + ' ' + num(m[3]) + ' ' + num(m[4]) + ' ' + num(m[5]) + " cm";
}

std::string hexOf(const std::string& bytes)
{
    static const char* digits = "0123456789ABCDEF";
    std::string out = "<";
    for (const unsigned char c : bytes) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out + '>';
}

bool finiteRect(const core::PdfRect& r)
{
    return std::isfinite(r.left()) && std::isfinite(r.bottom()) && std::isfinite(r.size.width) && std::isfinite(r.size.height);
}

// One object of the payload: its value, and a stream's bytes as written.
struct Made {
    CosObject value;
    std::optional<std::string> data;
};

// What the forms, fonts, appearances and sheets are written through -- as `ImpositionOps`' own: numbered from `next`, each
// key once, a reserved key written later.
class Objects final : public AppearanceObjects {
public:
    Objects(std::map<long long, Made>& into, long long next) : into_(into), next_(next) {}
    cos::CosRef shared(const std::string& key, CosObject object) override { return put(key, std::move(object), std::nullopt); }
    cos::CosRef sharedStream(const std::string& key, CosObject dictionary, std::string data) override
    {
        return put(key, std::move(dictionary), std::move(data));
    }
    cos::CosRef reserved(const std::string& key) override
    {
        const auto found = keys_.find(key);
        if (found != keys_.end()) return cos::CosRef{found->second, 0};
        const long long number = next_++;
        keys_.emplace(key, number);
        return cos::CosRef{number, 0};
    }
    long long next() const noexcept { return next_; }

private:
    cos::CosRef put(const std::string& key, CosObject object, std::optional<std::string> data)
    {
        const cos::CosRef at = reserved(key);
        if (into_.count(at.number) == 0) into_[at.number] = Made{std::move(object), std::move(data)};
        return at;
    }
    std::map<long long, Made>& into_;
    std::map<std::string, long long> keys_;
    long long next_;
};

// The payload written as a PDF: every object of `made`, numbered from 1 with no gap, one classic section.
core::Result<std::string> written(const std::map<long long, Made>& made)
{
    std::string out = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
    std::vector<std::size_t> offsets;
    long long expected = 1;
    for (const auto& [number, object] : made) {
        if (number != expected++)
            return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.assembly.verifyFailed"), QStringLiteral("numbering")};
        offsets.push_back(out.size());
        out += cos::serializeIndirect(number, 0, object.value, object.data);
        if (out.size() > static_cast<std::size_t>(core::kMaxCopiedGraphBytes) * 4)
            return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.copy.tooLarge"), QString()};
    }
    const std::size_t xref = out.size();
    out += "xref\n0 " + std::to_string(made.size() + 1) + "\n0000000000 65535 f\r\n";
    char row[24];
    for (const std::size_t offset : offsets) {
        std::snprintf(row, sizeof row, "%010llu 00000 n\r\n", static_cast<unsigned long long>(offset));
        out += row;
    }
    out += "trailer\n<< /Size " + std::to_string(made.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return out;
}

CosObject resolved(cos::XrefTable& table, const CosObject& value)
{
    if (!value.isReference()) return value;
    auto fetched = table.fetch(value.reference().number);
    return fetched ? fetched.value().object : CosObject::makeNull();
}

// One annotation's normal appearance, as a reader picks it: `/AP /N` a stream, or the state `/AS` names in a dictionary of
// them. The REFERENCE to it (a stream is always indirect), or none.
std::optional<CosObject> normalAppearance(cos::XrefTable& table, const CosObject& annotation)
{
    const CosObject ap = resolved(table, annotation.get("AP"));
    if (!ap.isDictionary()) return std::nullopt;
    CosObject normal = ap.get("N");
    if (!normal.isReference()) return std::nullopt;
    const CosObject value = resolved(table, normal);
    if (value.isStream()) return normal;
    if (!value.isDictionary()) return std::nullopt;
    const CosObject state = annotation.get("AS");
    if (!state.isName()) return std::nullopt;
    const CosObject chosen = value.get(state.text());
    if (!chosen.isReference() || !resolved(table, chosen).isStream()) return std::nullopt;
    return chosen;
}

std::optional<core::PdfRect> rectOf(const CosObject& value)
{
    if (!value.isArray() || value.items().size() != 4) return std::nullopt;
    double n[4];
    for (int i = 0; i < 4; ++i) {
        if (!value.items()[static_cast<std::size_t>(i)].isNumber()) return std::nullopt;
        n[i] = value.items()[static_cast<std::size_t>(i)].numberValue();
        if (!std::isfinite(n[i])) return std::nullopt;
    }
    const double left = std::min(n[0], n[2]);
    const double bottom = std::min(n[1], n[3]);
    return core::PdfRect{core::PdfPoint{left, bottom}, core::PdfSize{std::fabs(n[2] - n[0]), std::fabs(n[3] - n[1])}};
}

} // namespace

core::Result<ReportBuilder::Payload> ReportBuilder::payload(cos::XrefTable& source, const PageWalk& walk, const core::ReportSpec& spec)
{
    const int count = static_cast<int>(walk.pages.size());
    if (spec.sheets.empty()) return badSpec(QStringLiteral("sheets"));
    if (spec.sheets.size() > static_cast<std::size_t>(core::kMaxReportSheets)) return badSpec(QStringLiteral("sheets"));

    // THE PAGES PLACED, each copied once -- ascending, as the copier takes them.
    std::set<int> wanted;
    for (const core::ReportSheet& sheet : spec.sheets) {
        if (!(sheet.size.width >= 3.0) || !(sheet.size.height >= 3.0) || sheet.size.width > 14400.0 || sheet.size.height > 14400.0)
            return badSpec(QStringLiteral("size"));
        for (const core::ReportPlacedPage& placed : sheet.pages) {
            if (placed.page < 0 || placed.page >= count) return badSpec(QStringLiteral("page:%1").arg(placed.page + 1));
            if (!finiteRect(placed.placed) || !(placed.placed.size.width > 0.0) || !(placed.placed.size.height > 0.0))
                return badSpec(QStringLiteral("placed:%1").arg(placed.page + 1));
            wanted.insert(placed.page);
        }
    }
    const std::vector<int> pages(wanted.begin(), wanted.end());
    std::map<int, std::size_t> payloadIndex;   // source page -> its index in the payload
    for (std::size_t k = 0; k < pages.size(); ++k) payloadIndex[pages[k]] = k;

    Payload out;
    const long long sheets = static_cast<long long>(spec.sheets.size());
    std::map<long long, Made> made;
    Objects objects(made, 3 + sheets);

    // EACH PAGE ONE FORM, what the pages share written once (`ImpositionOps`' way).
    std::map<int, PageStamp::Form> forms;
    if (!pages.empty()) {
        auto copied = ObjectGraphCopier::copy(source, walk, pages);
        if (!copied) return copied.error();
        const std::string& graph = copied.value().pdf;
        auto loaded = cos::XrefTable::load(graph);
        if (!loaded) return loaded.error();
        cos::XrefTable& table = loaded.value();
        auto walked = PageOps::walk(table);
        if (!walked || !walked.value().notes.empty() || walked.value().pages.size() != pages.size())
            return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.assembly.verifyFailed"), QStringLiteral("payload")};
        std::set<long long> frame{1, 2};
        for (const PageEntry& entry : walked.value().pages) frame.insert(entry.number);
        for (std::size_t k = 0; k < pages.size(); ++k) {
            auto form = PageStamp::pageForm(table, walked.value().pages[k], frame, "report:", objects);
            if (!form) return pageError(pages[k], form.error().context);
            forms.emplace(pages[k], form.value());
        }
    }

    // THE APPEARANCES, read from the SOURCE, each annotation once however many sheets draw it.
    std::set<long long> sourceFrame;
    for (const PageEntry& entry : walk.pages) sourceFrame.insert(entry.number);
    if (const CosObject root = source.trailer().get("Root"); root.isReference()) sourceFrame.insert(root.reference().number);
    struct Drawn {
        std::string resource;
        cos::CosRef at;
        std::array<double, 6> placement{};
        std::optional<std::array<double, 6>> upright;
    };
    std::map<std::pair<int, int>, std::optional<Drawn>> appearances;   // (page, position) -> what draws it, or none
    int nextResource = 0;
    const auto appearanceOf = [&](int page, int position) -> core::Result<std::optional<Drawn>> {
        const auto key = std::make_pair(page, position);
        if (const auto found = appearances.find(key); found != appearances.end()) return found->second;
        auto fetched = source.fetch(walk.pages[static_cast<std::size_t>(page)].number);
        if (!fetched) return pageError(page, QStringLiteral("page"));
        const CosObject annots = resolved(source, fetched.value().object.get("Annots"));
        if (!annots.isArray() || position < 0 || static_cast<std::size_t>(position) >= annots.items().size())
            return badSpec(QStringLiteral("appearance:%1:%2").arg(page + 1).arg(position));
        const CosObject annotation = resolved(source, annots.items()[static_cast<std::size_t>(position)]);
        std::optional<Drawn> drawn;
        const std::optional<core::PdfRect> where = annotation.isDictionary() ? rectOf(annotation.get("Rect")) : std::nullopt;
        const std::uint32_t flags = static_cast<std::uint32_t>(annotation.get("F").integerValue(0));
        if (where && (flags & core::AnnotationFlag::Hidden) == 0) {
            if (const std::optional<CosObject> normal = normalAppearance(source, annotation)) {
                const CosObject stream = resolved(source, *normal);
                const std::optional<FlattenOps::FormGeometry> geometry = FlattenOps::geometryOf(stream);
                const std::optional<std::array<double, 6>> placement = geometry ? FlattenOps::placement(*geometry, *where) : std::nullopt;
                if (placement) {
                    const CosObject copied = PageStamp::copyGraph(source, *normal, sourceFrame, "report:annot:", objects);
                    if (copied.isReference()) {
                        Drawn a;
                        a.resource = "A" + std::to_string(nextResource++);
                        a.at = copied.reference();
                        a.placement = *placement;
                        if ((flags & core::AnnotationFlag::NoRotate) != 0)
                            a.upright = FlattenOps::upright(*where, walk.pages[static_cast<std::size_t>(page)].effectiveRotate());
                        drawn = a;
                    }
                }
            }
        }
        appearances.emplace(key, drawn);
        return drawn;
    };

    // THE FACES THE TEXT NEEDS, laid out first: a character none can show refuses the report before anything is drawn.
    std::vector<std::vector<std::vector<core::TypedRun>>> runs(spec.sheets.size());
    std::set<core::TypedFont> faces;
    for (std::size_t s = 0; s < spec.sheets.size(); ++s) {
        for (const core::ReportText& text : spec.sheets[s].texts) {
            auto laid = core::layoutTypedText(text.text, text.size, std::nullopt, spec.han);
            if (!laid) return laid.error();
            std::vector<core::TypedRun> line;
            for (const core::TypedLine& l : laid.value().lines)
                for (const core::TypedRun& run : l.runs) line.push_back(run);
            for (const core::TypedRun& run : line) faces.insert(run.font);
            runs[s].push_back(std::move(line));
        }
    }
    std::vector<CosObject::Entry> fontResources;
    for (const core::TypedFont face : faces) {
        const cos::CosRef at = AppearanceStreamBuilder::fontObject(face, objects);
        fontResources.push_back({core::typedFontSpec(face).resource, CosObject::makeReference(at.number, at.generation)});
    }

    // EACH SHEET A PAGE.
    for (std::size_t s = 0; s < spec.sheets.size(); ++s) {
        const core::ReportSheet& sheet = spec.sheets[s];
        std::string content = "q\n";
        std::vector<CosObject::Entry> xobjects;
        std::set<std::string> named;
        for (const core::ReportPlacedPage& placed : sheet.pages) {
            const PageStamp::Form& form = forms.at(placed.page);
            const std::string name = "P" + std::to_string(placed.page);
            if (named.insert(name).second) xobjects.push_back({name, CosObject::makeReference(form.at.number, form.at.generation)});
            const std::array<double, 6> m = core::placedPageMatrix(form.box, form.rotate, placed.placed);
            content += "q " + rect(placed.placed) + " W n\n";
            content += "q " + matrix(m) + " /" + name + " Do Q\n";
            out.pagesPlaced += 1;
            for (const int position : placed.appearances) {
                auto appearance = appearanceOf(placed.page, position);
                if (!appearance) return appearance.error();
                if (!appearance.value()) {
                    out.appearancesMissing += 1;
                    continue;
                }
                const Drawn& a = *appearance.value();
                if (named.insert(a.resource).second) xobjects.push_back({a.resource, CosObject::makeReference(a.at.number, a.at.generation)});
                content += "q " + matrix(m) + '\n' + FlattenOps::drawing(a.resource, a.placement, a.upright) + "\nQ\n";
                out.appearancesDrawn += 1;
            }
            content += "Q\n";
        }
        for (const core::ReportBox& box : sheet.boxes) {
            if (!finiteRect(box.rect) || (!box.fill && !box.stroke)) continue;
            content += "q ";
            if (box.fill) content += colour(*box.fill) + " rg ";
            if (box.stroke) content += num(box.width) + " w " + colour(*box.stroke) + " RG ";
            content += rect(box.rect) + (box.fill && box.stroke ? " B" : box.fill ? " f" : " S") + " Q\n";
        }
        for (const core::ReportLine& line : sheet.lines) {
            content += "q " + num(line.width) + " w 1 J " + colour(line.colour) + " RG " + num(line.from.x) + ' ' + num(line.from.y) + " m "
                       + num(line.to.x) + ' ' + num(line.to.y) + " l S Q\n";
        }
        for (std::size_t t = 0; t < sheet.texts.size(); ++t) {
            const core::ReportText& text = sheet.texts[t];
            double x = text.at.x;
            for (const core::TypedRun& run : runs[s][t]) {
                const std::string codes = AppearanceStreamBuilder::encodeText(run.font, run.text);
                if (!codes.empty())
                    content += "BT /" + std::string(core::typedFontSpec(run.font).resource) + ' ' + num(text.size) + " Tf " + colour(text.colour)
                               + " rg " + num(x) + ' ' + num(text.at.y) + " Td " + hexOf(codes) + " Tj ET\n";
                x += run.width;
            }
        }
        content += "Q\n";

        // T18 (D8-30): THE SHEET'S ANNOTATIONS, as RawPage writes one it creates -- the appearance Stage 6 draws, the
        // dictionary Stage 6 writes, `/P` this sheet -- then its LINKS, their targets written as a link's are (`OutlineOps`).
        const cos::CosRef self{3 + static_cast<long long>(s), 0};
        std::vector<CosObject> annots;
        for (std::size_t a = 0; a < sheet.annotations.size(); ++a) {
            const core::Annotation& annotation = sheet.annotations[a];
            const std::string key = "report:sheet:" + std::to_string(s) + ":annot:" + std::to_string(a);
            std::optional<cos::CosRef> appearance;
            if (!AppearanceStreamBuilder::drawsNothing(annotation)) {
                auto drawn = AppearanceStreamBuilder::normal(annotation, objects);
                if (!drawn) return drawn.error();
                appearance = objects.sharedStream(key + ":ap", std::move(drawn.value().dictionary), std::move(drawn.value().data));
            }
            auto dictionary = AnnotationOps::createdDictionary(annotation, self, appearance);
            if (!dictionary) return dictionary.error();
            const cos::CosRef at = objects.shared(key, std::move(dictionary).value());
            annots.push_back(CosObject::makeReference(at.number, at.generation));
            out.annotationsWritten += 1;
        }
        for (std::size_t l = 0; l < sheet.links.size(); ++l) {
            const core::ReportLink& link = sheet.links[l];
            if (!finiteRect(link.rect)) return badSpec(QStringLiteral("link:%1").arg(s + 1));
            core::OutlineAction action;
            std::optional<CosObject> target;
            action.destination.fit = core::Destination::Fit::XYZ;
            action.destination.hasY = true;
            action.destination.y = link.top;
            if (!link.file.isEmpty()) {
                action.kind = core::OutlineAction::Kind::GoToRemote;
                action.file = link.file;
                action.destination.pageIndex = std::max(0, link.filePage);
            } else {
                if (link.sheet < 0 || link.sheet >= static_cast<int>(sheets)) return badSpec(QStringLiteral("link:%1").arg(s + 1));
                action.kind = core::OutlineAction::Kind::GoTo;
                action.destination.pageIndex = link.sheet;
                target = CosObject::makeReference(3 + link.sheet, 0);
            }
            const core::PdfRect& r = link.rect;
            CosObject dictionary = CosObject::makeDictionary({
                {"Type", CosObject::makeName("Annot")},
                {"Subtype", CosObject::makeName("Link")},
                {"Rect", CosObject::makeArray({CosObject::makeReal(r.left()), CosObject::makeReal(r.bottom()), CosObject::makeReal(r.right()),
                                               CosObject::makeReal(r.top())})},
                {"Border", CosObject::makeArray({CosObject::makeInteger(0), CosObject::makeInteger(0), CosObject::makeInteger(0)})},
                {"F", CosObject::makeInteger(core::AnnotationFlag::Print)},
                {"P", CosObject::makeReference(self.number, self.generation)},
            });
            auto targeted = OutlineOps::withTarget(std::move(dictionary), action, std::move(target));
            if (!targeted) return targeted.error();
            const cos::CosRef at = objects.shared("report:sheet:" + std::to_string(s) + ":link:" + std::to_string(l), std::move(targeted).value());
            annots.push_back(CosObject::makeReference(at.number, at.generation));
            out.linksWritten += 1;
        }

        std::vector<CosObject::Entry> resources;
        if (!xobjects.empty()) resources.push_back({"XObject", CosObject::makeDictionary(std::move(xobjects))});
        if (!fontResources.empty()) resources.push_back({"Font", CosObject::makeDictionary(fontResources)});
        const cos::CosRef stream = objects.sharedStream("report:sheet:" + std::to_string(s),
                                                        CosObject::makeStream(std::vector<CosObject::Entry>{}, cos::CosStreamData{}), std::move(content));
        made[3 + static_cast<long long>(s)] = Made{
            CosObject::makeDictionary({
                {"Type", CosObject::makeName("Page")},
                {"Parent", CosObject::makeReference(2, 0)},
                {"MediaBox", CosObject::makeArray({CosObject::makeInteger(0), CosObject::makeInteger(0), CosObject::makeReal(sheet.size.width),
                                                   CosObject::makeReal(sheet.size.height)})},
                {"Resources", CosObject::makeDictionary(std::move(resources))},
                {"Contents", CosObject::makeReference(stream.number, stream.generation)},
            }),
            std::nullopt};
        if (!annots.empty())
            made[3 + static_cast<long long>(s)].value = AnnotationOps::withEntry(made[3 + static_cast<long long>(s)].value, "Annots",
                                                                                 CosObject::makeArray(std::move(annots)));
    }

    // THE FRAME: the catalog and the one node -- `DocumentAssembler::build` balances it.
    std::vector<CosObject> kids;
    for (long long k = 0; k < sheets; ++k) kids.push_back(CosObject::makeReference(3 + k, 0));
    made[1] = Made{CosObject::makeDictionary({{"Type", CosObject::makeName("Catalog")}, {"Pages", CosObject::makeReference(2, 0)}}), std::nullopt};
    made[2] = Made{CosObject::makeDictionary({{"Type", CosObject::makeName("Pages")},
                                              {"Kids", CosObject::makeArray(std::move(kids))},
                                              {"Count", CosObject::makeInteger(sheets)}}),
                   std::nullopt};
    if (static_cast<long long>(made.size()) != objects.next() - 1)
        return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.assembly.verifyFailed"), QStringLiteral("reserved")};
    auto pdf = written(made);
    if (!pdf) return pdf.error();
    out.pdf = std::move(pdf).value();
    return out;
}

core::Result<core::ReportDocument> ReportBuilder::build(cos::XrefTable& source, const PageWalk& walk, const core::ReportSpec& spec,
                                                        std::string_view idSeed)
{
    auto made = payload(source, walk, spec);
    if (!made) return made.error();
    auto built = DocumentAssembler::build(made.value().pdf, idSeed);
    if (!built) return built.error();
    if (core::Status verified = DocumentAssembler::verify(built.value(), made.value().pdf); !verified) return verified.error();
    core::ReportDocument out;
    out.bytes = QByteArray(built.value().data(), static_cast<qsizetype>(built.value().size()));
    out.pageCount = static_cast<int>(spec.sheets.size());
    out.pagesPlaced = made.value().pagesPlaced;
    out.appearancesDrawn = made.value().appearancesDrawn;
    out.appearancesMissing = made.value().appearancesMissing;
    out.annotationsWritten = made.value().annotationsWritten;
    out.linksWritten = made.value().linksWritten;
    return out;
}

} // namespace rawpage::pdf::ops
