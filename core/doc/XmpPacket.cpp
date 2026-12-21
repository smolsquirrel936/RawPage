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

// Stage 8 T11: an element `prefix:local` whose content is text alone, as characters of `text` -- its start tag may carry
// attributes (a namespace declared on itself). Found as text; the callers read the result back before trusting it.
struct TextElement {
    qsizetype start = -1;         // its `<`
    qsizetype contentBegin = -1;
    qsizetype contentEnd = -1;    // its end tag's `<`
    qsizetype end = -1;           // past its end tag's `>`
};
std::optional<TextElement> textElement(const QString& text, const QString& prefix, const QString& local)
{
    const QString open = QStringLiteral("<%1:%2").arg(prefix, local);
    const QString close = QStringLiteral("</%1:%2>").arg(prefix, local);
    for (qsizetype at = text.indexOf(open); at >= 0; at = text.indexOf(open, at + 1)) {
        const qsizetype after = at + open.size();
        if (after >= text.size() || !(isXmlWhitespace(text.at(after)) || text.at(after) == QLatin1Char('>'))) continue;
        const qsizetype tagEnd = text.indexOf(QLatin1Char('>'), after);
        if (tagEnd < 0 || text.at(tagEnd - 1) == QLatin1Char('/')) continue;
        const qsizetype closing = text.indexOf(close, tagEnd + 1);
        if (closing < 0 || QStringView(text).mid(tagEnd + 1, closing - tagEnd - 1).contains(QLatin1Char('<'))) continue;
        return TextElement{at, tagEnd + 1, closing, closing + close.size()};
    }
    return std::nullopt;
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

std::vector<QString> XmpPacket::propertyNamespaces() const
{
    std::vector<QString> out;
    for (const auto& [ns, name] : properties()) {
        (void)name;
        if (std::find(out.begin(), out.end(), ns) == out.end()) out.push_back(ns);
    }
    return out;
}

std::vector<std::pair<QString, QString>> XmpPacket::properties() const
{
    std::vector<std::pair<QString, QString>> out;
    if (state_ != State::Parsed) return out;
    const auto addOnce = [&out](const QString& ns, const QString& name) {
        const std::pair<QString, QString> property{ns, name};
        if (std::find(out.begin(), out.end(), property) == out.end()) out.push_back(property);
    };
    const qsizetype skip = (!text_.isEmpty() && text_.at(0) == QChar(0xFEFF)) ? 1 : 0;
    QXmlStreamReader xml(QStringView(text_).mid(skip).toString());
    xml.setNamespaceProcessing(true);
    xml.setEntityExpansionLimit(0);
    // The elements open: a property is a child of a description that is a child of `rdf:RDF`.
    std::vector<int> kinds;   // 1 rdf:RDF, 2 a description under it, 0 anything else
    while (!xml.atEnd()) {
        const QXmlStreamReader::TokenType token = xml.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const int parent = kinds.empty() ? -1 : kinds.back();
            int kind = 0;
            if (xml.namespaceUri() == kRdf && xml.name() == QLatin1String("RDF")) kind = 1;
            else if (parent == 1 && xml.namespaceUri() == kRdf && xml.name() == QLatin1String("Description")) kind = 2;
            if (parent == 2) addOnce(xml.namespaceUri().toString(), xml.name().toString());
            if (kind == 2) {
                for (const QXmlStreamAttribute& attribute : xml.attributes()) {
                    const QString ns = attribute.namespaceUri().toString();
                    if (ns.isEmpty() || ns == kRdf || ns == kXml) continue;
                    addOnce(ns, attribute.name().toString());
                }
            }
            kinds.push_back(kind);
        } else if (token == QXmlStreamReader::EndElement) {
            if (!kinds.empty()) kinds.pop_back();
        }
    }
    return out;
}

