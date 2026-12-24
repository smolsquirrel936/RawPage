#include "core/export/DocxWriter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <vector>

namespace rawpage::core {
namespace {

constexpr int kMargin = 1134;   // twips: 2 cm, as RTF's
constexpr const char* kXml = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n";
constexpr const char* kW = "http://schemas.openxmlformats.org/wordprocessingml/2006/main";
constexpr const char* kR = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
constexpr const char* kRelTypes = "http://schemas.openxmlformats.org/officeDocument/2006/relationships/";

int twips(double points)
{
    return static_cast<int>(std::lround(points * 20.0));
}

long long emu(double points)
{
    return std::llround(points * 12700.0);
}

std::string attr(const QString& text)
{
    return DocxWriter::escaped(text);
}

std::string number(long long value)
{
    return std::to_string(value);
}

const char* numFmt(FlowListStyle::Numbering numbering)
{
    switch (numbering) {
    case FlowListStyle::Numbering::Decimal: return "decimal";
    case FlowListStyle::Numbering::LowerRoman: return "lowerRoman";
    case FlowListStyle::Numbering::UpperLetter: return "upperLetter";
    case FlowListStyle::Numbering::LowerLetter: return "lowerLetter";
    case FlowListStyle::Numbering::Bullet: break;
    }
    return "bullet";
}

class Writer {
public:
    explicit Writer(const FlowDocument& flow) : flow_(flow) {}

    OpcPackage run()
    {
        pageWidth_ = 595.276;
        pageHeight_ = 841.89;   // A4, when the flow says no page
        if (!flow_.layout.empty() && flow_.layout.front().box.size.width > 0.0 && flow_.layout.front().box.size.height > 0.0) {
            pageWidth_ = flow_.layout.front().box.size.width;
            pageHeight_ = flow_.layout.front().box.size.height;
        }
        textWidth_ = std::max(1440, twips(pageWidth_) - 2 * kMargin);

        const std::string body = bodyXml();
        OpcPackage package;
        package.add(QStringLiteral("[Content_Types].xml"), contentTypes());
        package.add(QStringLiteral("_rels/.rels"), packageRelationships());
        package.add(QStringLiteral("docProps/core.xml"), coreProperties());
        package.add(QStringLiteral("docProps/app.xml"),
                    std::string(kXml) + "<Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties\">"
                                        "<Application>RawPage</Application></Properties>");
        package.add(QStringLiteral("word/document.xml"), body);
        package.add(QStringLiteral("word/styles.xml"), styles());
        package.add(QStringLiteral("word/settings.xml"),
                    std::string(kXml) + "<w:settings xmlns:w=\"" + kW + "\"><w:defaultTabStop w:val=\"720\"/>"
                        "<w:compat><w:compatSetting w:name=\"compatibilityMode\" w:uri=\"http://schemas.microsoft.com/office/word\" w:val=\"15\"/>"
                        "</w:compat></w:settings>");
        if (!lists_.empty()) package.add(QStringLiteral("word/numbering.xml"), numbering());
        for (const auto& [index, name] : media_)
            package.add(QStringLiteral("word/media/") + name, flow_.pictures[static_cast<std::size_t>(index)].bytes,
                        OpcPackage::Compression::Store);
        package.add(QStringLiteral("word/_rels/document.xml.rels"), documentRelationships());
        return package;
    }

private:
    // --- the body ------------------------------------------------------------------------------------------------------

