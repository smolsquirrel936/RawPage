// pdf/ops/MetadataOps -- implementation. Stage 8 T5. The header says what is read, written and checked.

#include "pdf/ops/MetadataOps.h"

#include "pdf/cos/filters/Filter.h"
#include "pdf/ops/AnnotationOps.h"
#include "pdf/ops/EmbeddedFileReader.h"

#include <QStringDecoder>

#include <algorithm>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace rawpage::pdf::ops {
namespace {

using cos::CosObject;
using Field = core::Metadata::Field;

// The fields an edit writes into the Info dictionary (`EditMetadataCommand`): the others are a save's or a copy's.
constexpr Field kEditable[] = {Field::Title, Field::Author, Field::Subject, Field::Keywords, Field::Creator};

core::Error mismatch(const QString& what)
{
    return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.save.verifyFailed"), QStringLiteral("metadata:") + what};
}

// A name's bytes as text: UTF-8 where they are (PDF 1.7 recommends it), else Latin-1, so nothing is lost either way.
QString nameText(const std::string& name)
{
    QStringDecoder decoder(QStringConverter::Utf8);
    QString text = decoder.decode(QByteArrayView(name.data(), static_cast<qsizetype>(name.size())));
    if (decoder.hasError()) return QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
    return text;
}

std::optional<Field> standardField(const std::string& key)
{
    for (int i = 0; i < core::Metadata::kFieldCount; ++i) {
        const Field field = static_cast<Field>(i);
        if (key == core::Metadata::infoKey(field)) return field;
    }
    return std::nullopt;
}

bool isEditable(Field field)
{
    return std::find(std::begin(kEditable), std::end(kEditable), field) != std::end(kEditable);
}

// The text a value says -- a string, or a reference to one, followed once.
std::optional<QString> textOf(cos::XrefTable& table, const CosObject& value)
{
    if (value.isString()) return EmbeddedFileReader::decodeTextString(value.text());
    if (value.isReference()) {
        auto fetched = table.fetch(value.reference().number);
        if (fetched && fetched.value().object.isString())
            return EmbeddedFileReader::decodeTextString(fetched.value().object.text());
    }
    return std::nullopt;
}

CosObject withoutSpans(CosObject value)
{
    value.clearSpansRecursively();
    return value;
}

// The Info dictionary as the trailer names it: its object number (-1 for a direct one) and its value.
std::optional<std::pair<long long, CosObject>> infoDictionary(cos::XrefTable& table)
{
    const CosObject& info = table.trailer().get("Info");
    if (info.isReference()) {
        auto fetched = table.fetch(info.reference().number);
        if (fetched && fetched.value().object.type() == cos::CosType::Dictionary)
            return std::make_pair(info.reference().number, std::move(fetched.value().object));
        return std::nullopt;
    }
    if (info.type() == cos::CosType::Dictionary) return std::make_pair(-1LL, info);
    return std::nullopt;
}

} // namespace

MetadataOps::Reading MetadataOps::read(cos::XrefTable& table)
{
    Reading out;
    if (auto info = infoDictionary(table)) {
        out.infoNumber = info->first;
        out.metadata.hasInfo = true;
        std::map<QString, std::size_t> customAt;   // a key written twice: the LAST value, at its FIRST place
        for (const CosObject::Entry& entry : info->second.entries()) {
            const std::optional<QString> text = textOf(table, entry.value);
            if (const std::optional<Field> field = standardField(entry.key)) {
                if (text) out.metadata.setInfo(*field, *text);
                continue;
            }
            if (entry.key == "Trapped" || !text) continue;
            const QString key = nameText(entry.key);
            if (const auto at = customAt.find(key); at != customAt.end()) {
                out.metadata.custom[at->second].value = *text;
                continue;
            }
            customAt.emplace(key, out.metadata.custom.size());
            out.metadata.custom.push_back(core::InfoEntry{key, *text});
        }
    }

    const CosObject& root = table.trailer().get("Root");
    if (!root.isReference()) return out;
    auto catalog = table.fetch(root.reference().number);
    if (!catalog || !catalog.value().object.isDictionary()) return out;
    const CosObject& packet = catalog.value().object.get("Metadata");
    if (!packet.isReference()) return out;
    const long long number = packet.reference().number;
    auto stream = table.fetch(number);
    if (!stream || !stream.value().object.isStream()) return out;
    out.packetNumber = number;
    auto decoded = cos::decodeStream(stream.value().object, table.sourceOf(number));
    if (!decoded) {
        out.metadata.xmp = core::XmpPacket::parse(QByteArray());   // malformed: nothing to read
        return out;
    }
    out.metadata.xmp = core::XmpPacket::parse(
        QByteArray(reinterpret_cast<const char*>(decoded.value().data()), static_cast<qsizetype>(decoded.value().size())));
    return out;
}

