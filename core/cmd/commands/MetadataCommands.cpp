// core/cmd/commands/MetadataCommands -- implementation. Stage 8 T5. The header says what an edit writes.

#include "core/cmd/commands/MetadataCommands.h"

#include "core/backend.h"
#include "core/doc/Document.h"

#include <QJsonArray>
#include <QJsonValue>

#include <set>

namespace rawpage::core {
namespace {

Error badCommand(const char* field)
{
    return Error{ErrorCode::ParseFailure, QLatin1String("error.command.malformed"),
                 QString(EditMetadataCommand::kTypeId) + QLatin1Char('.') + QLatin1String(field)};
}

Error refused(const char* key, const QString& context = QString())
{
    return Error{ErrorCode::InvalidArgument, QLatin1String(key), context};
}

// The JSON names of the fields a command may set, in `Metadata::Field` order (Created, Modified, Producer: none).
const char* jsonName(Metadata::Field field)
{
    switch (field) {
    case Metadata::Field::Title: return "title";
    case Metadata::Field::Author: return "author";
    case Metadata::Field::Subject: return "subject";
    case Metadata::Field::Keywords: return "keywords";
    case Metadata::Field::Creator: return "creator";
    default: return nullptr;
    }
}

bool editable(Metadata::Field field)
{
    return jsonName(field) != nullptr;
}

// A text an Info string and an XMP packet can both hold: within the bound, and no character XML 1.0 refuses.
bool writableText(const QString& text)
{
    if (text.size() > EditMetadataCommand::kMaxText) return false;
    for (const QChar c : text) {
        const char16_t u = c.unicode();
        if (u < 0x20 && u != 0x09 && u != 0x0A && u != 0x0D) return false;
        if (u == 0xFFFE || u == 0xFFFF) return false;
    }
    return true;
}

bool isStandardKey(const QString& key)
{
    for (int i = 0; i < Metadata::kFieldCount; ++i) {
        if (key == QLatin1String(Metadata::infoKey(static_cast<Metadata::Field>(i)))) return true;
    }
    return key == QLatin1String("Trapped");   // a name, not a text: never a custom key
}

} // namespace

EditMetadataCommand::EditMetadataCommand(MetadataEdit edit) : edit_(std::move(edit)) {}

CatalogText EditMetadataCommand::name() const
{
    return CatalogText{QLatin1String("command.metadata.edit"), {}};
}

Result<Metadata> EditMetadataCommand::applied(const Metadata& from, const MetadataEdit& edit)
{
    if (from.refusal) return *from.refusal;
    Metadata out = from;

    // The packet first, as a person typed it -- the fields of the same edit are then written over it.
    if (edit.packet) {
        if (out.xmp.isAbsent()) return refused("error.metadata.noPacket");
        XmpPacket typed = XmpPacket::parse(*edit.packet);
        if (!typed.isParsed())
            return refused("error.metadata.packetInvalid",
                           typed.problem() ? QString(typed.problem()->messageKey) : QString());
        out.xmp = std::move(typed);
    }

    std::vector<std::pair<XmpField, QString>> xmpValues;
    std::set<int> seen;
    for (const auto& [field, value] : edit.fields) {
        if (!editable(field)) return refused("error.metadata.fieldNotEditable", QLatin1String(Metadata::infoKey(field)));
        if (!seen.insert(static_cast<int>(field)).second)
            return refused("error.metadata.fieldTwice", QLatin1String(Metadata::infoKey(field)));
        if (!writableText(value)) return refused("error.metadata.invalidText", QLatin1String(Metadata::infoKey(field)));
        out.setInfo(field, value);
        if (!value.isEmpty()) out.hasInfo = true;
        xmpValues.emplace_back(Metadata::xmpField(field), value);
    }
    // BOTH HALVES (D8-8) -- the packet by span, and only a parsed one: a malformed packet is never rewritten.
    if (!xmpValues.empty() && out.xmp.isParsed()) {
        Result<QByteArray> edited = out.xmp.withValues(xmpValues);
        if (!edited) return edited.error();
        XmpPacket again = XmpPacket::parse(std::move(edited).value());
        if (!again.isParsed()) return refused("error.metadata.packetInvalid", QStringLiteral("edit"));
        out.xmp = std::move(again);
    }

    if (edit.custom) {
        if (static_cast<int>(edit.custom->size()) > kMaxCustom)
            return refused("error.metadata.tooManyKeys", QString::number(edit.custom->size()));
        std::set<QString> keys;
        for (const InfoEntry& entry : *edit.custom) {
            if (entry.key.isEmpty() || entry.key.size() > 127 || !writableText(entry.key)
                || entry.key.contains(QChar(0)))
                return refused("error.metadata.badKey", entry.key);
            if (isStandardKey(entry.key)) return refused("error.metadata.standardKey", entry.key);
            if (!keys.insert(entry.key).second) return refused("error.metadata.keyTwice", entry.key);
            if (!writableText(entry.value)) return refused("error.metadata.invalidText", entry.key);
        }
        out.custom = *edit.custom;
        if (!out.custom.empty()) out.hasInfo = true;
    }
    return out;
}

Status EditMetadataCommand::permitted(const Document& document) const
{
    if (Status status = document.permissions().may(Operation::EditMetadata); !status) return status;
    if (document.metadata().refusal) return *document.metadata().refusal;
    return Status{};
}

bool EditMetadataCommand::apply(Document& document, MutationSink& sink)
{
    refusal_.reset();
    Result<Metadata> after = applied(document.metadata(), edit_);
    if (!after) {
        refusal_ = after.error();
        return false;
    }
    if (Status written = sink.setMetadata(after.value()); !written) {
        refusal_ = written.error();
        return false;
    }
    before_ = document.metadata();
    document.metadata() = std::move(after).value();
    return true;
}

bool EditMetadataCommand::revert(Document& document, MutationSink& sink)
{
    // The journal undoes in order, so the model is what this command made and `before_` is exact.
    if (!before_) return false;
    if (!sink.setMetadata(*before_)) return false;
    document.metadata() = *before_;
    return true;
}

QJsonObject EditMetadataCommand::serialize() const
{
    QJsonObject json{{QStringLiteral("type"), QLatin1String(kTypeId)}};
    QJsonObject fields;
    for (const auto& [field, value] : edit_.fields) {
        if (const char* name = jsonName(field)) fields.insert(QLatin1String(name), value);
    }
    json.insert(QStringLiteral("fields"), fields);
    if (edit_.custom) {
        QJsonArray custom;
        for (const InfoEntry& entry : *edit_.custom)
            custom.append(QJsonObject{{QStringLiteral("key"), entry.key}, {QStringLiteral("value"), entry.value}});
        json.insert(QStringLiteral("custom"), custom);
    }
    if (edit_.packet) json.insert(QStringLiteral("packet"), QString::fromLatin1(edit_.packet->toBase64()));
    return json;
}

Result<std::unique_ptr<Command>> EditMetadataCommand::deserialize(const QJsonObject& json)
{
    const QJsonValue type = json.value(QStringLiteral("type"));
    if (!type.isString() || type.toString() != kTypeId) return badCommand("type");
    MetadataEdit edit;
    const QJsonValue fields = json.value(QStringLiteral("fields"));
    if (!fields.isObject()) return badCommand("fields");
    const QJsonObject fieldObject = fields.toObject();
    for (auto it = fieldObject.begin(); it != fieldObject.end(); ++it) {
        bool known = false;
        for (int i = 0; i < Metadata::kFieldCount; ++i) {
            const Metadata::Field field = static_cast<Metadata::Field>(i);
            const char* name = jsonName(field);
            if (name == nullptr || it.key() != QLatin1String(name)) continue;
            if (!it.value().isString()) return badCommand("fields");
            edit.fields.emplace_back(field, it.value().toString());
            known = true;
        }
        if (!known) return badCommand("fields");
    }
    if (json.contains(QStringLiteral("custom"))) {
        const QJsonValue custom = json.value(QStringLiteral("custom"));
        if (!custom.isArray() || custom.toArray().size() > kMaxCustom) return badCommand("custom");
        std::vector<InfoEntry> entries;
        for (const QJsonValue& value : custom.toArray()) {
            if (!value.isObject()) return badCommand("custom");
            const QJsonObject entry = value.toObject();
            const QJsonValue key = entry.value(QStringLiteral("key"));
            const QJsonValue text = entry.value(QStringLiteral("value"));
            if (!key.isString() || !text.isString()) return badCommand("custom");
            entries.push_back(InfoEntry{key.toString(), text.toString()});
        }
        edit.custom = std::move(entries);
    }
    if (json.contains(QStringLiteral("packet"))) {
        const QJsonValue packet = json.value(QStringLiteral("packet"));
        if (!packet.isString()) return badCommand("packet");
        const auto decoded = QByteArray::fromBase64Encoding(packet.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded) return badCommand("packet");
        edit.packet = *decoded;
    }
    if (edit.isEmpty()) return badCommand("fields");
    return std::unique_ptr<Command>(new EditMetadataCommand(std::move(edit)));
}

} // namespace rawpage::core