    std::string bodyXml()
    {
        std::string body;
        bool pendingPage = false;
        bool inList = false;
        bool lastWasTable = false;
        int list = 0;
        for (const FlowBlock& block : flow_.blocks) {
            if (block.kind == FlowKind::PageBreak) {
                pendingPage = !body.empty();
                continue;
            }
            if (block.kind != FlowKind::ListItem) inList = false;
            const bool breakBefore = pendingPage;
            pendingPage = false;
            switch (block.kind) {
            case FlowKind::Heading:
                body += paragraph(block.runs, "Heading" + std::to_string(std::clamp(block.level, 1, 6)), breakBefore, block.rightToLeft, 0,
                                  &block);
                break;
            case FlowKind::Paragraph: body += paragraph(block.runs, std::string(), breakBefore, block.rightToLeft, 0, &block); break;
            case FlowKind::ListItem:
                if (!inList) {
                    lists_.push_back(FlowListStyle::of(block));
                    list = static_cast<int>(lists_.size());
                    inList = true;
                }
                body += paragraph(block.runs, "ListParagraph", breakBefore, block.rightToLeft, list, &block);
                break;
            case FlowKind::Table:
                // A break before a table is a paragraph of its own; two tables in a row are kept apart by an empty one,
                // or Word reads them as one.
                if (breakBefore) body += "<w:p>" + bookmarkStart(block) + "<w:r><w:br w:type=\"page\"/></w:r>" + bookmarkEnd(block) + "</w:p>";
                else if (!block.anchor.isEmpty()) body += "<w:p>" + bookmarkStart(block) + bookmarkEnd(block) + "</w:p>";
                else if (lastWasTable) body += "<w:p/>";
                body += table(block);
                break;
            case FlowKind::Picture: body += picture(block, breakBefore); break;
            case FlowKind::PageBreak: break;
            }
            lastWasTable = block.kind == FlowKind::Table;
        }
        if (lastWasTable || body.empty()) body += "<w:p/>";   // the body ends in a paragraph, as Word writes it

        std::string section = "<w:sectPr><w:pgSz w:w=\"" + number(twips(pageWidth_)) + "\" w:h=\"" + number(twips(pageHeight_)) + "\"";
        if (pageWidth_ > pageHeight_) section += " w:orient=\"landscape\"";
        section += "/><w:pgMar w:top=\"" + number(kMargin) + "\" w:right=\"" + number(kMargin) + "\" w:bottom=\"" + number(kMargin)
                   + "\" w:left=\"" + number(kMargin) + "\" w:header=\"567\" w:footer=\"567\" w:gutter=\"0\"/></w:sectPr>";

        return std::string(kXml) + "<w:document xmlns:w=\"" + kW + "\" xmlns:r=\"" + kR
               + "\" xmlns:wp=\"http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing\""
                 " xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\""
                 " xmlns:pic=\"http://schemas.openxmlformats.org/drawingml/2006/picture\"><w:body>"
               + body + section + "</w:body></w:document>";
    }

    // `block`, where given, says what the paragraph is set on (Stage 8 guide I-61) and what lands on it (I-58). The
    // properties in the schema's order -- Word refuses another as a damaged file.
    std::string paragraph(const std::vector<FlowRun>& runs, const std::string& style, bool breakBefore, bool rightToLeft, int list = 0,
                          const FlowBlock* block = nullptr)
    {
        std::string properties;
        if (!style.empty()) properties += "<w:pStyle w:val=\"" + style + "\"/>";
        if (breakBefore) properties += "<w:pageBreakBefore/>";
        if (list > 0) properties += "<w:numPr><w:ilvl w:val=\"0\"/><w:numId w:val=\"" + number(list) + "\"/></w:numPr>";
        // A FILL AND ITS TEXT'S COLOURS GO TOGETHER OR NOT AT ALL (I-61, the user's rule, 2026-12-24): white text kept
        // without the bar it stood on is no text, which is what Word's own conversion made of `slides.pdf`'s titles.
        const bool shaded = block != nullptr && block->shading.has_value();
        if (shaded) properties += "<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"" + hex(*block->shading) + "\"/>";
        if (rightToLeft) properties += "<w:bidi/>";
        std::string out = "<w:p>";
        if (!properties.empty()) out += "<w:pPr>" + properties + "</w:pPr>";
        if (block != nullptr) out += bookmarkStart(*block);
        out += this->runs(runs, shaded);
        if (block != nullptr) out += bookmarkEnd(*block);
        return out + "</w:p>";
    }