std::vector<QString> XmpPacket::describedNamespaces() const
{
    std::vector<QString> out;
    if (state_ != State::Parsed) return out;
    static const QString kPdfaSchema = QStringLiteral("http://www.aiim.org/pdfa/ns/schema#");
    const qsizetype skip = (!text_.isEmpty() && text_.at(0) == QChar(0xFEFF)) ? 1 : 0;
    QXmlStreamReader xml(QStringView(text_).mid(skip).toString());
    xml.setNamespaceProcessing(true);
    xml.setEntityExpansionLimit(0);
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement) continue;
        if (xml.namespaceUri() == kPdfaSchema && xml.name() == QLatin1String("namespaceURI"))
            out.push_back(xml.readElementText(QXmlStreamReader::IncludeChildElements).trimmed());
        for (const QXmlStreamAttribute& attribute : xml.attributes()) {
            if (attribute.namespaceUri() == kPdfaSchema && attribute.name() == QLatin1String("namespaceURI"))
                out.push_back(attribute.value().toString().trimmed());
        }
    }
    return out;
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

Result<QByteArray> XmpPacket::withSimpleProperties(const std::vector<SimpleProperty>& properties) const
{
    const Error refused{ErrorCode::Unsupported, QLatin1String("error.xmp.notEditable"), QStringLiteral("readBack")};
    if (state_ != State::Parsed)
        return Error{ErrorCode::Unsupported, QLatin1String("error.xmp.notEditable"), problem_ ? QString(problem_->messageKey) : QString()};

    struct Replacement {
        qsizetype begin = 0;
        qsizetype end = 0;
        QString text;
    };
    std::vector<Replacement> replacements;
    QString inserted;
    const bool newline = insertion_.intoDescription
                         && QStringView(text_).mid(insertion_.whitespaceBegin, insertion_.endTag - insertion_.whitespaceBegin)
                                .contains(QLatin1Char('\n'));
    for (const SimpleProperty& property : properties) {
        if (!writable(property.value))
            return Error{ErrorCode::InvalidArgument, QLatin1String("error.xmp.invalidCharacter"), property.localName};
        const std::optional<QString> now = simpleProperty(property.namespaceUri, property.localName);
        if (now && *now == property.value) continue;
        if (now) {
            // WHERE IT IS: every prefix this packet binds to the namespace, as an element of text alone or as an
            // attribute. Found as text and judged by the read-back below, never trusted.
            bool placed = false;
            qsizetype from = 0;
            const QString declared = QStringLiteral("=\"%1\"").arg(property.namespaceUri);
            while (!placed) {
                const qsizetype at = text_.indexOf(declared, from);
                if (at < 0) break;
                from = at + declared.size();
                const qsizetype colon = text_.lastIndexOf(QLatin1String("xmlns:"), at);
                if (colon < 0) continue;
                const QString prefix = text_.mid(colon + 6, at - colon - 6).trimmed();
                if (const std::optional<TextElement> element = textElement(text_, prefix, property.localName)) {
                    replacements.push_back({element->contentBegin, element->contentEnd, escapeText(property.value)});
                    placed = true;
                    break;
                }
                const QString attribute = QStringLiteral("%1:%2").arg(prefix, property.localName);
                for (qsizetype a = text_.indexOf(attribute); a >= 0 && !placed; a = text_.indexOf(attribute, a + 1)) {
                    qsizetype i = a + attribute.size();
                    while (i < text_.size() && isXmlWhitespace(text_.at(i))) ++i;
                    if (i >= text_.size() || text_.at(i) != QLatin1Char('=')) continue;
                    ++i;
                    while (i < text_.size() && isXmlWhitespace(text_.at(i))) ++i;
                    if (i >= text_.size() || (text_.at(i) != QLatin1Char('"') && text_.at(i) != QLatin1Char('\''))) continue;
                    const QChar quote = text_.at(i);
                    const qsizetype end = text_.indexOf(quote, i + 1);
                    if (end < 0) continue;
                    replacements.push_back({i + 1, end, escapeAttribute(property.value, quote)});
                    placed = true;
                }
            }
            if (!placed) return refused;
            continue;
        }
        if (newline) inserted += QLatin1Char('\n') + insertion_.childIndent;
        inserted += QStringLiteral("<%1:%2 xmlns:%1=\"%3\">%4</%1:%2>")
                        .arg(property.prefix, property.localName, property.namespaceUri, escapeText(property.value));
    }
    if (!inserted.isEmpty()) {
        if (insertion_.endTag < 0) return refused;
        if (insertion_.intoDescription) {
            const qsizetype at = newline ? insertion_.whitespaceBegin : insertion_.endTag;
            replacements.push_back({at, at, inserted});
        } else {
            const QString r = insertion_.rdfPrefix.isEmpty() ? QStringLiteral("rdf") : insertion_.rdfPrefix;
            const QString declaration =
                insertion_.rdfPrefix.isEmpty() ? QStringLiteral(" xmlns:rdf=\"%1\"").arg(kRdf) : QString();
            replacements.push_back({insertion_.endTag, insertion_.endTag,
                                    QStringLiteral("<%1:Description%2 %1:about=\"\">%3</%1:Description>").arg(r, declaration, inserted)});
        }
    }
    if (replacements.empty()) return bytes_;
    std::sort(replacements.begin(), replacements.end(), [](const Replacement& a, const Replacement& b) { return a.begin > b.begin; });
    for (std::size_t i = 1; i < replacements.size(); ++i) {
        if (replacements[i].end > replacements[i - 1].begin) return refused;   // two spans that overlap
    }
    QString text = text_;
    for (const Replacement& replacement : replacements)
        text.replace(replacement.begin, replacement.end - replacement.begin, replacement.text);
    QStringConverter::Encoding encoding = QStringConverter::Utf8;
    if (encoding_ == Encoding::Utf16BE) encoding = QStringConverter::Utf16BE;
    else if (encoding_ == Encoding::Utf16LE) encoding = QStringConverter::Utf16LE;
    QStringEncoder encoder(encoding, QStringConverter::Flag::Default);
    QByteArray out = encoder.encode(text);
    if (encoder.hasError()) return Error{ErrorCode::InvalidArgument, QLatin1String("error.xmp.invalidCharacter"), QString()};

    // READ BACK: every property written says its value, and every field what it said.
    const XmpPacket again = parse(out);
    if (!again.isParsed()) return refused;
    for (const SimpleProperty& property : properties) {
        if (again.simpleProperty(property.namespaceUri, property.localName) != std::optional<QString>(property.value)) return refused;
    }
    for (int f = 0; f < kXmpFieldCount; ++f) {
        if (again.value(static_cast<XmpField>(f)) != value(static_cast<XmpField>(f))) return refused;
    }
    return out;
}

