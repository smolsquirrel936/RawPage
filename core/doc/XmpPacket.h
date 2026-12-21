// core/doc/XmpPacket -- an XMP packet, read, and edited IN PLACE BY SPAN. Stage 8 T5, decision D8-8
// (`Stage8-SaveExport-Plan.md` §3.3).
//
// ---------------------------------------------------------------------------------------------
// WHY BY SPAN, AND NOT BY REGENERATING THE PACKET
// ---------------------------------------------------------------------------------------------
// A packet carries schemas nobody here knows -- a photographer's IPTC block, a DAM system's record, a
// property written as an attribute, a comment -- and a writer that rebuilt the packet from the fields it
// understands would drop all of it the first time somebody fixed a title. So an edit replaces ONLY the
// characters of the property it changes: the text inside `<pdf:Keywords>`, the `x-default` item of
// `dc:title`'s `rdf:Alt`, an attribute's value between its quotes. **Every other byte of the packet is
// the byte it was** -- guide case A-34 compares exactly that, and its control is a writer that
// regenerates. A property the packet does not have is INSERTED, whole, into the first top-level
// `rdf:Description` (or as a new one before `</rdf:RDF>` when that description is self-closing), naming
// its namespace on itself when the prefix is not in scope; nothing around it moves.
//
// A property written in a form this does not edit in place -- with child elements of its own, a
// `rdf:parseType`, mixed content -- is replaced WHOLE by its canonical form when, and only when, it is the
// property being changed; it is read as absent. Nothing else in the packet is ever rewritten.
//
// ---------------------------------------------------------------------------------------------
// WHAT IS NEVER PARSED (D6-20's rule, `core/doc/XfdfCodec.h`)
// ---------------------------------------------------------------------------------------------
// A packet with a DOCTYPE is refused the moment the reader meets it (`error.xmp.dtd`), before any entity
// is declared, let alone resolved, and the reader's entity expansion limit is nothing besides. Such a
// packet -- like one that is not well formed, is not UTF-8 or UTF-16, or is larger than `kMaxBytes` -- is
// MALFORMED: shown as malformed, and never rewritten by an edit (the `/Info` half is). Guide case A-39.
//
// ---------------------------------------------------------------------------------------------
// HOW THE SPANS ARE FOUND
// ---------------------------------------------------------------------------------------------
// The packet is decoded to a `QString` -- UTF-8, or UTF-16 behind its byte-order mark -- and ACCEPTED ONLY
// IF ENCODING IT AGAIN GIVES BACK EVERY BYTE, so an edit in characters is an edit in bytes. Then
// `QXmlStreamReader` walks it token by token: each token runs from where the previous one ended to
// `characterOffset()` after it, so every element's start tag, content and end tag is known by position
// without a second parser. Attributes are the one thing the reader gives no position for: their values
// are found by scanning the start tag's own characters, quote by quote.
//
// `core/` and portable (QtCore only, convention 24): `pdf/ops/MetadataOps` composes with it, and the
// headless suite tests it with no engine.

#ifndef RAWPAGE_CORE_DOC_XMPPACKET_H
#define RAWPAGE_CORE_DOC_XMPPACKET_H

#include "core/Result.h"

