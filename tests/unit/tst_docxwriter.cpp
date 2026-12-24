// Stage 8 T15 -- `core/export/OpcPackage` and `core/export/DocxWriter`, decisions D8-27 and D8-28
// (`Stage8-SaveExport-Plan.md` §3.7). The headless half of guide cases A-87 and A-91 (`Stage8-SaveExport-Testing-Guide.md`
// §5.17): a ZIP a reader can unpack, and a flow written as the parts Word reads.
//
// WHAT IT DOES NOT COVER (convention 19): no Office reads anything here. The parts are read BEFORE they are zipped
// (`DocxWriter::package`) and checked as XML by QtCore's `QXmlStreamReader`; the ZIP is checked byte by byte on parts
// whose bytes the case knows. Python's `zipfile` and `xml.etree` unpack and judge the REAL packages of the labelled files
// (`tools/export-fidelity/package.py`, run by `render.flowexport.score`), and Word opens them by hand (A-90).

#include <catch2/catch_test_macros.hpp>

#include "core/export/DocxWriter.h"
#include "core/export/FlowDocument.h"
#include "core/export/FlowExport.h"
#include "core/export/OfficeEngine.h"
#include "core/export/OpcPackage.h"
#include "core/settings/Settings.h"
#include "core/settings/SettingsSchema.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QString>
#include <QTemporaryDir>
#include <QXmlStreamReader>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

using namespace rawpage::core;

namespace {

std::uint32_t le16(const std::string& bytes, std::size_t at)
{
    return static_cast<unsigned char>(bytes[at]) | (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 1])) << 8);
}

std::uint32_t le32(const std::string& bytes, std::size_t at)
{
    return le16(bytes, at) | (le16(bytes, at + 2) << 16);
}

std::uint32_t adler32(const std::string& bytes)
{
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    for (const char c : bytes) {
        a = (a + static_cast<unsigned char>(c)) % 65521U;
        b = (b + a) % 65521U;
    }
    return (b << 16) | a;
}

struct Entry {
    std::string name;
    std::uint32_t method = 0;
    std::uint32_t time = 0;
    std::uint32_t date = 0;
    std::uint32_t crc = 0;
    std::string data;
    std::uint32_t size = 0;
};

// The ZIP's local entries in the order written, and the end record's count -- a reader of its own, for the case.
std::vector<Entry> entries(const std::string& zip, std::uint32_t* counted)
{
    std::vector<Entry> out;
    std::size_t at = 0;
    while (at + 30 <= zip.size() && le32(zip, at) == 0x04034B50U) {
        Entry entry;
        entry.method = le16(zip, at + 8);
        entry.time = le16(zip, at + 10);
        entry.date = le16(zip, at + 12);
        entry.crc = le32(zip, at + 14);
        const std::uint32_t packed = le32(zip, at + 18);
        entry.size = le32(zip, at + 22);
        const std::uint32_t nameLength = le16(zip, at + 26);
        const std::uint32_t extra = le16(zip, at + 28);
        entry.name = zip.substr(at + 30, nameLength);
        entry.data = zip.substr(at + 30 + nameLength + extra, packed);
        at += 30 + nameLength + extra + packed;
        out.push_back(entry);
    }
    const std::size_t end = zip.size() - 22;
    *counted = le32(zip, end) == 0x06054B50U ? le16(zip, end + 10) : 0xFFFFFFFFU;
    return out;
}

// A deflated entry read back: rewrapped as the zlib stream `qUncompress` reads, its Adler-32 from the bytes expected.
std::string inflated(const Entry& entry, const std::string& expected)
{
    QByteArray zlib;
    for (int shift = 24; shift >= 0; shift -= 8) zlib.append(static_cast<char>((entry.size >> shift) & 0xFFU));
    zlib.append('\x78');
    zlib.append('\xDA');
    zlib.append(entry.data.data(), static_cast<qsizetype>(entry.data.size()));
    const std::uint32_t adler = adler32(expected);
    for (int shift = 24; shift >= 0; shift -= 8) zlib.append(static_cast<char>((adler >> shift) & 0xFFU));
    const QByteArray out = qUncompress(zlib);
    return std::string(out.constData(), static_cast<std::size_t>(out.size()));
}

