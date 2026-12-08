// core/cmd/commands/FlattenCommands -- implementation. Stage 8 T6. The header says what a flatten writes and undoes.

#include "core/cmd/commands/FlattenCommands.h"

#include "core/backend.h"
#include "core/cmd/commands/PageCommands.h"   // newCommandKey
#include "core/doc/AnnotationStore.h"
#include "core/doc/Document.h"

#include <QJsonValue>

#include <algorithm>
#include <set>

namespace rawpage::core {
namespace {

Error badCommand(const char* field)
{
    return Error{ErrorCode::ParseFailure, QLatin1String("error.command.malformed"),
                 QString(FlattenContentCommand::kTypeId) + QLatin1Char('.') + QLatin1String(field)};
}

} // namespace

FlattenContentCommand::FlattenContentCommand(FlattenOptions options, QString key)
    : options_(std::move(options)), key_(key.isEmpty() ? newCommandKey() : std::move(key))
{
}

CatalogText FlattenContentCommand::name() const
{
    return CatalogText{QLatin1String("command.flatten.content"), {}};
}

Scope FlattenContentCommand::scope() const
{
    if (!applied_) return Scope::wholeDocument();
    std::set<int> pages;
    for (const auto& [placement, annotation] : removed_) pages.insert(placement.page);
    return Scope::pages(std::vector<int>(pages.begin(), pages.end()));
}

Status FlattenContentCommand::permitted(const Document& document) const
{
    if (Status allowed = document.permissions().may(Operation::Annotate); !allowed) return allowed;
    if (Status allowed = document.permissions().may(Operation::EditPages); !allowed) return allowed;
    const int count = document.pages().count();
    for (int page = 0; page < count; ++page) {
        if (!options_.pages.empty() && std::find(options_.pages.begin(), options_.pages.end(), page) == options_.pages.end())
            continue;
        if (Status annotate = document.permissions().mayAnnotate(page); !annotate) return annotate;
        if (Status edit = document.permissions().mayEditPage(page); !edit) return edit;
    }
    return Status{};
}

bool FlattenContentCommand::apply(Document& document, MutationSink& sink)
{
    refusal_.reset();
    Result<FlattenPlan> planned = planFlatten(document, options_);
    if (!planned) {
        refusal_ = planned.error();
        return false;
    }
    FlattenPlan plan = std::move(planned).value();

    // Taken out from the LAST listing back, so no removal moves an entry a later one names (the delete's order).
    std::vector<AnnotationPlacement> order;
    order.reserve(plan.removed.size());
    for (auto it = plan.removed.rbegin(); it != plan.removed.rend(); ++it) order.push_back(it->first);
    std::vector<AnnotationPlacement> at;
    std::vector<Annotation> annotations;
    for (const auto& [placement, annotation] : plan.removed) {
        at.push_back(placement);
        annotations.push_back(annotation);
    }

    if (Status removed = sink.removeAnnotations(order); !removed) {
        refusal_ = removed.error();
        return false;
    }
    if (!plan.pages.empty()) {
        if (Status added = sink.addPageDecorations(plan.pages, plan.decorations, key_); !added) {
            (void)sink.insertAnnotations(at, annotations);
            refusal_ = added.error();
            return false;
        }
    }
    if (!document.annotations().remove(order)) {
        if (!plan.pages.empty()) (void)sink.removePageDecorations(plan.pages, key_);
        (void)sink.insertAnnotations(at, annotations);
        return false;
    }
    removed_ = std::move(plan.removed);
    decorated_ = std::move(plan.pages);
    report_ = plan.report;
    applied_ = true;
    return true;
}

bool FlattenContentCommand::revert(Document& document, MutationSink& sink)
{
    if (!applied_) return false;
    std::vector<AnnotationPlacement> at;
    std::vector<Annotation> annotations;
    for (const auto& [placement, annotation] : removed_) {
        at.push_back(placement);
        annotations.push_back(annotation);
    }
    if (!decorated_.empty() && !sink.removePageDecorations(decorated_, key_)) return false;
    if (!sink.insertAnnotations(at, annotations)) return false;
    if (!document.annotations().insert(removed_)) {
        std::vector<AnnotationPlacement> back(at.rbegin(), at.rend());
        (void)sink.removeAnnotations(back);
        return false;
    }
    return true;
}

QJsonObject FlattenContentCommand::serialize() const
{
    return QJsonObject{{QStringLiteral("type"), QLatin1String(kTypeId)},
                       {QStringLiteral("key"), key_},
                       {QStringLiteral("options"), options_.toJson()}};
}

Result<std::unique_ptr<Command>> FlattenContentCommand::deserialize(const QJsonObject& json)
{
    const QJsonValue type = json.value(QStringLiteral("type"));
    if (!type.isString() || type.toString() != kTypeId) return badCommand("type");
    const QJsonValue key = json.value(QStringLiteral("key"));
    if (!key.isString() || key.toString().isEmpty() || key.toString().size() > 128) return badCommand("key");
    const QJsonValue options = json.value(QStringLiteral("options"));
    if (!options.isObject()) return badCommand("options");
    std::optional<FlattenOptions> parsed = FlattenOptions::fromJson(options.toObject());
    if (!parsed) return badCommand("options");
    return std::unique_ptr<Command>(new FlattenContentCommand(std::move(*parsed), key.toString()));
}

} // namespace rawpage::core