#include <QByteArray>
#include <QString>

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace rawpage::core {

// The properties a document's metadata model reads from a packet, each the counterpart of an `/Info` key
// (`Metadata::Field`). Their order is the order a new one is inserted in.
enum class XmpField : std::uint8_t {
    Title,          // dc:title, an rdf:Alt -- the x-default item, else the first
    Author,         // dc:creator, an rdf:Seq -- its items joined by "; "
    Subject,        // dc:description, an rdf:Alt
    Keywords,       // pdf:Keywords
    CreatorTool,    // xmp:CreatorTool
    Producer,       // pdf:Producer
    CreateDate,     // xmp:CreateDate
    ModifyDate,     // xmp:ModifyDate
    MetadataDate,   // xmp:MetadataDate
};
inline constexpr int kXmpFieldCount = 9;

class XmpPacket {
public:
    enum class State : std::uint8_t { Absent, Parsed, Malformed };
    enum class Encoding : std::uint8_t { Utf8, Utf16BE, Utf16LE };

    // Larger than this is not parsed: malformed by `error.xmp.tooLarge` (guide A-39's 50 MB packet).
    static constexpr qsizetype kMaxBytes = 8 * 1024 * 1024;

    XmpPacket() = default;   // absent: the document has no packet
    static XmpPacket parse(QByteArray bytes);

    State state() const noexcept { return state_; }
    bool isParsed() const noexcept { return state_ == State::Parsed; }
    bool isAbsent() const noexcept { return state_ == State::Absent; }
    // Why a malformed packet is malformed, by key -- `error.xmp.dtd`, `.notWellFormed`, `.encoding`,
    // `.tooLarge`, `.notXmp` -- its context the line, where there is one. Empty otherwise.
    const std::optional<Error>& problem() const noexcept { return problem_; }

    // The packet exactly as it was handed in. Empty for an absent one.
    const QByteArray& bytes() const noexcept { return bytes_; }
    Encoding encoding() const noexcept { return encoding_; }

    // What the packet says of `field`; nothing when it does not say, or says it in a form not read (the header).
    std::optional<QString> value(XmpField field) const;
    // Stage 8 T10 (D8-18): the FIRST property of that namespace and local name anywhere in a parsed packet -- as an
    // element, its text (any child elements' text joined, trimmed), or as an attribute of an `rdf:Description`, its
    // value. For the simple properties a conformance check reads (`pdfaid:part`, `pdfxid:GTS_PDFXVersion`,
    // `pdf:Trapped`, `xmpMM:DocumentID`); nothing for a packet not parsed or a property not there.
    std::optional<QString> simpleProperty(const QString& namespaceUri, const QString& localName) const;
    // Stage 8 T11 (D8-18's `xmpSchema` rule): the namespace of every PROPERTY of a parsed packet -- each child element of
    // an `rdf:Description` under `rdf:RDF`, and each of its attributes but RDF's, XML's and declarations -- once each, in
    // order; and every namespace an extension schema describes (`pdfaSchema:namespaceURI`, ISO 19005-1 6.7.8). Empty
    // for a packet not parsed.
    std::vector<QString> propertyNamespaces() const;
    std::vector<QString> describedNamespaces() const;
    // Stage 8 guide I-26: every such PROPERTY as its namespace and local name, once each, in order -- a schema's
    // namespace being predefined does not make every name in it so (`pdf:Trapped` is no property of XMP 2004's or
    // 2005's Adobe PDF schema, and veraPDF says so).
    std::vector<std::pair<QString, QString>> properties() const;

    // THE EDIT: the packet with each of `values` written, every other byte as it was (the header). An empty
    // value written over a property the packet does not have adds nothing. Refused by `error.xmp.notEditable`
    // for a packet that is not parsed, with nothing changed.
    Result<QByteArray> withValues(const std::vector<std::pair<XmpField, QString>>& values) const;

    // Stage 8 T11 (D8-19): a SIMPLE property by namespace -- `pdfaid:part`, `pdfxid:GTS_PDFXVersion`, `pdf:Trapped`,
    // `xmpMM:DocumentID` -- written as `withValues` writes a field: an element whose whole content is text, or an
    // attribute of an `rdf:Description`, has its value replaced and nothing else; a property the packet lacks is
    // inserted whole with `prefix` declared on itself. **The result is parsed again and must read back** -- each property
    // its value, each `XmpField` what it was -- or the edit is refused by `error.xmp.notEditable` (`readBack`): a form
    // this does not edit (a property with child elements, two of the same name) is never half-written.
    struct SimpleProperty {
        QString namespaceUri;
        QString prefix;
        QString localName;
        QString value;
    };
    Result<QByteArray> withSimpleProperties(const std::vector<SimpleProperty>& properties) const;
    // Each property of that namespace and local name TAKEN OUT -- an element of text alone, or an attribute of an
    // `rdf:Description` -- every other byte as it was. Read back as `withSimpleProperties` is: none of them left, every
    // `XmpField` what it was, or `error.xmp.notEditable`. A conforming copy's first act (Stage 8 T11): a claim the source
    // made is not the copy's.
    Result<QByteArray> withoutSimpleProperties(const std::vector<std::pair<QString, QString>>& properties) const;

    // Stage 8 guide I-45: every property the packet states, WITH THE FORM its value is written in -- once for each time it is
    // stated -- which PDF/A holds a predefined property to (`dc:language` a list, `dc:title` an alternative, a date a date).
    // `items` are the value's text, or the list's items'; `plain` is false where any of them has fields of its own.
    enum class ValueForm : std::uint8_t { Simple, Bag, Seq, Alt, Other };
    struct PropertyValue {
        QString namespaceUri;
        QString localName;
        ValueForm form = ValueForm::Other;
        bool plain = true;
        std::vector<QString> items;
    };
    std::vector<PropertyValue> propertyValues() const;
    // A property written as simple text, written again as the `Bag`, `Seq` or `Alt` its schema asks for, holding that text
    // as its one item. Read back: that form, that item, and every `XmpField` what it said -- or `error.xmp.notEditable`.
    Result<QByteArray> withSimpleAsList(const QString& namespaceUri, const QString& prefix, const QString& localName, ValueForm form) const;

    // Stage 8 guide I-44: a schema DESCRIBED, as PDF/A asks of every schema it does not define (ISO 19005-1 6.7.8, -2
    // 6.6.2.3): its title, namespace, prefix and each property's name, type, category and words, as one more item of the
    // packet's `pdfaExtension:schemas` -- or, where it has none, that property in a description of its own before
    // `</rdf:RDF>`. Every other byte as it was. Read back: the namespace among `describedNamespaces`, every property and
    // every `XmpField` what it was -- or `error.xmp.notEditable`, as for an extension schema written in no `rdf:Bag`.
    struct SchemaDescription {
        struct Property {
            QString name;
            QString valueType;     // `Integer`, `Text`
            QString category;      // `internal`, `external`
            QString description;
        };
        QString title;
        QString namespaceUri;
        QString prefix;
        std::vector<Property> properties;
    };
    Result<QByteArray> withSchemaDescribed(const SchemaDescription& schema) const;

    // Stage 8 T11: a NEW packet -- UTF-8, one `rdf:Description`, the `xpacket` wrapper PDF/A asks for (no `bytes` or
    // `encoding` attribute) -- holding `values`. For a document that has none; parses as `Parsed`.
    static Result<QByteArray> fresh(const std::vector<std::pair<XmpField, QString>>& values);

    // Where `field`'s VALUE lies in `bytes()`, as [begin, end) byte offsets -- the characters an edit of it
    // replaces. For a case that compares the packet outside it (guide A-34). Nothing for a property absent
    // or not read.
    std::optional<std::pair<qsizetype, qsizetype>> valueSpan(XmpField field) const;

    // The namespace and local name of each field's property, and its qualified name as written new.
    static QString namespaceOf(XmpField field);
    static QString localNameOf(XmpField field);

    bool operator==(const XmpPacket& other) const noexcept { return state_ == other.state_ && bytes_ == other.bytes_; }
    bool operator!=(const XmpPacket& other) const noexcept { return !(*this == other); }

private:
    struct Span {
        qsizetype begin = 0;
        qsizetype end = 0;
    };
    // How a property is written, and therefore how it is edited (the header).
    enum class Form : std::uint8_t { Text, Item, Items, Attribute, Replace };
    struct Property {
        bool found = false;
        Form form = Form::Text;
        Span element;      // the whole element, or the whole attribute
        Span value;        // what an edit replaces: text, an item's text, every item, an attribute's value
        std::optional<QString> read;
        QString qualifiedName;   // as written
        QString itemName;        // Items: the item element's qualified name as written
        QChar quote;             // Attribute: the quote its value sits between
    };
    // Where a new property goes: the first top-level description's end tag, or `</rdf:RDF>`'s.
    struct Insertion {
        bool intoDescription = false;
        qsizetype endTag = -1;               // where the closing tag begins
        qsizetype whitespaceBegin = -1;      // the whitespace run before it
        QString childIndent;                 // the indentation of its first property
        QString rdfPrefix;                   // the prefix the RDF namespace is bound to there
        std::array<QString, 3> prefixes;     // dc, pdf and xmp's prefixes in scope there, empty when unbound
    };

    void fail(QLatin1String key, qsizetype line);
    std::optional<QString> textWithoutSimple(const std::vector<std::pair<QString, QString>>& properties) const;
    void scan();
    QString canonical(XmpField field, const QString& escaped, bool declare, const QString& prefix) const;
    QString prefixFor(XmpField field) const;

    State state_ = State::Absent;
    std::optional<Error> problem_;
    QByteArray bytes_;
    Encoding encoding_ = Encoding::Utf8;
    QString text_;
    std::array<Property, kXmpFieldCount> properties_{};
    Insertion insertion_;
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_XMPPACKET_H