// Well formed, by QtCore's reader -- nothing of the writer's.
QString xmlError(const std::string& part)
{
    QXmlStreamReader reader(QByteArray::fromRawData(part.data(), static_cast<qsizetype>(part.size())));
    while (!reader.atEnd()) reader.readNext();
    return reader.hasError() ? reader.errorString() : QString();
}

QString partText(const OpcPackage& package, const char* name)
{
    const std::string* part = package.part(QString::fromLatin1(name));
    return part != nullptr ? QString::fromUtf8(part->data(), static_cast<qsizetype>(part->size())) : QString();
}

FlowRun textRun(const QString& text, double size = 11.0, bool bold = false, bool italic = false, const QString& face = QStringLiteral("Helvetica"))
{
    FlowRun run;
    run.text = text;
    run.face = face;
    run.size = size;
    run.bold = bold;
    run.italic = italic;
    return run;
}

FlowBlock textBlock(FlowKind kind, std::vector<FlowRun> runs)
{
    FlowBlock block;
    block.kind = kind;
    block.runs = std::move(runs);
    return block;
}

FlowBlock listItem(const QString& marker, bool ordered, const QString& text)
{
    FlowBlock block = textBlock(FlowKind::ListItem, {textRun(text)});
    block.marker = marker;
    block.ordered = ordered;
    return block;
}

FlowCell cell(int row, int column, const QString& text, int rowSpan = 1, int columnSpan = 1)
{
    FlowCell out;
    out.row = row;
    out.column = column;
    out.rowSpan = rowSpan;
    out.columnSpan = columnSpan;
    out.runs = {textRun(text)};
    return out;
}

// A JPEG's first bytes and its end: enough to be stored and named, not decoded.
std::string jpegBytes()
{
    return std::string("\xFF\xD8\xFF\xE0", 4) + std::string(40, 'J') + std::string("\xFF\xD9", 2);
}

FlowDocument sample()
{
    FlowDocument flow;
    flow.title = QStringLiteral("A <report> & \"more\"");
    flow.pages = 2;
    flow.bodySize = 11.0;
    flow.layout.push_back(FlowLayoutPage{0, PdfRect{PdfPoint{0, 0}, PdfSize{612, 792}}, {}, 0, std::nullopt});
    flow.blocks.push_back(textBlock(FlowKind::Heading, {textRun(QStringLiteral("The title"), 20.0, true)}));
    flow.blocks.back().level = 2;
    flow.blocks.push_back(textBlock(FlowKind::Paragraph, {textRun(QStringLiteral("Plain, ")), textRun(QStringLiteral("bold"), 11.0, true),
                                                          textRun(QStringLiteral(" and slanted\tafter a tab"), 11.5, false, true)}));
    FlowRun link = textRun(QStringLiteral("a site"));
    link.link = QStringLiteral("https://example.com/a?b=1&c=2");
    FlowRun script = textRun(QStringLiteral("a script"));
    script.link = QStringLiteral("javascript:alert(1)");
    flow.blocks.push_back(textBlock(FlowKind::Paragraph, {textRun(QStringLiteral("See ")), link, textRun(QStringLiteral(" and ")), script}));
    flow.blocks.push_back(listItem(QStringLiteral("3."), true, QStringLiteral("third")));
    flow.blocks.push_back(listItem(QStringLiteral("4."), true, QStringLiteral("fourth")));
    flow.blocks.push_back(textBlock(FlowKind::Paragraph, {textRun(QStringLiteral("between lists"))}));
    flow.blocks.push_back(listItem(QStringLiteral("-"), false, QStringLiteral("a dash")));
    FlowBlock page;
    page.kind = FlowKind::PageBreak;
    flow.blocks.push_back(page);
    FlowBlock rtl = textBlock(FlowKind::Paragraph, {textRun(QString::fromUtf8("\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d"))});
    rtl.rightToLeft = true;
    flow.blocks.push_back(rtl);
    // A table of three columns: a cell across two at the top, one down two at the left.
    FlowBlock table;
    table.kind = FlowKind::Table;
    table.rows = 3;
    table.columns = 3;
    table.ruled = true;
    table.box = PdfRect{PdfPoint{50, 300}, PdfSize{300, 60}};
    table.cells = {cell(0, 0, QStringLiteral("Item")), cell(0, 1, QStringLiteral("Price"), 1, 2), cell(1, 0, QStringLiteral("Down"), 2, 1),
                   cell(1, 1, QStringLiteral("1")), cell(1, 2, QStringLiteral("2")), cell(2, 1, QStringLiteral("3"))};
    FlowPicture picture;
    picture.page = 1;
    picture.box = PdfRect{PdfPoint{0, 0}, PdfSize{100, 50}};
    picture.width = 200;
    picture.height = 100;
    picture.bytes = jpegBytes();
    picture.mime = QStringLiteral("image/jpeg");
    flow.pictures.push_back(picture);
    FlowBlock drawn;
    drawn.kind = FlowKind::Picture;
    drawn.picture = 0;
    flow.blocks.push_back(drawn);
    flow.blocks.push_back(table);
    flow.blocks.push_back(table);   // two tables in a row, and the body ending in one
    return flow;
}

} // namespace

