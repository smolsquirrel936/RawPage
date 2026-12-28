// pdf/ops/ConformanceChecker -- implementation. Stage 8 T10, D8-18. The header says what each rule reads; the table is
// `pdf/ops/ConformanceRules.def`.

#include "pdf/ops/ConformanceChecker.h"

#include "core/doc/Metadata.h"
#include "core/doc/XmpPacket.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/ops/ContentWalker.h"
#include "pdf/ops/EmbeddedFileReader.h"
#include "pdf/ops/FontSubsetter.h"
#include "pdf/ops/MetadataOps.h"
#include "pdf/ops/PageOps.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>

namespace rawpage::pdf::ops {
namespace {

using core::ConformanceTarget;
using cos::CosObject;

constexpr unsigned A1 = core::conformanceTargetBit(ConformanceTarget::PdfA1b);
constexpr unsigned A2 = core::conformanceTargetBit(ConformanceTarget::PdfA2b);
constexpr unsigned A3 = core::conformanceTargetBit(ConformanceTarget::PdfA3b);
constexpr unsigned X1 = core::conformanceTargetBit(ConformanceTarget::PdfX1a);
constexpr unsigned X4 = core::conformanceTargetBit(ConformanceTarget::PdfX4);
constexpr unsigned AALL = A1 | A2 | A3;
constexpr unsigned XALL = X1 | X4;

const QString kPdfaId = QStringLiteral("http://www.aiim.org/pdfa/ns/id/");
const QString kPdfxId = QStringLiteral("http://www.npes.org/pdfx/ns/id/");
const QString kPdf = QStringLiteral("http://ns.adobe.com/pdf/1.3/");
const QString kXmpMM = QStringLiteral("http://ns.adobe.com/xap/1.0/mm/");

QString text(std::string_view value) { return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())); }

bool isDevice(const std::string& family)
{
    return family == "DeviceRGB" || family == "DeviceCMYK" || family == "DeviceGray";
}

bool knownIntent(const std::string& name)
{
    return name == "RelativeColorimetric" || name == "AbsoluteColorimetric" || name == "Perceptual" || name == "Saturation";
}

// ISO 19005-1 6.5.2: PDF 1.4's annotation types, but FileAttachment, Sound and Movie.
const std::set<std::string>& partOneAnnotations()
{
    // Stage 8 guide I-49: PDF 1.4's types -- not Polygon and PolyLine, which PDF 1.5 added and veraPDF refuses in part 1.
    static const std::set<std::string> types{"Text", "Link", "FreeText", "Line", "Square", "Circle", "Highlight", "Underline",
                                             "Squiggly", "StrikeOut", "Stamp", "Ink", "Popup", "Widget", "PrinterMark", "TrapNet"};
    return types;
}
// ISO 19005-2 6.3.1: ISO 32000-1's Table 169, but 3D, Sound, Screen and Movie.
const std::set<std::string>& partTwoAnnotations()
{
    static const std::set<std::string> types{"Text", "Link", "FreeText", "Line", "Square", "Circle", "Polygon", "PolyLine",
                                             "Highlight", "Underline", "Squiggly", "StrikeOut", "Stamp", "Caret", "Ink",
                                             "Popup", "FileAttachment", "Widget", "PrinterMark", "TrapNet", "Watermark",
                                             "Redact"};
    return types;
}

// The schemas XMP itself defines, which a PDF/A packet may use without describing them (ISO 19005-1 6.7.8: those of
// the XMP Specification of 2004; -2 6.6.2.3: of 2005 -- the same namespaces), PDF/A's own identification and
// extension schemas, and the structures and qualifiers their values are written with.
const std::set<QString>& predefinedSchemas()
{
    static const std::set<QString> namespaces{
        QStringLiteral("http://purl.org/dc/elements/1.1/"), QStringLiteral("http://ns.adobe.com/xap/1.0/"),
        QStringLiteral("http://ns.adobe.com/xap/1.0/rights/"), QStringLiteral("http://ns.adobe.com/xap/1.0/mm/"),
        QStringLiteral("http://ns.adobe.com/xap/1.0/bj/"), QStringLiteral("http://ns.adobe.com/xap/1.0/t/pg/"),
        QStringLiteral("http://ns.adobe.com/xmp/1.0/DynamicMedia/"), QStringLiteral("http://ns.adobe.com/pdf/1.3/"),
        QStringLiteral("http://ns.adobe.com/photoshop/1.0/"), QStringLiteral("http://ns.adobe.com/camera-raw-settings/1.0/"),
        QStringLiteral("http://ns.adobe.com/exif/1.0/"), QStringLiteral("http://ns.adobe.com/exif/1.0/aux/"),
        QStringLiteral("http://ns.adobe.com/tiff/1.0/"), QStringLiteral("http://www.aiim.org/pdfa/ns/id/"),
        QStringLiteral("http://www.aiim.org/pdfa/ns/extension/"), QStringLiteral("http://ns.adobe.com/xmp/Identifier/qual/1.0/"),
    };
    return namespaces;
}

// Stage 8 guide I-26: the PROPERTIES of the predefined schemas a conforming copy meets -- those every part admits, and
// those XMP 2005 added, which parts 2 and 3 admit (ISO 19005-2 6.6.2.3 names XMP 2005; -1 6.7.8, XMP 2004). A schema
// predefined and not listed here is read by namespace alone, a bound the `xmpSchemas` row keeps saying.
struct ListedSchema {
    std::set<QString> everyPart;
    std::set<QString> laterParts;
};
const std::map<QString, ListedSchema>& predefinedProperties()
{
    const auto names = [](std::initializer_list<const char*> list) {
        std::set<QString> out;
        for (const char* one : list) out.insert(QLatin1String(one));
        return out;
    };
    static const std::map<QString, ListedSchema> schemas{
        {QStringLiteral("http://purl.org/dc/elements/1.1/"),
         {names({"contributor", "coverage", "creator", "date", "description", "format", "identifier", "language", "publisher",
                 "relation", "rights", "source", "subject", "title", "type"}), {}}},
        {QStringLiteral("http://ns.adobe.com/xap/1.0/"),
         {names({"Advisory", "BaseURL", "CreateDate", "CreatorTool", "Identifier", "MetadataDate", "ModifyDate", "Nickname",
                 "Thumbnails"}),
          names({"Label", "Rating"})}},
        {QStringLiteral("http://ns.adobe.com/xap/1.0/rights/"), {names({"Certificate", "Marked", "Owner", "UsageTerms", "WebStatement"}), {}}},
        {QStringLiteral("http://ns.adobe.com/xap/1.0/mm/"),
         {names({"DerivedFrom", "DocumentID", "History", "ManagedFrom", "Manager", "ManageTo", "ManageUI", "ManagerVariant",
                 "RenditionClass", "RenditionParams", "VersionID", "Versions", "LastURL", "RenditionOf", "SaveID"}),
          names({"InstanceID"})}},
        {QStringLiteral("http://ns.adobe.com/pdf/1.3/"), {names({"Keywords", "PDFVersion", "Producer"}), {}}},
        {QStringLiteral("http://www.aiim.org/pdfa/ns/id/"), {names({"part", "conformance", "amd"}), {}}},
    };
    return schemas;
}

// Stage 8 guide I-45: HOW each listed property's value is written, and of what -- measured against veraPDF 1.30.4 on
// 2026-12-22, every property in six forms with six values at 1b and 2b. A date is held to XMP's own grammar, which is
// stricter than veraPDF (it takes `1`, and nothing at all).
enum class ValueType { Text, Date, Integer, Boolean, MimeType, Fields };
struct ValueShape {
    core::XmpPacket::ValueForm form;
    ValueType type;
};
const std::map<std::pair<QString, QString>, ValueShape>& valueShapes()
{
    using Form = core::XmpPacket::ValueForm;
    static const std::map<std::pair<QString, QString>, ValueShape> shapes = [] {
        std::map<std::pair<QString, QString>, ValueShape> out;
        const auto put = [&out](const char* ns, Form form, ValueType type, std::initializer_list<const char*> names) {
            for (const char* name : names) out[{QLatin1String(ns), QLatin1String(name)}] = {form, type};
        };
        const char* dc = "http://purl.org/dc/elements/1.1/";
        put(dc, Form::Bag, ValueType::Text, {"contributor", "language", "publisher", "relation", "subject", "type"});
        put(dc, Form::Seq, ValueType::Text, {"creator"});
        put(dc, Form::Seq, ValueType::Date, {"date"});
        put(dc, Form::Alt, ValueType::Text, {"description", "rights", "title"});
        put(dc, Form::Simple, ValueType::Text, {"coverage", "identifier", "source"});
        put(dc, Form::Simple, ValueType::MimeType, {"format"});
        const char* xmp = "http://ns.adobe.com/xap/1.0/";
        put(xmp, Form::Bag, ValueType::Text, {"Advisory", "Identifier"});
        put(xmp, Form::Simple, ValueType::Text, {"BaseURL", "CreatorTool", "Label", "Nickname"});
        put(xmp, Form::Simple, ValueType::Date, {"CreateDate", "MetadataDate", "ModifyDate"});
        put(xmp, Form::Simple, ValueType::Integer, {"Rating"});
        put(xmp, Form::Alt, ValueType::Fields, {"Thumbnails"});
        const char* rights = "http://ns.adobe.com/xap/1.0/rights/";
        put(rights, Form::Simple, ValueType::Text, {"Certificate", "WebStatement"});
        put(rights, Form::Simple, ValueType::Boolean, {"Marked"});
        put(rights, Form::Bag, ValueType::Text, {"Owner"});
        put(rights, Form::Alt, ValueType::Text, {"UsageTerms"});
        put("http://ns.adobe.com/pdf/1.3/", Form::Simple, ValueType::Text, {"Keywords", "PDFVersion", "Producer"});
        const char* mm = "http://ns.adobe.com/xap/1.0/mm/";
        put(mm, Form::Simple, ValueType::Text, {"DocumentID", "InstanceID", "LastURL", "ManageTo", "ManageUI", "Manager",
                                                "ManagerVariant", "RenditionClass", "RenditionParams", "VersionID"});
        put(mm, Form::Simple, ValueType::Integer, {"SaveID"});
        put(mm, Form::Seq, ValueType::Fields, {"History", "Versions"});
        put(mm, Form::Other, ValueType::Fields, {"DerivedFrom", "ManagedFrom", "RenditionOf"});
        return out;
    }();
    return shapes;
}

