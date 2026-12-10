// core/doc/XmpPacket -- implementation. Stage 8 T5. The header says why by span, what is never parsed, and
// how the spans are found.

#include "core/doc/XmpPacket.h"

#include <QStringConverter>
#include <QStringDecoder>
#include <QStringEncoder>
#include <QXmlStreamReader>

#include <algorithm>
#include <map>

namespace rawpage::core {
namespace {

const QString kRdf = QStringLiteral("http://www.w3.org/1999/02/22-rdf-syntax-ns#");
const QString kDc = QStringLiteral("http://purl.org/dc/elements/1.1/");
const QString kPdf = QStringLiteral("http://ns.adobe.com/pdf/1.3/");
const QString kXmp = QStringLiteral("http://ns.adobe.com/xap/1.0/");
const QString kXml = QStringLiteral("http://www.w3.org/XML/1998/namespace");

struct Known {
    const QString* ns;
    const char* local;
    const char* prefix;   // as written new
};

// In `XmpField` order.
const Known kKnown[kXmpFieldCount] = {
    {&kDc, "title", "dc"},           {&kDc, "creator", "dc"},        {&kDc, "description", "dc"},
    {&kPdf, "Keywords", "pdf"},      {&kXmp, "CreatorTool", "xmp"},  {&kPdf, "Producer", "pdf"},
    {&kXmp, "CreateDate", "xmp"},    {&kXmp, "ModifyDate", "xmp"},   {&kXmp, "MetadataDate", "xmp"},
};

int namespaceSlot(const QString& ns)
{
    if (ns == kDc) return 0;
    if (ns == kPdf) return 1;
    if (ns == kXmp) return 2;
    return -1;
}

std::optional<XmpField> fieldOf(QStringView ns, QStringView local)
{
    for (int i = 0; i < kXmpFieldCount; ++i) {
        if (ns == *kKnown[i].ns && local == QLatin1String(kKnown[i].local)) return static_cast<XmpField>(i);
    }
    return std::nullopt;
}

bool isXmlWhitespace(QChar c)
{
    return c == QLatin1Char(' ') || c == QLatin1Char('\t') || c == QLatin1Char('\n') || c == QLatin1Char('\r');
}

// XML 1.0's characters: no C0 control but tab, line feed and carriage return, and no lone surrogate or U+FFFE/F.
bool writable(const QString& value)
{
    for (qsizetype i = 0; i < value.size(); ++i) {
        const QChar c = value.at(i);
        const char16_t u = c.unicode();
        if (u < 0x20 && u != 0x09 && u != 0x0A && u != 0x0D) return false;
        if (u == 0xFFFE || u == 0xFFFF) return false;
        if (c.isHighSurrogate()) {
            if (i + 1 >= value.size() || !value.at(i + 1).isLowSurrogate()) return false;
            ++i;
        } else if (c.isLowSurrogate()) {
            return false;
        }
    }
    return true;
}

QString escapeText(const QString& value)
{
    QString out;
    out.reserve(value.size());
    for (const QChar c : value) {
        if (c == QLatin1Char('&')) out += QLatin1String("&amp;");
        else if (c == QLatin1Char('<')) out += QLatin1String("&lt;");
        else if (c == QLatin1Char('>')) out += QLatin1String("&gt;");
        else out += c;
    }
    return out;
}

QString escapeAttribute(const QString& value, QChar quote)
{
    QString out = escapeText(value);
    if (quote == QLatin1Char('"')) out.replace(QLatin1Char('"'), QLatin1String("&quot;"));
    else out.replace(QLatin1Char('\''), QLatin1String("&apos;"));
    return out;
}

QString prefixOf(QStringView qualified)
{
    const qsizetype colon = qualified.indexOf(QLatin1Char(':'));
    return colon < 0 ? QString() : qualified.left(colon).toString();
}

} // namespace

QString XmpPacket::namespaceOf(XmpField field)
{
    return *kKnown[static_cast<int>(field)].ns;
}

QString XmpPacket::localNameOf(XmpField field)
{
    return QLatin1String(kKnown[static_cast<int>(field)].local);
}

void XmpPacket::fail(QLatin1String key, qsizetype line)
{
    state_ = State::Malformed;
    problem_ = Error{ErrorCode::Corrupted, key, line > 0 ? QString::number(line) : QString()};
    text_.clear();
    properties_ = {};
    insertion_ = Insertion{};
}

XmpPacket XmpPacket::parse(QByteArray bytes)
{
    XmpPacket packet;
    packet.bytes_ = std::move(bytes);
    packet.state_ = State::Parsed;
    if (packet.bytes_.size() > kMaxBytes) {
        packet.fail(QLatin1String("error.xmp.tooLarge"), 0);
        packet.problem_->context = QString::number(packet.bytes_.size());
        return packet;
    }

    // THE ENCODING, and the rule that makes an edit in characters an edit in bytes: decoding and encoding
    // again must give back every byte, or the packet is not edited at all (the header).
    const QByteArray& raw = packet.bytes_;
    QStringConverter::Encoding encoding = QStringConverter::Utf8;
    packet.encoding_ = Encoding::Utf8;
    if (raw.size() >= 2 && static_cast<unsigned char>(raw[0]) == 0xFE && static_cast<unsigned char>(raw[1]) == 0xFF) {
        encoding = QStringConverter::Utf16BE;
        packet.encoding_ = Encoding::Utf16BE;
    } else if (raw.size() >= 2 && static_cast<unsigned char>(raw[0]) == 0xFF && static_cast<unsigned char>(raw[1]) == 0xFE) {
        if (raw.size() >= 4 && raw[2] == 0 && raw[3] == 0) {   // UTF-32LE: not read
            packet.fail(QLatin1String("error.xmp.encoding"), 0);
            return packet;
        }
        encoding = QStringConverter::Utf16LE;
        packet.encoding_ = Encoding::Utf16LE;
    }
    QStringDecoder decoder(encoding, QStringConverter::Flag::ConvertInitialBom);
    QString text = decoder.decode(raw);
    if (decoder.hasError()) {
        packet.fail(QLatin1String("error.xmp.encoding"), 0);
        return packet;
    }
    QStringEncoder encoder(encoding, QStringConverter::Flag::Default);
    const QByteArray again = encoder.encode(text);
    if (encoder.hasError() || again != raw) {
        packet.fail(QLatin1String("error.xmp.encoding"), 0);
        return packet;
    }
    packet.text_ = std::move(text);
    packet.scan();
    return packet;
}

void XmpPacket::scan()
{
    // A leading byte-order mark is kept in `text_` (so it is encoded again) and not handed to the reader.
    const qsizetype skip = (!text_.isEmpty() && text_.at(0) == QChar(0xFEFF)) ? 1 : 0;
    QXmlStreamReader xml(QStringView(text_).mid(skip).toString());
    xml.setNamespaceProcessing(true);
    // The second wall (`core/doc/XfdfCodec.h`): no entity, declared or not, expands into anything.
    xml.setEntityExpansionLimit(0);

    struct Token {
        QXmlStreamReader::TokenType type = QXmlStreamReader::NoToken;
        qsizetype begin = 0;
        qsizetype end = 0;
    };
    qsizetype previousEnd = skip;
    bool refused = false;
    // WHERE A TAG BEGINS, found from where it ENDS. `characterOffset()` after a start or an end tag is just past its `>`,
    // but after TEXT it is past the `<` the reader had to see to know the text was over -- one character into the next
    // tag (measured by this suite's first run). So a token's start is never taken from the one before it: a start tag
    // begins at the last `<` before its end (an attribute value cannot hold one), an end tag at the last `</`.
    const auto startTagBegin = [this](qsizetype end) { return text_.lastIndexOf(QLatin1Char('<'), end - 1); };
    const auto endTagBegin = [this](qsizetype end) { return text_.lastIndexOf(QLatin1String("</"), end - 1); };
    const auto selfClosing = [this](qsizetype end) {
        return end >= 2 && text_.at(end - 2) == QLatin1Char('/') && text_.at(end - 1) == QLatin1Char('>');
    };
    auto next = [&]() -> Token {
        Token token;
        token.type = xml.readNext();
        token.begin = previousEnd;
        token.end = skip + static_cast<qsizetype>(xml.characterOffset());
        previousEnd = token.end;
        if (token.type == QXmlStreamReader::DTD || token.type == QXmlStreamReader::EntityReference) {
            fail(QLatin1String("error.xmp.dtd"), static_cast<qsizetype>(xml.lineNumber()));
            refused = true;
        }
        return token;
    };

    // Namespace scope: one map per open element, prefix to URI.
    std::vector<std::map<QString, QString>> scopes;
    auto pushScope = [&]() {
        std::map<QString, QString> scope = scopes.empty() ? std::map<QString, QString>{} : scopes.back();
        for (const QXmlStreamNamespaceDeclaration& declaration : xml.namespaceDeclarations())
            scope[declaration.prefix().toString()] = declaration.namespaceUri().toString();
        scopes.push_back(std::move(scope));
    };

    int depth = 0;
    int rdfDepth = -1;              // the rdf:RDF element's depth, once met
    QString rdfPrefix;
    qsizetype rdfEndTag = -1;
    int descriptionDepth = -1;      // a top-level rdf:Description open now
    bool firstDescriptionDone = false;
    bool sawRoot = false;

    // The property element just opened, read to its end. `start` is its start tag; `startTag` its name.
    auto readProperty = [&](XmpField field, const Token& start, const QString& qualified,
                            const QXmlStreamAttributes& attributes) {
        Property property;
        property.found = true;
        property.qualifiedName = qualified;
        property.element.begin = startTagBegin(start.end);
        bool editableForm = true;
        for (const QXmlStreamAttribute& attribute : attributes) {
            if (attribute.namespaceUri() == kXml && attribute.name() == QLatin1String("lang")) continue;
            editableForm = false;   // rdf:resource, rdf:parseType, anything: not edited in place
        }

        struct Item {
            Span tag;          // the whole item element
            Span content;
            QString text;
            QString lang;
            QString qualified;
            bool plain = true;
        };
        std::vector<Item> items;
        QString containerKind;      // Alt, Seq, Bag
        int containers = 0;
        bool textSeen = false;
        bool otherContent = false;
        QString directText;
        qsizetype contentEnd = start.end;
        int local = 1;              // depth inside the property element
        const bool emptyElement = selfClosing(start.end);

        while (!refused && !xml.atEnd()) {
            const Token token = next();
            if (refused || token.type == QXmlStreamReader::Invalid) return;
            if (token.type == QXmlStreamReader::StartElement) {
                ++depth;
                pushScope();
                ++local;
                if (local == 2) {
                    ++containers;
                    if (xml.namespaceUri() == kRdf
                        && (xml.name() == QLatin1String("Alt") || xml.name() == QLatin1String("Seq")
                            || xml.name() == QLatin1String("Bag"))
                        && xml.attributes().isEmpty()) {
                        containerKind = xml.name().toString();
                    } else {
                        otherContent = true;
                    }
                } else if (local == 3) {
                    Item item;
                    item.tag.begin = startTagBegin(token.end);
                    item.content.begin = token.end;
                    if (selfClosing(token.end)) item.plain = false;   // <rdf:li/>
                    item.qualified = xml.qualifiedName().toString();
                    if (!(xml.namespaceUri() == kRdf && xml.name() == QLatin1String("li"))) item.plain = false;
                    for (const QXmlStreamAttribute& attribute : xml.attributes()) {
                        if (attribute.namespaceUri() == kXml && attribute.name() == QLatin1String("lang"))
                            item.lang = attribute.value().toString();
                        else
                            item.plain = false;
                    }
                    items.push_back(std::move(item));
                } else {
                    if (!items.empty()) items.back().plain = false;   // an item with elements of its own
                    otherContent = true;
                }
            } else if (token.type == QXmlStreamReader::EndElement) {
                --depth;
                scopes.pop_back();
                if (local == 3 && !items.empty()) {
                    items.back().tag.end = token.end;
                    items.back().content.end = items.back().plain ? endTagBegin(token.end) : token.end;
                } else if (local == 1) {
                    contentEnd = emptyElement ? start.end : endTagBegin(token.end);
                    property.element.end = token.end;
                    break;
                }
                --local;
            } else if (token.type == QXmlStreamReader::Characters) {
                if (local == 1) {
                    if (!xml.isWhitespace()) textSeen = true;
                    directText += xml.text();
                } else if (local == 3 && !items.empty()) {
                    items.back().text += xml.text();
                } else if (!xml.isWhitespace()) {
                    otherContent = true;
                }
            } else if (token.type == QXmlStreamReader::Comment || token.type == QXmlStreamReader::ProcessingInstruction) {
                otherContent = true;
                if (local == 3 && !items.empty()) items.back().plain = false;
            }
        }
        if (refused) return;

        const bool itemsPlain = std::all_of(items.begin(), items.end(), [](const Item& i) { return i.plain; });
        if (emptyElement) {
            property.form = Form::Replace;
            property.read = QString();
        } else if (!editableForm) {
            property.form = Form::Replace;
        } else if (containers == 0 && !otherContent) {
            property.form = Form::Text;
            property.value = Span{start.end, contentEnd};
            property.read = directText;
        } else if (containers == 1 && !otherContent && !textSeen && !containerKind.isEmpty() && itemsPlain
                   && !items.empty()) {
            if (containerKind == QLatin1String("Alt")) {
                const auto chosen = std::find_if(items.begin(), items.end(),
                                                 [](const Item& i) { return i.lang == QLatin1String("x-default"); });
                const Item& item = chosen != items.end() ? *chosen : items.front();
                property.form = Form::Item;
                property.value = item.content;
                property.read = item.text;
            } else if (items.size() == 1) {
                property.form = Form::Item;
                property.value = items.front().content;
                property.read = items.front().text;
            } else {
                property.form = Form::Items;
                property.value = Span{items.front().tag.begin, items.back().tag.end};
                property.itemName = items.front().qualified;
                QStringList texts;
                for (const Item& item : items) texts << item.text;
                property.read = texts.join(QLatin1String("; "));
            }
        } else {
            property.form = Form::Replace;
        }
        Property& slot = properties_[static_cast<int>(field)];
        if (!slot.found) slot = std::move(property);   // the first one written wins
    };

    // A property written as an attribute of the description: its value is found by scanning the start tag.
    auto readAttributes = [&](const Token& start) {
        const qsizetype tagBegin = startTagBegin(start.end);
        const QStringView tag = QStringView(text_).mid(tagBegin, start.end - tagBegin);
        for (const QXmlStreamAttribute& attribute : xml.attributes()) {
            const std::optional<XmpField> field = fieldOf(attribute.namespaceUri(), attribute.name());
            if (!field) continue;
            Property& slot = properties_[static_cast<int>(*field)];
            if (slot.found) continue;
            // Scan the tag: name, '=', a quote, the value, the same quote -- skipping the element's own name first.
            qsizetype at = 1;
            while (at < tag.size() && !isXmlWhitespace(tag.at(at)) && tag.at(at) != QLatin1Char('>')
                   && tag.at(at) != QLatin1Char('/'))
                ++at;
            const QString wanted = attribute.qualifiedName().toString();
            while (at < tag.size()) {
                while (at < tag.size() && isXmlWhitespace(tag.at(at))) ++at;
                const qsizetype nameBegin = at;
                while (at < tag.size() && !isXmlWhitespace(tag.at(at)) && tag.at(at) != QLatin1Char('=')
                       && tag.at(at) != QLatin1Char('>') && tag.at(at) != QLatin1Char('/'))
                    ++at;
                if (at == nameBegin) break;
                const QStringView name = tag.mid(nameBegin, at - nameBegin);
                while (at < tag.size() && isXmlWhitespace(tag.at(at))) ++at;
                if (at >= tag.size() || tag.at(at) != QLatin1Char('=')) break;
                ++at;
                while (at < tag.size() && isXmlWhitespace(tag.at(at))) ++at;
                if (at >= tag.size()) break;
                const QChar quote = tag.at(at);
                if (quote != QLatin1Char('"') && quote != QLatin1Char('\'')) break;
                const qsizetype valueBegin = ++at;
                while (at < tag.size() && tag.at(at) != quote) ++at;
                if (at >= tag.size()) break;
                const qsizetype valueEnd = at++;
                if (name == wanted) {
                    slot.found = true;
                    slot.form = Form::Attribute;
                    slot.qualifiedName = wanted;
                    slot.element = Span{tagBegin + nameBegin, tagBegin + valueEnd + 1};
                    slot.value = Span{tagBegin + valueBegin, tagBegin + valueEnd};
                    slot.read = attribute.value().toString();
                    slot.quote = quote;
                    break;
                }
            }
        }
    };

    // The indentation of the line `position` begins on, when everything before it on that line is blank.
    auto indentAt = [&](qsizetype position) -> QString {
        qsizetype at = position;
        while (at > 0 && (text_.at(at - 1) == QLatin1Char(' ') || text_.at(at - 1) == QLatin1Char('\t'))) --at;
        if (at > 0 && text_.at(at - 1) != QLatin1Char('\n') && text_.at(at - 1) != QLatin1Char('\r')) return QString();
        return text_.mid(at, position - at);
    };

    Insertion insertion;
    bool descriptionClosed = false;   // the open description's start tag ended `/>`
    while (!refused && !xml.atEnd()) {
        const Token token = next();
        if (refused) return;
        if (token.type == QXmlStreamReader::Invalid) break;
        if (token.type == QXmlStreamReader::StartElement) {
            sawRoot = true;
            ++depth;
            pushScope();
            const bool isRdf = xml.namespaceUri() == kRdf && xml.name() == QLatin1String("RDF");
            if (isRdf && rdfDepth < 0) {
                rdfDepth = depth;
                rdfPrefix = prefixOf(xml.qualifiedName());
                continue;
            }
            if (rdfDepth > 0 && depth == rdfDepth + 1 && xml.namespaceUri() == kRdf
                && xml.name() == QLatin1String("Description")) {
                descriptionDepth = depth;
                descriptionClosed = selfClosing(token.end);
                readAttributes(token);
                if (!firstDescriptionDone) {
                    insertion.rdfPrefix = prefixOf(xml.qualifiedName());
                    for (const auto& [prefix, uri] : scopes.back()) {
                        const int slot = namespaceSlot(uri);
                        if (slot >= 0 && !prefix.isEmpty() && insertion.prefixes[static_cast<std::size_t>(slot)].isEmpty())
                            insertion.prefixes[static_cast<std::size_t>(slot)] = prefix;
                    }
                    insertion.childIndent.clear();
                }
                continue;
            }
            if (descriptionDepth > 0 && depth == descriptionDepth + 1) {
                if (!firstDescriptionDone && insertion.childIndent.isEmpty())
                    insertion.childIndent = indentAt(startTagBegin(token.end));
                const std::optional<XmpField> field = fieldOf(xml.namespaceUri(), xml.name());
                if (field) {
                    const QString qualified = xml.qualifiedName().toString();
                    const QXmlStreamAttributes attributes = xml.attributes();
                    readProperty(*field, token, qualified, attributes);
                    if (refused) return;
                    // `readProperty` consumed the end element and closed its scope.
                }
                continue;
            }
        } else if (token.type == QXmlStreamReader::EndElement) {
            if (descriptionDepth > 0 && depth == descriptionDepth) {
                if (!firstDescriptionDone && !descriptionClosed) {
                    firstDescriptionDone = true;
                    insertion.intoDescription = true;
                    insertion.endTag = endTagBegin(token.end);
                    qsizetype at = insertion.endTag;
                    while (at > 0 && isXmlWhitespace(text_.at(at - 1))) --at;
                    insertion.whitespaceBegin = at;
                } else if (!firstDescriptionDone) {
                    // Self-closing: nothing goes inside it. Its prefixes do not apply to a new description.
                    insertion = Insertion{};
                }
                descriptionDepth = -1;
            }
            if (rdfDepth > 0 && depth == rdfDepth) {
                rdfEndTag = endTagBegin(token.end);
                rdfDepth = 0;   // closed: no second one is read
            }
            --depth;
            if (!scopes.empty()) scopes.pop_back();
        }
    }
    if (refused) return;
    if (xml.hasError()) {
        fail(QLatin1String("error.xmp.notWellFormed"), static_cast<qsizetype>(xml.lineNumber()));
        return;
    }
    if (!sawRoot || rdfEndTag < 0) {
        fail(QLatin1String("error.xmp.notXmp"), 0);
        return;
    }
    if (!insertion.intoDescription) {
        insertion = Insertion{};
        insertion.endTag = rdfEndTag;
        insertion.whitespaceBegin = rdfEndTag;
        while (insertion.whitespaceBegin > 0 && isXmlWhitespace(text_.at(insertion.whitespaceBegin - 1)))
            --insertion.whitespaceBegin;
        insertion.rdfPrefix = rdfPrefix;
    }
    insertion_ = std::move(insertion);
}

std::optional<QString> XmpPacket::value(XmpField field) const
{
    if (state_ != State::Parsed) return std::nullopt;
    const Property& property = properties_[static_cast<int>(field)];
    if (!property.found) return std::nullopt;
    return property.read;
}

std::optional<QString> XmpPacket::simpleProperty(const QString& namespaceUri, const QString& localName) const
{
    if (state_ != State::Parsed) return std::nullopt;
    const qsizetype skip = (!text_.isEmpty() && text_.at(0) == QChar(0xFEFF)) ? 1 : 0;
    QXmlStreamReader xml(QStringView(text_).mid(skip).toString());
    xml.setNamespaceProcessing(true);
    xml.setEntityExpansionLimit(0);
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement) continue;
        if (xml.namespaceUri() == kRdf && xml.name() == QLatin1String("Description")) {
            for (const QXmlStreamAttribute& attribute : xml.attributes()) {
                if (attribute.namespaceUri() == namespaceUri && attribute.name() == localName)
                    return attribute.value().toString().trimmed();
            }
            continue;
        }
        if (xml.namespaceUri() == namespaceUri && xml.name() == localName)
            return xml.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
    }
    return std::nullopt;
}