TEST_CASE("opcpackage writes a zip of sorted parts dated 1980 that inflates to what was added", "[core][export][docx][A-91]")
{
    CHECK(OpcPackage::crc32("123456789") == 0xCBF43926U);   // the check value of CRC-32/ISO-HDLC
    CHECK(OpcPackage::crc32(std::string()) == 0U);

    std::string text;
    for (int i = 0; i < 200; ++i) text += "<w:p>words that repeat " + std::to_string(i % 7) + "</w:p>";
    const std::string picture = jpegBytes();
    OpcPackage package;
    package.add(QStringLiteral("word/document.xml"), text);
    package.add(QStringLiteral("[Content_Types].xml"), "<Types/>");
    package.add(QStringLiteral("word/media/image1.jpeg"), picture, OpcPackage::Compression::Store);
    package.add(QStringLiteral("_rels/.rels"), "<Relationships/>");
    const Result<std::string> zip = package.bytes();
    REQUIRE(zip);

    std::uint32_t counted = 0;
    const std::vector<Entry> read = entries(zip.value(), &counted);
    REQUIRE(read.size() == 4);
    CHECK(counted == 4);
    CHECK(read[0].name == "[Content_Types].xml");   // sorted: `[` before `_` before the lowercase names
    CHECK(read[1].name == "_rels/.rels");
    CHECK(read[2].name == "word/document.xml");
    CHECK(read[3].name == "word/media/image1.jpeg");
    for (const Entry& entry : read) {
        CHECK(entry.time == 0U);
        CHECK(entry.date == 33U);   // 1980-01-01
    }
    // The document deflated, and inflating it gives it back with its CRC; the picture stored as it was.
    CHECK(read[2].method == 8U);
    CHECK(read[2].data.size() < text.size() / 4);
    CHECK(inflated(read[2], text) == text);
    CHECK(read[2].crc == OpcPackage::crc32(text));
    CHECK(read[3].method == 0U);
    CHECK(read[3].data == picture);
    CHECK(read[3].crc == OpcPackage::crc32(picture));
    // A part too small to shrink is stored rather than made larger.
    CHECK(read[1].method == 0U);
    CHECK(read[1].data == "<Relationships/>");

    // Control: the inflating helper finds a corrupted entry -- its Adler-32 is checked.
    Entry broken = read[2];
    broken.data[broken.data.size() / 2] = static_cast<char>(broken.data[broken.data.size() / 2] ^ 0x55);
    CHECK(inflated(broken, text) != text);

    // The same parts added in another order are the same bytes.
    OpcPackage again;
    again.add(QStringLiteral("_rels/.rels"), "<Relationships/>");
    again.add(QStringLiteral("word/media/image1.jpeg"), picture, OpcPackage::Compression::Store);
    again.add(QStringLiteral("word/document.xml"), text);
    again.add(QStringLiteral("[Content_Types].xml"), "<Types/>");
    REQUIRE(again.bytes());
    CHECK(again.bytes().value() == zip.value());
}