    // Stage 8 guide I-58: a block a jump lands on holds a bookmark of its name -- one whose name starts with `_`, which
    // Word keeps out of its list of bookmarks, as it does its own `_Toc` ones.
    std::string bookmarkStart(const FlowBlock& block)
    {
        if (block.anchor.isEmpty()) return {};
        const auto id = bookmarks_.emplace(block.anchor, static_cast<int>(bookmarks_.size())).first->second;
        return "<w:bookmarkStart w:id=\"" + number(id) + "\" w:name=\"" + attr(block.anchor) + "\"/>";
    }
    std::string bookmarkEnd(const FlowBlock& block)
    {
        if (block.anchor.isEmpty()) return {};
        return "<w:bookmarkEnd w:id=\"" + number(bookmarks_.at(block.anchor)) + "\"/>";
    }

    static std::string hex(std::uint32_t argb)
    {
        static const char* digits = "0123456789ABCDEF";
        std::string out;
        for (int shift = 20; shift >= 0; shift -= 4) out += digits[(argb >> shift) & 0xFu];
        return out;
    }

    std::string runXml(const FlowRun& run, bool link, bool coloured = false) const
    {
        std::string properties;
        if (link) properties += "<w:rStyle w:val=\"Hyperlink\"/>";
        if (!run.face.isEmpty()) {
            const std::string face = attr(run.face);
            properties += "<w:rFonts w:ascii=\"" + face + "\" w:hAnsi=\"" + face + "\" w:eastAsia=\"" + face + "\" w:cs=\"" + face + "\"/>";
        }
        if (run.bold) properties += "<w:b/><w:bCs/>";
        if (run.italic) properties += "<w:i/><w:iCs/>";
        if (coloured) properties += "<w:color w:val=\"" + hex(run.colour) + "\"/>";
        if (run.size > 0.0) {
            const std::string half = number(std::max(2L, std::lround(run.size * 2.0)));
            properties += "<w:sz w:val=\"" + half + "\"/><w:szCs w:val=\"" + half + "\"/>";
        }
        std::string out = "<w:r>";
        if (!properties.empty()) out += "<w:rPr>" + properties + "</w:rPr>";
        // A TAB and a line break are elements of their own, never characters in `w:t`.
        QString piece;
        const auto flush = [&] {
            if (piece.isEmpty()) return;
            out += "<w:t xml:space=\"preserve\">" + DocxWriter::escaped(piece) + "</w:t>";
            piece.clear();
        };
        for (const QChar c : run.text) {
            if (c == QLatin1Char('\t')) {
                flush();
                out += "<w:tab/>";
            } else if (c == QLatin1Char('\n') || c == QLatin1Char('\r')) {
                flush();
                out += "<w:br/>";
            } else {
                piece += c;
            }
        }
        flush();
        return out + "</w:r>";
    }

    std::string runs(const std::vector<FlowRun>& runs, bool coloured = false)
    {
        std::string out;
        std::size_t i = 0;
        while (i < runs.size()) {
            const QString link = runs[i].link;
            const QString anchor = link.isEmpty() ? runs[i].anchor : QString();   // Stage 8 guide I-58
            std::size_t end = i + 1;
            if (!link.isEmpty())
                while (end < runs.size() && runs[end].link == link) ++end;
            else if (!anchor.isEmpty())
                while (end < runs.size() && runs[end].link.isEmpty() && runs[end].anchor == anchor) ++end;
            const bool kept = !link.isEmpty() && FlowBuilder::isKeptAddress(link);
            std::string inner;
            for (std::size_t r = i; r < end; ++r) inner += runXml(runs[r], kept || !anchor.isEmpty(), coloured);
            if (kept) out += "<w:hyperlink r:id=\"" + hyperlink(link.trimmed()) + "\" w:history=\"1\">" + inner + "</w:hyperlink>";
            else if (!anchor.isEmpty()) out += "<w:hyperlink w:anchor=\"" + attr(anchor) + "\" w:history=\"1\">" + inner + "</w:hyperlink>";
            else out += inner;
            i = end;
        }
        return out;
    }