// The JP2 file's boxes (ISO 15444-1 Annex I), each as its type and its contents; nothing past a box that does not fit.
std::vector<std::pair<std::string, std::string_view>> boxes(std::string_view data)
{
    std::vector<std::pair<std::string, std::string_view>> out;
    std::size_t at = 0;
    const auto u32 = [&data](std::size_t i) {
        return (static_cast<unsigned long long>(static_cast<unsigned char>(data[i])) << 24) | (static_cast<unsigned char>(data[i + 1]) << 16)
               | (static_cast<unsigned char>(data[i + 2]) << 8) | static_cast<unsigned char>(data[i + 3]);
    };
    while (at + 8 <= data.size() && out.size() < 1024) {
        unsigned long long length = u32(at);
        std::size_t header = 8;
        if (length == 1) {
            if (at + 16 > data.size()) break;
            length = (u32(at + 8) << 32) | u32(at + 12);
            header = 16;
        } else if (length == 0) {
            length = data.size() - at;
        }
        if (length < header || length > data.size() - at) break;
        out.emplace_back(std::string(data.substr(at + 4, 4)), data.substr(at + header, static_cast<std::size_t>(length) - header));
        at += static_cast<std::size_t>(length);
    }
    return out;
}

// The targets an action of type `kind` (`named`: a named action's `/N`) breaks: ISO 19005-1 6.6.1, -2 6.5.1.
// AN ALLOWLIST, as veraPDF 1.30.4 reads both clauses (Stage 9 guide I-02, measured 2026-12-28 on one-action probes of
// `good-a1b.pdf`): GoTo, GoToR, GoToE, Thread, URI, Named and SubmitForm are admitted in every part, and every other
// type -- Rendition, SetOCGState, Trans and GoTo3DView in part 1 too, a type nobody defines, an action with no `/S` --
// is refused in every part. Until then those four were refused in parts 2 and 3 alone, and the rest admitted.
unsigned forbiddenBy(const std::string& kind, const std::string& named)
{
    static const std::set<std::string> admitted{"GoTo", "GoToR", "GoToE", "Thread", "URI", "Named", "SubmitForm"};
    if (admitted.count(kind) == 0) return AALL;
    if (kind == "Named" && named != "NextPage" && named != "PrevPage" && named != "FirstPage" && named != "LastPage")
        return AALL;
    return 0;
}

const std::vector<ConformanceRuleRow>& ruleRows()
{
    static const std::vector<ConformanceRuleRow> rows{
#define RAWPAGE_CONFORMANCE_RULE(Enumerator, Id, Targets, ClauseA1, ClauseA23, Key) \
    {ConformanceRule::Enumerator, Id, Targets, ClauseA1, ClauseA23, Key},
#include "pdf/ops/ConformanceRules.def"
#undef RAWPAGE_CONFORMANCE_RULE
    };
    return rows;
}

const std::vector<ConformanceRuleRow>& uncheckedRows()
{
    static const std::vector<ConformanceRuleRow> rows{
#define RAWPAGE_CONFORMANCE_UNCHECKED(Enumerator, Id, Targets, ClauseA1, ClauseA23, Key) \
    {ConformanceRule::FileHeader, Id, Targets, ClauseA1, ClauseA23, Key},
#include "pdf/ops/ConformanceRules.def"
#undef RAWPAGE_CONFORMANCE_UNCHECKED
    };
    return rows;
}

// ---------------------------------------------------------------------------------------------
// One check
// ---------------------------------------------------------------------------------------------

class Check {
public:
    Check(std::string_view file, cos::XrefTable& table, bool repaired) : file_(file), table_(table), repaired_(repaired) {}
    core::Result<core::ConformanceReports> run();

private:
    struct Found {
        ConformanceRule rule;
        unsigned targets = 0;
        long long object = -1;
        int page = -1;
        std::optional<core::PdfRect> box;
        QString context;
    };
    struct Intent {
        long long object = -1;
        std::string kind;              // `/S`
        long long profile = -1;        // `/DestOutputProfile`'s object, -1 for none
        long long components = 0;      // its `/N`
        bool identified = false;       // `/OutputConditionIdentifier`
        bool registered = false;       // `/RegistryName`
    };

    void add(ConformanceRule rule, unsigned targets, long long object, QString context = {}, std::optional<int> page = {},
             std::optional<core::PdfRect> box = {});
    const CosObject* fetch(long long number);
    const CosObject* resolve(const CosObject& value) { return value.isReference() ? fetch(value.reference().number) : &value; }
    // A name entry through a reference: pdfTeX writes an included figure's `/BaseFont` as `400 0 R` (guide I-50).
    std::string nameIn(const CosObject& dictionary, std::string_view key)
    {
        const CosObject* value = resolve(dictionary.get(key));
        return value != nullptr && value->isName() ? value->text() : std::string();
    }
    // A field's `/FT`, read up its `/Parent`s, where it is inherited from (ISO 32000-1 12.7.3.1); empty for none.
    std::string fieldType(const CosObject& field)
    {
        const CosObject* at = &field;
        for (int depth = 0; at != nullptr && at->isDictionary() && depth < 32; ++depth) {
            if (std::string type = nameIn(*at, "FT"); !type.empty()) return type;
            at = resolve(at->get("Parent"));
        }
        return {};
    }
    // The object a value is, or the holder's where it is written inside it.
    static long long numberOr(const CosObject& value, long long holder) { return value.isReference() ? value.reference().number : holder; }
    void references(const CosObject& value, std::vector<long long>& out, int depth) const;
    std::optional<std::string> decoded(long long number);

    void reach();
    void structure();
    void associate();
    void objects();
    void written(long long holder, const CosObject& value, int depth, bool inAf);
    void embeddedFile(long long number, const CosObject& spec, bool associated);
    void graphicsStates(long long holder, const CosObject& resources);
    void intents();
    void catalog();
    void optionalContent(const CosObject& catalog);
    void pageResources();
    void walked();
    void fonts();
    void widths(long long object, const CosObject& font, const CosObject& descriptor, const FontUse& use);
    void charSet(long long object, const CosObject& font, const CosObject& descriptor);
    void annotations();
    void actions();
    void action(const CosObject& value, long long holder, int depth, std::set<long long>& seen);
    void metadata();
    std::optional<core::PdfRect> imageBox(long long object, int page) const;

    std::string_view file_;
    cos::XrefTable& table_;
    bool repaired_ = false;
    std::map<long long, std::optional<CosObject>> cache_;
    std::set<long long> reachable_;
    std::set<long long> associated_;   // file specifications an `/AF` array lists
    std::map<long long, int> firstPage_;
    std::vector<long long> pages_;
    long long root_ = -1;
    ContentUse use_;
    std::vector<Intent> intents_;
    MetadataOps::Reading reading_;
    std::map<std::tuple<int, long long, QString>, std::size_t> index_;
    std::vector<Found> found_;
};

void Check::add(ConformanceRule rule, unsigned targets, long long object, QString context, std::optional<int> page,
                std::optional<core::PdfRect> box)
{
    targets &= ConformanceChecker::row(rule).targets;
    if (targets == 0) return;
    const auto key = std::make_tuple(static_cast<int>(rule), object, context);
    if (const auto known = index_.find(key); known != index_.end()) {
        found_[known->second].targets |= targets;
        return;
    }
    Found one{rule, targets, object, -1, std::move(box), std::move(context)};
    if (page) one.page = *page;
    else if (const auto first = firstPage_.find(object); first != firstPage_.end()) one.page = first->second;
    index_.emplace(key, found_.size());
    found_.push_back(std::move(one));
}

const CosObject* Check::fetch(long long number)
{
    if (const auto known = cache_.find(number); known != cache_.end()) return known->second ? &*known->second : nullptr;
    std::optional<CosObject> value;
    if (auto fetched = table_.fetch(number)) value = std::move(fetched).value().object;
    auto& slot = cache_[number];
    slot = std::move(value);
    return slot ? &*slot : nullptr;
}

void Check::references(const CosObject& value, std::vector<long long>& out, int depth) const
{
    if (depth > 64) return;
    if (value.isReference()) {
        out.push_back(value.reference().number);
    } else if (value.isArray()) {
        for (const CosObject& item : value.items()) references(item, out, depth + 1);
    } else if (value.isDictionary()) {
        for (const CosObject::Entry& entry : value.entries()) references(entry.value, out, depth + 1);
    }
}

std::optional<std::string> Check::decoded(long long number)
{
    const CosObject* stream = fetch(number);
    if (stream == nullptr || !stream->isStream()) return std::nullopt;
    auto bytes = cos::decodeStream(*stream, table_.sourceOf(number));
    if (!bytes) return std::nullopt;
    return std::string(reinterpret_cast<const char*>(bytes.value().data()), bytes.value().size());
}