core::Result<MetadataOps::Expected> MetadataOps::compose(cos::XrefTable& table, const Reading& disk,
                                                         const core::Metadata* desired,
                                                         const std::optional<QDateTime>& modified, bool changed,
                                                         cos::ObjectDelta& delta)
{
    Expected out;
    const core::Metadata& want = desired != nullptr ? *desired : disk.metadata;
    bool fieldsDiffer = false;
    for (const Field field : kEditable) fieldsDiffer = fieldsDiffer || want.info(field) != disk.metadata.info(field);
    const bool infoEdit = desired != nullptr && (fieldsDiffer || want.custom != disk.metadata.custom);
    const bool packetEdit = desired != nullptr && disk.packetNumber > 0 && !want.xmp.isAbsent()
                            && want.xmp.bytes() != disk.metadata.xmp.bytes();
    const bool dated = modified.has_value() && (changed || infoEdit || packetEdit);
    if (!infoEdit && !packetEdit && !dated) return out;

    // ---- The Info dictionary -------------------------------------------------------------------------------------
    if (infoEdit || dated) {
        std::vector<CosObject::Entry> entries;
        std::set<std::string> handled;
        std::set<QString> customUsed;
        std::map<QString, QString> wantedCustom;
        for (const core::InfoEntry& entry : want.custom) wantedCustom.emplace(entry.key, entry.value);
        const QString date = modified ? core::Metadata::pdfDate(*modified) : QString();
        if (auto info = infoDictionary(table)) {
            for (const CosObject::Entry& entry : info->second.entries()) {
                if (handled.count(entry.key) != 0) continue;   // a key written twice is written once
                const std::optional<QString> text = textOf(table, entry.value);
                if (const std::optional<Field> field = standardField(entry.key)) {
                    if (*field == Field::Modified && dated) {
                        handled.insert(entry.key);
                        entries.push_back({entry.key, CosObject::makeString(date.toStdString())});
                        continue;
                    }
                    if (!isEditable(*field)) {
                        entries.push_back({entry.key, withoutSpans(entry.value)});
                        continue;
                    }
                    handled.insert(entry.key);
                    const QString wanted = want.info(*field);
                    if (text && *text == wanted) entries.push_back({entry.key, withoutSpans(entry.value)});
                    else if (!wanted.isEmpty()) entries.push_back({entry.key, AnnotationOps::textString(wanted)});
                    continue;   // emptied: taken out
                }
                if (entry.key == "Trapped" || !text) {
                    entries.push_back({entry.key, withoutSpans(entry.value)});
                    continue;
                }
                handled.insert(entry.key);
                const QString key = nameText(entry.key);
                const auto found = wantedCustom.find(key);
                if (found == wantedCustom.end()) continue;   // the model dropped it
                customUsed.insert(key);
                if (*text == found->second) entries.push_back({entry.key, withoutSpans(entry.value)});
                else entries.push_back({entry.key, AnnotationOps::textString(found->second)});
            }
        }
        for (const Field field : kEditable) {
            const std::string key = core::Metadata::infoKey(field);
            if (handled.count(key) == 0 && !want.info(field).isEmpty())
                entries.push_back({key, AnnotationOps::textString(want.info(field))});
        }
        for (const core::InfoEntry& entry : want.custom) {
            if (customUsed.count(entry.key) != 0) continue;
            entries.push_back({entry.key.toUtf8().toStdString(), AnnotationOps::textString(entry.value)});
        }
        if (dated && handled.count("ModDate") == 0) entries.push_back({"ModDate", CosObject::makeString(date.toStdString())});

        if (disk.infoNumber > 0) {
            if (delta.touches(disk.infoNumber))
                return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.metadata.notWritten"), QStringLiteral("info")};
            delta.replace(disk.infoNumber, CosObject::makeDictionary(std::move(entries)));
        } else {
            delta.setInfo(delta.add(std::string("metadata:info"), CosObject::makeDictionary(std::move(entries))));
        }
        out.infoWritten = true;
        out.metadata = want;
        if (dated) out.modDate = date;
    }

    // ---- The packet ----------------------------------------------------------------------------------------------
    if (disk.packetNumber > 0 && !want.xmp.isAbsent()) {
        QByteArray bytes = want.xmp.bytes();
        if (dated && want.xmp.isParsed()) {
            const QString date = core::Metadata::xmpDate(*modified);
            core::Result<QByteArray> stamped =
                want.xmp.withValues({{core::XmpField::ModifyDate, date}, {core::XmpField::MetadataDate, date}});
            if (!stamped) return stamped.error();
            bytes = std::move(stamped).value();
        }
        if (packetEdit || bytes != disk.metadata.xmp.bytes()) {
            if (core::Status replaced = replacePacket(table, disk.packetNumber, bytes, delta); !replaced) return replaced.error();
            out.packet = std::move(bytes);
        }
    }
    return out;
}