TEST_CASE("docxwriter writes every part well formed and typed with no macro and no date", "[core][export][docx][A-91]")
{
    const FlowDocument flow = sample();
    const OpcPackage package = DocxWriter::package(flow);
    const char* const names[] = {"[Content_Types].xml", "_rels/.rels", "docProps/core.xml", "docProps/app.xml", "word/document.xml",
                                 "word/styles.xml", "word/settings.xml", "word/numbering.xml", "word/_rels/document.xml.rels"};
    for (const char* name : names) {
        INFO(name);
        const std::string* part = package.part(QString::fromLatin1(name));
        REQUIRE(part != nullptr);
        CHECK(xmlError(*part).isEmpty());
    }
    REQUIRE(package.part(QStringLiteral("word/media/image1.jpeg")) != nullptr);
    CHECK(*package.part(QStringLiteral("word/media/image1.jpeg")) == jpegBytes());
    CHECK(package.parts() == 10);

    const QString types = partText(package, "[Content_Types].xml");
    CHECK(types.contains(QStringLiteral("<Default Extension=\"jpeg\" ContentType=\"image/jpeg\"/>")));
    CHECK_FALSE(types.contains(QStringLiteral("image/png")));   // only what the package holds
    for (const char* part : {"/word/document.xml", "/word/styles.xml", "/word/settings.xml", "/word/numbering.xml", "/docProps/core.xml", "/docProps/app.xml"})
        CHECK(types.contains(QStringLiteral("PartName=\"%1\"").arg(QString::fromLatin1(part))));
    CHECK_FALSE(types.contains(QStringLiteral("macroEnabled")));
    const QString core = partText(package, "docProps/core.xml");
    CHECK(core.contains(QStringLiteral("<dc:title>A &lt;report&gt; &amp; &quot;more&quot;</dc:title>")));
    CHECK_FALSE(core.contains(QStringLiteral("dcterms")));   // no date: two exports of one document are the same bytes
    CHECK(partText(package, "word/settings.xml").contains(QStringLiteral("w:name=\"compatibilityMode\"")));

    // Relationships: every internal target is a part; the one external one is the person's web link.
    const QString rels = partText(package, "word/_rels/document.xml.rels");
    CHECK(rels.contains(QStringLiteral("Target=\"styles.xml\"")));
    CHECK(rels.contains(QStringLiteral("Target=\"numbering.xml\"")));
    CHECK(rels.contains(QStringLiteral("Id=\"rIdP1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/image\" Target=\"media/image1.jpeg\"")));
    CHECK(rels.contains(QStringLiteral("Target=\"https://example.com/a?b=1&amp;c=2\" TargetMode=\"External\"")));
    CHECK(rels.count(QStringLiteral("TargetMode=\"External\"")) == 1);
    CHECK_FALSE(rels.contains(QStringLiteral("javascript")));

    // Written twice, byte-identical.
    const Result<std::string> first = DocxWriter::write(flow);
    const Result<std::string> second = DocxWriter::write(flow);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first.value() == second.value());
    CHECK(first.value().substr(0, 2) == "PK");
}

