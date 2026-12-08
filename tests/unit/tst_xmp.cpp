// tests/unit/tst_xmp.cpp -- `core/doc/XmpPacket`, headless: the packet read, edited by span, and refused when hostile.
// Stage 8 T5, decision D8-8; guide cases A-32 (the packet's half), A-34 and A-39 (`Stage8-SaveExport-Testing-Guide.md`
// §5.7).
//
// THE ORACLES. Each `export/meta-*.pdf` packet is held to its LABEL (`corpus/labels/export-meta-*.json`, written by
// `corpus/make-export.py` beside the file) -- its SHA-256 and every field -- never to what `XmpPacket` reads of another
// one. An edit is held to the BYTES: the packet before, with exactly the value's span replaced by the new value's UTF-8,
// computed here from `valueSpan` and the label's `mustSurvive` strings, and nothing else.
//
// WHAT IT DOES NOT COVER (convention 19). The packet inside a saved PDF -- its stream written, filters and all -- is
// `tst_metadata.cpp`'s; what a reader other than ours makes of the edited packet is the Python XML parser's run recorded
// in the guide (A-33).

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "core/doc/Metadata.h"
#include "core/doc/XmpPacket.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/MetadataOps.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringEncoder>
#include <QTemporaryDir>

#include <algorithm>
#include <string>
#include <vector>

using namespace rawpage;
using core::XmpField;
using core::XmpPacket;