    std::string table(const FlowBlock& table)
    {
        const int rows = std::max(0, table.rows);
        const int columns = std::max(1, table.columns);
        std::vector<std::vector<const FlowCell*>> owner(static_cast<std::size_t>(rows), std::vector<const FlowCell*>(static_cast<std::size_t>(columns)));
        for (const FlowCell& cell : table.cells)
            for (int r = std::max(0, cell.row); r < std::min(rows, cell.row + cell.rowSpan); ++r)
                for (int c = std::max(0, cell.column); c < std::min(columns, cell.column + cell.columnSpan); ++c)
                    owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] = &cell;
        const int wanted = table.box.size.width > 0.0 ? twips(table.box.size.width) : textWidth_;
        const int columnWidth = std::max(360, std::min(wanted, textWidth_) / columns);

        std::string out = "<w:tbl><w:tblPr><w:tblW w:w=\"" + number(columnWidth * columns) + "\" w:type=\"dxa\"/>";
        if (table.ruled) {
            out += "<w:tblBorders>";
            for (const char* side : {"top", "left", "bottom", "right", "insideH", "insideV"})
                out += std::string("<w:") + side + " w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"000000\"/>";
            out += "</w:tblBorders>";
        }
        out += "<w:tblLayout w:type=\"fixed\"/><w:tblLook w:val=\"0000\" w:firstRow=\"0\" w:lastRow=\"0\" w:firstColumn=\"0\""
               " w:lastColumn=\"0\" w:noHBand=\"1\" w:noVBand=\"1\"/></w:tblPr><w:tblGrid>";
        for (int c = 0; c < columns; ++c) out += "<w:gridCol w:w=\"" + number(columnWidth) + "\"/>";
        out += "</w:tblGrid>";
        for (int r = 0; r < rows; ++r) {
            out += "<w:tr>";
            int c = 0;
            while (c < columns) {
                const FlowCell* cell = owner[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)];
                // A place no cell owns is an empty cell; a cell is written at its left column, its span counted there.
                const int span = cell != nullptr && cell->column == c ? std::clamp(cell->columnSpan, 1, columns - c) : 1;
                std::string properties = "<w:tcW w:w=\"" + number(columnWidth * span) + "\" w:type=\"dxa\"/>";
                if (span > 1) properties += "<w:gridSpan w:val=\"" + number(span) + "\"/>";
                const bool owned = cell != nullptr && cell->column == c;
                if (owned && cell->rowSpan > 1) properties += r == cell->row ? "<w:vMerge w:val=\"restart\"/>" : "<w:vMerge/>";
                out += "<w:tc><w:tcPr>" + properties + "</w:tcPr>";
                if (owned && cell->row == r) out += paragraph(cell->runs, std::string(), false, false);
                else out += "<w:p/>";
                out += "</w:tc>";
                c += span;
            }
            out += "</w:tr>";
        }
        return out + "</w:tbl>";
    }