std::optional<std::pair<qsizetype, qsizetype>> XmpPacket::valueSpan(XmpField field) const
{
    if (state_ != State::Parsed) return std::nullopt;
    const Property& property = properties_[static_cast<int>(field)];
    if (!property.found || property.form == Form::Replace) return std::nullopt;
    // Characters to bytes: the encoded length of everything before each end.
    const auto bytesBefore = [this](qsizetype characters) -> qsizetype {
        const QStringView prefix = QStringView(text_).left(characters);
        if (encoding_ == Encoding::Utf8) return prefix.toUtf8().size();
        return characters * 2;
    };
    return std::make_pair(bytesBefore(property.value.begin), bytesBefore(property.value.end));
}

QString XmpPacket::prefixFor(XmpField field) const
{
    return QLatin1String(kKnown[static_cast<int>(field)].prefix);
}

QString XmpPacket::canonical(XmpField field, const QString& escaped, bool declare, const QString& prefix) const
{
    const Known& known = kKnown[static_cast<int>(field)];
    const QString name = prefix.isEmpty() ? QLatin1String(known.local) : prefix + QLatin1Char(':') + QLatin1String(known.local);
    const QString declaration =
        declare ? QStringLiteral(" xmlns:%1=\"%2\"").arg(prefix, *known.ns) : QString();
    const QString r = insertion_.rdfPrefix.isEmpty() ? QStringLiteral("rdf") : insertion_.rdfPrefix;
    const QString rdfDeclaration =
        insertion_.rdfPrefix.isEmpty() ? QStringLiteral(" xmlns:rdf=\"%1\"").arg(kRdf) : QString();
    QString inner;
    switch (field) {
    case XmpField::Title:
    case XmpField::Subject:
        inner = QStringLiteral("<%1:Alt%2><%1:li xml:lang=\"x-default\">%3</%1:li></%1:Alt>").arg(r, rdfDeclaration, escaped);
        break;
    case XmpField::Author:
        inner = QStringLiteral("<%1:Seq%2><%1:li>%3</%1:li></%1:Seq>").arg(r, rdfDeclaration, escaped);
        break;
    default:
        inner = escaped;
        break;
    }
    return QStringLiteral("<%1%2>%3</%1>").arg(name, declaration, inner);
}

