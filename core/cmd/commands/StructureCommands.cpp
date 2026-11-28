#include "core/cmd/commands/StructureCommands.h"

#include "core/backend.h"

#include <QJsonArray>
#include <QJsonValue>

#include <set>

namespace rawpage::core {
namespace {

Error badLayerCommand(QLatin1String type, const char* field)
{
    return Error{ErrorCode::ParseFailure, QLatin1String("error.command.malformed"), QString(type) + QLatin1Char('.') + QLatin1String(field)};
}

bool typeIs(const QJsonObject& json, QLatin1String type)
{
    const QJsonValue value = json.value(QStringLiteral("type"));
    return value.isString() && value.toString() == type;
}

std::optional<LayerId> idFrom(const QJsonValue& value)
{
    return value.isString() ? LayerId::fromString(value.toString()) : std::nullopt;
}

// A list of ids, each once, 1 ... `kMaxLayers` of them.
std::optional<std::vector<LayerId>> idsFrom(const QJsonValue& value)
{
    if (!value.isArray()) return std::nullopt;
    const QJsonArray array = value.toArray();
    if (array.isEmpty() || static_cast<std::size_t>(array.size()) > kMaxLayers) return std::nullopt;
    std::vector<LayerId> out;
    std::set<LayerId> seen;
    for (const QJsonValue& item : array) {
        const std::optional<LayerId> id = idFrom(item);
        if (!id || !seen.insert(*id).second) return std::nullopt;
        out.push_back(*id);
    }
    return out;
}

QJsonArray idsTo(const std::vector<LayerId>& ids)
{
    QJsonArray out;
    for (const LayerId& id : ids) out.append(id.toString());
    return out;
}

QString nameOf(const Document& document, const LayerId& id)
{
    const Layer* layer = document.layers().find(id);
    return layer != nullptr ? layer->name : id.toString();
}

} // namespace

Status layerCommandPermitted(const Document& document)
{
    if (Status status = document.permissions().may(Operation::EditLayers); !status) return status;
    return document.layers().status();
}

bool LayerEditState::apply(Document& document, MutationSink& sink, Result<LayerTree> after)
{
    refusal.reset();
    if (!after) {
        refusal = after.error();
        return false;
    }
    LayerTree next = std::move(after).value();
    if (Status valid = next.validate(); !valid) {
        refusal = valid.error();
        return false;
    }
    if (Status written = sink.setLayers(next); !written) {
        refusal = written.error();
        return false;
    }
    before = document.layers();
    next.setStatus(document.layers().status());
    document.layers() = std::move(next);
    return true;
}

bool LayerEditState::revert(Document& document, MutationSink& sink)
{
    // The journal undoes in order, so the model is what this command made and `before` is exact.
    if (!before) return false;
    if (!sink.setLayers(*before)) return false;
    document.layers() = *before;
    return true;
}

// ---- CreateLayerCommand ----------------------------------------------------------------------------------------------

CreateLayerCommand::CreateLayerCommand(Layer layer, LayerId parent) : layer_(std::move(layer)), parent_(std::move(parent)) {}

CatalogText CreateLayerCommand::name() const
{
    return CatalogText{QLatin1String("command.layer.create"), {layer_.name}};
}

bool CreateLayerCommand::apply(Document& document, MutationSink& sink)
{
    Result<LayerTree> after = [&]() -> Result<LayerTree> {
        if (!layer_.id.isCreated()) return Error{ErrorCode::InvalidArgument, QLatin1String("error.layer.badId"), layer_.id.toString()};
        LayerTree out = document.layers();
        Layer layer = layer_;
        layer.decoration = false;
        if (Status inserted = out.insert(std::move(layer), parent_); !inserted) return inserted.error();
        return out;
    }();
    return state_.apply(document, sink, std::move(after));
}

QJsonObject CreateLayerCommand::serialize() const
{
    QJsonObject out{{QStringLiteral("type"), QLatin1String(kTypeId)}, {QStringLiteral("layer"), layer_.toJson()}};
    if (parent_.isValid()) out.insert(QStringLiteral("parent"), parent_.toString());
    return out;
}

Result<std::unique_ptr<Command>> CreateLayerCommand::deserialize(const QJsonObject& json)
{
    if (!typeIs(json, kTypeId)) return badLayerCommand(kTypeId, "type");
    const QJsonValue layer = json.value(QStringLiteral("layer"));
    if (!layer.isObject()) return badLayerCommand(kTypeId, "layer");
    Result<Layer> parsed = Layer::fromJson(layer.toObject());
    if (!parsed || !parsed.value().id.isCreated()) return badLayerCommand(kTypeId, "layer");
    LayerId parent;
    if (const QJsonValue value = json.value(QStringLiteral("parent")); !value.isUndefined()) {
        const std::optional<LayerId> id = idFrom(value);
        if (!id) return badLayerCommand(kTypeId, "parent");
        parent = *id;
    }
    return std::unique_ptr<Command>(new CreateLayerCommand(std::move(parsed).value(), std::move(parent)));
}

// ---- DeleteLayerCommand ----------------------------------------------------------------------------------------------

DeleteLayerCommand::DeleteLayerCommand(std::vector<LayerId> ids) : ids_(std::move(ids)) {}

CatalogText DeleteLayerCommand::name() const
{
    if (ids_.size() == 1) return CatalogText{QLatin1String("command.layer.delete"), {firstName_.isEmpty() ? ids_.front().toString() : firstName_}};
    return CatalogText{QLatin1String("command.layer.deleteMany"), {QString::number(static_cast<qulonglong>(ids_.size()))}};
}

bool DeleteLayerCommand::apply(Document& document, MutationSink& sink)
{
    if (!ids_.empty()) firstName_ = nameOf(document, ids_.front());
    Result<LayerTree> after = [&]() -> Result<LayerTree> {
        if (ids_.empty()) return Error{ErrorCode::InvalidArgument, QLatin1String("error.layer.notFound"), QString()};
        LayerTree out = document.layers();
        for (const LayerId& id : ids_) {
            if (Status removed = out.remove(id); !removed) return removed.error();
        }
        return out;
    }();
    return state_.apply(document, sink, std::move(after));
}

QJsonObject DeleteLayerCommand::serialize() const
{
    return QJsonObject{{QStringLiteral("type"), QLatin1String(kTypeId)}, {QStringLiteral("ids"), idsTo(ids_)}};
}

Result<std::unique_ptr<Command>> DeleteLayerCommand::deserialize(const QJsonObject& json)
{
    if (!typeIs(json, kTypeId)) return badLayerCommand(kTypeId, "type");
    std::optional<std::vector<LayerId>> ids = idsFrom(json.value(QStringLiteral("ids")));
    if (!ids) return badLayerCommand(kTypeId, "ids");
    return std::unique_ptr<Command>(new DeleteLayerCommand(std::move(*ids)));
}

// ---- MergeLayersCommand ----------------------------------------------------------------------------------------------

MergeLayersCommand::MergeLayersCommand(std::vector<LayerId> from, LayerId into) : from_(std::move(from)), into_(std::move(into)) {}

CatalogText MergeLayersCommand::name() const
{
    return CatalogText{QLatin1String("command.layer.merge"),
                       {QString::number(static_cast<qulonglong>(from_.size())), intoName_.isEmpty() ? into_.toString() : intoName_}};
}

bool MergeLayersCommand::apply(Document& document, MutationSink& sink)
{
    intoName_ = nameOf(document, into_);
    Result<LayerTree> after = [&]() -> Result<LayerTree> {
        if (from_.empty()) return Error{ErrorCode::InvalidArgument, QLatin1String("error.layer.notFound"), QString()};
        LayerTree out = document.layers();
        for (const LayerId& id : from_) {
            if (Status merged = out.merge(id, into_); !merged) return merged.error();
        }
        return out;
    }();
    return state_.apply(document, sink, std::move(after));
}

QJsonObject MergeLayersCommand::serialize() const
{
    return QJsonObject{{QStringLiteral("type"), QLatin1String(kTypeId)}, {QStringLiteral("from"), idsTo(from_)}, {QStringLiteral("into"), into_.toString()}};
}

Result<std::unique_ptr<Command>> MergeLayersCommand::deserialize(const QJsonObject& json)
{
    if (!typeIs(json, kTypeId)) return badLayerCommand(kTypeId, "type");
    std::optional<std::vector<LayerId>> from = idsFrom(json.value(QStringLiteral("from")));
    const std::optional<LayerId> into = idFrom(json.value(QStringLiteral("into")));
    if (!from) return badLayerCommand(kTypeId, "from");
    if (!into) return badLayerCommand(kTypeId, "into");
    return std::unique_ptr<Command>(new MergeLayersCommand(std::move(*from), *into));
}

// ---- SetLayerPropertiesCommand ---------------------------------------------------------------------------------------

SetLayerPropertiesCommand::SetLayerPropertiesCommand(LayerId id, LayerProperties properties)
    : id_(std::move(id)), properties_(std::move(properties))
{
}

CatalogText SetLayerPropertiesCommand::name() const
{
    return CatalogText{QLatin1String("command.layer.properties"), {properties_.name}};
}

bool SetLayerPropertiesCommand::apply(Document& document, MutationSink& sink)
{
    Result<LayerTree> after = [&]() -> Result<LayerTree> {
        if (LayerProperties::of(document.layers(), id_) == properties_ && document.layers().find(id_) != nullptr)
            return Error{ErrorCode::InvalidArgument, QLatin1String("error.layer.unchanged"), properties_.name.left(64)};
        LayerTree out = document.layers();
        if (Status set = out.setProperties(id_, properties_); !set) return set.error();
        return out;
    }();
    return state_.apply(document, sink, std::move(after));
}

QJsonObject SetLayerPropertiesCommand::serialize() const
{
    return QJsonObject{{QStringLiteral("type"), QLatin1String(kTypeId)},
                       {QStringLiteral("id"), id_.toString()},
                       {QStringLiteral("properties"), properties_.toJson()}};
}

Result<std::unique_ptr<Command>> SetLayerPropertiesCommand::deserialize(const QJsonObject& json)
{
    if (!typeIs(json, kTypeId)) return badLayerCommand(kTypeId, "type");
    const std::optional<LayerId> id = idFrom(json.value(QStringLiteral("id")));
    if (!id) return badLayerCommand(kTypeId, "id");
    const QJsonValue properties = json.value(QStringLiteral("properties"));
    if (!properties.isObject()) return badLayerCommand(kTypeId, "properties");
    Result<LayerProperties> parsed = LayerProperties::fromJson(properties.toObject());
    if (!parsed) return badLayerCommand(kTypeId, "properties");
    return std::unique_ptr<Command>(new SetLayerPropertiesCommand(*id, std::move(parsed).value()));
}

// =====================================================================================================================
// The tag tree's three (Stage 7 T18) -- see the header
// =====================================================================================================================

namespace {

// An element's id as a command carries it: a whole number 1 ... 2^31 -- or 0, the root, where `rootAllowed`.
std::optional<TagElementId> elementFrom(const QJsonValue& value, bool rootAllowed)
{
    if (!value.isDouble()) return std::nullopt;
    const double number = value.toDouble();
    if (number != static_cast<double>(static_cast<long long>(number))) return std::nullopt;
    const long long id = static_cast<long long>(number);
    if (id < (rootAllowed ? 0 : 1) || id > 2147483647LL) return std::nullopt;
    return id;
}

QString elementName(const Document& document, TagElementId id)
{
    const TagElement* element = document.tags().find(id);
    return element != nullptr ? element->type : QString::number(id);
}

} // namespace

Status tagCommandPermitted(const Document& document)
{
    if (Status status = document.permissions().may(Operation::EditTags); !status) return status;
    return document.tags().status();
}

bool TagEditState::apply(Document& document, MutationSink& sink, Result<TagTree> after)
{
    refusal.reset();
    if (!after) {
        refusal = after.error();
        return false;
    }
    TagTree next = std::move(after).value();
    if (Status valid = next.validate(); !valid) {
        refusal = valid.error();
        return false;
    }
    if (Status written = sink.setStructure(next); !written) {
        refusal = written.error();
        return false;
    }
    before = document.tags();
    next.setStatus(document.tags().status());
    document.tags() = std::move(next);
    return true;
}

bool TagEditState::revert(Document& document, MutationSink& sink)
{
    // The journal undoes in order, so the model is what this command made and `before` is exact.
    if (!before) return false;
    if (!sink.setStructure(*before)) return false;
    document.tags() = *before;
    return true;
}

// ---- RetagElementCommand ---------------------------------------------------------------------------------------------

RetagElementCommand::RetagElementCommand(TagElementId id, QString type) : id_(id), type_(std::move(type)) {}

CatalogText RetagElementCommand::name() const
{
    return CatalogText{QLatin1String("command.tag.retype"), {type_}};
}

bool RetagElementCommand::apply(Document& document, MutationSink& sink)
{
    Result<TagTree> after = [&]() -> Result<TagTree> {
        TagTree out = document.tags();
        if (Status retyped = out.retype(id_, type_); !retyped) return retyped.error();
        return out;
    }();
    return state_.apply(document, sink, std::move(after));
}

QJsonObject RetagElementCommand::serialize() const
{
    return QJsonObject{{QStringLiteral("type"), QLatin1String(kTypeId)},
                       {QStringLiteral("id"), static_cast<double>(id_)},
                       {QStringLiteral("as"), type_}};
}

Result<std::unique_ptr<Command>> RetagElementCommand::deserialize(const QJsonObject& json)
{
    if (!typeIs(json, kTypeId)) return badLayerCommand(kTypeId, "type");
    const std::optional<TagElementId> id = elementFrom(json.value(QStringLiteral("id")), false);
    if (!id) return badLayerCommand(kTypeId, "id");
    const QJsonValue as = json.value(QStringLiteral("as"));
    if (!as.isString() || as.toString().isEmpty() || as.toString().size() > kMaxTagTypeLength) return badLayerCommand(kTypeId, "as");
    return std::unique_ptr<Command>(new RetagElementCommand(*id, as.toString()));
}

// ---- MoveStructureElementCommand -------------------------------------------------------------------------------------

MoveStructureElementCommand::MoveStructureElementCommand(TagElementId id, TagElementId parent, int position)
    : id_(id), parent_(parent), position_(position)
{
}

CatalogText MoveStructureElementCommand::name() const
{
    return CatalogText{QLatin1String("command.tag.move"), {typeName_.isEmpty() ? QString::number(id_) : typeName_}};
}

bool MoveStructureElementCommand::apply(Document& document, MutationSink& sink)
{
    typeName_ = elementName(document, id_);
    Result<TagTree> after = [&]() -> Result<TagTree> {
        TagTree out = document.tags();
        if (Status moved = out.move(id_, parent_, position_); !moved) return moved.error();
        return out;
    }();
    return state_.apply(document, sink, std::move(after));
}

QJsonObject MoveStructureElementCommand::serialize() const
{
    return QJsonObject{{QStringLiteral("type"), QLatin1String(kTypeId)},
                       {QStringLiteral("id"), static_cast<double>(id_)},
                       {QStringLiteral("parent"), static_cast<double>(parent_)},
                       {QStringLiteral("position"), position_}};
}

Result<std::unique_ptr<Command>> MoveStructureElementCommand::deserialize(const QJsonObject& json)
{
    if (!typeIs(json, kTypeId)) return badLayerCommand(kTypeId, "type");
    const std::optional<TagElementId> id = elementFrom(json.value(QStringLiteral("id")), false);
    if (!id) return badLayerCommand(kTypeId, "id");
    const std::optional<TagElementId> parent = elementFrom(json.value(QStringLiteral("parent")), true);
    if (!parent) return badLayerCommand(kTypeId, "parent");
    const QJsonValue position = json.value(QStringLiteral("position"));
    if (!position.isDouble() || position.toDouble() != static_cast<double>(position.toInt()) || position.toInt() < 0
        || static_cast<std::size_t>(position.toInt()) > kMaxTagElements)
        return badLayerCommand(kTypeId, "position");
    return std::unique_ptr<Command>(new MoveStructureElementCommand(*id, *parent, position.toInt()));
}

// ---- SetStructureLanguageCommand -------------------------------------------------------------------------------------

SetStructureLanguageCommand::SetStructureLanguageCommand(TagElementId id, QString language) : id_(id), language_(std::move(language)) {}

CatalogText SetStructureLanguageCommand::name() const
{
    if (id_ == kTagRoot) {
        if (language_.isEmpty()) return CatalogText{QLatin1String("command.tag.documentLanguageCleared"), {}};
        return CatalogText{QLatin1String("command.tag.documentLanguage"), {language_}};
    }
    if (language_.isEmpty()) return CatalogText{QLatin1String("command.tag.languageCleared"), {}};
    return CatalogText{QLatin1String("command.tag.language"), {language_}};
}

bool SetStructureLanguageCommand::apply(Document& document, MutationSink& sink)
{
    Result<TagTree> after = [&]() -> Result<TagTree> {
        TagTree out = document.tags();
        if (Status set = out.setElementLanguage(id_, language_); !set) return set.error();
        return out;
    }();
    return state_.apply(document, sink, std::move(after));
}

QJsonObject SetStructureLanguageCommand::serialize() const
{
    return QJsonObject{{QStringLiteral("type"), QLatin1String(kTypeId)},
                       {QStringLiteral("id"), static_cast<double>(id_)},
                       {QStringLiteral("language"), language_}};
}

Result<std::unique_ptr<Command>> SetStructureLanguageCommand::deserialize(const QJsonObject& json)
{
    if (!typeIs(json, kTypeId)) return badLayerCommand(kTypeId, "type");
    const std::optional<TagElementId> id = elementFrom(json.value(QStringLiteral("id")), true);
    if (!id) return badLayerCommand(kTypeId, "id");
    const QJsonValue language = json.value(QStringLiteral("language"));
    if (!language.isString() || !isWritableLanguage(language.toString())) return badLayerCommand(kTypeId, "language");
    return std::unique_ptr<Command>(new SetStructureLanguageCommand(*id, language.toString()));
}

} // namespace rawpage::core