// The packet's text with each of `properties` taken out, wherever it is written as text alone; none in another form.
std::optional<QString> XmpPacket::textWithoutSimple(const std::vector<std::pair<QString, QString>>& properties) const
{
    QString text = text_;
    for (const auto& [namespaceUri, localName] : properties) {
        // Every prefix bound to the namespace; each element or attribute of that name, taken out. Up to 16 rounds: a
        // packet that says a thing sixteen times is refused below rather than read for ever.
        for (int round = 0; round < 16; ++round) {
            const XmpPacket now = parse([&] {
                QStringEncoder encoder(encoding_ == Encoding::Utf8 ? QStringConverter::Utf8
                                       : encoding_ == Encoding::Utf16BE ? QStringConverter::Utf16BE : QStringConverter::Utf16LE);
                return QByteArray(encoder.encode(text));
            }());
            if (!now.simpleProperty(namespaceUri, localName)) break;
            bool removed = false;
            const QString declared = QStringLiteral("=\"%1\"").arg(namespaceUri);
            for (qsizetype at = text.indexOf(declared); at >= 0 && !removed; at = text.indexOf(declared, at + 1)) {
                const qsizetype colon = text.lastIndexOf(QLatin1String("xmlns:"), at);
                if (colon < 0) continue;
                const QString prefix = text.mid(colon + 6, at - colon - 6).trimmed();
                if (const std::optional<TextElement> element = textElement(text, prefix, localName)) {
                    // The element and the line it stood on, where it stood alone on one.
                    qsizetype from = element->start;
                    while (from > 0 && (text.at(from - 1) == QLatin1Char(' ') || text.at(from - 1) == QLatin1Char('\t'))) --from;
                    if (from > 0 && text.at(from - 1) == QLatin1Char('\n')) --from;
                    else from = element->start;
                    text.remove(from, element->end - from);
                    removed = true;
                    break;
                }
                const QString attribute = QStringLiteral("%1:%2").arg(prefix, localName);
                for (qsizetype a = text.indexOf(attribute); a > 0 && !removed; a = text.indexOf(attribute, a + 1)) {
                    if (!isXmlWhitespace(text.at(a - 1))) continue;
                    qsizetype i = a + attribute.size();
                    while (i < text.size() && isXmlWhitespace(text.at(i))) ++i;
                    if (i >= text.size() || text.at(i) != QLatin1Char('=')) continue;
                    ++i;
                    while (i < text.size() && isXmlWhitespace(text.at(i))) ++i;
                    if (i >= text.size() || (text.at(i) != QLatin1Char('"') && text.at(i) != QLatin1Char('\''))) continue;
                    const qsizetype end = text.indexOf(text.at(i), i + 1);
                    if (end < 0) continue;
                    qsizetype from = a;
                    while (from > 0 && isXmlWhitespace(text.at(from - 1))) --from;
                    text.remove(from, end + 1 - from);
                    removed = true;
                }
            }
            if (!removed) return std::nullopt;
        }
    }
    return text;
}

