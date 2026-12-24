#include "core/export/PptxWriter.h"

#include "core/export/DocxWriter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace rawpage::core {
namespace {

constexpr const char* kXml = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n";
constexpr const char* kNamespaces = " xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\""
                                    " xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\""
                                    " xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"";
constexpr const char* kRelTypes = "http://schemas.openxmlformats.org/officeDocument/2006/relationships/";
constexpr const char* kRelationships = "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
constexpr const char* kGroup = "<p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr><p:grpSpPr><a:xfrm>"
                               "<a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/>"
                               "</a:xfrm></p:grpSpPr>";

long long emu(double points)
{
    return std::llround(points * 12700.0);
}

std::string number(long long value)
{
    return std::to_string(value);
}

std::string relationship(const std::string& id, const std::string& type, const std::string& target)
{
    return "<Relationship Id=\"" + id + "\" Type=\"" + kRelTypes + type + "\" Target=\"" + target + "\"/>";
}

// A box's text: what XML holds, every control character a space -- a box is one line.
// 0xAARRGGBB as DrawingML's `RRGGBB` (Stage 8 guide I-56).
std::string rgbHex(std::uint32_t argb)
{
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    for (int shift = 20; shift >= 0; shift -= 4) out += digits[(argb >> shift) & 0xFu];
    return out;
}

std::string boxText(const QString& text)
{
    QString clean = text;
    for (QChar& c : clean)
        if (c.unicode() < 0x20) c = QLatin1Char(' ');
    return DocxWriter::escaped(clean);
}

struct Placement {
    double scale = 1.0;   // page points to slide points
    double x = 0.0;       // where the page as shown starts on the slide
    double y = 0.0;
};

class Deck {
public:
    explicit Deck(const FlowDocument& flow) : flow_(flow), slide_(PptxWriter::slideSize(flow)) {}