    std::string picture(const FlowBlock& block, bool breakBefore)
    {
        if (block.picture < 0 || static_cast<std::size_t>(block.picture) >= flow_.pictures.size()) return {};
        const FlowPicture& picture = flow_.pictures[static_cast<std::size_t>(block.picture)];
        if (picture.bytes.empty()) return {};
        const std::string id = mediaRelationship(block.picture, picture);
        // The size it was drawn at; its pixels at 96 to the inch when the page said none; never wider than the text.
        double width = picture.box.size.width > 0.0 ? picture.box.size.width : picture.width * 0.75;
        double height = picture.box.size.height > 0.0 ? picture.box.size.height : picture.height * 0.75;
        const double widest = textWidth_ / 20.0;
        if (width > widest && width > 0.0) {
            height *= widest / width;
            width = widest;
        }
        const std::string cx = number(std::max(1LL, emu(width)));
        const std::string cy = number(std::max(1LL, emu(height)));
        const std::string n = number(++drawings_);
        std::string out = "<w:p>";
        if (breakBefore) out += "<w:pPr><w:pageBreakBefore/></w:pPr>";
        out += bookmarkStart(block);
        out += "<w:r><w:drawing><wp:inline distT=\"0\" distB=\"0\" distL=\"0\" distR=\"0\"><wp:extent cx=\"" + cx + "\" cy=\"" + cy
               + "\"/><wp:docPr id=\"" + n + "\" name=\"Picture " + n
               + "\"/><wp:cNvGraphicFramePr><a:graphicFrameLocks noChangeAspect=\"1\"/></wp:cNvGraphicFramePr>"
                 "<a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\"><pic:pic><pic:nvPicPr>"
                 "<pic:cNvPr id=\"" + n + "\" name=\"" + attr(media_[block.picture]) + "\"/><pic:cNvPicPr/></pic:nvPicPr><pic:blipFill>"
                 "<a:blip r:embed=\"" + id + "\"/><a:stretch><a:fillRect/></a:stretch></pic:blipFill><pic:spPr><a:xfrm><a:off x=\"0\" y=\"0\"/>"
                 "<a:ext cx=\"" + cx + "\" cy=\"" + cy + "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></pic:spPr></pic:pic>"
                 "</a:graphicData></a:graphic></wp:inline></w:drawing></w:r>" + bookmarkEnd(block) + "</w:p>";
        return out;
    }

    // --- relationships -------------------------------------------------------------------------------------------------

    std::string hyperlink(const QString& address)
    {
        const auto at = linkIds_.find(address);
        if (at != linkIds_.end()) return at->second;
        const std::string id = "rIdL" + number(static_cast<long long>(links_.size()) + 1);
        linkIds_[address] = id;
        links_.emplace_back(id, address);
        return id;
    }

    std::string mediaRelationship(int index, const FlowPicture& picture)
    {
        const auto at = mediaIds_.find(index);
        if (at != mediaIds_.end()) return at->second;
        const bool jpeg = picture.mime == QLatin1String("image/jpeg");
        const std::string id = "rIdP" + number(static_cast<long long>(mediaIds_.size()) + 1);
        mediaIds_[index] = id;
        media_[index] = QStringLiteral("image%1.%2").arg(mediaIds_.size()).arg(jpeg ? QStringLiteral("jpeg") : QStringLiteral("png"));
        (jpeg ? jpeg_ : png_) = true;
        return id;
    }

    std::string documentRelationships() const
    {
        std::string out = std::string(kXml) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
        const auto relationship = [&out](const std::string& id, const std::string& type, const std::string& target, bool external) {
            out += "<Relationship Id=\"" + id + "\" Type=\"" + kRelTypes + type + "\" Target=\"" + target + "\"";
            if (external) out += " TargetMode=\"External\"";
            out += "/>";
        };
        relationship("rId1", "styles", "styles.xml", false);
        relationship("rId2", "settings", "settings.xml", false);
        if (!lists_.empty()) relationship("rId3", "numbering", "numbering.xml", false);
        for (const auto& [index, id] : mediaIds_) relationship(id, "image", "media/" + attr(media_.at(index)), false);
        for (const auto& [id, address] : links_) relationship(id, "hyperlink", attr(address), true);
        return out + "</Relationships>";
    }

    // --- the other parts -----------------------------------------------------------------------------------------------