Result<QByteArray> XmpPacket::withoutSimpleProperties(const std::vector<std::pair<QString, QString>>& properties) const
{
    const Error refused{ErrorCode::Unsupported, QLatin1String("error.xmp.notEditable"), QStringLiteral("readBack")};
    if (state_ != State::Parsed)
        return Error{ErrorCode::Unsupported, QLatin1String("error.xmp.notEditable"), problem_ ? QString(problem_->messageKey) : QString()};
    const std::optional<QString> without = textWithoutSimple(properties);
    if (!without) return refused;
    const QString& text = *without;
    if (text == text_) return bytes_;
    QStringEncoder encoder(encoding_ == Encoding::Utf8 ? QStringConverter::Utf8
                           : encoding_ == Encoding::Utf16BE ? QStringConverter::Utf16BE : QStringConverter::Utf16LE);
    QByteArray out = encoder.encode(text);
    if (encoder.hasError()) return Error{ErrorCode::InvalidArgument, QLatin1String("error.xmp.invalidCharacter"), QString()};
    const XmpPacket again = parse(out);
    if (!again.isParsed()) return refused;
    for (const auto& [namespaceUri, localName] : properties)
        if (again.simpleProperty(namespaceUri, localName)) return refused;
    for (int f = 0; f < kXmpFieldCount; ++f) {
        if (again.value(static_cast<XmpField>(f)) != value(static_cast<XmpField>(f))) return refused;
    }
    return out;
}