namespace {

const std::vector<std::string> kFixtures = {"info-only", "xmp-only", "agree", "disagree", "unknown-schema",
                                            "custom-info", "malformed", "entity"};

QJsonObject labelOf(const std::string& name)
{
    QFile file(tests::corpusFile("labels/export-meta-" + name + ".json"));
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QJsonDocument::fromJson(file.readAll()).object();
}

// The packet a corpus file carries, as `MetadataOps` reads it out of the file.
pdf::ops::MetadataOps::Reading readingOf(const std::string& relative)
{
    const QByteArray bytes = tests::readAllBytes(tests::corpusFile(relative));
    auto opened = pdf::cos::openWithRepair(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    REQUIRE(opened);
    return pdf::ops::MetadataOps::read(opened.value().table);
}

XmpPacket packetOf(const std::string& name)
{
    return readingOf("export/meta-" + name + ".pdf").metadata.xmp;
}

// A small packet in the generator's shape, for the forms the corpus does not carry.
QByteArray packet(const QString& description, const QString& body)
{
    return (QStringLiteral("<?xpacket begin=\"﻿\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
                           "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
                           " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n  ")
            + description + body
            + QStringLiteral("\n </rdf:RDF>\n</x:xmpmeta>\n<?xpacket end=\"w\"?>"))
        .toUtf8();
}

// How long the common prefix and the common suffix of two byte strings are -- the suffix not overlapping the prefix.
std::pair<qsizetype, qsizetype> commonEnds(const QByteArray& a, const QByteArray& b)
{
    qsizetype prefix = 0;
    while (prefix < a.size() && prefix < b.size() && a[prefix] == b[prefix]) ++prefix;
    qsizetype suffix = 0;
    while (suffix < a.size() - prefix && suffix < b.size() - prefix && a[a.size() - 1 - suffix] == b[b.size() - 1 - suffix])
        ++suffix;
    return {prefix, suffix};
}

const char* fieldName(XmpField field)
{
    switch (field) {
    case XmpField::Title: return "title";
    case XmpField::Author: return "author";
    case XmpField::Subject: return "subject";
    case XmpField::Keywords: return "keywords";
    case XmpField::CreatorTool: return "creator";
    case XmpField::Producer: return "producer";
    case XmpField::CreateDate: return "creationDate";
    case XmpField::ModifyDate: return "modificationDate";
    case XmpField::MetadataDate: return "metadataDate";
    }
    return "";
}

} // namespace

TEST_CASE("unit.xmp: every metadata fixture's packet reads as its label says", "[xmp][metadata][A-32]")
{
    for (const std::string& name : kFixtures) {
        INFO("meta-" << name);
        const QJsonObject label = labelOf(name);
        const XmpPacket xmp = packetOf(name);
        if (label.value(QStringLiteral("packetSha256")).isNull()) {
            CHECK(xmp.isAbsent());
            continue;
        }
        CHECK(tests::sha256(xmp.bytes()) == label.value(QStringLiteral("packetSha256")).toString().toStdString());
        if (label.value(QStringLiteral("malformed")).toBool()) {
            CHECK(xmp.state() == XmpPacket::State::Malformed);
            REQUIRE(xmp.problem().has_value());
            CHECK_FALSE(xmp.value(XmpField::Title).has_value());
            continue;
        }
        REQUIRE(xmp.isParsed());
        const QJsonObject fields = label.value(QStringLiteral("xmp")).toObject();
        for (int i = 0; i < 8; ++i) {
            const XmpField field = static_cast<XmpField>(i);
            INFO(fieldName(field));
            const QJsonValue want = fields.value(QLatin1String(fieldName(field)));
            const std::optional<QString> got = xmp.value(field);
            if (want.isUndefined()) {
                CHECK_FALSE(got.has_value());
            } else {
                REQUIRE(got.has_value());
                CHECK(got->toStdString() == want.toString().toStdString());
            }
        }
    }
}

TEST_CASE("unit.xmp: an edit replaces the spans it names and not one other byte", "[xmp][metadata][A-34]")
{
    SECTION("the title of the packet that carries a schema nobody knows")
    {
        const QJsonObject label = labelOf("unknown-schema");
        const XmpPacket xmp = packetOf("unknown-schema");
        REQUIRE(xmp.isParsed());
        const auto span = xmp.valueSpan(XmpField::Title);
        REQUIRE(span.has_value());
        const QByteArray before = xmp.bytes();
        CHECK(before.mid(span->first, span->second - span->first) == QStringLiteral("Métadonnées").toUtf8());

        const QString title = QStringLiteral("A title & <another> — ok");
        auto edited = xmp.withValues({{XmpField::Title, title}});
        REQUIRE(edited);
        const QByteArray expected = before.left(span->first) + QByteArray("A title &amp; &lt;another&gt; \xe2\x80\x94 ok")
                                    + before.mid(span->second);
        CHECK(edited.value() == expected);
        for (const QJsonValue survive : label.value(QStringLiteral("mustSurvive")).toArray())
            CHECK(edited.value().contains(survive.toString().toUtf8()));
        const XmpPacket again = XmpPacket::parse(edited.value());
        REQUIRE(again.isParsed());
        CHECK(again.value(XmpField::Title) == title);
        CHECK(again.value(XmpField::Author) == xmp.value(XmpField::Author));
    }
    SECTION("every field at once, each span replaced and every byte between kept")
    {
        const XmpPacket xmp = packetOf("agree");
        REQUIRE(xmp.isParsed());
        std::vector<std::pair<XmpField, QString>> values;
        std::vector<std::pair<std::pair<qsizetype, qsizetype>, QByteArray>> spans;
        for (int i = 0; i < core::kXmpFieldCount; ++i) {
            const XmpField field = static_cast<XmpField>(i);
            const auto span = xmp.valueSpan(field);
            REQUIRE(span.has_value());   // the generator writes all nine
            const QString value = QStringLiteral("new %1 é").arg(i);
            values.emplace_back(field, value);
            spans.push_back({*span, value.toUtf8()});
        }
        auto edited = xmp.withValues(values);
        REQUIRE(edited);
        QByteArray expected = xmp.bytes();
        std::sort(spans.begin(), spans.end(), [](const auto& a, const auto& b) { return a.first.first > b.first.first; });
        for (const auto& [span, value] : spans) expected.replace(span.first, span.second - span.first, value);
        CHECK(edited.value() == expected);
        const XmpPacket again = XmpPacket::parse(edited.value());
        REQUIRE(again.isParsed());
        for (const auto& [field, value] : values) CHECK(again.value(field) == value);
    }
    SECTION("a value equal to what the packet says changes nothing")
    {
        const XmpPacket xmp = packetOf("agree");
        auto edited = xmp.withValues({{XmpField::Title, *xmp.value(XmpField::Title)}});
        REQUIRE(edited);
        CHECK(edited.value() == xmp.bytes());
    }
}

TEST_CASE("unit.xmp: a property the packet lacks is inserted whole and nothing around it moves", "[xmp][metadata][A-34]")
{
    // The unknown schema's packet with its ModifyDate and MetadataDate taken out: a save's date inserts both.
    const QByteArray original = packet(QStringLiteral("<rdf:Description rdf:about=\"\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\">\n"),
                                       QStringLiteral("   <dc:title><rdf:Alt><rdf:li xml:lang=\"x-default\">T</rdf:li></rdf:Alt></dc:title>\n"
                                                      "   <zoo:X xmlns:zoo=\"http://example.org/zoo\">keep</zoo:X>\n  </rdf:Description>"));
    const XmpPacket xmp = XmpPacket::parse(original);
    REQUIRE(xmp.isParsed());
    CHECK_FALSE(xmp.value(XmpField::ModifyDate).has_value());
    auto edited = xmp.withValues({{XmpField::ModifyDate, QStringLiteral("2026-12-08T12:00:00Z")},
                                  {XmpField::MetadataDate, QStringLiteral("2026-12-08T12:00:00Z")},
                                  {XmpField::Author, QStringLiteral("Ana")}});
    REQUIRE(edited);
    const auto [prefix, suffix] = commonEnds(original, edited.value());
    CHECK(prefix + suffix == original.size());   // one insertion, nothing else moved
    const XmpPacket again = XmpPacket::parse(edited.value());
    REQUIRE(again.isParsed());
    CHECK(again.value(XmpField::ModifyDate) == QStringLiteral("2026-12-08T12:00:00Z"));
    CHECK(again.value(XmpField::MetadataDate) == QStringLiteral("2026-12-08T12:00:00Z"));
    CHECK(again.value(XmpField::Author) == QStringLiteral("Ana"));
    CHECK(again.value(XmpField::Title) == QStringLiteral("T"));
    // The new properties are indented as the first one is, each on its own line.
    CHECK(edited.value().contains("\n   <xmp:ModifyDate xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\">2026-12-08T12:00:00Z</xmp:ModifyDate>"));
    CHECK(edited.value().contains("\n   <dc:creator><rdf:Seq><rdf:li>Ana</rdf:li></rdf:Seq></dc:creator>"));

    SECTION("into a packet whose only description is self-closing: a new description before </rdf:RDF>")
    {
        const QByteArray closed = packet(QStringLiteral("<rdf:Description rdf:about=\"\" xmlns:pdf=\"http://ns.adobe.com/pdf/1.3/\" pdf:Producer=\"P\"/>"),
                                         QString());
        const XmpPacket bare = XmpPacket::parse(closed);
        REQUIRE(bare.isParsed());
        CHECK(bare.value(XmpField::Producer) == QStringLiteral("P"));
        auto into = bare.withValues({{XmpField::Title, QStringLiteral("New")}});
        REQUIRE(into);
        const auto ends = commonEnds(closed, into.value());
        CHECK(ends.first + ends.second == closed.size());
        const XmpPacket read = XmpPacket::parse(into.value());
        REQUIRE(read.isParsed());
        CHECK(read.value(XmpField::Title) == QStringLiteral("New"));
        CHECK(read.value(XmpField::Producer) == QStringLiteral("P"));
    }
}

TEST_CASE("unit.xmp: the forms a property is written in -- attribute, several items, another language, its own children", "[xmp][metadata]")
{
    const QByteArray original = packet(
        QStringLiteral("<rdf:Description rdf:about=\"\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
                       "xmlns:pdf=\"http://ns.adobe.com/pdf/1.3/\" xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\" "
                       "pdf:Keywords='a, &quot;b&quot;' xmp:CreatorTool=\"Tool\">\r\n"),
        QStringLiteral("   <dc:title><rdf:Alt><rdf:li xml:lang=\"fr\">Titre</rdf:li><rdf:li xml:lang=\"x-default\">Title</rdf:li></rdf:Alt></dc:title>\r\n"
                       "   <dc:creator><rdf:Seq><rdf:li>One</rdf:li><rdf:li>Two</rdf:li></rdf:Seq></dc:creator>\r\n"
                       "   <dc:description rdf:parseType=\"Resource\"><x:y xmlns:x=\"urn:x\">odd</x:y></dc:description>\r\n"
                       "  </rdf:Description>"));
    const XmpPacket xmp = XmpPacket::parse(original);
    REQUIRE(xmp.isParsed());
    CHECK(xmp.value(XmpField::Keywords) == QStringLiteral("a, \"b\""));
    CHECK(xmp.value(XmpField::CreatorTool) == QStringLiteral("Tool"));
    CHECK(xmp.value(XmpField::Title) == QStringLiteral("Title"));   // x-default, not the first
    CHECK(xmp.value(XmpField::Author) == QStringLiteral("One; Two"));
    CHECK_FALSE(xmp.value(XmpField::Subject).has_value());          // a form not read

    auto edited = xmp.withValues({{XmpField::Keywords, QStringLiteral("it's")},
                                  {XmpField::Title, QStringLiteral("Nouveau")},
                                  {XmpField::Author, QStringLiteral("Three")},
                                  {XmpField::Subject, QStringLiteral("Plain")}});
    REQUIRE(edited);
    const XmpPacket again = XmpPacket::parse(edited.value());
    REQUIRE(again.isParsed());
    CHECK(again.value(XmpField::Keywords) == QStringLiteral("it's"));
    CHECK(again.value(XmpField::Title) == QStringLiteral("Nouveau"));
    CHECK(again.value(XmpField::Author) == QStringLiteral("Three"));
    CHECK(again.value(XmpField::Subject) == QStringLiteral("Plain"));
    CHECK(edited.value().contains("<rdf:li xml:lang=\"fr\">Titre</rdf:li>"));   // the other language kept
    CHECK(edited.value().contains("pdf:Keywords='it&apos;s'"));                 // its own quote, escaped
    CHECK(edited.value().contains("\r\n   <dc:creator>"));                       // the line ends kept
    CHECK_FALSE(edited.value().contains("odd"));                                 // the odd form replaced whole

    SECTION("a packet in UTF-16 is edited in UTF-16")
    {
        QStringEncoder encoder(QStringConverter::Utf16BE, QStringConverter::Flag::WriteBom);
        const QByteArray wide = encoder.encode(QString::fromUtf8(original));
        const XmpPacket utf16 = XmpPacket::parse(wide);
        REQUIRE(utf16.isParsed());
        CHECK(utf16.encoding() == XmpPacket::Encoding::Utf16BE);
        CHECK(utf16.value(XmpField::Title) == QStringLiteral("Title"));
        auto out = utf16.withValues({{XmpField::Title, QStringLiteral("Wide")}});
        REQUIRE(out);
        CHECK(out.value().startsWith(QByteArray("\xfe\xff", 2)));
        CHECK(XmpPacket::parse(out.value()).value(XmpField::Title) == QStringLiteral("Wide"));
        const auto ends = commonEnds(wide, out.value());
        CHECK(ends.first + ends.second + 2 * (QStringLiteral("Title").size()) >= wide.size());
    }
}

TEST_CASE("unit.xmp: a hostile packet is malformed, expands nothing and is never rewritten", "[xmp][metadata][A-39]")
{
    SECTION("the corpus's entity names a file, and its title is not read")
    {
        const XmpPacket xmp = packetOf("entity");
        CHECK(xmp.state() == XmpPacket::State::Malformed);
        REQUIRE(xmp.problem().has_value());
        CHECK(QString(xmp.problem()->messageKey) == QStringLiteral("error.xmp.dtd"));
        CHECK_FALSE(xmp.withValues({{XmpField::Title, QStringLiteral("x")}}));
    }
    SECTION("an entity naming a scratch file that exists: its text appears nowhere")
    {
        QTemporaryDir scratch;
        REQUIRE(scratch.isValid());
        const QString secret = scratch.filePath(QStringLiteral("secret.txt"));
        {
            QFile file(secret);
            REQUIRE(file.open(QIODevice::WriteOnly));
            file.write("LEAKED-BY-AN-ENTITY");
        }
        const QString url = QStringLiteral("file:///") + QDir::fromNativeSeparators(secret);
        const QByteArray hostile =
            (QStringLiteral("<?xpacket begin=\"\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n<!DOCTYPE x [ <!ENTITY probe SYSTEM \"%1\"> ]>\n").arg(url)
             + QStringLiteral("<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
                              "<rdf:Description rdf:about=\"\" xmlns:pdf=\"http://ns.adobe.com/pdf/1.3/\"><pdf:Keywords>&probe;</pdf:Keywords>"
                              "</rdf:Description></rdf:RDF></x:xmpmeta>"))
                .toUtf8();
        const XmpPacket xmp = XmpPacket::parse(hostile);
        CHECK(xmp.state() == XmpPacket::State::Malformed);
        CHECK_FALSE(xmp.value(XmpField::Keywords).has_value());
        // The control (convention 7): without the DOCTYPE the same packet's text reads -- the reader is not simply blind.
        const QByteArray plain = QByteArray(hostile).replace(hostile.mid(hostile.indexOf("<!DOCTYPE"), hostile.indexOf("]>") + 3 - hostile.indexOf("<!DOCTYPE")), "")
                                     .replace("&probe;", "visible");
        CHECK(XmpPacket::parse(plain).value(XmpField::Keywords) == QStringLiteral("visible"));
    }
    SECTION("not well formed, not XMP, not text")
    {
        CHECK(QString(packetOf("malformed").problem()->messageKey) == QStringLiteral("error.xmp.notWellFormed"));
        CHECK(QString(XmpPacket::parse(QByteArray("<a/>")).problem()->messageKey) == QStringLiteral("error.xmp.notXmp"));
        CHECK(QString(XmpPacket::parse(QByteArray("\xff\xfe\x00\x00", 4)).problem()->messageKey) == QStringLiteral("error.xmp.encoding"));
        CHECK(QString(XmpPacket::parse(QByteArray("<a>\xc3</a>")).problem()->messageKey) == QStringLiteral("error.xmp.encoding"));
    }
    SECTION("50 MB is refused unread, at once; under the bound a large one is read in bounded time")
    {
        QElapsedTimer timer;
        timer.start();
        const XmpPacket huge = XmpPacket::parse(QByteArray(50 * 1024 * 1024, ' '));
        CHECK(QString(huge.problem()->messageKey) == QStringLiteral("error.xmp.tooLarge"));
        const QByteArray big = packet(QStringLiteral("<rdf:Description rdf:about=\"\" xmlns:pdf=\"http://ns.adobe.com/pdf/1.3/\">"),
                                      QStringLiteral("<pdf:Keywords>k</pdf:Keywords></rdf:Description>"))
                               + QByteArray(7 * 1024 * 1024, ' ');
        const XmpPacket large = XmpPacket::parse(big);
        CHECK(large.isParsed());
        CHECK(large.value(XmpField::Keywords) == QStringLiteral("k"));
        CHECK(timer.elapsed() < 5000);
    }
    SECTION("a character XML cannot hold is refused by key, the packet unchanged")
    {
        const XmpPacket xmp = packetOf("agree");
        auto edited = xmp.withValues({{XmpField::Title, QStringLiteral("bell \a")}});
        REQUIRE_FALSE(edited);
        CHECK(QString(edited.error().messageKey) == QStringLiteral("error.xmp.invalidCharacter"));
    }
}

TEST_CASE("unit.xmp: the two date forms a save writes, and the two halves compared as instants", "[xmp][metadata][A-36]")
{
    const QDateTime utc(QDate(2026, 12, 8), QTime(12, 0, 0), QTimeZone::utc());
    CHECK(core::Metadata::pdfDate(utc) == QStringLiteral("D:20261208120000Z"));
    CHECK(core::Metadata::xmpDate(utc) == QStringLiteral("2026-12-08T12:00:00Z"));
    const QDateTime taipei(QDate(2026, 12, 8), QTime(20, 0, 0), QTimeZone(8 * 3600));
    CHECK(core::Metadata::pdfDate(taipei) == QStringLiteral("D:20261208200000+08'00'"));
    CHECK(core::Metadata::xmpDate(taipei) == QStringLiteral("2026-12-08T20:00:00+08:00"));
    const QDateTime west(QDate(2026, 12, 8), QTime(6, 30, 0), QTimeZone(-(5 * 3600 + 30 * 60)));
    CHECK(core::Metadata::pdfDate(west) == QStringLiteral("D:20261208063000-05'30'"));
    CHECK(core::Metadata::parseDate(core::Metadata::pdfDate(taipei))->toMSecsSinceEpoch() == utc.toMSecsSinceEpoch());
    CHECK(core::Metadata::parseXmpDate(core::Metadata::xmpDate(west))->toMSecsSinceEpoch() == utc.toMSecsSinceEpoch());
    CHECK(core::Metadata::parseXmpDate(QStringLiteral("2026-09-15T08:30:00+02:00"))->toUTC().time() == QTime(6, 30));
    CHECK(core::Metadata::parseXmpDate(QStringLiteral("2026")).has_value());
    CHECK_FALSE(core::Metadata::parseXmpDate(QStringLiteral("yesterday")).has_value());
}