    OpcPackage run(PptxWriter::Written* said)
    {
        OpcPackage package;
        int slide = 0;
        int image = 0;
        for (const FlowLayoutPage& page : flow_.layout) {
            ++slide;
            const bool picture = page.backdrop.has_value() && !page.backdrop->bytes.empty();
            if (picture) {
                ++image;
                package.add(QStringLiteral("ppt/media/image%1.jpeg").arg(image), page.backdrop->bytes, OpcPackage::Compression::Store);
            }
            package.add(QStringLiteral("ppt/slides/slide%1.xml").arg(slide), slideXml(page, slide, picture));
            std::string rels = std::string(kXml) + kRelationships + relationship("rId1", "slideLayout", "../slideLayouts/slideLayout1.xml");
            if (picture) rels += relationship("rId2", "image", "../media/image" + number(image) + ".jpeg");
            package.add(QStringLiteral("ppt/slides/_rels/slide%1.xml.rels").arg(slide), rels + "</Relationships>");
        }
        slides_ = slide;
        backdrops_ = image;
        package.add(QStringLiteral("[Content_Types].xml"), contentTypes());
        package.add(QStringLiteral("_rels/.rels"),
                    std::string(kXml) + kRelationships + relationship("rId1", "officeDocument", "ppt/presentation.xml")
                        + "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
                        + relationship("rId3", "extended-properties", "docProps/app.xml") + "</Relationships>");
        package.add(QStringLiteral("docProps/core.xml"), coreProperties());
        package.add(QStringLiteral("docProps/app.xml"),
                    std::string(kXml) + "<Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties\">"
                                        "<Application>RawPage</Application></Properties>");
        package.add(QStringLiteral("ppt/presentation.xml"), presentation());
        package.add(QStringLiteral("ppt/_rels/presentation.xml.rels"), presentationRelationships());
        package.add(QStringLiteral("ppt/presProps.xml"), std::string(kXml) + "<p:presentationPr" + kNamespaces + "/>");
        package.add(QStringLiteral("ppt/viewProps.xml"), std::string(kXml) + "<p:viewPr" + kNamespaces + "/>");
        package.add(QStringLiteral("ppt/tableStyles.xml"),
                    std::string(kXml) + "<a:tblStyleLst xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\""
                                        " def=\"{5C22544A-7EE6-4342-B048-85BDC9FD1C3A}\"/>");
        package.add(QStringLiteral("ppt/slideMasters/slideMaster1.xml"),
                    std::string(kXml) + "<p:sldMaster" + kNamespaces + "><p:cSld><p:spTree>" + kGroup + "</p:spTree></p:cSld>"
                        "<p:clrMap bg1=\"lt1\" tx1=\"dk1\" bg2=\"lt2\" tx2=\"dk2\" accent1=\"accent1\" accent2=\"accent2\" accent3=\"accent3\""
                        " accent4=\"accent4\" accent5=\"accent5\" accent6=\"accent6\" hlink=\"hlink\" folHlink=\"folHlink\"/>"
                        "<p:sldLayoutIdLst><p:sldLayoutId id=\"2147483649\" r:id=\"rId1\"/></p:sldLayoutIdLst></p:sldMaster>");
        package.add(QStringLiteral("ppt/slideMasters/_rels/slideMaster1.xml.rels"),
                    std::string(kXml) + kRelationships + relationship("rId1", "slideLayout", "../slideLayouts/slideLayout1.xml")
                        + relationship("rId2", "theme", "../theme/theme1.xml") + "</Relationships>");
        package.add(QStringLiteral("ppt/slideLayouts/slideLayout1.xml"),
                    std::string(kXml) + "<p:sldLayout" + kNamespaces + " type=\"blank\" preserve=\"1\"><p:cSld name=\"Blank\"><p:spTree>"
                        + kGroup + "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sldLayout>");
        package.add(QStringLiteral("ppt/slideLayouts/_rels/slideLayout1.xml.rels"),
                    std::string(kXml) + kRelationships + relationship("rId1", "slideMaster", "../slideMasters/slideMaster1.xml")
                        + "</Relationships>");
        package.add(QStringLiteral("ppt/theme/theme1.xml"), theme());
        if (said != nullptr) {
            said->slides = slides_;
            said->boxes = boxes_;
            said->backdrops = backdrops_;
        }
        return package;
    }

private:
    Placement placementOf(const FlowLayoutPage& page) const
    {
        const PdfSize shown = PptxWriter::shownSize(page);
        Placement out;
        if (shown.width <= 0.0 || shown.height <= 0.0) return out;
        out.scale = std::min(slide_.width / shown.width, slide_.height / shown.height);
        out.x = (slide_.width - shown.width * out.scale) / 2.0;
        out.y = (slide_.height - shown.height * out.scale) / 2.0;
        return out;
    }

    // A point of the page -- `u` from its box's left, `t` down from its box's top, before its turn -- on the slide.
    PdfPoint onSlide(const FlowLayoutPage& page, const Placement& at, double u, double t) const
    {
        const double w = page.box.size.width;
        const double h = page.box.size.height;
        double x = u;
        double y = t;
        switch (((page.quarters % 4) + 4) % 4) {
        case 1: x = h - t; y = u; break;
        case 2: x = w - u; y = h - t; break;
        case 3: x = t; y = w - u; break;
        default: break;
        }
        return PdfPoint{at.x + x * at.scale, at.y + y * at.scale};
    }