TEST_CASE("docxwriter writes headings runs lists links and breaks as Word reads them", "[core][export][docx][A-87]")
{
    const OpcPackage package = DocxWriter::package(sample());
    const QString document = partText(package, "word/document.xml");

    // A heading by its built-in style, whose outline level is the heading's level.
    CHECK(document.contains(QStringLiteral("<w:pStyle w:val=\"Heading2\"/>")));
    const QString styles = partText(package, "word/styles.xml");
    CHECK(styles.contains(QStringLiteral("w:styleId=\"Heading2\"><w:name w:val=\"heading 2\"/>")));
    CHECK(styles.contains(QStringLiteral("<w:outlineLvl w:val=\"1\"/>")));
    CHECK(styles.contains(QStringLiteral("<w:sz w:val=\"22\"/>")));   // the body's size by default
    // Every run says its own face, size, weight and slant.
    CHECK(document.contains(QStringLiteral("<w:rFonts w:ascii=\"Helvetica\" w:hAnsi=\"Helvetica\" w:eastAsia=\"Helvetica\" w:cs=\"Helvetica\"/><w:b/><w:bCs/><w:sz w:val=\"40\"/>")));
    CHECK(document.contains(QStringLiteral("<w:i/><w:iCs/><w:sz w:val=\"23\"/>")));
    CHECK(document.contains(QStringLiteral("<w:t xml:space=\"preserve\"> and slanted</w:t><w:tab/><w:t xml:space=\"preserve\">after a tab</w:t>")));
    // A link a person can follow is a hyperlink over its relationship; a script is text and no more.
    CHECK(document.contains(QStringLiteral("<w:hyperlink r:id=\"rIdL1\" w:history=\"1\"><w:r><w:rPr><w:rStyle w:val=\"Hyperlink\"/>")));
    CHECK(document.count(QStringLiteral("<w:hyperlink ")) == 1);
    CHECK(document.contains(QStringLiteral(">a script</w:t>")));

    // Two lists, each its own numbering: the first decimal from 3, the second a dash.
    CHECK(document.count(QStringLiteral("<w:numId w:val=\"1\"/>")) == 2);
    CHECK(document.count(QStringLiteral("<w:numId w:val=\"2\"/>")) == 1);
    const QString numbering = partText(package, "word/numbering.xml");
    CHECK(numbering.contains(QStringLiteral("<w:start w:val=\"3\"/><w:numFmt w:val=\"decimal\"/><w:lvlText w:val=\"%1.\"/>")));
    CHECK(numbering.contains(QStringLiteral("<w:numFmt w:val=\"bullet\"/><w:lvlText w:val=\"-\"/>")));
    CHECK(numbering.count(QStringLiteral("<w:num w:numId=")) == 2);

    // The break between pages on the next paragraph, which is right to left.
    CHECK(document.contains(QStringLiteral("<w:p><w:pPr><w:pageBreakBefore/><w:bidi/></w:pPr>")));
    CHECK(document.count(QStringLiteral("<w:pageBreakBefore/>")) == 1);
    // The paper is the first page's: US Letter in twips, 2 cm margins.
    CHECK(document.contains(QStringLiteral("<w:pgSz w:w=\"12240\" w:h=\"15840\"/>")));
    CHECK(document.contains(QStringLiteral("w:left=\"1134\"")));
    // Two tables in a row are kept apart, and the body ends in a paragraph before its section.
    CHECK(document.contains(QStringLiteral("</w:tbl><w:p/><w:tbl>")));
    CHECK(document.contains(QStringLiteral("</w:tbl><w:p/><w:sectPr>")));
}

TEST_CASE("docxwriter writes a table's spans and every place on its grid", "[core][export][docx][A-87]")
{
    const QString document = partText(DocxWriter::package(sample()), "word/document.xml");
    const int start = static_cast<int>(document.indexOf(QStringLiteral("<w:tbl>")));
    const QString table = document.mid(start, document.indexOf(QStringLiteral("</w:tbl>"), start) - start);
    CHECK(table.contains(QStringLiteral("<w:tblBorders><w:top w:val=\"single\"")));   // ruled where the page ruled it
    CHECK(table.count(QStringLiteral("<w:gridCol ")) == 3);
    // Each row covers the grid exactly: its cells and their spans sum to three columns.
    const QStringList rows = table.split(QStringLiteral("<w:tr>")).mid(1);
    REQUIRE(rows.size() == 3);
    const QRegularExpression span(QStringLiteral("<w:gridSpan w:val=\"(\\d+)\"/>"));
    for (const QString& row : rows) {
        int columns = 0;
        for (const QString& tc : row.split(QStringLiteral("<w:tc>")).mid(1)) {
            const QRegularExpressionMatch match = span.match(tc);
            columns += match.hasMatch() ? match.captured(1).toInt() : 1;
        }
        CHECK(columns == 3);
    }
    CHECK(rows[0].contains(QStringLiteral("<w:gridSpan w:val=\"2\"/>")));
    CHECK(rows[0].contains(QStringLiteral(">Price</w:t>")));
    // Down two at the left: started in the second row, continued in the third with no text of its own.
    CHECK(rows[1].startsWith(QStringLiteral("<w:tc><w:tcPr><w:tcW w:w=\"2000\" w:type=\"dxa\"/><w:vMerge w:val=\"restart\"/></w:tcPr>")));
    CHECK(rows[2].startsWith(QStringLiteral("<w:tc><w:tcPr><w:tcW w:w=\"2000\" w:type=\"dxa\"/><w:vMerge/></w:tcPr><w:p/></w:tc>")));
    // The place no cell owns (third row, third column) is an empty cell.
    CHECK(rows[2].endsWith(QStringLiteral("<w:tc><w:tcPr><w:tcW w:w=\"2000\" w:type=\"dxa\"/></w:tcPr><w:p/></w:tc></w:tr>")));
}

