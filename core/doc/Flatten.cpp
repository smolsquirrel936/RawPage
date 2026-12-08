// core/doc/Flatten -- implementation. Stage 8 T6. The header says who goes, who stays, and what is said.

#include "core/doc/Flatten.h"

#include "core/doc/AnnotationStore.h"
#include "core/doc/Document.h"
#include "core/doc/PageMap.h"

#include <QJsonArray>
#include <QJsonValue>

#include <algorithm>
#include <map>
#include <set>

namespace rawpage::core {
namespace {

Error refused(const char* key, const QString& context = QString())
{
    return Error{ErrorCode::InvalidArgument, QLatin1String(key), context};
}

bool shown(const Annotation& annotation, FlattenReading reading)
{
    if ((annotation.flags & AnnotationFlag::Hidden) != 0) return false;
    if (reading == FlattenReading::Screen) return (annotation.flags & AnnotationFlag::NoView) == 0;
    return (annotation.flags & AnnotationFlag::Print) != 0;
}

} // namespace

QJsonObject FlattenOptions::toJson() const
{
    QJsonArray pageList;
    for (const int page : pages) pageList.append(page);
    QJsonArray hidden;
    for (const AnnotationId& id : hiddenByLayer) hidden.append(id.toString());
    return QJsonObject{{QStringLiteral("pages"), pageList},
                       {QStringLiteral("reading"), reading == FlattenReading::Print ? QStringLiteral("print") : QStringLiteral("screen")},
                       {QStringLiteral("comments"), comments},
                       {QStringLiteral("fields"), fields},
                       {QStringLiteral("removeHidden"), removeHidden},
                       {QStringLiteral("hiddenByLayer"), hidden}};
}

std::optional<FlattenOptions> FlattenOptions::fromJson(const QJsonObject& json)
{
    FlattenOptions out;
    const QJsonValue pageList = json.value(QStringLiteral("pages"));
    const QJsonValue reading = json.value(QStringLiteral("reading"));
    const QJsonValue comments = json.value(QStringLiteral("comments"));
    const QJsonValue fields = json.value(QStringLiteral("fields"));
    const QJsonValue removeHidden = json.value(QStringLiteral("removeHidden"));
    const QJsonValue hidden = json.value(QStringLiteral("hiddenByLayer"));
    if (!pageList.isArray() || !reading.isString() || !comments.isBool() || !fields.isBool() || !removeHidden.isBool()
        || !hidden.isArray())
        return std::nullopt;
    if (pageList.toArray().size() > 100000 || hidden.toArray().size() > 100000) return std::nullopt;
    for (const QJsonValue& page : pageList.toArray()) {
        if (!page.isDouble()) return std::nullopt;
        const double value = page.toDouble();
        if (value < 0 || value > 2147483647.0 || value != static_cast<double>(static_cast<int>(value))) return std::nullopt;
        out.pages.push_back(static_cast<int>(value));
    }
    if (reading.toString() == QLatin1String("screen")) out.reading = FlattenReading::Screen;
    else if (reading.toString() == QLatin1String("print")) out.reading = FlattenReading::Print;
    else return std::nullopt;
    out.comments = comments.toBool();
    out.fields = fields.toBool();
    out.removeHidden = removeHidden.toBool();
    for (const QJsonValue& id : hidden.toArray()) {
        if (!id.isString()) return std::nullopt;
        const std::optional<AnnotationId> parsed = AnnotationId::fromString(id.toString());
        if (!parsed) return std::nullopt;
        out.hiddenByLayer.push_back(*parsed);
    }
    if (!out.comments && !out.fields) return std::nullopt;
    return out;
}

Result<FlattenPlan> planFlatten(const Document& document, const FlattenOptions& options)
{
    const AnnotationStore& store = document.annotations();
    if (Status status = store.status(); !status) return status.error();
    const int count = document.pages().count();
    std::vector<int> pages = options.pages;
    if (pages.empty()) {
        for (int page = 0; page < count; ++page) pages.push_back(page);
    } else if (!PageMap::isPageSet(count, pages)) {
        return refused("error.flatten.pages");
    }
    std::sort(pages.begin(), pages.end());
    const std::set<AnnotationId> hiddenByLayer(options.hiddenByLayer.begin(), options.hiddenByLayer.end());

    enum class Fate { Stay, Bake, Remove };
    std::map<std::size_t, Fate> fates;   // by the annotation's index in the store
    FlattenReport report;

    // 1. Each annotation of the set's pages, by its own facts.
    for (const int page : pages) {
        for (const AnnotationListingEntry& entry : store.listing(page)) {
            if (!entry.annotation) continue;
            const std::size_t index = *entry.annotation;
            if (fates.count(index) != 0) continue;
            const Annotation& annotation = store.at(index);
            Fate fate = Fate::Stay;
            switch (annotation.subtype) {
            case AnnotationSubtype::Link:
                ++report.links;
                break;
            case AnnotationSubtype::Popup:
                break;   // decided by its parent, below
            case AnnotationSubtype::Widget: {
                if (!options.fields) break;
                const WidgetFacts* facts = store.widgetFacts(annotation.id);
                if (facts != nullptr && facts->type == QLatin1String("Sig")) {
                    ++report.leftSignatures;
                    break;
                }
                const QString name = facts != nullptr ? facts->field : annotation.id.toString();
                if (store.needAppearances()) return refused("error.flatten.needAppearances", name);
                if (!annotation.hasAppearance) {
                    report.fieldsWithoutAppearance.push_back(name);
                    break;
                }
                fate = shown(annotation, options.reading) && hiddenByLayer.count(annotation.id) == 0
                           ? Fate::Bake
                           : (options.removeHidden ? Fate::Remove : Fate::Stay);
                break;
            }
            default: {
                if (!options.comments) break;
                const bool visible = shown(annotation, options.reading) && hiddenByLayer.count(annotation.id) == 0;
                if (visible && annotation.hasAppearance) fate = Fate::Bake;
                else if (!visible && options.removeHidden) fate = Fate::Remove;
                break;
            }
            }
            fates.emplace(index, fate);
        }
    }

    // 2. What goes with what goes: a reply with its parent (the /IRT chain, to a fixed point), a pop-up with its own.
    const auto parentGoes = [&](const std::optional<AnnotationId>& parent) {
        if (!parent) return false;
        const std::optional<std::size_t> at = store.find(*parent);
        if (!at) return false;
        const auto fate = fates.find(*at);
        return fate != fates.end() && fate->second != Fate::Stay;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (auto& [index, fate] : fates) {
            const Annotation& annotation = store.at(index);
            if (fate != Fate::Stay || annotation.subtype == AnnotationSubtype::Popup || !annotation.inReplyTo) continue;
            if (!parentGoes(annotation.inReplyTo)) continue;
            // A reply goes with its parent: drawn where it shows and has a picture, else taken out with nothing drawn.
            fate = shown(annotation, options.reading) && hiddenByLayer.count(annotation.id) == 0 && annotation.hasAppearance
                       ? Fate::Bake
                       : Fate::Remove;
            changed = true;
        }
    }
    for (auto& [index, fate] : fates) {
        const Annotation& annotation = store.at(index);
        if (annotation.subtype != AnnotationSubtype::Popup) continue;
        if (parentGoes(annotation.parent)) {
            fate = Fate::Remove;
            ++report.popups;
        }
    }

    // 3. The plan, in listing order: every listing of each that goes, and each page's drawing.
    FlattenPlan plan;
    std::set<int> touched;
    for (const int page : pages) {
        FlattenDrawing drawing;
        const std::vector<AnnotationListingEntry>& listing = store.listing(page);
        for (std::size_t position = 0; position < listing.size(); ++position) {
            if (!listing[position].annotation) continue;
            const auto fate = fates.find(*listing[position].annotation);
            if (fate == fates.end() || fate->second == Fate::Stay) continue;
            const Annotation& annotation = store.at(fate->first);
            plan.removed.emplace_back(AnnotationPlacement{page, static_cast<int>(position)}, annotation);
            touched.insert(page);
            if (fate->second == Fate::Bake) drawing.annotations.push_back(annotation);
        }
        if (drawing.annotations.empty()) continue;
        PageDecoration decoration;
        decoration.kind = DecorationKind::Flatten;
        if (const Page* drawn = document.pages().at(page)) {
            decoration.box = drawn->mediaBox();
            drawing.rotation = static_cast<int>(drawn->rotation());
        }
        decoration.behind = false;
        decoration.flatten = std::move(drawing);
        plan.pages.push_back(page);
        plan.decorations.push_back(std::move(decoration));
    }
    // Each annotation once, however many listings name it.
    for (const auto& [index, fate] : fates) {
        const Annotation& annotation = store.at(index);
        if (fate == Fate::Stay && options.comments && annotation.subtype != AnnotationSubtype::Link
            && annotation.subtype != AnnotationSubtype::Popup && annotation.subtype != AnnotationSubtype::Widget
            && !annotation.hasAppearance && shown(annotation, options.reading) && hiddenByLayer.count(annotation.id) == 0)
            ++report.leftNoAppearance;
        if (fate == Fate::Bake) {
            ++report.baked;
            if (annotation.subtype == AnnotationSubtype::Widget) ++report.fields;
        } else if (fate == Fate::Remove && annotation.subtype != AnnotationSubtype::Popup) {
            ++report.removedHidden;
        }
        if (fate != Fate::Stay && annotation.inReplyTo && annotation.subtype != AnnotationSubtype::Popup
            && annotation.replyType == ReplyType::Reply
            && (!annotation.contents.isEmpty() || !annotation.richText.isEmpty()))
            ++report.repliesLost;
    }
    if (plan.removed.empty()) return refused("error.flatten.nothing");
    report.pages.assign(touched.begin(), touched.end());
    plan.report = report;
    return plan;
}

} // namespace rawpage::core