    std::string slideXml(const FlowLayoutPage& page, int slide, bool picture)
    {
        const Placement at = placementOf(page);
        std::string shapes;
        int id = 1;
        if (picture) {
            const PdfSize shown = PptxWriter::shownSize(page);
            const std::string n = number(++id);
            shapes += "<p:pic><p:nvPicPr><p:cNvPr id=\"" + n + "\" name=\"Page " + number(slide)
                      + "\"/><p:cNvPicPr><a:picLocks noChangeAspect=\"1\"/></p:cNvPicPr><p:nvPr/></p:nvPicPr><p:blipFill>"
                        "<a:blip r:embed=\"rId2\"/><a:stretch><a:fillRect/></a:stretch></p:blipFill><p:spPr><a:xfrm><a:off x=\""
                      + number(emu(at.x)) + "\" y=\"" + number(emu(at.y)) + "\"/><a:ext cx=\"" + number(std::max(1LL, emu(shown.width * at.scale)))
                      + "\" cy=\"" + number(std::max(1LL, emu(shown.height * at.scale)))
                      + "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr></p:pic>";
        }
        const double top = page.box.top();
        const double left = page.box.left();
        int box = 0;
        for (const FlowLine& line : page.lines) {
            // A box for each piece of the line (`FlowLine::pieces`); a line built with none is one piece.
            std::vector<FlowPiece> pieces = line.pieces;
            if (pieces.empty() || line.vertical) {
                FlowPiece whole{line.text, line.left, line.right};
                if (!line.pieces.empty()) {
                    whole.colour = line.pieces.front().colour;
                    whole.invisible = line.pieces.front().invisible;
                }
                pieces = {whole};
            }
            for (const FlowPiece& piece : pieces) {
                if (piece.text.trimmed().isEmpty()) continue;
                const double size = line.size > 0.0 ? line.size : 10.0;
                const bool rightToLeft = piece.text.isRightToLeft();
                // The box in the page's frame before its turn: `u` across from the box's left, `t` down from its top.
                double u0 = 0.0;
                double t0 = 0.0;
                double width = 0.0;
                double height = 0.0;
                if (line.vertical) {
                    u0 = line.left - left;
                    width = std::max(size, line.right - line.left);
                    t0 = top - std::max(line.top, line.bottom);
                    height = std::max(size, std::abs(line.top - line.bottom));
                } else {
                    // Never narrower than its type: a short piece keeps the edge its text is set from -- the right for
                    // right-to-left text, else the left.
                    width = std::max(size, piece.right - piece.left);
                    u0 = (rightToLeft ? piece.right - width : piece.left) - left;
                    t0 = (top - line.baseline) - PptxWriter::kBaselineDrop * size;
                    height = size;
                }
                // Turned with the page about its own centre: the centre placed, then the box round it.
                const PdfPoint centre = onSlide(page, at, u0 + width / 2.0, t0 + height / 2.0);
                const double w = width * at.scale;
                const double h = height * at.scale;
                const std::string n = number(++id);
                ++box;
                const int quarters = ((page.quarters % 4) + 4) % 4;
                const long long points = std::clamp<long long>(std::llround(size * at.scale * 100.0), 100, 158400);
                std::string properties = "<a:rPr lang=\"en-US\" sz=\"" + number(std::min(points, 400000LL)) + "\"";
                if (line.bold) properties += " b=\"1\"";
                if (line.italic) properties += " i=\"1\"";
                // ITS OWN COLOUR (Stage 8 guide I-56): the slide's backdrop keeps what the text was set on, so the text
                // keeps its fill -- white over a navy bar stays white. INVISIBLE TEXT STAYS INVISIBLE (I-63): a scan's
                // OCR layer is in the slide as text, found and selected, its letters fully transparent over the picture
                // that shows them. A colour's own alpha is the page's; drawn text is opaque in a slide.
                properties += " dirty=\"0\"><a:solidFill><a:srgbClr val=\"" + rgbHex(piece.colour) + "\">";
                if (piece.invisible) properties += "<a:alpha val=\"0\"/>";
                properties += "</a:srgbClr></a:solidFill>";
                if (!line.face.isEmpty()) {
                    const std::string face = DocxWriter::escaped(line.face);
                    properties += "<a:latin typeface=\"" + face + "\"/><a:ea typeface=\"" + face + "\"/><a:cs typeface=\"" + face + "\"/>";
                }
                properties += "</a:rPr>";
                shapes += "<p:sp><p:nvSpPr><p:cNvPr id=\"" + n + "\" name=\"Text " + number(box)
                          + "\"/><p:cNvSpPr txBox=\"1\"/><p:nvPr/></p:nvSpPr><p:spPr><a:xfrm";
                if (quarters != 0) shapes += " rot=\"" + number(quarters * 5400000LL) + "\"";
                shapes += "><a:off x=\"" + number(emu(centre.x - w / 2.0)) + "\" y=\"" + number(emu(centre.y - h / 2.0)) + "\"/><a:ext cx=\""
                          + number(std::max(1LL, emu(w))) + "\" cy=\"" + number(std::max(1LL, emu(h)))
                          + "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom><a:noFill/></p:spPr><p:txBody><a:bodyPr wrap=\"none\""
                            " lIns=\"0\" tIns=\"0\" rIns=\"0\" bIns=\"0\" rtlCol=\"0\" anchor=\"t\"";
                if (line.vertical) shapes += " vert=\"eaVert\"";
                shapes += "><a:noAutofit/></a:bodyPr><a:lstStyle/><a:p><a:pPr";
                if (rightToLeft) shapes += " algn=\"r\" rtl=\"1\"";
                shapes += "><a:lnSpc><a:spcPts val=\"" + number(points) + "\"/></a:lnSpc></a:pPr><a:r>" + properties + "<a:t>"
                          + boxText(piece.text) + "</a:t></a:r></a:p></p:txBody></p:sp>";
            }
        }
        boxes_ += box;
        return std::string(kXml) + "<p:sld" + kNamespaces + "><p:cSld><p:spTree>" + kGroup + shapes
               + "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sld>";
    }