core::Result<MetadataOps::Produced> MetadataOps::produce(cos::XrefTable& table, const QString& producer, cos::ObjectDelta& delta)
{
    Produced out;
    if (producer.isEmpty()) return out;
    const Reading disk = read(table);

    // ---- The Info dictionary: `/Producer` replaced where it differs, every other key as written ------------------
    if (disk.metadata.producer != producer || !disk.metadata.hasInfo) {
        std::vector<CosObject::Entry> entries;
        bool placed = false;
        if (auto info = infoDictionary(table)) {
            for (const CosObject::Entry& entry : info->second.entries()) {
                if (entry.key == "Producer") {
                    if (!placed) entries.push_back({entry.key, AnnotationOps::textString(producer)});
                    placed = true;   // a key written twice is written once
                    continue;
                }
                entries.push_back({entry.key, withoutSpans(entry.value)});
            }
        }
        if (!placed) entries.push_back({"Producer", AnnotationOps::textString(producer)});
        if (disk.infoNumber > 0) {
            if (delta.touches(disk.infoNumber))
                return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.metadata.notWritten"), QStringLiteral("info")};
            delta.replace(disk.infoNumber, CosObject::makeDictionary(std::move(entries)));
        } else {
            delta.setInfo(delta.add(std::string("metadata:info"), CosObject::makeDictionary(std::move(entries))));
        }
        out.infoWritten = true;
    }

    // ---- The packet: `pdf:Producer` by span, where one parses and says otherwise ---------------------------------
    // A packet that does not parse, or a form `withValues` will not edit, is left as it is: never half-written.
    if (disk.packetNumber > 0 && disk.metadata.xmp.isParsed()
        && disk.metadata.xmp.value(core::XmpField::Producer) != std::optional<QString>(producer)) {
        core::Result<QByteArray> stamped = disk.metadata.xmp.withValues({{core::XmpField::Producer, producer}});
        if (stamped) {
            if (core::Status replaced = replacePacket(table, disk.packetNumber, stamped.value(), delta); !replaced)
                return replaced.error();
            out.packetWritten = true;
        }
    }
    return out;
}

core::Status MetadataOps::checkProduced(cos::XrefTable& written, const QString& producer, bool packetWritten)
{
    if (producer.isEmpty()) return core::Status{};
    const Reading got = read(written);
    // An Info dictionary a later pass discarded (D8-16's metadata) has no producer to check; one that is there says ours.
    if (got.metadata.hasInfo && got.metadata.producer != producer) return mismatch(QStringLiteral("Producer"));
    if (packetWritten && got.packetNumber > 0 && got.metadata.xmp.isParsed()
        && got.metadata.xmp.value(core::XmpField::Producer) != std::optional<QString>(producer))
        return mismatch(QStringLiteral("pdf:Producer"));
    return core::Status{};
}

core::Status MetadataOps::replacePacket(cos::XrefTable& table, long long number, const QByteArray& bytes, cos::ObjectDelta& delta)
{
    if (delta.touches(number))
        return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.metadata.notWritten"), QStringLiteral("packet")};
    auto stream = table.fetch(number);
    if (!stream || !stream.value().object.isStream())
        return core::Error{core::ErrorCode::Corrupted, QLatin1String("error.metadata.notWritten"), QStringLiteral("packet")};
    std::vector<CosObject::Entry> entries;
    bool typed = false;
    bool subtyped = false;
    for (const CosObject::Entry& entry : stream.value().object.entries()) {
        // Unfiltered, as PDF/A wants it: every key that describes the encoding goes with it.
        if (entry.key == "Filter" || entry.key == "DecodeParms" || entry.key == "Length" || entry.key == "DL" || entry.key == "F"
            || entry.key == "FFilter" || entry.key == "FDecodeParms")
            continue;
        typed = typed || entry.key == "Type";
        subtyped = subtyped || entry.key == "Subtype";
        entries.push_back({entry.key, withoutSpans(entry.value)});
    }
    if (!typed) entries.push_back({"Type", CosObject::makeName("Metadata")});
    if (!subtyped) entries.push_back({"Subtype", CosObject::makeName("XML")});
    delta.replace(number, CosObject::makeStream(std::move(entries), cos::CosStreamData{}),
                  std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    return core::Status{};
}

core::Status MetadataOps::reconcile(cos::XrefTable& written, const Expected& expected)
{
    if (!expected.infoWritten && !expected.packet) return core::Status{};
    const Reading got = read(written);
    if (expected.infoWritten) {
        if (!got.metadata.hasInfo) return mismatch(QStringLiteral("info"));
        for (const Field field : kEditable) {
            if (got.metadata.info(field) != expected.metadata.info(field))
                return mismatch(QLatin1String(core::Metadata::infoKey(field)));
        }
        // The custom keys as a set: the file keeps its own order for the keys it had, and a command's list may differ.
        const auto asMap = [](const std::vector<core::InfoEntry>& entries) {
            std::map<QString, QString> out;
            for (const core::InfoEntry& entry : entries) out.insert_or_assign(entry.key, entry.value);
            return out;
        };
        if (asMap(got.metadata.custom) != asMap(expected.metadata.custom)) return mismatch(QStringLiteral("custom"));
        if (expected.modDate && got.metadata.modificationDate != *expected.modDate) return mismatch(QStringLiteral("ModDate"));
    }
    if (expected.packet && got.metadata.xmp.bytes() != *expected.packet) return mismatch(QStringLiteral("packet"));
    return core::Status{};
}

} // namespace rawpage::pdf::ops