TEST_CASE("docxwriter draws a picture at its size within the text and escapes what XML cannot hold", "[core][export][docx][A-87]")
{
    FlowDocument flow = sample();
    const QString document = partText(DocxWriter::package(flow), "word/document.xml");
    // 100 x 50 points: 1270000 x 635000 EMU.
    CHECK(document.contains(QStringLiteral("<wp:extent cx=\"1270000\" cy=\"635000\"/>")));
    CHECK(document.contains(QStringLiteral("<a:blip r:embed=\"rIdP1\"/>")));

    // Wider than the text (612 points less two 2 cm margins: 498.6): narrowed, its shape kept.
    flow.pictures[0].box.size = PdfSize{1000, 500};
    const QString wide = partText(DocxWriter::package(flow), "word/document.xml");
    CHECK(wide.contains(QStringLiteral("<wp:extent cx=\"6332220\" cy=\"3166110\"/>")));

    // Markup in text is text; a control character, a lone surrogate half and U+FFFE are dropped; U+FFFD and a character
    // past U+FFFF are kept.
    QString hostile = QStringLiteral("<script>alert('x')</script> & \"q\"");
    hostile += QChar(0x0001);
    hostile += QChar(0xD800);
    hostile += QStringLiteral("x");
    hostile += QChar(0xFFFE);
    hostile += QChar(0xFFFD);
    hostile += QString::fromUcs4(U"\U0001F600");
    const std::string escaped = DocxWriter::escaped(hostile);
    CHECK(escaped == std::string("&lt;script&gt;alert('x')&lt;/script&gt; &amp; &quot;q&quot;x\xEF\xBF\xBD\xF0\x9F\x98\x80"));
    FlowDocument text;
    text.blocks.push_back(textBlock(FlowKind::Paragraph, {textRun(hostile)}));
    const OpcPackage package = DocxWriter::package(text);
    const std::string* part = package.part(QStringLiteral("word/document.xml"));
    REQUIRE(part != nullptr);
    CHECK(xmlError(*part).isEmpty());
    // Control: the same text unescaped is not XML, so the check above can fail.
    CHECK_FALSE(xmlError("<w:t>" + hostile.toStdString() + "</w:t>").isEmpty());
}

TEST_CASE("flowexport renders the docx format and an empty flow is still a document", "[core][export][docx][A-87]")
{
    FlowExportRequest request;
    request.format = FlowFormat::Docx;
    request.path = QStringLiteral("out.docx");
    const Result<FlowFiles> files = FlowExport::render(FlowDocument{}, request);
    REQUIRE(files);
    CHECK(files.value().main.substr(0, 4) == std::string("PK\x03\x04", 4));
    CHECK(files.value().folder.isEmpty());
    const QString document = partText(DocxWriter::package(FlowDocument{}), "word/document.xml");
    CHECK(document.contains(QStringLiteral("<w:body><w:p/><w:sectPr>")));   // A4 when the flow names no page
    CHECK(document.contains(QStringLiteral("<w:pgSz w:w=\"11906\" w:h=\"16838\"/>")));
    CHECK(DocxWriter::package(FlowDocument{}).part(QStringLiteral("word/numbering.xml")) == nullptr);
}