    std::string contentTypes() const
    {
        std::string out = std::string(kXml) + "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                          "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                          "<Default Extension=\"xml\" ContentType=\"application/xml\"/>";
        if (jpeg_) out += "<Default Extension=\"jpeg\" ContentType=\"image/jpeg\"/>";
        if (png_) out += "<Default Extension=\"png\" ContentType=\"image/png\"/>";
        const auto overridden = [&out](const char* name, const char* type) {
            out += std::string("<Override PartName=\"") + name + "\" ContentType=\"" + type + "\"/>";
        };
        overridden("/docProps/app.xml", "application/vnd.openxmlformats-officedocument.extended-properties+xml");
        overridden("/docProps/core.xml", "application/vnd.openxmlformats-package.core-properties+xml");
        overridden("/word/document.xml", "application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml");
        if (!lists_.empty()) overridden("/word/numbering.xml", "application/vnd.openxmlformats-officedocument.wordprocessingml.numbering+xml");
        overridden("/word/settings.xml", "application/vnd.openxmlformats-officedocument.wordprocessingml.settings+xml");
        overridden("/word/styles.xml", "application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml");
        return out + "</Types>";
    }

    static std::string packageRelationships()
    {
        return std::string(kXml) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
               "<Relationship Id=\"rId1\" Type=\"" + kRelTypes + "officeDocument\" Target=\"word/document.xml\"/>"
               "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
               "<Relationship Id=\"rId3\" Type=\"" + kRelTypes + "extended-properties\" Target=\"docProps/app.xml\"/></Relationships>";
    }

    std::string coreProperties() const
    {
        std::string out = std::string(kXml) + "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\""
                          " xmlns:dc=\"http://purl.org/dc/elements/1.1/\">";
        if (!flow_.title.trimmed().isEmpty()) out += "<dc:title>" + DocxWriter::escaped(flow_.title.trimmed()) + "</dc:title>";
        return out + "</cp:coreProperties>";
    }

    std::string styles() const
    {
        const double body = flow_.bodySize > 0.0 ? flow_.bodySize : 11.0;
        const std::string half = number(std::max(2L, std::lround(body * 2.0)));
        std::string out = std::string(kXml) + "<w:styles xmlns:w=\"" + kW + "\"><w:docDefaults><w:rPrDefault><w:rPr>"
                          "<w:rFonts w:ascii=\"Arial\" w:hAnsi=\"Arial\" w:eastAsia=\"Arial\" w:cs=\"Arial\"/><w:sz w:val=\"" + half
                          + "\"/><w:szCs w:val=\"" + half + "\"/></w:rPr></w:rPrDefault><w:pPrDefault><w:pPr>"
                          "<w:spacing w:after=\"120\" w:line=\"240\" w:lineRule=\"auto\"/></w:pPr></w:pPrDefault></w:docDefaults>"
                          "<w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\"><w:name w:val=\"Normal\"/><w:qFormat/></w:style>"
                          "<w:style w:type=\"character\" w:default=\"1\" w:styleId=\"DefaultParagraphFont\"><w:name w:val=\"Default Paragraph Font\"/>"
                          "<w:uiPriority w:val=\"1\"/><w:semiHidden/><w:unhideWhenUsed/></w:style>";
        for (int level = 1; level <= 6; ++level) {
            const std::string n = number(level);
            out += "<w:style w:type=\"paragraph\" w:styleId=\"Heading" + n + "\"><w:name w:val=\"heading " + n
                   + "\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:uiPriority w:val=\"9\"/><w:qFormat/><w:pPr><w:keepNext/>"
                     "<w:keepLines/><w:spacing w:before=\"240\" w:after=\"120\"/><w:outlineLvl w:val=\"" + number(level - 1)
                   + "\"/></w:pPr></w:style>";
        }
        out += "<w:style w:type=\"paragraph\" w:styleId=\"ListParagraph\"><w:name w:val=\"List Paragraph\"/><w:basedOn w:val=\"Normal\"/>"
               "<w:uiPriority w:val=\"34\"/><w:qFormat/><w:pPr><w:spacing w:after=\"60\"/><w:ind w:left=\"720\"/></w:pPr></w:style>"
               "<w:style w:type=\"character\" w:styleId=\"Hyperlink\"><w:name w:val=\"Hyperlink\"/><w:basedOn w:val=\"DefaultParagraphFont\"/>"
               "<w:uiPriority w:val=\"99\"/><w:unhideWhenUsed/><w:rPr><w:color w:val=\"0563C1\"/><w:u w:val=\"single\"/></w:rPr></w:style>"
               "</w:styles>";
        return out;
    }