    std::string presentation() const
    {
        std::string out = std::string(kXml) + "<p:presentation" + kNamespaces + " saveSubsetFonts=\"1\"><p:sldMasterIdLst>"
                          "<p:sldMasterId id=\"2147483648\" r:id=\"rId1\"/></p:sldMasterIdLst>";
        if (slides_ > 0) {
            out += "<p:sldIdLst>";
            for (int s = 0; s < slides_; ++s)
                out += "<p:sldId id=\"" + number(256 + s) + "\" r:id=\"rId" + number(6 + s) + "\"/>";
            out += "</p:sldIdLst>";
        }
        return out + "<p:sldSz cx=\"" + number(emu(slide_.width)) + "\" cy=\"" + number(emu(slide_.height))
               + "\"/><p:notesSz cx=\"6858000\" cy=\"9144000\"/></p:presentation>";
    }

    std::string presentationRelationships() const
    {
        std::string out = std::string(kXml) + kRelationships + relationship("rId1", "slideMaster", "slideMasters/slideMaster1.xml")
                          + relationship("rId2", "presProps", "presProps.xml") + relationship("rId3", "viewProps", "viewProps.xml")
                          + relationship("rId4", "theme", "theme/theme1.xml") + relationship("rId5", "tableStyles", "tableStyles.xml");
        for (int s = 0; s < slides_; ++s) out += relationship("rId" + number(6 + s), "slide", "slides/slide" + number(s + 1) + ".xml");
        return out + "</Relationships>";
    }

    std::string contentTypes() const
    {
        std::string out = std::string(kXml) + "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                          "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                          "<Default Extension=\"xml\" ContentType=\"application/xml\"/>";
        if (backdrops_ > 0) out += "<Default Extension=\"jpeg\" ContentType=\"image/jpeg\"/>";
        const auto overridden = [&out](const std::string& name, const char* type) {
            out += "<Override PartName=\"" + name + "\" ContentType=\"" + type + "\"/>";
        };
        const std::string pml = "application/vnd.openxmlformats-officedocument.presentationml.";
        overridden("/docProps/app.xml", "application/vnd.openxmlformats-officedocument.extended-properties+xml");
        overridden("/docProps/core.xml", "application/vnd.openxmlformats-package.core-properties+xml");
        overridden("/ppt/presProps.xml", (pml + "presProps+xml").c_str());
        overridden("/ppt/presentation.xml", (pml + "presentation.main+xml").c_str());
        overridden("/ppt/slideLayouts/slideLayout1.xml", (pml + "slideLayout+xml").c_str());
        overridden("/ppt/slideMasters/slideMaster1.xml", (pml + "slideMaster+xml").c_str());
        for (int s = 0; s < slides_; ++s) overridden("/ppt/slides/slide" + number(s + 1) + ".xml", (pml + "slide+xml").c_str());
        overridden("/ppt/tableStyles.xml", (pml + "tableStyles+xml").c_str());
        overridden("/ppt/theme/theme1.xml", "application/vnd.openxmlformats-officedocument.theme+xml");
        overridden("/ppt/viewProps.xml", (pml + "viewProps+xml").c_str());
        return out + "</Types>";
    }