// D8-27, D8-33: `convertFrom/officeEngine`, which engine writes Word and RTF -- RawPage's own, as A-89's verdict chose
// (2026-12-23), kept by name, a token no build wrote read as the default, and a Preferences choice of the two. WHAT IT DOES NOT
// COVER (convention 19): that the export dialog opens on it and the shell writes it back, which is
// `tests/composition/tst_wordexportproduct.cpp`'s; nor that the bridge's choice is disabled where Word is absent there.
TEST_CASE("convertFrom/officeEngine defaults to RawPage's own and is kept by name", "[settings][docx][A-89]")
{
    QTemporaryDir directory;
    const QString ini = QDir(directory.path()).filePath(QStringLiteral("settings.ini"));
    {
        Settings settings(ini);
        CHECK(settings.get(keys::convertFrom::officeEngine) == OfficeEngine::FirstParty);
        settings.set(keys::convertFrom::officeEngine, OfficeEngine::OfficeBridge);
        REQUIRE(settings.sync());
    }
    QFile file(ini);
    REQUIRE(file.open(QIODevice::ReadOnly));
    CHECK(file.readAll().contains("officeEngine=officeBridge"));
    file.close();
    CHECK(Settings(ini).get(keys::convertFrom::officeEngine) == OfficeEngine::OfficeBridge);
    {
        QFile edited(ini);
        REQUIRE(edited.open(QIODevice::WriteOnly | QIODevice::Truncate));
        edited.write("[convertFrom]\nofficeEngine=commercial\n");
    }
    CHECK(Settings(ini).get(keys::convertFrom::officeEngine) == OfficeEngine::FirstParty);
    for (const OfficeEngine engine : kOfficeEngines) CHECK(officeEngineFromName(officeEngineName(engine)) == engine);

    const SettingsKeyInfo* info = SettingsSchema::findKey(QStringLiteral("convertFrom/officeEngine"));
    REQUIRE(info != nullptr);
    CHECK(info->group == SettingsGroup::ConvertFromPdf);
    CHECK(info->editor == SettingsEditor::Choice);
    std::vector<std::string> tokens, labels;
    for (const SettingsChoice& choice : info->choices) {
        tokens.push_back(choice.token);
        labels.push_back(choice.labelKey);
    }
    CHECK(tokens == std::vector<std::string>{"firstParty", "officeBridge"});
    CHECK(labels == std::vector<std::string>{"prefs.choice.officeEngine.firstParty", "prefs.choice.officeEngine.officeBridge"});
}

// Stage 8 guide I-61 and I-58 (M-06): Word's paragraph and run properties are a SEQUENCE in the schema -- an element out
// of its place is a file Word "repairs". A shaded heading: `w:shd` after the numbering and before `w:bidi`; its white run:
// `w:color` after the weight and slant and before `w:sz`. A jump: a `w:hyperlink` by `w:anchor` over the run, and the bookmark it names
// around the target's runs. The control: an unshaded block's runs say no colour, whatever colour they carry -- a white
// run on Word's white page would be invisible.
TEST_CASE("docxwriter shades a block with its colour and links a jump to a bookmark", "[core][export][docx][S8-I-58][S8-I-61]")
{
    FlowDocument flow;
    FlowRun white = textRun(QStringLiteral("A white title"), 26.0, true);
    white.colour = 0xFFFFFFFFu;
    FlowBlock title = textBlock(FlowKind::Heading, {white});
    title.level = 1;
    title.shading = 0xFF1F3361u;
    title.rightToLeft = true;
    flow.blocks.push_back(title);
    FlowRun jump = textRun(QStringLiteral("Section 3"));
    jump.anchor = QStringLiteral("_RawPage1");
    FlowRun pale = textRun(QStringLiteral(" in white on no shading"));
    pale.colour = 0xFFFFFFFFu;
    flow.blocks.push_back(textBlock(FlowKind::Paragraph, {textRun(QStringLiteral("See ")), jump, pale}));
    FlowBlock target = textBlock(FlowKind::Heading, {textRun(QStringLiteral("3 Results"), 15.0, true)});
    target.level = 2;
    target.anchor = QStringLiteral("_RawPage1");
    flow.blocks.push_back(target);

    const QString document = partText(DocxWriter::package(flow), "word/document.xml");
    CHECK(xmlError(*DocxWriter::package(flow).part(QStringLiteral("word/document.xml"))).isEmpty());
    CHECK(document.contains(QStringLiteral("<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"1F3361\"/><w:bidi/>")));
    CHECK(document.contains(QStringLiteral("<w:b/><w:bCs/><w:color w:val=\"FFFFFF\"/><w:sz w:val=\"52\"/>")));
    CHECK(document.count(QStringLiteral("<w:color ")) == 1);   // the control: the unshaded white run says none
    CHECK(document.contains(QStringLiteral("<w:hyperlink w:anchor=\"_RawPage1\" w:history=\"1\"><w:r>")));
    const QRegularExpression bookmark(QStringLiteral("<w:bookmarkStart w:id=\"(\\d+)\" w:name=\"_RawPage1\"/>(.*)<w:bookmarkEnd w:id=\"\\1\"/>"));
    const QRegularExpressionMatch around = bookmark.match(document);
    REQUIRE(around.hasMatch());
    CHECK(around.captured(2).contains(QStringLiteral("3 Results")));
    CHECK_FALSE(around.captured(2).contains(QStringLiteral("Section 3")));
}