std::vector<XmpPacket::PropertyValue> XmpPacket::propertyValues() const
{
    std::vector<PropertyValue> out;
    if (state_ != State::Parsed) return out;
    const qsizetype skip = (!text_.isEmpty() && text_.at(0) == QChar(0xFEFF)) ? 1 : 0;
    QXmlStreamReader xml(QStringView(text_).mid(skip).toString());
    xml.setNamespaceProcessing(true);
    xml.setEntityExpansionLimit(0);
    const auto rdf = [&xml](const char* name) { return xml.namespaceUri() == kRdf && xml.name() == QLatin1String(name); };
    // An element's text; false where it holds elements, or attributes that give it fields (all but `xml:lang`).
    const auto plainText = [&xml](QString& text) {
        bool plain = true;
        for (const QXmlStreamAttribute& attribute : xml.attributes()) {
            if (attribute.namespaceUri() == kXml) continue;
            if (attribute.namespaceUri() == kRdf && attribute.name() == QLatin1String("resource")) text = attribute.value().toString();
            else plain = false;
        }
        int depth = 1;
        while (depth > 0 && !xml.atEnd()) {
            const QXmlStreamReader::TokenType type = xml.readNext();
            if (type == QXmlStreamReader::StartElement) {
                ++depth;
                plain = false;
            } else if (type == QXmlStreamReader::EndElement) {
                --depth;
            } else if (type == QXmlStreamReader::Characters && depth == 1) {
                text += xml.text().toString();
            }
        }
        return plain;
    };
    const auto property = [&] {
        PropertyValue value{xml.namespaceUri().toString(), xml.name().toString(), ValueForm::Simple, true, {}};
        QString direct;
        bool fields = false;
        for (const QXmlStreamAttribute& attribute : xml.attributes()) {
            if (attribute.namespaceUri() == kXml) continue;
            if (attribute.namespaceUri() == kRdf && attribute.name() == QLatin1String("resource")) direct = attribute.value().toString();
            else fields = true;
        }
        int containers = 0;
        for (bool open = true; open && !xml.atEnd();) {
            const QXmlStreamReader::TokenType type = xml.readNext();
            if (type == QXmlStreamReader::EndElement) {
                open = false;
            } else if (type == QXmlStreamReader::Characters) {
                direct += xml.text().toString();
            } else if (type == QXmlStreamReader::StartElement) {
                ++containers;
                value.form = rdf("Bag") ? ValueForm::Bag : rdf("Seq") ? ValueForm::Seq : rdf("Alt") ? ValueForm::Alt : ValueForm::Other;
                if (value.form == ValueForm::Other) {
                    xml.skipCurrentElement();
                    continue;
                }
                for (bool inside = true; inside && !xml.atEnd();) {
                    const QXmlStreamReader::TokenType item = xml.readNext();
                    if (item == QXmlStreamReader::EndElement) inside = false;
                    if (item != QXmlStreamReader::StartElement) continue;
                    if (!rdf("li")) value.plain = false;
                    QString text;
                    if (!plainText(text)) value.plain = false;
                    value.items.push_back(text);
                }
            }
        }
        if (fields || containers > 1 || (containers == 1 && !direct.trimmed().isEmpty())) value.form = ValueForm::Other;
        if (value.form == ValueForm::Simple) value.items = {direct};
        if (value.form == ValueForm::Other) value.plain = false;
        out.push_back(std::move(value));
    };
    // `rdf:RDF`, each description under it, each property of one -- `properties`' walk.
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement || !rdf("RDF")) continue;
        while (!xml.atEnd() && xml.readNext() != QXmlStreamReader::EndElement) {
            if (!xml.isStartElement()) continue;
            if (!rdf("Description")) {
                xml.skipCurrentElement();
                continue;
            }
            for (const QXmlStreamAttribute& attribute : xml.attributes()) {
                const QString ns = attribute.namespaceUri().toString();
                if (ns.isEmpty() || ns == kRdf || ns == kXml) continue;
                out.push_back({ns, attribute.name().toString(), ValueForm::Simple, true, {attribute.value().toString()}});
            }
            while (!xml.atEnd() && xml.readNext() != QXmlStreamReader::EndElement)
                if (xml.isStartElement()) property();
        }
    }
    return out;
}

Result<QByteArray> XmpPacket::withSimpleAsList(const QString& namespaceUri, const QString& prefix, const QString& localName, ValueForm form) const
{
    const Error refused{ErrorCode::Unsupported, QLatin1String("error.xmp.notEditable"), QStringLiteral("readBack")};
    if (state_ != State::Parsed)
        return Error{ErrorCode::Unsupported, QLatin1String("error.xmp.notEditable"), problem_ ? QString(problem_->messageKey) : QString()};
    const std::optional<QString> said = simpleProperty(namespaceUri, localName);
    const char* list = form == ValueForm::Bag ? "Bag" : form == ValueForm::Seq ? "Seq" : form == ValueForm::Alt ? "Alt" : nullptr;
    if (!said || !writable(*said) || list == nullptr) return refused;
    const std::optional<QString> without = textWithoutSimple({{namespaceUri, localName}});
    if (!without) return refused;
    const auto encoded = [this](const QString& text) {
        QStringEncoder encoder(encoding_ == Encoding::Utf8 ? QStringConverter::Utf8
                               : encoding_ == Encoding::Utf16BE ? QStringConverter::Utf16BE : QStringConverter::Utf16LE);
        return QByteArray(encoder.encode(text));
    };
    const Insertion where = parse(encoded(*without)).insertion_;
    if (where.endTag < 0) return refused;
    QString xml = QStringLiteral("<%1:%2 xmlns:%1=\"%3\" xmlns:rdf=\"%4\"><rdf:%5><rdf:li%6>%7</rdf:li></rdf:%5></%1:%2>")
                      .arg(prefix, localName, namespaceUri, kRdf, QLatin1String(list),
                           form == ValueForm::Alt ? QStringLiteral(" xml:lang=\"x-default\"") : QString(), escapeText(*said));
    if (!where.intoDescription) xml = QStringLiteral("<rdf:Description xmlns:rdf=\"%1\" rdf:about=\"\">%2</rdf:Description>").arg(kRdf, xml);
    QString text = *without;
    text.insert(where.endTag, xml);
    const QByteArray out = encoded(text);

    // READ BACK.
    const XmpPacket again = parse(out);
    if (!again.isParsed()) return refused;
    int found = 0;
    for (const PropertyValue& value : again.propertyValues()) {
        if (value.namespaceUri != namespaceUri || value.localName != localName) continue;
        ++found;
        if (value.form != form || value.items != std::vector<QString>{*said}) return refused;
    }
    if (found != 1) return refused;
    for (int f = 0; f < kXmpFieldCount; ++f) {
        if (again.value(static_cast<XmpField>(f)) != value(static_cast<XmpField>(f))) return refused;
    }
    return out;
}