Result<QByteArray> XmpPacket::withValues(const std::vector<std::pair<XmpField, QString>>& values) const
{
    if (state_ != State::Parsed)
        return Error{ErrorCode::Unsupported, QLatin1String("error.xmp.notEditable"),
                     problem_ ? QString(problem_->messageKey) : QString()};

    struct Replacement {
        qsizetype begin = 0;
        qsizetype end = 0;
        QString text;
    };
    std::vector<Replacement> replacements;
    std::map<int, QString> inserted;   // field -> its new element, in field order
    for (const auto& [field, value] : values) {
        if (!writable(value))
            return Error{ErrorCode::InvalidArgument, QLatin1String("error.xmp.invalidCharacter"), localNameOf(field)};
        const Property& property = properties_[static_cast<int>(field)];
        if (!property.found) {
            if (value.isEmpty()) continue;
            const int slot = namespaceSlot(namespaceOf(field));
            const QString& bound = insertion_.prefixes[static_cast<std::size_t>(slot)];
            inserted[static_cast<int>(field)] =
                bound.isEmpty() ? canonical(field, escapeText(value), true, prefixFor(field))
                                : canonical(field, escapeText(value), false, bound);
            continue;
        }
        if (property.read && *property.read == value && property.form != Form::Replace) continue;
        switch (property.form) {
        case Form::Text:
        case Form::Item:
            replacements.push_back({property.value.begin, property.value.end, escapeText(value)});
            break;
        case Form::Items:
            replacements.push_back({property.value.begin, property.value.end,
                                    QStringLiteral("<%1>%2</%1>").arg(property.itemName, escapeText(value))});
            break;
        case Form::Attribute:
            replacements.push_back({property.value.begin, property.value.end, escapeAttribute(value, property.quote)});
            break;
        case Form::Replace: {
            // Its own prefix, declared on itself: a declaration it carried goes with the element it replaces.
            QString prefix = prefixOf(property.qualifiedName);
            if (prefix.isEmpty()) prefix = prefixFor(field);
            replacements.push_back({property.element.begin, property.element.end,
                                    canonical(field, escapeText(value), true, prefix)});
            break;
        }
        }
    }
    if (!inserted.empty()) {
        QString elements;
        const bool newline = insertion_.intoDescription
                             && QStringView(text_).mid(insertion_.whitespaceBegin, insertion_.endTag - insertion_.whitespaceBegin)
                                    .contains(QLatin1Char('\n'));
        for (const auto& [field, element] : inserted) {
            if (newline) elements += QLatin1Char('\n') + insertion_.childIndent;
            elements += element;
        }
        if (insertion_.intoDescription) {
            const qsizetype at = newline ? insertion_.whitespaceBegin : insertion_.endTag;
            replacements.push_back({at, at, elements});
        } else {
            // No description takes children: a new one, before `</rdf:RDF>`.
            const QString r = insertion_.rdfPrefix.isEmpty() ? QStringLiteral("rdf") : insertion_.rdfPrefix;
            const QString declaration =
                insertion_.rdfPrefix.isEmpty() ? QStringLiteral(" xmlns:rdf=\"%1\"").arg(kRdf) : QString();
            replacements.push_back({insertion_.endTag, insertion_.endTag,
                                    QStringLiteral("<%1:Description%2 %1:about=\"\">%3</%1:Description>")
                                        .arg(r, declaration, elements)});
        }
    }
    if (replacements.empty()) return bytes_;

    std::sort(replacements.begin(), replacements.end(),
              [](const Replacement& a, const Replacement& b) { return a.begin > b.begin; });
    QString text = text_;
    for (const Replacement& replacement : replacements)
        text.replace(replacement.begin, replacement.end - replacement.begin, replacement.text);

    QStringConverter::Encoding encoding = QStringConverter::Utf8;
    if (encoding_ == Encoding::Utf16BE) encoding = QStringConverter::Utf16BE;
    else if (encoding_ == Encoding::Utf16LE) encoding = QStringConverter::Utf16LE;
    QStringEncoder encoder(encoding, QStringConverter::Flag::Default);
    QByteArray out = encoder.encode(text);
    if (encoder.hasError())
        return Error{ErrorCode::InvalidArgument, QLatin1String("error.xmp.invalidCharacter"), QString()};
    return out;
}

} // namespace rawpage::core