    std::string numbering() const
    {
        std::string out = std::string(kXml) + "<w:numbering xmlns:w=\"" + kW + "\">";
        for (std::size_t l = 0; l < lists_.size(); ++l) {
            const FlowListStyle& style = lists_[l];
            const bool bullet = style.numbering == FlowListStyle::Numbering::Bullet;
            const QString text = bullet ? (style.bullet.isEmpty() ? QString(QChar(0x2022)) : style.bullet.left(2)) : QStringLiteral("%1") + style.suffix;
            out += "<w:abstractNum w:abstractNumId=\"" + number(static_cast<long long>(l)) + "\"><w:multiLevelType w:val=\"singleLevel\"/>"
                   "<w:lvl w:ilvl=\"0\"><w:start w:val=\"" + number(std::max(bullet ? 1 : 0, style.start)) + "\"/><w:numFmt w:val=\""
                   + numFmt(style.numbering) + "\"/><w:lvlText w:val=\"" + attr(text)
                   + "\"/><w:lvlJc w:val=\"left\"/><w:pPr><w:ind w:left=\"720\" w:hanging=\"360\"/></w:pPr></w:lvl></w:abstractNum>";
        }
        for (std::size_t l = 0; l < lists_.size(); ++l)
            out += "<w:num w:numId=\"" + number(static_cast<long long>(l + 1)) + "\"><w:abstractNumId w:val=\""
                   + number(static_cast<long long>(l)) + "\"/></w:num>";
        return out + "</w:numbering>";
    }

    const FlowDocument& flow_;
    double pageWidth_ = 0.0;
    double pageHeight_ = 0.0;
    int textWidth_ = 0;
    int drawings_ = 0;
    bool jpeg_ = false;
    bool png_ = false;
    std::vector<FlowListStyle> lists_;
    std::map<QString, int> bookmarks_;                      // Stage 8 guide I-58: a block's anchor, and its bookmark's id
    std::map<QString, std::string> linkIds_;                // an address, and its relationship
    std::vector<std::pair<std::string, QString>> links_;    // the same, in the order first met
    std::map<int, std::string> mediaIds_;     // a picture of the flow, and its relationship
    std::map<int, QString> media_;            // a picture of the flow, and its part's name
};

} // namespace

std::string DocxWriter::escaped(const QString& text)
{
    QString clean;
    clean.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        const char16_t unit = c.unicode();
        if (c.isHighSurrogate()) {
            if (i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
                clean += c;
                clean += text.at(++i);
            }
            continue;   // a lone half: XML cannot hold it
        }
        if (c.isLowSurrogate()) continue;
        if ((unit < 0x20 && unit != u'\t' && unit != u'\n' && unit != u'\r') || unit == 0xFFFE || unit == 0xFFFF) continue;
        switch (unit) {
        case u'&': clean += QLatin1String("&amp;"); break;
        case u'<': clean += QLatin1String("&lt;"); break;
        case u'>': clean += QLatin1String("&gt;"); break;
        case u'"': clean += QLatin1String("&quot;"); break;
        default: clean += c;
        }
    }
    const QByteArray utf8 = clean.toUtf8();
    return std::string(utf8.constData(), static_cast<std::size_t>(utf8.size()));
}

OpcPackage DocxWriter::package(const FlowDocument& flow)
{
    Writer writer(flow);
    return writer.run();
}

Result<std::string> DocxWriter::write(const FlowDocument& flow)
{
    return package(flow).bytes();
}

} // namespace rawpage::core