Result<QByteArray> XmpPacket::withSchemaDescribed(const SchemaDescription& schema) const
{
    const Error refused{ErrorCode::Unsupported, QLatin1String("error.xmp.notEditable"), QStringLiteral("readBack")};
    if (state_ != State::Parsed)
        return Error{ErrorCode::Unsupported, QLatin1String("error.xmp.notEditable"), problem_ ? QString(problem_->messageKey) : QString()};
    static const QString kExtension = QStringLiteral("http://www.aiim.org/pdfa/ns/extension/");

    // WHERE IT GOES: the end tag of the first `pdfaExtension:schemas`' `rdf:Bag`, or of `rdf:RDF`. An end tag is found from
    // where it ENDS, as `scan` finds it.
    const qsizetype skip = (!text_.isEmpty() && text_.at(0) == QChar(0xFEFF)) ? 1 : 0;
    QXmlStreamReader xml(QStringView(text_).mid(skip).toString());
    xml.setNamespaceProcessing(true);
    xml.setEntityExpansionLimit(0);
    int depth = 0;
    int rdfDepth = -1;
    int schemasDepth = -1;
    int bagDepth = -1;
    bool hasSchemas = false;
    qsizetype rdfEnd = -1;
    qsizetype bagEnd = -1;
    while (!xml.atEnd()) {
        const QXmlStreamReader::TokenType type = xml.readNext();
        const qsizetype end = skip + static_cast<qsizetype>(xml.characterOffset());
        if (type == QXmlStreamReader::StartElement) {
            ++depth;
            const bool selfClosing = end >= 2 && text_.at(end - 2) == QLatin1Char('/');
            if (rdfDepth < 0 && xml.namespaceUri() == kRdf && xml.name() == QLatin1String("RDF")) {
                rdfDepth = depth;
            } else if (!hasSchemas && xml.namespaceUri() == kExtension && xml.name() == QLatin1String("schemas")) {
                hasSchemas = true;
                schemasDepth = depth;
            } else if (schemasDepth > 0 && bagDepth < 0 && depth == schemasDepth + 1 && xml.namespaceUri() == kRdf
                       && xml.name() == QLatin1String("Bag") && !selfClosing) {
                bagDepth = depth;
            }
        } else if (type == QXmlStreamReader::EndElement) {
            if (depth == bagDepth && bagEnd < 0) bagEnd = text_.lastIndexOf(QLatin1String("</"), end - 1);
            if (depth == rdfDepth && rdfEnd < 0) rdfEnd = text_.lastIndexOf(QLatin1String("</"), end - 1);
            if (depth == schemasDepth) schemasDepth = -1;
            --depth;
        }
    }
    const qsizetype at = hasSchemas ? bagEnd : rdfEnd;
    if (at < 0) return refused;

    // THE ITEM, every prefix it uses declared on itself: PDF/A asks for these prefixes by name.
    QString properties;
    for (const SchemaDescription::Property& property : schema.properties) {
        for (const QString* part : {&property.name, &property.valueType, &property.category, &property.description})
            if (!writable(*part)) return Error{ErrorCode::InvalidArgument, QLatin1String("error.xmp.invalidCharacter"), property.name};
        properties += QStringLiteral("      <rdf:li rdf:parseType=\"Resource\">\n"
                                     "       <pdfaProperty:name>%1</pdfaProperty:name>\n"
                                     "       <pdfaProperty:valueType>%2</pdfaProperty:valueType>\n"
                                     "       <pdfaProperty:category>%3</pdfaProperty:category>\n"
                                     "       <pdfaProperty:description>%4</pdfaProperty:description>\n"
                                     "      </rdf:li>\n")
                          .arg(escapeText(property.name), escapeText(property.valueType), escapeText(property.category),
                               escapeText(property.description));
    }
    for (const QString* part : {&schema.title, &schema.namespaceUri, &schema.prefix})
        if (!writable(*part)) return Error{ErrorCode::InvalidArgument, QLatin1String("error.xmp.invalidCharacter"), schema.prefix};
    QString item = QStringLiteral("<rdf:li xmlns:rdf=\"%1\" xmlns:pdfaSchema=\"http://www.aiim.org/pdfa/ns/schema#\""
                                  " xmlns:pdfaProperty=\"http://www.aiim.org/pdfa/ns/property#\" rdf:parseType=\"Resource\">\n"
                                  "     <pdfaSchema:schema>%2</pdfaSchema:schema>\n"
                                  "     <pdfaSchema:namespaceURI>%3</pdfaSchema:namespaceURI>\n"
                                  "     <pdfaSchema:prefix>%4</pdfaSchema:prefix>\n"
                                  "     <pdfaSchema:property><rdf:Seq>\n")
                       .arg(kRdf, escapeText(schema.title), escapeText(schema.namespaceUri), escapeText(schema.prefix));
    item += properties + QStringLiteral("     </rdf:Seq></pdfaSchema:property>\n    </rdf:li>\n");
    if (!hasSchemas) {
        item = QStringLiteral("<rdf:Description xmlns:rdf=\"%1\" rdf:about=\"\" xmlns:pdfaExtension=\"%2\">\n"
                              "   <pdfaExtension:schemas><rdf:Bag>\n    ")
                   .arg(kRdf, kExtension)
               + item + QStringLiteral("   </rdf:Bag></pdfaExtension:schemas>\n  </rdf:Description>\n");
    }
    QString text = text_;
    text.insert(at, item);
    QStringEncoder encoder(encoding_ == Encoding::Utf8 ? QStringConverter::Utf8
                           : encoding_ == Encoding::Utf16BE ? QStringConverter::Utf16BE : QStringConverter::Utf16LE);
    const QByteArray out = encoder.encode(text);
    if (encoder.hasError()) return Error{ErrorCode::InvalidArgument, QLatin1String("error.xmp.invalidCharacter"), QString()};

    // READ BACK.
    const XmpPacket again = parse(out);
    if (!again.isParsed()) return refused;
    const std::vector<QString> described = again.describedNamespaces();
    if (std::find(described.begin(), described.end(), schema.namespaceUri) == described.end()) return refused;
    const std::vector<std::pair<QString, QString>> now = again.properties();
    for (const auto& property : this->properties())
        if (std::find(now.begin(), now.end(), property) == now.end()) return refused;
    for (int f = 0; f < kXmpFieldCount; ++f) {
        if (again.value(static_cast<XmpField>(f)) != value(static_cast<XmpField>(f))) return refused;
    }
    return out;
}

Result<QByteArray> XmpPacket::fresh(const std::vector<std::pair<XmpField, QString>>& values)
{
    // The wrapper: `begin` is U+FEFF, and no `bytes` or `encoding` attribute (ISO 19005-1 6.7.5); `end="w"`, writable.
    const QByteArray empty = QByteArrayLiteral(
        "<?xpacket begin=\"\xEF\xBB\xBF\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
        "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
        " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
        "  <rdf:Description rdf:about=\"\"\n"
        "    xmlns:dc=\"http://purl.org/dc/elements/1.1/\"\n"
        "    xmlns:pdf=\"http://ns.adobe.com/pdf/1.3/\"\n"
        "    xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\">\n"
        "  </rdf:Description>\n"
        " </rdf:RDF>\n"
        "</x:xmpmeta>\n"
        "<?xpacket end=\"w\"?>");
    const XmpPacket packet = parse(empty);
    if (!packet.isParsed()) return Error{ErrorCode::Corrupted, QLatin1String("error.xmp.notEditable"), QStringLiteral("fresh")};
    return packet.withValues(values);
}

} // namespace rawpage::core