    std::string coreProperties() const
    {
        std::string out = std::string(kXml) + "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\""
                          " xmlns:dc=\"http://purl.org/dc/elements/1.1/\">";
        if (!flow_.title.trimmed().isEmpty()) out += "<dc:title>" + DocxWriter::escaped(flow_.title.trimmed()) + "</dc:title>";
        return out + "</cp:coreProperties>";
    }

    static std::string theme()
    {
        std::string colours;
        const std::pair<const char*, const char*> scheme[] = {{"dk2", "44546A"},    {"lt2", "E7E6E6"},     {"accent1", "4472C4"},
                                                              {"accent2", "ED7D31"}, {"accent3", "A5A5A5"}, {"accent4", "FFC000"},
                                                              {"accent5", "5B9BD5"}, {"accent6", "70AD47"}, {"hlink", "0563C1"},
                                                              {"folHlink", "954F72"}};
        for (const auto& [name, value] : scheme)
            colours += std::string("<a:") + name + "><a:srgbClr val=\"" + value + "\"/></a:" + name + ">";
        std::string three;
        for (int i = 0; i < 3; ++i) three += "<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>";
        std::string lines;
        for (const char* width : {"6350", "12700", "19050"})
            lines += std::string("<a:ln w=\"") + width + "\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln>";
        return std::string(kXml) + "<a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" name=\"Office Theme\">"
               "<a:themeElements><a:clrScheme name=\"Office\"><a:dk1><a:sysClr val=\"windowText\" lastClr=\"000000\"/></a:dk1>"
               "<a:lt1><a:sysClr val=\"window\" lastClr=\"FFFFFF\"/></a:lt1>" + colours + "</a:clrScheme>"
               "<a:fontScheme name=\"Office\"><a:majorFont><a:latin typeface=\"Calibri Light\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/>"
               "</a:majorFont><a:minorFont><a:latin typeface=\"Calibri\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:minorFont></a:fontScheme>"
               "<a:fmtScheme name=\"Office\"><a:fillStyleLst>" + three + "</a:fillStyleLst><a:lnStyleLst>" + lines + "</a:lnStyleLst>"
               "<a:effectStyleLst><a:effectStyle><a:effectLst/></a:effectStyle><a:effectStyle><a:effectLst/></a:effectStyle>"
               "<a:effectStyle><a:effectLst/></a:effectStyle></a:effectStyleLst><a:bgFillStyleLst>" + three
               + "</a:bgFillStyleLst></a:fmtScheme></a:themeElements></a:theme>";
    }

    const FlowDocument& flow_;
    PdfSize slide_;
    int slides_ = 0;
    int boxes_ = 0;
    int backdrops_ = 0;
};

} // namespace

PdfSize PptxWriter::shownSize(const FlowLayoutPage& page)
{
    const bool turned = (((page.quarters % 4) + 4) % 4) % 2 == 1;
    return turned ? PdfSize{page.box.size.height, page.box.size.width} : page.box.size;
}

PdfSize PptxWriter::slideSize(const FlowDocument& flow)
{
    if (flow.layout.empty()) return PdfSize{720.0, 540.0};
    const PdfSize shown = shownSize(flow.layout.front());
    if (!(shown.width > 0.0) || !(shown.height > 0.0)) return PdfSize{720.0, 540.0};
    const double shrink = std::min(1.0, kMaxSide / std::max(shown.width, shown.height));
    return PdfSize{std::clamp(shown.width * shrink, kMinSide, kMaxSide), std::clamp(shown.height * shrink, kMinSide, kMaxSide)};
}

OpcPackage PptxWriter::package(const FlowDocument& flow, Written* said)
{
    Deck deck(flow);
    return deck.run(said);
}

Result<PptxWriter::Written> PptxWriter::write(const FlowDocument& flow)
{
    Written out;
    Result<std::string> bytes = package(flow, &out).bytes();
    if (!bytes) return bytes.error();
    out.bytes = std::move(bytes.value());
    return out;
}

} // namespace rawpage::core