// What the trailer reaches, and the first page that reaches each object -- not through another page, the page tree,
// the catalog, a `/Parent` or a `/P`, which point back rather than own.
void Check::reach()
{
    const CosObject& trailer = table_.trailer();
    if (const CosObject* root = trailer.find("Root"); root != nullptr && root->isReference()) root_ = root->reference().number;
    std::deque<long long> queue;
    for (const char* key : {"Root", "Info"}) {
        if (const CosObject* value = trailer.find(key); value != nullptr && value->isReference()) queue.push_back(value->reference().number);
    }
    while (!queue.empty()) {
        const long long number = queue.front();
        queue.pop_front();
        if (!reachable_.insert(number).second) continue;
        const CosObject* value = fetch(number);
        if (value == nullptr) continue;
        std::vector<long long> next;
        references(*value, next, 0);
        for (const long long n : next) {
            if (reachable_.count(n) == 0) queue.push_back(n);
        }
    }

    const auto isTreeNode = [this](long long number) {
        const CosObject* value = fetch(number);
        if (value == nullptr || !value->isDictionary()) return false;
        const CosObject& type = value->get("Type");
        return number == root_ || (type.isName() && (type.text() == "Page" || type.text() == "Pages"));
    };
    for (std::size_t index = 0; index < pages_.size(); ++index) {
        std::deque<long long> pending{pages_[index]};
        while (!pending.empty()) {
            const long long number = pending.front();
            pending.pop_front();
            if (firstPage_.count(number) != 0) continue;
            if (number != pages_[index] && isTreeNode(number)) continue;
            firstPage_.emplace(number, static_cast<int>(index));
            const CosObject* value = fetch(number);
            if (value == nullptr || !value->isDictionary()) {
                if (value != nullptr && value->isArray()) {
                    std::vector<long long> next;
                    references(*value, next, 0);
                    for (const long long n : next) pending.push_back(n);
                }
                continue;
            }
            for (const CosObject::Entry& entry : value->entries()) {
                if (entry.key == "Parent" || entry.key == "P") continue;
                std::vector<long long> next;
                references(entry.value, next, 0);
                for (const long long n : next) pending.push_back(n);
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------
// The file, the trailer, the packing
// ---------------------------------------------------------------------------------------------

void Check::structure()
{
    // The header at offset 0, and its comment: `%` and at least four bytes above 127 (ISO 19005-1 6.1.2).
    const bool header = file_.size() >= 9 && file_.substr(0, 7) == "%PDF-1." && file_[7] >= '0' && file_[7] <= '7'
                        && (file_[8] == '\n' || file_[8] == '\r');
    if (!header) {
        add(ConformanceRule::FileHeader, AALL, -1, QStringLiteral("header"));
    } else {
        std::size_t at = 9;
        if (file_[8] == '\r' && at < file_.size() && file_[at] == '\n') ++at;
        bool comment = at + 5 <= file_.size() && file_[at] == '%';
        for (std::size_t i = 1; comment && i <= 4; ++i) comment = static_cast<unsigned char>(file_[at + i]) > 127;
        if (!comment) add(ConformanceRule::FileHeader, AALL, -1, QStringLiteral("comment"));
    }

    // Nothing after the last `%%EOF` but one end-of-line marker (6.1.3).
    const std::size_t eof = file_.rfind("%%EOF");
    if (eof == std::string_view::npos) {
        add(ConformanceRule::AfterEof, AALL, -1, QStringLiteral("none"));
    } else {
        const std::string_view after = file_.substr(eof + 5);
        if (!(after.empty() || after == "\n" || after == "\r" || after == "\r\n"))
            add(ConformanceRule::AfterEof, AALL, -1, QString::number(static_cast<qulonglong>(after.size())));
    }

    // The trailer's `/ID`: two strings (6.1.3).
    const CosObject& id = table_.trailer().get("ID");
    if (!id.isArray() || id.items().size() != 2 || !id.items()[0].isString() || !id.items()[1].isString())
        add(ConformanceRule::TrailerId, AALL | XALL, -1);

    // Object streams and cross-reference streams: PDF 1.5's, which part 1 and X-1a, both of PDF 1.4, do not have.
    long long packedIn = -1;
    for (const auto& [number, entry] : table_.entries()) {
        if (entry.type == cos::XrefEntryType::InObjectStream && reachable_.count(number) != 0) {
            packedIn = entry.field2;
            break;
        }
    }
    bool streamed = false;
    for (const cos::XrefSection& section : table_.sections()) streamed = streamed || section.isStream;
    if (packedIn >= 0 || streamed) add(ConformanceRule::ObjectStreams, A1 | X1, packedIn, {}, -1);
}

// ---------------------------------------------------------------------------------------------
// Every object the trailer reaches
// ---------------------------------------------------------------------------------------------

void Check::objects()
{
    for (const long long number : reachable_) {
        const CosObject* value = fetch(number);
        if (value == nullptr || !value->isDictionary()) continue;
        if (value->isStream()) {
            for (const char* key : {"F", "FFilter", "FDecodeParms"}) {
                if (value->has(key)) {
                    add(ConformanceRule::StreamExternal, AALL, number, text(key));
                    break;
                }
            }
            const CosObject* filter = resolve(value->get("Filter"));
            bool lzw = filter != nullptr && filter->isName() && filter->text() == "LZWDecode";
            if (filter != nullptr && filter->isArray()) {
                for (const CosObject& item : filter->items()) lzw = lzw || (item.isName() && item.text() == "LZWDecode");
            }
            if (lzw) add(ConformanceRule::Lzw, AALL, number);

            const std::string subtype = value->get("Subtype").isName() ? value->get("Subtype").text() : std::string();
            if (subtype == "Image") {
                if (resolve(value->get("Interpolate")) != nullptr && resolve(value->get("Interpolate"))->booleanValue())
                    add(ConformanceRule::ImageInterpolate, AALL, number, {}, {}, imageBox(number, -1));
                if (value->has("Alternates")) add(ConformanceRule::ImageAlternates, AALL, number, {}, {}, imageBox(number, -1));
                bool jpx = filter != nullptr && filter->isName() && filter->text() == "JPXDecode";
                if (filter != nullptr && filter->isArray())
                    for (const CosObject& item : filter->items()) jpx = jpx || (item.isName() && item.text() == "JPXDecode");
                if (jpx) {
                    add(ConformanceRule::Jpx, A1, number, QStringLiteral("JPXDecode"), {}, imageBox(number, -1));
                    // Parts 2 and 3: the data itself, read as the JP2 file it must be -- through no filter but its own.
                    const QString fault = filter->isName() ? ConformanceChecker::jpxFault(value->rawStreamData(table_.sourceOf(number)))
                                                           : QStringLiteral("filters");
                    if (!fault.isEmpty()) add(ConformanceRule::Jpx, A2 | A3, number, fault, {}, imageBox(number, -1));
                }
                const CosObject& intent = value->get("Intent");
                if (intent.isName() && !knownIntent(intent.text())) add(ConformanceRule::RenderingIntent, AALL, number, text(intent.text()));
            } else if (subtype == "PS") {
                add(ConformanceRule::PostScript, AALL | XALL, number, QStringLiteral("PS"));
            } else if (subtype == "Form") {
                const CosObject& second = value->get("Subtype2");
                if ((second.isName() && second.text() == "PS") || value->has("PS"))
                    add(ConformanceRule::PostScript, AALL | XALL, number, QStringLiteral("Form"));
            }
        }
        written(number, *value, 0, false);
    }
}

// Every file specification an `/AF` array lists by reference, wherever the array is (guide I-26: ISO 19005-3 6.8
// wants each embedded file associated with the document or a part of it). One written inside the array is seen there.
void Check::associate()
{
    std::vector<const CosObject*> pending;
    for (const long long number : reachable_) {
        if (const CosObject* value = fetch(number)) pending.push_back(value);
    }
    std::size_t visited = 0;
    while (!pending.empty() && ++visited < 1'000'000) {
        const CosObject* value = pending.back();
        pending.pop_back();
        if (value->isArray()) {
            for (const CosObject& item : value->items())
                if (item.isArray() || item.isDictionary()) pending.push_back(&item);
            continue;
        }
        if (!value->isDictionary()) continue;
        for (const CosObject::Entry& entry : value->entries()) {
            if (entry.key == "AF") {
                const CosObject* list = resolve(entry.value);
                if (list != nullptr && list->isArray())
                    for (const CosObject& item : list->items())
                        if (item.isReference()) associated_.insert(item.reference().number);
            } else if (entry.value.isArray() || entry.value.isDictionary()) {
                pending.push_back(&entry.value);
            }
        }
    }
}

// What is written INSIDE an object, not as one of its own: a page's `/Resources << /ExtGState << ... >> >>`, a file
// specification in an `/AF` array. Direct values only -- a reference is an object `objects` visits for itself. `inAf`:
// the value is written in an `/AF` array; at depth 0 it is the object `holder` itself.
void Check::written(long long holder, const CosObject& value, int depth, bool inAf)
{
    if (depth > 32) return;
    if (value.isArray()) {
        for (const CosObject& item : value.items()) written(holder, item, depth + 1, inAf);
        return;
    }
    if (!value.isDictionary()) return;
    if (value.has("EF")) embeddedFile(holder, value, inAf || (depth == 0 && associated_.count(holder) != 0));
    if (const CosObject* states = resolve(value.get("ExtGState")); states != nullptr && states->isDictionary())
        graphicsStates(numberOr(value.get("ExtGState"), holder), *states);
    for (const CosObject::Entry& entry : value.entries()) written(holder, entry.value, depth + 1, entry.key == "AF");
}

void Check::graphicsStates(long long holder, const CosObject& resources)
{
    for (const CosObject::Entry& entry : resources.entries()) {
        const CosObject* state = resolve(entry.value);
        if (state == nullptr || !state->isDictionary()) continue;
        const long long object = numberOr(entry.value, holder);
        const CosObject& second = state->get("TR2");
        if (state->has("TR")) add(ConformanceRule::TransferFunction, AALL, object, QStringLiteral("TR"));
        else if (state->has("TR2") && !(second.isName() && second.text() == "Default"))
            add(ConformanceRule::TransferFunction, AALL, object, QStringLiteral("TR2"));
        const CosObject& intent = state->get("RI");
        if (intent.isName() && !knownIntent(intent.text())) add(ConformanceRule::RenderingIntent, AALL, object, text(intent.text()));
    }
}

// A file specification with an embedded file: none in part 1; a PDF/A-1 or -2 in part 2, by its own claim; named and
// related in part 3, and listed by some `/AF` array (ISO 19005-1 6.1.11; -2 and -3 6.8).
void Check::embeddedFile(long long number, const CosObject& spec, bool associated)
{
    add(ConformanceRule::EmbeddedFile, A1, number);

    const CosObject* files = resolve(spec.get("EF"));
    long long stream = -1;
    if (files != nullptr && files->isDictionary()) {
        for (const char* key : {"UF", "F"}) {
            if (const CosObject* value = files->find(key); value != nullptr && value->isReference()) {
                stream = value->reference().number;
                break;
            }
        }
    }
    bool pdfa = false;
    if (const std::optional<std::string> bytes = stream >= 0 ? decoded(stream) : std::nullopt; bytes && bytes->rfind("%PDF-", 0) == 0) {
        if (auto opened = cos::openWithRepair(*bytes)) {
            const MetadataOps::Reading inner = MetadataOps::read(opened.value().table);
            const std::optional<QString> part = inner.metadata.xmp.simpleProperty(kPdfaId, QStringLiteral("part"));
            pdfa = part && (*part == QLatin1String("1") || *part == QLatin1String("2"));
        }
    }
    if (!pdfa) add(ConformanceRule::EmbeddedFileNotPdfA, A2, number);

    QString missing;
    if (!spec.get("AFRelationship").isName()) missing = QStringLiteral("AFRelationship");
    else if (!spec.has("F")) missing = QStringLiteral("F");
    else if (!spec.has("UF")) missing = QStringLiteral("UF");
    else if (const CosObject* data = stream >= 0 ? fetch(stream) : nullptr; data == nullptr || !data->get("Subtype").isName())
        missing = QStringLiteral("Subtype");
    else if (!associated)
        missing = QStringLiteral("AF");
    if (!missing.isEmpty()) add(ConformanceRule::EmbeddedFileRelation, A3, number, missing);
}

// ---------------------------------------------------------------------------------------------
// The catalog and its output intents
// ---------------------------------------------------------------------------------------------

void Check::intents()
{
    const CosObject* catalog = root_ >= 0 ? fetch(root_) : nullptr;
    const CosObject* list = catalog != nullptr ? resolve(catalog->get("OutputIntents")) : nullptr;
    if (list == nullptr || !list->isArray()) return;
    for (const CosObject& item : list->items()) {
        const CosObject* intent = resolve(item);
        if (intent == nullptr || !intent->isDictionary()) continue;
        Intent one;
        one.object = numberOr(item, root_);
        one.kind = intent->get("S").isName() ? intent->get("S").text() : std::string();
        if (const CosObject* profile = intent->find("DestOutputProfile"); profile != nullptr && profile->isReference()) {
            const CosObject* stream = fetch(profile->reference().number);
            if (stream != nullptr && stream->isStream()) {
                one.profile = profile->reference().number;
                one.components = resolve(stream->get("N")) != nullptr ? resolve(stream->get("N"))->integerValue() : 0;
            }
        }
        one.identified = intent->get("OutputConditionIdentifier").isString();
        one.registered = intent->get("RegistryName").isString();
        intents_.push_back(one);
    }
    // Every intent with a profile names the SAME one (ISO 19005-1 6.2.2, -2 6.2.3).
    long long first = -1;
    for (const Intent& intent : intents_) {
        if (intent.profile < 0) continue;
        if (first < 0) first = intent.profile;
        else if (intent.profile != first) add(ConformanceRule::OutputIntentsDiffer, AALL, intent.object, {}, -1);
    }
}

void Check::catalog()
{
    const CosObject* catalog = root_ >= 0 ? fetch(root_) : nullptr;
    if (catalog == nullptr || !catalog->isDictionary()) return;
    if (catalog->has("OCProperties")) add(ConformanceRule::OptionalContent, A1 | X1, root_, {}, -1);
    optionalContent(*catalog);
    if (catalog->has("AA")) add(ConformanceRule::AdditionalActions, AALL, root_, QStringLiteral("Catalog"), -1);
    if (const CosObject* form = resolve(catalog->get("AcroForm")); form != nullptr && form->isDictionary()) {
        const CosObject* need = resolve(form->get("NeedAppearances"));
        if (need != nullptr && need->booleanValue()) add(ConformanceRule::NeedAppearances, AALL, numberOr(catalog->get("AcroForm"), root_), {}, -1);
        // Stage 9 guide I-02: parts 2 and 3 admit no XFA beside the form (ISO 19005-2 6.4.2).
        if (form->has("XFA")) add(ConformanceRule::Xfa, A2 | A3, numberOr(catalog->get("AcroForm"), root_), QStringLiteral("XFA"), -1);
    }
    // ... nor a catalog asking a reader to draw the pages from it (the same clause).
    if (catalog->has("NeedsRendering")) add(ConformanceRule::Xfa, A2 | A3, root_, QStringLiteral("NeedsRendering"), -1);
    if (const CosObject* names = resolve(catalog->get("Names")); names != nullptr && names->isDictionary() && names->has("JavaScript"))
        add(ConformanceRule::ForbiddenAction, AALL, numberOr(catalog->get("Names"), root_), QStringLiteral("JavaScript"), -1);

    // PDF/X: one PDF/X intent, identified, with its profile unless a registry names the condition; a trim or art box
    // on every page.
    std::vector<const Intent*> pdfx;
    for (const Intent& intent : intents_) {
        if (intent.kind == "GTS_PDFX") pdfx.push_back(&intent);
    }
    if (pdfx.empty()) add(ConformanceRule::OutputIntentX, XALL, root_, QStringLiteral("none"), -1);
    else if (pdfx.size() > 1) add(ConformanceRule::OutputIntentX, XALL, pdfx[1]->object, QStringLiteral("several"), -1);
    else if (!pdfx.front()->identified) add(ConformanceRule::OutputIntentX, XALL, pdfx.front()->object, QStringLiteral("OutputConditionIdentifier"), -1);
    else if (pdfx.front()->profile < 0)
        // X-1a may name a registered condition instead of embedding its profile; X-4 embeds it (ISO 15930-7, whose `p`
        // variant alone refers to one outside the file). Stage 8 T11 added X-4's half.
        add(ConformanceRule::OutputIntentX, pdfx.front()->registered ? X4 : XALL, pdfx.front()->object, QStringLiteral("DestOutputProfile"), -1);
    for (std::size_t index = 0; index < pages_.size(); ++index) {
        const CosObject* page = fetch(pages_[index]);
        if (page != nullptr && !page->has("TrimBox") && !page->has("ArtBox"))
            add(ConformanceRule::TrimBox, XALL, pages_[index], {}, static_cast<int>(index));
    }
}

// Parts 2 and 3 (ISO 19005-2 6.9, guide I-26): each configuration -- `/D` and every `/Configs` entry -- named (an empty
// name is none, as veraPDF reads it), the names distinct, no `/AS`, and an `/Order`, where there is one, listing every group of `/OCGs`.
void Check::optionalContent(const CosObject& catalog)
{
    const CosObject* properties = resolve(catalog.get("OCProperties"));
    if (properties == nullptr || !properties->isDictionary()) return;
    const long long holder = numberOr(catalog.get("OCProperties"), root_);
    std::set<long long> groups;
    if (const CosObject* list = resolve(properties->get("OCGs")); list != nullptr && list->isArray())
        for (const CosObject& item : list->items())
            if (item.isReference()) groups.insert(item.reference().number);
    std::vector<CosObject> configs;
    if (properties->has("D")) configs.push_back(properties->get("D"));
    if (const CosObject* more = resolve(properties->get("Configs")); more != nullptr && more->isArray())
        for (const CosObject& item : more->items()) configs.push_back(item);
    std::set<std::string> names;
    for (const CosObject& value : configs) {
        const CosObject* config = resolve(value);
        if (config == nullptr || !config->isDictionary()) continue;
        const long long object = numberOr(value, holder);
        const CosObject* name = resolve(config->get("Name"));
        if (name == nullptr || !name->isString() || name->text().empty() || !names.insert(name->text()).second)
            add(ConformanceRule::OptionalContentConfig, A2 | A3, object, QStringLiteral("Name"), -1);
        if (config->has("AS")) add(ConformanceRule::OptionalContentConfig, A2 | A3, object, QStringLiteral("AS"), -1);
        if (const CosObject* order = resolve(config->get("Order")); order != nullptr && order->isArray()) {
            std::vector<long long> listed;
            references(*order, listed, 0);
            const std::set<long long> inOrder(listed.begin(), listed.end());
            if (!std::includes(inOrder.begin(), inOrder.end(), groups.begin(), groups.end()))
                add(ConformanceRule::OptionalContentConfig, A2 | A3, object, QStringLiteral("Order"), -1);
        }
    }
}

// Parts 2 and 3 (ISO 19005-2 6.2.2, guide I-26): a page with content has resources of its OWN -- veraPDF does not count
// those it inherits as "explicitly associated". Stricter than it where a page's content names no resource at all.
void Check::pageResources()
{
    for (std::size_t index = 0; index < pages_.size(); ++index) {
        const CosObject* page = fetch(pages_[index]);
        if (page == nullptr || !page->isDictionary() || page->has("Resources") || !page->has("Contents")) continue;
        add(ConformanceRule::PageResources, A2 | A3, pages_[index], {}, static_cast<int>(index));
    }
}

// ---------------------------------------------------------------------------------------------
// What the walk saw: colour, transparency, operators, intents, inline images
// ---------------------------------------------------------------------------------------------

std::optional<core::PdfRect> Check::imageBox(long long object, int page) const
{
    for (const auto& [key, image] : use_.images) {
        if (key.object != object || !key.place.empty()) continue;
        for (const ImagePlacement& placed : image.placements) {
            if (page >= 0 && placed.page != page) continue;
            const auto& m = placed.matrix;
            double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
            for (const auto& [u, v] : {std::pair{0.0, 0.0}, {1.0, 0.0}, {0.0, 1.0}, {1.0, 1.0}}) {
                const double x = m[0] * u + m[2] * v + m[4];
                const double y = m[1] * u + m[3] * v + m[5];
                x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
            }
            if (!std::isfinite(x0) || !std::isfinite(y1)) return std::nullopt;
            return core::PdfRect{{x0, y0}, {x1 - x0, y1 - y0}};
        }
    }
    return std::nullopt;
}

void Check::walked()
{
    const Intent* pdfa = nullptr;
    const Intent* pdfx = nullptr;
    for (const Intent& intent : intents_) {
        if (intent.kind == "GTS_PDFA1" && intent.profile >= 0 && pdfa == nullptr) pdfa = &intent;
        if (intent.kind == "GTS_PDFX" && pdfx == nullptr) pdfx = &intent;
    }
    static const std::set<std::string> independent{"CalRGB", "CalGray", "Lab", "ICCBased"};

    for (const auto& [index, page] : use_.pages) {
        const long long here = page.object;
        for (const auto& [space, how] : page.colourSpaces) {
            (void)how;
            const long long object = space.key.object != 0 ? space.key.object : here;
            for (const std::string* family : {&space.family, &space.base}) {
                if (family->empty()) continue;
                const QString name = text(*family);
                if (isDevice(*family)) {
                    if (pdfa == nullptr) {
                        add(ConformanceRule::DeviceColourNoIntent, AALL, object, name, index);
                    } else if ((*family == "DeviceRGB" && pdfa->components != 3) || (*family == "DeviceCMYK" && pdfa->components != 4)) {
                        add(ConformanceRule::DeviceColourMismatch, AALL, object, name, index);
                    }
                    if (pdfx != nullptr && pdfx->profile >= 0
                        && ((*family == "DeviceRGB" && pdfx->components != 3) || (*family == "DeviceCMYK" && pdfx->components != 4)))
                        add(ConformanceRule::DeviceColourMismatch, X4, object, name, index);
                }
                if (*family == "DeviceRGB" || independent.count(*family) != 0) add(ConformanceRule::ColourNotCmyk, X1, object, name, index);
            }
        }

        const std::pair<unsigned, ConformanceRule> transparency[] = {
            {SoftMasked, ConformanceRule::SoftMask}, {BlendsOver, ConformanceRule::BlendMode},
            {ConstantAlpha, ConformanceRule::ConstantAlpha}, {ImageMasked, ConformanceRule::ImageSoftMask},
            {Grouped, ConformanceRule::TransparencyGroup}, {PageGrouped, ConformanceRule::TransparencyGroup}};
        for (const auto& [use, rule] : transparency) {
            if (const auto at = page.transparencyAt.find(use); at != page.transparencyAt.end())
                add(rule, A1 | X1, at->second, {}, index, rule == ConformanceRule::ImageSoftMask ? imageBox(at->second, index) : std::nullopt);
        }
        for (const auto& [object, word] : page.unknownOperators) add(ConformanceRule::UnknownOperator, AALL, object, text(word), index);
        for (const auto& [object, intent] : page.renderingIntents) {
            if (!knownIntent(intent)) add(ConformanceRule::RenderingIntent, AALL, object, text(intent), index);
        }
    }

    // Inline images, which no object holds: their filter and `/I` (the walk wrote their abbreviations out).
    for (const auto& [key, image] : use_.images) {
        if (!image.isInline) continue;
        const int page = image.placements.empty() ? -1 : image.placements.front().page;
        const CosObject& filter = image.dictionary.get("Filter");
        bool lzw = filter.isName() && filter.text() == "LZWDecode";
        for (const CosObject& item : filter.items()) lzw = lzw || (item.isName() && item.text() == "LZWDecode");
        if (lzw) add(ConformanceRule::Lzw, AALL, key.object, text(key.place), page);
        if (image.dictionary.get("Interpolate").booleanValue()) add(ConformanceRule::ImageInterpolate, AALL, key.object, text(key.place), page);
    }
}

// ---------------------------------------------------------------------------------------------
// Fonts
// ---------------------------------------------------------------------------------------------

void Check::fonts()
{
    for (const auto& [key, font] : use_.fonts) {
        const CosObject& dictionary = font.dictionary;
        const std::string subtype = dictionary.get("Subtype").isName() ? dictionary.get("Subtype").text() : std::string();
        if (subtype == "Type3") continue;
        const QString name = text(nameIn(dictionary, "BaseFont"));
        const CosObject* holder = &dictionary;
        if (subtype == "Type0") {
            const CosObject* descendants = resolve(dictionary.get("DescendantFonts"));
            holder = descendants != nullptr && descendants->isArray() && !descendants->items().empty() ? resolve(descendants->items()[0]) : nullptr;
        }
        const CosObject* descriptor = holder != nullptr ? resolve(holder->get("FontDescriptor")) : nullptr;
        bool embedded = false;
        if (descriptor != nullptr && descriptor->isDictionary()) {
            for (const char* file : {"FontFile", "FontFile2", "FontFile3"}) {
                const CosObject* program = resolve(descriptor->get(file));
                embedded = embedded || (program != nullptr && program->isStream());
            }
        }
        if (font.rendered && !embedded) add(ConformanceRule::FontNotEmbedded, AALL | XALL, key.object, name);

        if (subtype == "TrueType" && descriptor != nullptr && descriptor->isDictionary()) {
            const bool symbolic = (resolve(descriptor->get("Flags")) != nullptr ? resolve(descriptor->get("Flags"))->integerValue() : 0) & 4;
            const CosObject* encoding = resolve(dictionary.get("Encoding"));
            const auto allowed = [](const CosObject* value) {
                return value != nullptr && value->isName() && (value->text() == "WinAnsiEncoding" || value->text() == "MacRomanEncoding");
            };
            const bool written = encoding != nullptr && !encoding->isNull();
            bool fine = symbolic ? !written : allowed(encoding);
            if (!symbolic && !fine && encoding != nullptr && encoding->isDictionary()) fine = allowed(resolve(encoding->get("BaseEncoding")));
            if (!fine) add(ConformanceRule::TrueTypeEncoding, AALL, key.object, name);
        }
        if (embedded && subtype != "Type0" && descriptor != nullptr) widths(key.object, dictionary, *descriptor, font);
        if (embedded && (subtype == "Type1" || subtype == "MMType1") && descriptor != nullptr && descriptor->isDictionary())
            charSet(key.object, dictionary, *descriptor);
    }
}

// A subset Type 1 font's `/CharSet` against its program (guide I-47; the rule's row says what each part asks).
void Check::charSet(long long object, const CosObject& font, const CosObject& descriptor)
{
    const std::string base = nameIn(font, "BaseFont");
    if (!ConformanceChecker::subsetName(base)) return;
    bool type1 = true;
    long long program = -1;
    if (const CosObject* one = descriptor.find("FontFile"); one != nullptr && one->isReference()) {
        program = one->reference().number;
    } else if (const CosObject* three = descriptor.find("FontFile3"); three != nullptr && three->isReference()) {
        const CosObject* stream = fetch(three->reference().number);
        if (stream == nullptr || !stream->get("Subtype").isName() || stream->get("Subtype").text() != "Type1C") return;
        type1 = false;
        program = three->reference().number;
    } else {
        return;
    }
    std::optional<std::set<std::string>> names;
    if (std::optional<std::string> bytes = decoded(program)) names = programGlyphNames(*bytes, type1);
    std::optional<std::set<std::string>> listed;
    if (const CosObject* written = resolve(descriptor.get("CharSet")); written != nullptr && written->isString())
        listed = ConformanceChecker::charSetNames(written->text());
    unsigned breaks = 0;
    if (!names || !listed || !std::includes(listed->begin(), listed->end(), names->begin(), names->end())) breaks |= A1;
    if (listed && (!names || *listed != *names)) breaks |= A2 | A3;
    if (breaks != 0) add(ConformanceRule::FontCharSet, breaks, object, text(base));
}

// Each code shown against the advance of the glyph it draws (ISO 19005-1 6.3.6): one unit in a thousand of slack, as
// veraPDF allows; a code several glyphs could answer is a fault only when none of them fits.
void Check::widths(long long object, const CosObject& font, const CosObject& descriptor, const FontUse& use)
{
    if (!use.codesKnown || use.codes.empty()) return;
    std::optional<ProgramKind> kind;
    long long program = -1;
    if (const CosObject* two = descriptor.find("FontFile2"); two != nullptr && two->isReference()) {
        kind = ProgramKind::Sfnt;
        program = two->reference().number;
    } else if (const CosObject* three = descriptor.find("FontFile3"); three != nullptr && three->isReference()) {
        const CosObject* stream = fetch(three->reference().number);
        const std::string sub = stream != nullptr && stream->get("Subtype").isName() ? stream->get("Subtype").text() : std::string();
        if (sub == "OpenType") kind = ProgramKind::Sfnt;
        else if (sub == "Type1C") kind = ProgramKind::Cff;
        program = three->reference().number;
    }
    if (!kind) return;
    std::optional<std::string> bytes = decoded(program);
    if (!bytes) return;
    auto read = FontProgram::read(std::move(*bytes), *kind);
    if (!read) return;
    const FontProgram& face = read.value();
    if (face.unitsPerEm() == 0) return;
    const CosObject* list = resolve(font.get("Widths"));
    const long long first = resolve(font.get("FirstChar")) != nullptr ? resolve(font.get("FirstChar"))->integerValue(-1) : -1;
    if (list == nullptr || !list->isArray() || first < 0) return;
    const double missing = resolve(descriptor.get("MissingWidth")) != nullptr ? resolve(descriptor.get("MissingWidth"))->numberValue(0.0) : 0.0;
    const bool trueType = font.get("Subtype").isName() && font.get("Subtype").text() == "TrueType";
    const bool symbolic = (resolve(descriptor.get("Flags")) != nullptr ? resolve(descriptor.get("Flags"))->integerValue() : 0) & 4;
    const SimpleEncoding encoding = simpleEncodingOf(font, [this](const CosObject& value) { return resolve(value); });
    const QString name = text(nameIn(font, "BaseFont"));
    bool glyphMissing = false;
    bool widthWrong = false;
    for (const CharCode& code : use.codes) {
        if (glyphMissing && widthWrong) return;
        const long long at = static_cast<long long>(code.value) - first;
        double width = missing;
        if (at >= 0 && at < static_cast<long long>(list->items().size())) {
            const CosObject* written = resolve(list->items()[static_cast<std::size_t>(at)]);
            width = written != nullptr ? written->numberValue(missing) : missing;
        }
        const auto glyphs = simpleGlyphs(face, trueType, symbolic, encoding, {code});
        if (!glyphs) continue;
        std::set<unsigned> candidates = glyphs->glyphs;
        candidates.erase(0);
        if (candidates.empty()) {
            // It draws `.notdef` (ISO 19005-1 6.3.5, -2 6.2.11.4.1) -- where the font is drawn at all, which is where the
            // codes are: a font shown only in render mode 3 is exempt, and one shown both ways is read as drawn.
            if (use.rendered && !glyphMissing) add(ConformanceRule::FontGlyphs, AALL, object, name + QLatin1Char(' ') + QString::number(code.value));
            glyphMissing = true;
            continue;
        }
        if (widthWrong) continue;
        bool fits = false;
        for (const unsigned glyph : candidates) {
            const auto advance = face.advance(glyph);
            fits = fits || (advance && std::fabs(*advance * 1000.0 / face.unitsPerEm() - width) <= 1.0);
        }
        if (!fits) {
            add(ConformanceRule::FontWidths, AALL, object, name + QLatin1Char(' ') + QString::number(code.value));
            widthWrong = true;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Annotations and actions
// ---------------------------------------------------------------------------------------------

void Check::annotations()
{
    for (std::size_t index = 0; index < pages_.size(); ++index) {
        const int page = static_cast<int>(index);
        const CosObject* dictionary = fetch(pages_[index]);
        if (dictionary == nullptr || !dictionary->isDictionary()) continue;
        if (dictionary->has("AA")) add(ConformanceRule::AdditionalActions, A2 | A3, pages_[index], QStringLiteral("Page"), page);
        const CosObject* list = resolve(dictionary->get("Annots"));
        if (list == nullptr || !list->isArray()) continue;
        for (const CosObject& item : list->items()) {
            const CosObject* annotation = resolve(item);
            if (annotation == nullptr || !annotation->isDictionary()) continue;
            const long long object = numberOr(item, pages_[index]);
            const std::string subtype = annotation->get("Subtype").isName() ? annotation->get("Subtype").text() : std::string();
            std::optional<core::PdfRect> box;
            double width = 0.0, height = 0.0;
            if (const CosObject* rect = resolve(annotation->get("Rect")); rect != nullptr && rect->isArray() && rect->items().size() == 4) {
                const auto n = [&](std::size_t i) { return resolve(rect->items()[i]) != nullptr ? resolve(rect->items()[i])->numberValue() : 0.0; };
                const double x0 = std::min(n(0), n(2)), x1 = std::max(n(0), n(2)), y0 = std::min(n(1), n(3)), y1 = std::max(n(1), n(3));
                width = x1 - x0;
                height = y1 - y0;
                box = core::PdfRect{{x0, y0}, {width, height}};
            }
            const QString kind = text(subtype);
            const unsigned typeBreaks = (partOneAnnotations().count(subtype) == 0 ? A1 : 0u)
                                        | (partTwoAnnotations().count(subtype) == 0 ? (A2 | A3) : 0u);
            if (typeBreaks != 0) add(ConformanceRule::AnnotationType, typeBreaks, object, kind, page, box);

            if (subtype != "Popup") {
                const CosObject* written = resolve(annotation->get("F"));
                const long long flags = written != nullptr ? written->integerValue() : 0;
                const bool printed = (flags & 4) != 0 && (flags & (1 | 2 | 32)) == 0;
                unsigned breaks = printed ? 0u : AALL;
                if (printed && (flags & 256) != 0) breaks = A2 | A3;
                if (breaks != 0) add(ConformanceRule::AnnotationFlags, breaks, object, QString::number(flags), page, box);
            }
            if (const CosObject* alpha = resolve(annotation->get("CA")); alpha != nullptr && alpha->isNumber() && alpha->numberValue() != 1.0)
                add(ConformanceRule::AnnotationAlpha, A1, object, QString::number(alpha->numberValue()), page, box);
            const CosObject* appearance = resolve(annotation->get("AP"));
            if (appearance != nullptr && appearance->isDictionary()) {
                for (const CosObject::Entry& entry : appearance->entries()) {
                    if (entry.key != "N") {
                        add(ConformanceRule::AppearanceKeys, AALL, object, text(entry.key), page, box);
                        break;
                    }
                }
            }
            const bool normal = appearance != nullptr && appearance->isDictionary() && appearance->has("N");
            if (!normal && subtype != "Popup" && subtype != "Link" && (width > 0.0 || height > 0.0))
                add(ConformanceRule::AppearanceMissing, A2 | A3, object, kind, page, box);
            // Part 1's form rule has no exception for size: a signature's widget of none has an appearance too.
            if (!normal && subtype == "Widget") add(ConformanceRule::FieldAppearance, A1, object, kind, page, box);
            if (subtype == "Widget" && annotation->has("AA")) add(ConformanceRule::AdditionalActions, AALL, object, kind, page, box);
            // Stage 9 guide I-02: a field's widget performs no action of any kind, an admitted one neither (ISO 19005-1
            // 6.6.1, -2 6.4.1); and a button's normal appearance is a SET of states, not one stream (-1 6.5.3, -2
            // 6.3.3), a push button's too -- `/FT` read up the field's `/Parent`s.
            if (subtype == "Widget" && annotation->has("A")) add(ConformanceRule::WidgetAction, AALL, object, kind, page, box);
            if (subtype == "Widget" && normal && fieldType(*annotation) == "Btn") {
                const CosObject* states = resolve(appearance->get("N"));
                if (states == nullptr || !states->isDictionary() || states->isStream())
                    add(ConformanceRule::ButtonAppearance, AALL, object, kind, page, box);
            }
        }
    }
}

void Check::action(const CosObject& value, long long holder, int depth, std::set<long long>& seen)
{
    if (depth > 32) return;
    if (value.isReference() && !seen.insert(value.reference().number).second) return;
    const CosObject* dictionary = resolve(value);
    if (dictionary == nullptr) return;
    if (dictionary->isArray()) {
        for (const CosObject& item : dictionary->items()) action(item, holder, depth + 1, seen);
        return;
    }
    if (!dictionary->isDictionary()) return;
    const long long object = numberOr(value, holder);
    const std::string kind = dictionary->get("S").isName() ? dictionary->get("S").text() : std::string();
    const std::string named = dictionary->get("N").isName() ? dictionary->get("N").text() : std::string();
    if (const unsigned breaks = forbiddenBy(kind, named); breaks != 0)
        add(ConformanceRule::ForbiddenAction, breaks, object, kind == "Named" ? text("Named " + named) : text(kind));
    if (const CosObject* next = dictionary->find("Next"); next != nullptr) action(*next, object, depth + 1, seen);
}

void Check::actions()
{
    std::set<long long> seen;
    const auto additional = [&](const CosObject& holderValue, long long holder) {
        const CosObject* triggers = resolve(holderValue);
        if (triggers == nullptr || !triggers->isDictionary()) return;
        for (const CosObject::Entry& entry : triggers->entries()) action(entry.value, numberOr(holderValue, holder), 0, seen);
    };
    const CosObject* catalog = root_ >= 0 ? fetch(root_) : nullptr;
    if (catalog != nullptr && catalog->isDictionary()) {
        if (const CosObject* open = catalog->find("OpenAction"); open != nullptr) {
            const CosObject* resolved = resolve(*open);
            if (resolved != nullptr && resolved->isDictionary()) action(*open, root_, 0, seen);
        }
        additional(catalog->get("AA"), root_);
        // The outline, each item's `/A`.
        if (const CosObject* outlines = resolve(catalog->get("Outlines")); outlines != nullptr && outlines->isDictionary()) {
            std::deque<std::pair<CosObject, int>> items;
            items.emplace_back(outlines->get("First"), 0);
            std::set<long long> visited;
            while (!items.empty()) {
                auto [value, depth] = items.front();
                items.pop_front();
                if (!value.isReference() || depth > 64 || !visited.insert(value.reference().number).second) continue;
                const CosObject* item = fetch(value.reference().number);
                if (item == nullptr || !item->isDictionary()) continue;
                if (const CosObject* a = item->find("A"); a != nullptr) action(*a, value.reference().number, 0, seen);
                items.emplace_back(item->get("First"), depth + 1);
                items.emplace_back(item->get("Next"), depth);
            }
        }
        // The form's fields: `/AA` on any is forbidden in every part, and what it holds is read.
        if (const CosObject* form = resolve(catalog->get("AcroForm")); form != nullptr && form->isDictionary()) {
            std::deque<std::pair<CosObject, int>> fields;
            if (const CosObject* list = resolve(form->get("Fields")); list != nullptr && list->isArray())
                for (const CosObject& item : list->items()) fields.emplace_back(item, 0);
            std::set<long long> visited;
            while (!fields.empty()) {
                auto [value, depth] = fields.front();
                fields.pop_front();
                if (!value.isReference() || depth > 32 || !visited.insert(value.reference().number).second) continue;
                const long long number = value.reference().number;
                const CosObject* field = fetch(number);
                if (field == nullptr || !field->isDictionary()) continue;
                if (field->has("AA")) {
                    add(ConformanceRule::AdditionalActions, AALL, number, QStringLiteral("Field"));
                    additional(field->get("AA"), number);
                }
                if (const CosObject* kids = resolve(field->get("Kids")); kids != nullptr && kids->isArray())
                    for (const CosObject& kid : kids->items()) fields.emplace_back(kid, depth + 1);
            }
        }
    }
    for (std::size_t index = 0; index < pages_.size(); ++index) {
        const CosObject* page = fetch(pages_[index]);
        if (page == nullptr || !page->isDictionary()) continue;
        additional(page->get("AA"), pages_[index]);
        const CosObject* list = resolve(page->get("Annots"));
        if (list == nullptr || !list->isArray()) continue;
        for (const CosObject& item : list->items()) {
            const CosObject* annotation = resolve(item);
            if (annotation == nullptr || !annotation->isDictionary()) continue;
            const long long object = numberOr(item, pages_[index]);
            if (const CosObject* a = annotation->find("A"); a != nullptr) action(*a, object, 0, seen);
            additional(annotation->get("AA"), object);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Metadata and identification
// ---------------------------------------------------------------------------------------------

void Check::metadata()
{
    reading_ = MetadataOps::read(table_);
    const core::XmpPacket& packet = reading_.metadata.xmp;
    const long long packetObject = reading_.packetNumber;
    const long long infoObject = reading_.infoNumber;
    const bool hasPacket = packetObject >= 0 && !packet.isAbsent();
    if (!hasPacket) add(ConformanceRule::MetadataMissing, AALL | X4, root_, {}, -1);

    if (hasPacket) {
        if (!packet.isParsed()) {
            add(ConformanceRule::Identification, AALL | X4, packetObject, QStringLiteral("malformed"), -1);
        } else {
            const QString part = packet.simpleProperty(kPdfaId, QStringLiteral("part")).value_or(QString());
            const QString level = packet.simpleProperty(kPdfaId, QStringLiteral("conformance")).value_or(QString());
            const QString said = QStringLiteral("%1%2").arg(part.isEmpty() ? QStringLiteral("-") : part, level.isEmpty() ? QStringLiteral("-") : level);
            const bool aOrB = level == QLatin1String("A") || level == QLatin1String("B");
            const bool aBOrU = aOrB || level == QLatin1String("U");
            if (!(part == QLatin1String("1") && aOrB)) add(ConformanceRule::Identification, A1, packetObject, said, -1);
            if (!(part == QLatin1String("2") && aBOrU)) add(ConformanceRule::Identification, A2, packetObject, said, -1);
            if (!(part == QLatin1String("3") && aBOrU)) add(ConformanceRule::Identification, A3, packetObject, said, -1);
            const QString version = packet.simpleProperty(kPdfxId, QStringLiteral("GTS_PDFXVersion")).value_or(QString());
            if (!version.startsWith(QLatin1String("PDF/X-4"))) add(ConformanceRule::Identification, X4, packetObject, version, -1);
            const QString trapped = packet.simpleProperty(kPdf, QStringLiteral("Trapped")).value_or(QString());
            if (trapped != QLatin1String("True") && trapped != QLatin1String("False"))
                add(ConformanceRule::Trapped, X4, packetObject, trapped, -1);
            for (const char* id : {"DocumentID", "VersionID", "RenditionClass"}) {
                if (!packet.simpleProperty(kXmpMM, QLatin1String(id))) {
                    add(ConformanceRule::XmpIdentifiers, X4, packetObject, QLatin1String(id), -1);
                    break;
                }
            }
            // Every property predefined, or of a schema described in the packet (ISO 19005-1 6.7.8, -2 6.6.2.3) -- a
            // property of a schema whose properties are listed, by name (guide I-26).
            const std::vector<QString> described = packet.describedNamespaces();
            for (const auto& [ns, local] : packet.properties()) {
                if (std::find(described.begin(), described.end(), ns) != described.end()) continue;
                if (predefinedProperties().count(ns) == 0) {
                    if (predefinedSchemas().count(ns) == 0) add(ConformanceRule::XmpSchema, AALL, packetObject, ns, -1);
                    continue;
                }
                unsigned breaks = 0;
                for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b})
                    if (!ConformanceChecker::xmpPropertyAdmitted(ns, local, target)) breaks |= core::conformanceTargetBit(target);
                if (breaks != 0) add(ConformanceRule::XmpSchema, breaks, packetObject, ns + QLatin1Char(' ') + local, -1);
            }
            // ...each value written in the form, and of the type, its schema gives it (6.7.9, -2 6.6.2.3.1; guide I-45).
            for (const core::XmpPacket::PropertyValue& value : packet.propertyValues()) {
                if (std::find(described.begin(), described.end(), value.namespaceUri) != described.end()) continue;
                unsigned breaks = 0;
                for (const ConformanceTarget target : {ConformanceTarget::PdfA1b, ConformanceTarget::PdfA2b, ConformanceTarget::PdfA3b})
                    if (ConformanceChecker::xmpPropertyAdmitted(value.namespaceUri, value.localName, target)) breaks |= core::conformanceTargetBit(target);
                if (breaks != 0 && !ConformanceChecker::xmpValueFits(value))
                    add(ConformanceRule::XmpSchema, breaks, packetObject, value.namespaceUri + QLatin1Char(' ') + value.localName, -1);
            }
            // Part 1: every Info entry has its XMP counterpart, and they agree (dates as instants). An entry that is THERE
            // and empty is an entry (guide I-46: `hyperref`'s `/Title ()`), agreeing only with a counterpart as empty.
            const CosObject* infoDictionary = infoObject >= 0 ? fetch(infoObject) : nullptr;
            for (int f = 0; f < core::Metadata::kFieldCount; ++f) {
                const auto field = static_cast<core::Metadata::Field>(f);
                if (reading_.metadata.info(field).isEmpty()) {
                    const CosObject* entry = infoDictionary != nullptr && infoDictionary->isDictionary()
                                                 ? resolve(infoDictionary->get(core::Metadata::infoKey(field)))
                                                 : nullptr;
                    if (entry == nullptr || entry->isNull()) continue;
                    const std::optional<QString> counterpart = reading_.metadata.fromXmp(field);
                    if (counterpart && counterpart->isEmpty()) continue;
                    add(ConformanceRule::InfoMatchesXmp, A1, infoObject, QLatin1String(core::Metadata::infoKey(field)), -1);
                    continue;
                }
                if (!reading_.metadata.fromXmp(field) || reading_.metadata.disagrees(field))
                    add(ConformanceRule::InfoMatchesXmp, A1, infoObject >= 0 ? infoObject : root_, QLatin1String(core::Metadata::infoKey(field)), -1);
            }
        }
    }

    // PDF/X-1a says itself in the Info dictionary.
    const CosObject* info = infoObject >= 0 ? fetch(infoObject) : nullptr;
    const auto infoText = [&](const char* key) {
        const CosObject* value = info != nullptr && info->isDictionary() ? resolve(info->get(key)) : nullptr;
        return value != nullptr && value->isString() ? EmbeddedFileReader::decodeTextString(value->text()) : QString();
    };
    const QString version = infoText("GTS_PDFXVersion");
    if (!version.startsWith(QLatin1String("PDF/X-1"))) add(ConformanceRule::Identification, X1, infoObject >= 0 ? infoObject : root_, version, -1);
    const CosObject* trapped = info != nullptr && info->isDictionary() ? resolve(info->get("Trapped")) : nullptr;
    if (trapped == nullptr || !trapped->isName() || (trapped->text() != "True" && trapped->text() != "False"))
        add(ConformanceRule::Trapped, X1, infoObject >= 0 ? infoObject : root_, {}, -1);
}

// ---------------------------------------------------------------------------------------------
// The run, and the five reports
// ---------------------------------------------------------------------------------------------

core::Result<core::ConformanceReports> Check::run()
{
    auto pages = PageOps::walk(table_);
    if (!pages) return pages.error();
    for (const PageEntry& page : pages.value().pages) pages_.push_back(page.number);
    auto contents = ContentWalker::document(table_);
    if (!contents) return contents.error();
    use_ = std::move(contents).value();

    reach();
    structure();
    if (const std::optional<long long> fault = ConformanceChecker::pageTreeFault(table_))
        add(ConformanceRule::PageTree, AALL | XALL, *fault, {}, -1);
    associate();
    objects();
    intents();
    catalog();
    walked();
    fonts();
    pageResources();
    annotations();
    actions();
    metadata();

    std::map<ConformanceRule, std::size_t> order;
    for (std::size_t i = 0; i < ruleRows().size(); ++i) order.emplace(ruleRows()[i].rule, i);
    std::stable_sort(found_.begin(), found_.end(), [&order](const Found& a, const Found& b) {
        return std::make_tuple(a.page, order.at(a.rule), a.object) < std::make_tuple(b.page, order.at(b.rule), b.object);
    });

    core::ConformanceReports out;
    for (const ConformanceTarget target : core::kConformanceTargets) {
        const unsigned bit = core::conformanceTargetBit(target);
        core::ConformanceReport report;
        report.target = target;
        report.repaired = repaired_;
        std::map<ConformanceRule, std::size_t> listed;
        bool identified = true;
        for (const Found& one : found_) {
            if ((one.targets & bit) == 0) continue;
            const ConformanceRuleRow& row = ConformanceChecker::row(one.rule);
            if (one.rule == ConformanceRule::Identification || one.rule == ConformanceRule::MetadataMissing) identified = false;
            if (listed[one.rule]++ >= core::ConformanceReport::kMaxPerRule) {
                ++report.omitted[text(row.id)];
                continue;
            }
            report.violations.push_back({text(row.id), text(row.key), ConformanceChecker::clause(row, target), one.object, one.page,
                                         one.box, one.context});
        }
        report.claimed = identified;
        for (const ConformanceRuleRow& row : uncheckedRows()) {
            if ((row.targets & bit) != 0)
                report.notChecked.push_back({text(row.id), text(row.key), ConformanceChecker::clause(row, target)});
        }
        out.reports.push_back(std::move(report));
    }
    return out;
}

} // namespace

const std::vector<ConformanceRuleRow>& ConformanceChecker::rules() { return ruleRows(); }

const std::vector<ConformanceRuleRow>& ConformanceChecker::unchecked() { return uncheckedRows(); }

const ConformanceRuleRow& ConformanceChecker::row(ConformanceRule rule)
{
    return ruleRows()[static_cast<std::size_t>(rule)];
}

QString ConformanceChecker::clause(const ConformanceRuleRow& row, ConformanceTarget target)
{
    switch (target) {
    case ConformanceTarget::PdfA1b: return QStringLiteral("ISO 19005-1 ") + text(row.clauseA1);
    case ConformanceTarget::PdfA2b: return QStringLiteral("ISO 19005-2 ") + text(row.clauseA23);
    case ConformanceTarget::PdfA3b: return QStringLiteral("ISO 19005-3 ") + text(row.clauseA23);
    case ConformanceTarget::PdfX1a: return QStringLiteral("ISO 15930-4");
    case ConformanceTarget::PdfX4: return QStringLiteral("ISO 15930-7");
    }
    return {};
}

bool ConformanceChecker::annotationAdmitted(std::string_view subtype, ConformanceTarget target)
{
    const std::string kind(subtype);
    if (target == ConformanceTarget::PdfA1b) return partOneAnnotations().count(kind) != 0;
    if (target == ConformanceTarget::PdfA2b || target == ConformanceTarget::PdfA3b) return partTwoAnnotations().count(kind) != 0;
    return true;
}

bool ConformanceChecker::actionAdmitted(std::string_view kind, std::string_view named, ConformanceTarget target)
{
    return (forbiddenBy(std::string(kind), std::string(named)) & core::conformanceTargetBit(target)) == 0;
}

bool ConformanceChecker::xmpPropertyAdmitted(const QString& namespaceUri, const QString& localName, ConformanceTarget target)
{
    if (!core::isPdfA(target)) return true;
    const auto listed = predefinedProperties().find(namespaceUri);
    if (listed == predefinedProperties().end()) return predefinedSchemas().count(namespaceUri) != 0;
    if (listed->second.everyPart.count(localName) != 0) return true;
    return target != ConformanceTarget::PdfA1b && listed->second.laterParts.count(localName) != 0;
}

bool ConformanceChecker::xmpSchemaPredefined(const QString& namespaceUri)
{
    return predefinedProperties().count(namespaceUri) != 0 || predefinedSchemas().count(namespaceUri) != 0;
}

bool ConformanceChecker::subsetName(std::string_view name)
{
    if (name.size() < 7 || name[6] != '+') return false;
    return std::all_of(name.begin(), name.begin() + 6, [](char c) { return c >= 'A' && c <= 'Z'; });
}

std::set<std::string> ConformanceChecker::charSetNames(std::string_view charSet)
{
    std::set<std::string> out;
    std::size_t at = 0;
    while (at < charSet.size()) {
        if (charSet[at] != '/') {
            ++at;
            continue;
        }
        std::size_t end = at + 1;
        while (end < charSet.size() && charSet[end] != '/' && charSet[end] != ' ' && charSet[end] != '\n' && charSet[end] != '\r'
               && charSet[end] != '\t')
            ++end;
        std::string name(charSet.substr(at + 1, end - at - 1));
        if (!name.empty() && name != ".notdef") out.insert(std::move(name));
        at = end;
    }
    return out;
}

std::optional<core::XmpPacket::ValueForm> ConformanceChecker::xmpPropertyForm(const QString& namespaceUri, const QString& localName)
{
    const auto shape = valueShapes().find({namespaceUri, localName});
    if (shape == valueShapes().end()) return std::nullopt;
    return shape->second.form;
}

bool ConformanceChecker::xmpValueFits(const core::XmpPacket::PropertyValue& value)
{
    const auto shape = valueShapes().find({value.namespaceUri, value.localName});
    if (shape == valueShapes().end()) return true;
    if (value.form != shape->second.form) return false;
    if (shape->second.type == ValueType::Fields) return !value.plain || value.items.empty();   // text where fields are asked for
    if (!value.plain) return false;
    static const QRegularExpression kDate(QStringLiteral("^\\d{4}(-\\d\\d(-\\d\\d(T\\d\\d:\\d\\d(:\\d\\d(\\.\\d+)?)?(Z|[+-]\\d\\d:\\d\\d)?)?)?)?$"));
    static const QRegularExpression kInteger(QStringLiteral("^[+-]?\\d+$"));
    static const QRegularExpression kMime(QStringLiteral("^[-\\w+.]+/[-\\w+.]+$"));
    return std::all_of(value.items.begin(), value.items.end(), [&](const QString& item) {
        switch (shape->second.type) {
        case ValueType::Date: return kDate.match(item).hasMatch();
        case ValueType::Integer: return kInteger.match(item).hasMatch();
        case ValueType::Boolean: return item == QLatin1String("True") || item == QLatin1String("False");
        case ValueType::MimeType: return kMime.match(item).hasMatch();
        case ValueType::Text:
        case ValueType::Fields: break;
        }
        return true;
    });
}

std::optional<long long> ConformanceChecker::pageTreeFault(cos::XrefTable& table)
{
    auto walk = PageOps::walk(table);
    if (!walk) return std::nullopt;   // no tree at all: the check's own refusal says it
    if (!walk.value().notes.empty()) return walk.value().notes.front().objectNumber;
    auto shape = PageOps::shape(table);
    if (!shape) return std::nullopt;
    for (const PageTreeNode& node : shape.value().nodes) {
        auto fetched = table.fetch(node.number);
        if (!fetched || !fetched.value().object.isDictionary()) return node.number;
        const CosObject& count = fetched.value().object.get("Count");
        if (!count.isInteger() || count.integerValue() != node.leaves) return node.number;
        for (const PageTreeNode::Kid& kid : node.kids) {
            auto child = table.fetch(kid.number);
            if (!child || !child.value().object.isDictionary()) return kid.number;
            const CosObject& parent = child.value().object.get("Parent");
            if (!parent.isReference() || parent.reference().number != node.number) return kid.number;
        }
    }
    return std::nullopt;
}

QString ConformanceChecker::jpxFault(std::string_view data)
{
    static constexpr std::string_view kSignature("\x00\x00\x00\x0C\x6A\x50\x20\x20\x0D\x0A\x87\x0A", 12);
    if (data.substr(0, kSignature.size()) != kSignature) return QStringLiteral("codestream");
    std::string_view header;
    for (const auto& [type, contents] : boxes(data)) {
        if (type == "jp2h") {
            header = contents;
            break;
        }
    }
    std::optional<std::string_view> ihdr, bpcc;
    std::vector<std::string_view> colours;
    for (const auto& [type, contents] : boxes(header)) {
        if (type == "ihdr" && !ihdr) ihdr = contents;
        else if (type == "bpcc" && !bpcc) bpcc = contents;
        else if (type == "colr") colours.push_back(contents);
    }
    if (!ihdr || ihdr->size() < 14) return QStringLiteral("ihdr");
    const auto byte = [](std::string_view s, std::size_t i) { return static_cast<unsigned>(static_cast<unsigned char>(s[i])); };
    const unsigned channels = (byte(*ihdr, 8) << 8) | byte(*ihdr, 9);
    if (channels != 1 && channels != 3 && channels != 4) return QStringLiteral("channels");
    // Each channel's depth: the header's one, or -- 255 -- each in `bpcc`; one depth, of 1 to 38 bits.
    std::set<unsigned> depths;
    if (byte(*ihdr, 10) != 255) depths.insert(byte(*ihdr, 10));
    else if (bpcc && bpcc->size() >= channels)
        for (std::size_t i = 0; i < channels; ++i) depths.insert(byte(*bpcc, i));
    if (depths.size() != 1 || ((*depths.begin() & 0x7F) + 1) > 38) return QStringLiteral("depth");
    if (colours.empty()) return QStringLiteral("colr");
    std::string_view chosen = colours.front();
    if (colours.size() > 1) {
        int best = 0;
        for (const std::string_view colour : colours) {
            if (colour.size() >= 3 && byte(colour, 2) == 1) {
                ++best;
                chosen = colour;
            }
        }
        if (best != 1) return QStringLiteral("approx");
    }
    if (chosen.size() < 3) return QStringLiteral("colr");
    const unsigned method = byte(chosen, 0);
    if (method < 1 || method > 3) return QStringLiteral("method");
    if (method == 1 && chosen.size() >= 7 && ((byte(chosen, 3) << 24) | (byte(chosen, 4) << 16) | (byte(chosen, 5) << 8) | byte(chosen, 6)) == 19)
        return QStringLiteral("enumCs");
    return {};
}

core::Result<core::ConformanceReports> ConformanceChecker::check(std::string_view file)
{
    auto opened = cos::openWithRepair(file);
    if (!opened) {
        // The reader's own refusal of an encrypted file is said as such; anything else it could not open is unreadable.
        if (QLatin1String(opened.error().messageKey) == QLatin1String("error.pdf.encrypted")) return opened.error();
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.conformance.unreadable"),
                           QString(opened.error().messageKey)};
    }
    cos::XrefTable& table = opened.value().table;
    if (table.isEncrypted()) return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.pdf.encrypted"), QString()};
    Check check(file, table, !opened.value().usedOriginalXref);
    return check.run();
}

} // namespace rawpage::pdf::ops
