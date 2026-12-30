// core/doc/FormModel -- implementation. Stage 9 T3. The header says what is modelled and why.

#include "core/doc/FormModel.h"

#include "core/doc/Annotation.h"
#include "core/doc/TagTree.h"

#include <QCryptographicHash>

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <utility>

namespace rawpage::core {
namespace {

Error disagree(const QString& what)
{
    return Error{ErrorCode::Corrupted, QLatin1String("error.form.readingsDisagree"), what};
}

// Big-endian and fixed-width, as `Document::modelHash` builds its input, and for its reason.
void addInt(QByteArray& out, qint64 value)
{
    const quint64 bits = static_cast<quint64>(value);
    for (int shift = 56; shift >= 0; shift -= 8) out.append(static_cast<char>((bits >> shift) & 0xFF));
}

void addReal(QByteArray& out, double value)
{
    quint64 bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    addInt(out, static_cast<qint64>(bits));
}

void addText(QByteArray& out, const QString& text)
{
    const QByteArray bytes = text.toUtf8();
    addInt(out, bytes.size());   // length-prefixed, so one string cannot run into the next
    out.append(bytes);
}

void addList(QByteArray& out, const QStringList& list)
{
    addInt(out, list.size());
    for (const QString& item : list) addText(out, item);
}

void addValue(QByteArray& out, const FieldValue& value)
{
    addInt(out, static_cast<qint64>(value.form));
    addList(out, value.items);
}

void hashAction(QByteArray& out, const FieldAction& action)
{
    addText(out, action.type);
    addText(out, action.script);
    addInt(out, action.chained);
    // T9 (D9-20): what it does.
    addText(out, QLatin1String(outlineActionKindName(action.target.kind)));
    addInt(out, action.target.destination.pageIndex);
    addText(out, action.target.name);
    addText(out, action.target.file);
    addText(out, action.target.uri);
    addInt(out, action.target.hide ? 1 : 0);
    addList(out, action.fields);
    addInt(out, action.flags);
    addInt(out, static_cast<qint64>(action.next.size()));
    for (const FieldAction& next : action.next) hashAction(out, next);
}

void hashActions(QByteArray& out, const FieldActions& actions)
{
    addInt(out, static_cast<qint64>(actions.size()));
    for (const auto& [trigger, action] : actions) {
        addText(out, trigger);
        hashAction(out, action);
    }
}

void addColour(QByteArray& out, const std::vector<double>& colour)
{
    addInt(out, static_cast<qint64>(colour.size()));
    for (const double component : colour) addReal(out, component);
}

void addId(QByteArray& out, const FieldId& id)
{
    addText(out, id.toString());
}

} // namespace

FormModel::FormModel()
    : refusal_(Error{ErrorCode::Unavailable, QLatin1String("error.edit.notAssessed"), QString()})
{
}

FormModel FormModel::fromReading(Reading reading)
{
    FormModel model;
    model.refusal_.reset();
    model.present_ = reading.present;
    model.fields_ = std::move(reading.fields);
    model.calculationOrder_ = std::move(reading.calculationOrder);
    model.documentScripts_ = std::move(reading.documentScripts);
    model.openAction_ = std::move(reading.openAction);
    model.tabs_ = std::move(reading.tabs);
    model.pages_ = std::move(reading.pages);
    model.pages_.resize(model.tabs_.size());
    model.needAppearances_ = reading.needAppearances;
    model.hasXfa_ = reading.hasXfa;
    model.sigFlags_ = reading.sigFlags;
    model.da_ = std::move(reading.da);
    model.quadding_ = reading.quadding;
    model.resourceFonts_ = std::move(reading.resourceFonts);
    model.notes_ = std::move(reading.notes);
    // A FORM READ ONLY UP TO A BOUND IS READ-ONLY: a field the walk never reached cannot be told from one that does
    // not exist, and a calculation or an import that names it would be refused for the wrong reason.
    if (model.truncated()) {
        long long object = -1;
        for (const FormNote& note : model.notes_) {
            if (note.kind == FormNoteKind::FieldLimit || note.kind == FormNoteKind::DepthLimit) {
                object = note.object;
                break;
            }
        }
        model.refusal_ = Error{ErrorCode::Corrupted, QLatin1String("error.form.truncated"), QString::number(object)};
    }
    return model;
}

FormModel FormModel::fromEngine(const std::vector<FormFieldFact>& facts, int pageCount, Error why)
{
    FormModel model;
    model.refusal_ = std::move(why);
    model.tabs_.assign(static_cast<std::size_t>(std::max(0, pageCount)), QString());
    model.pages_.resize(model.tabs_.size());
    std::map<QString, std::size_t> byName;
    for (const FormFieldFact& fact : facts) {
        if (fact.name.isEmpty()) continue;
        auto [found, inserted] = byName.emplace(fact.name, model.fields_.size());
        if (inserted) {
            FormField field;   // no identity: nothing is ever edited through an engine's reading
            field.name = fact.name;
            field.partialName = fact.name.section(QLatin1Char('.'), -1);
            field.type = fact.type;
            switch (fact.type) {
            case FieldType::Text: field.ft = QStringLiteral("Tx"); break;
            case FieldType::Signature: field.ft = QStringLiteral("Sig"); break;
            case FieldType::ComboBox:
            case FieldType::ListBox: field.ft = QStringLiteral("Ch"); break;
            case FieldType::PushButton:
            case FieldType::CheckBox:
            case FieldType::RadioButton: field.ft = QStringLiteral("Btn"); break;
            case FieldType::Unknown: break;
            }
            field.flags = fact.flags;
            if (!fact.value.isEmpty()) {
                const bool button = fact.type == FieldType::CheckBox || fact.type == FieldType::RadioButton;
                field.value = FieldValue{button ? ValueForm::Name : ValueForm::Text, QStringList{fact.value}};
            }
            model.fields_.push_back(std::move(field));
        }
        FormField& field = model.fields_[found->second];
        FieldWidget widget;
        widget.page = fact.page;
        widget.position = fact.position;
        field.widgets.push_back(widget);
        if (fact.page >= 0 && fact.page < pageCount) {
            model.pages_[static_cast<std::size_t>(fact.page)].push_back(
                WidgetRef{found->second, field.widgets.size() - 1});
        }
    }
    model.present_ = !model.fields_.empty();
    return model;
}

Status FormModel::status() const
{
    if (refusal_) return *refusal_;
    return Status{};
}

void FormModel::refuse(Error why)
{
    refusal_ = std::move(why);
}

Status FormModel::assess(const std::vector<FormFieldFact>& engine) const
{
    // TWO FIELDS, ONE NAME: the engine reads them as one field with both widgets, so a value set on one is shown in
    // the other (PDFium's `CPDF_InteractiveForm` files each terminal field under its full name).
    std::set<QString> names;
    for (const FormField& field : fields_) {
        if (!names.insert(field.name).second) return disagree(QStringLiteral("%1: two fields").arg(field.name));
    }

    std::map<std::pair<int, int>, const FormFieldFact*> at;
    for (const FormFieldFact& fact : engine) at.emplace(std::make_pair(fact.page, fact.position), &fact);

    // Every widget a page lists, as the engine reads the same entry. The value is named and never quoted: a
    // password's would reach the log (D9-5).
    std::set<std::pair<int, int>> listed;
    for (const FormField& field : fields_) {
        for (const FieldWidget& widget : field.widgets) {
            if (widget.page < 0) continue;
            listed.emplace(widget.page, widget.position);
            const auto found = at.find({widget.page, widget.position});
            if (found == at.end() || found->second->name.isEmpty()) {
                return disagree(QStringLiteral("%1: the engine reads no field on page %2")
                                    .arg(field.name)
                                    .arg(widget.page + 1));
            }
            const FormFieldFact& fact = *found->second;
            if (fact.name != field.name)
                return disagree(QStringLiteral("%1: the engine reads %2 on page %3").arg(field.name, fact.name).arg(widget.page + 1));
            if (fact.type != field.type) {
                return disagree(QStringLiteral("%1: type %2, the engine's %3")
                                    .arg(field.name, fieldTypeName(field.type), fieldTypeName(fact.type)));
            }
            if (fact.flags != field.flags)
                return disagree(QStringLiteral("%1: flags %2, the engine's %3").arg(field.name).arg(field.flags).arg(fact.flags));
            if (fact.widgets != static_cast<int>(field.widgets.size())) {
                return disagree(QStringLiteral("%1: %2 widget(s), the engine's %3")
                                    .arg(field.name)
                                    .arg(field.widgets.size())
                                    .arg(fact.widgets));
            }
            if (const std::optional<QString> value = field.comparableValue(); value && fact.value != *value)
                return disagree(QStringLiteral("%1: the value").arg(field.name));
        }
    }
    // And every field widget the engine reads, as an entry this reading lists.
    for (const FormFieldFact& fact : engine) {
        if (fact.name.isEmpty() || listed.count({fact.page, fact.position}) != 0) continue;
        return disagree(QStringLiteral("%1: on page %2, a field this reading does not list").arg(fact.name).arg(fact.page + 1));
    }
    return Status{};
}

std::optional<std::size_t> FormModel::find(const FieldId& id) const
{
    if (!id.isValid()) return std::nullopt;
    for (std::size_t index = 0; index < fields_.size(); ++index) {
        if (fields_[index].id == id) return index;
    }
    return std::nullopt;
}

std::optional<std::size_t> FormModel::findByName(const QString& fullName) const
{
    for (std::size_t index = 0; index < fields_.size(); ++index) {
        if (fields_[index].name == fullName) return index;
    }
    return std::nullopt;
}

std::vector<std::size_t> FormModel::fieldsUnder(const QString& name) const
{
    std::vector<std::size_t> out;
    if (name.isEmpty()) return out;
    const QString prefix = name + QLatin1Char('.');
    for (std::size_t index = 0; index < fields_.size(); ++index) {
        const QString& full = fields_[index].name;
        if (full == name || full.startsWith(prefix)) out.push_back(index);
    }
    return out;
}

std::vector<std::size_t> FormModel::requiredFields() const
{
    std::vector<std::size_t> out;
    for (std::size_t index = 0; index < fields_.size(); ++index) {
        if (fields_[index].isRequired()) out.push_back(index);
    }
    return out;
}

QString FormModel::tabs(int page) const
{
    if (page < 0 || page >= pageCount()) return QString();
    return tabs_[static_cast<std::size_t>(page)];
}

const std::vector<WidgetRef>& FormModel::widgetsOn(int page) const
{
    static const std::vector<WidgetRef> kNone;
    if (page < 0 || static_cast<std::size_t>(page) >= pages_.size()) return kNone;
    return pages_[static_cast<std::size_t>(page)];
}

bool FormModel::truncated() const noexcept
{
    for (const FormNote& note : notes_) {
        if (note.kind == FormNoteKind::FieldLimit || note.kind == FormNoteKind::DepthLimit) return true;
    }
    return false;
}

// ===========================================================================================
// Tab order (Stage 9 T6, D9-9)
// ===========================================================================================

std::vector<long long> FormModel::structureOrder(const TagTree& tags, int page)
{
    // DEPTH FIRST, in kid order -- the tree's reading order. Each element once: a tree that reaches one twice was said
    // at read (`TagTree`'s own bound), and walking it twice here would visit a widget twice.
    std::vector<long long> out;
    std::set<TagElementId> seen;
    std::vector<const TagKid*> stack;
    const auto pushKids = [&stack](const std::vector<TagKid>& kids) {
        for (auto it = kids.rbegin(); it != kids.rend(); ++it) stack.push_back(&*it);
    };
    pushKids(tags.rootKids());
    while (!stack.empty()) {
        const TagKid* kid = stack.back();
        stack.pop_back();
        if (kid->isElement) {
            if (!seen.insert(kid->element).second) continue;
            if (const TagElement* element = tags.find(kid->element)) pushKids(element->kids);
            continue;
        }
        const TagContent& content = kid->content;
        if (content.kind == TagContent::Kind::Object && content.object >= 0 && (content.page == page || content.page < 0))
            out.push_back(content.object);
    }
    return out;
}

namespace {

struct Placed {
    WidgetRef ref;
    PdfRect rect;
    int annots = 0;   // its place in the page's /Annots
};

// Rows (or, `columns`, columns): the first remaining widget along the reading axis starts a band, and every widget whose
// centre on the other axis lies inside its extent joins it; a band is read along its own axis. See `tabOrder`.
std::vector<WidgetRef> banded(std::vector<Placed> placed, bool columns)
{
    std::vector<WidgetRef> out;
    // The band's leader: the topmost (rows) or leftmost (columns), ties by /Annots order.
    const auto leads = [columns](const Placed& a, const Placed& b) {
        if (columns) {
            if (a.rect.left() != b.rect.left()) return a.rect.left() < b.rect.left();
        } else if (a.rect.top() != b.rect.top()) {
            return a.rect.top() > b.rect.top();
        }
        return a.annots < b.annots;
    };
    while (!placed.empty()) {
        const auto leader = std::min_element(placed.begin(), placed.end(), leads);
        const double low = columns ? leader->rect.left() : leader->rect.bottom();
        const double high = columns ? leader->rect.right() : leader->rect.top();
        std::vector<Placed> band{*leader};
        placed.erase(leader);
        for (auto it = placed.begin(); it != placed.end();) {
            const double centre = columns ? (it->rect.left() + it->rect.right()) / 2.0
                                          : (it->rect.bottom() + it->rect.top()) / 2.0;
            if (centre > low && centre < high) {
                band.push_back(*it);
                it = placed.erase(it);
            } else {
                ++it;
            }
        }
        // Along the band: left to right (rows), top to bottom (columns), ties by /Annots order.
        std::stable_sort(band.begin(), band.end(), [columns](const Placed& a, const Placed& b) {
            if (columns) {
                if (a.rect.top() != b.rect.top()) return a.rect.top() > b.rect.top();
            } else if (a.rect.left() != b.rect.left()) {
                return a.rect.left() < b.rect.left();
            }
            return a.annots < b.annots;
        });
        for (const Placed& p : band) out.push_back(p.ref);
    }
    return out;
}

} // namespace

std::vector<WidgetRef> FormModel::tabOrder(int page, const StructureOrder& structure) const
{
    const std::vector<WidgetRef>& annots = widgetsOn(page);
    const QString kind = tabs(page);
    if (kind == QLatin1String("S")) {
        std::vector<WidgetRef> out;
        std::vector<bool> taken(annots.size(), false);
        if (structure) {
            for (const long long object : structure(page)) {
                for (std::size_t i = 0; i < annots.size(); ++i) {
                    if (taken[i]) continue;
                    const FormField& field = fields_[annots[i].field];
                    const FieldWidget& widget = field.widgets[annots[i].widget];
                    if (widget.object >= 0 && widget.object == object) {
                        out.push_back(annots[i]);
                        taken[i] = true;
                    }
                }
            }
        }
        for (std::size_t i = 0; i < annots.size(); ++i)
            if (!taken[i]) out.push_back(annots[i]);
        return out;
    }
    if (kind != QLatin1String("R") && kind != QLatin1String("C")) return annots;

    std::vector<Placed> placed;
    std::vector<WidgetRef> unplaced;
    for (std::size_t i = 0; i < annots.size(); ++i) {
        const FieldWidget& widget = fields_[annots[i].field].widgets[annots[i].widget];
        if (widget.hasRect) placed.push_back(Placed{annots[i], widget.rect, static_cast<int>(i)});
        else unplaced.push_back(annots[i]);
    }
    std::vector<WidgetRef> out = banded(std::move(placed), kind == QLatin1String("C"));
    out.insert(out.end(), unplaced.begin(), unplaced.end());
    return out;
}

bool FormModel::isTabStop(const WidgetRef& ref) const
{
    if (!status()) return false;
    if (ref.field >= fields_.size()) return false;
    const FormField& field = fields_[ref.field];
    if (ref.widget >= field.widgets.size()) return false;
    switch (field.type) {
    case FieldType::Text:
    case FieldType::CheckBox:
    case FieldType::RadioButton:
    case FieldType::ComboBox:
    case FieldType::ListBox:
    case FieldType::PushButton:
        break;
    default:
        return false;
    }
    if (field.isReadOnly()) return false;
    const std::uint32_t flags = field.widgets[ref.widget].annotationFlags;
    return (flags & (AnnotationFlag::Hidden | AnnotationFlag::NoView)) == 0;
}

std::optional<WidgetRef> FormModel::nextTabStop(std::optional<WidgetRef> from, int startPage, bool forward,
                                                bool acrossPages, const StructureOrder& structure) const
{
    const int pages = pageCount();
    if (pages <= 0 || !status()) return std::nullopt;

    // Where `from` stands: its page, and its place in that page's order.
    int page = std::clamp(startPage, 0, pages - 1);
    std::optional<std::size_t> at;
    if (from && from->field < fields_.size() && from->widget < fields_[from->field].widgets.size()) {
        const int itsPage = fields_[from->field].widgets[from->widget].page;
        if (itsPage >= 0 && itsPage < pages) {
            page = itsPage;
            const std::vector<WidgetRef> order = tabOrder(page, structure);
            const auto found = std::find(order.begin(), order.end(), *from);
            if (found != order.end()) at = static_cast<std::size_t>(found - order.begin());
        }
    }

    // The rest of this page past `at` (or all of it), then -- across pages -- each page after it, wrapping, and finally
    // this page again up to `at`: every widget of the document once, the first stop found wins.
    const auto scan = [this](const std::vector<WidgetRef>& order, std::size_t begin, std::size_t end,
                             bool ahead) -> std::optional<WidgetRef> {
        if (ahead) {
            for (std::size_t i = begin; i < end; ++i)
                if (isTabStop(order[i])) return order[i];
        } else {
            for (std::size_t i = end; i > begin; --i)
                if (isTabStop(order[i - 1])) return order[i - 1];
        }
        return std::nullopt;
    };

    const std::vector<WidgetRef> here = tabOrder(page, structure);
    if (forward) {
        const std::size_t begin = at ? *at + 1 : 0;
        if (const auto stop = scan(here, begin, here.size(), true)) return stop;
    } else {
        const std::size_t end = at ? *at : here.size();
        if (const auto stop = scan(here, 0, end, false)) return stop;
    }
    if (!acrossPages) {
        // No `from`: the page's first (or last) stop was the whole search, and it found none.
        return std::nullopt;
    }
    for (int step = 1; step < pages; ++step) {
        const int next = forward ? (page + step) % pages : (page - step + pages) % pages;
        const std::vector<WidgetRef> order = tabOrder(next, structure);
        if (const auto stop = scan(order, 0, order.size(), forward)) return stop;
    }
    // Round the whole document: this page again, from its start (forward) or its end, up to and including `from`.
    if (at) {
        if (forward) {
            if (const auto stop = scan(here, 0, *at + 1, true)) return stop;
        } else if (const auto stop = scan(here, *at, here.size(), false)) {
            return stop;
        }
    }
    return std::nullopt;
}

FormField* FormModel::mutableField(const FieldId& id)
{
    const std::optional<std::size_t> index = find(id);
    return index ? &fields_[*index] : nullptr;
}

QByteArray FormModel::digest() const
{
    QByteArray buffer;
    addInt(buffer, refusal_ ? 0 : 1);
    addInt(buffer, present_ ? 1 : 0);
    addInt(buffer, static_cast<qint64>(fields_.size()));
    for (const FormField& field : fields_) {
        addId(buffer, field.id);
        addText(buffer, field.name);
        addText(buffer, field.partialName);
        addText(buffer, field.ft);
        addInt(buffer, static_cast<qint64>(field.type));
        addInt(buffer, field.flags);
        addValue(buffer, field.value);
        addValue(buffer, field.defaultValue);
        addInt(buffer, field.maxLen.value_or(-1));
        addInt(buffer, field.quadding);
        addText(buffer, field.da);
        addText(buffer, field.tooltip);
        addText(buffer, field.mappingName);
        addInt(buffer, static_cast<qint64>(field.options.size()));
        for (const FieldOption& option : field.options) {
            addText(buffer, option.exportValue);
            addText(buffer, option.display);
        }
        addInt(buffer, static_cast<qint64>(field.selected.size()));
        for (const int index : field.selected) addInt(buffer, index);
        addInt(buffer, static_cast<qint64>(field.widgets.size()));
        for (const FieldWidget& widget : field.widgets) {
            addInt(buffer, widget.object);
            addInt(buffer, widget.page);
            addInt(buffer, widget.position);
            addInt(buffer, widget.hasRect ? 1 : 0);
            addReal(buffer, widget.rect.origin.x);
            addReal(buffer, widget.rect.origin.y);
            addReal(buffer, widget.rect.size.width);
            addReal(buffer, widget.rect.size.height);
            addText(buffer, widget.state);
            addList(buffer, widget.states);
            addInt(buffer, widget.annotationFlags);
            addInt(buffer, widget.appearance ? 1 : 0);
            addText(buffer, widget.nm);
            hashActions(buffer, widget.actions);
            // T9 (D9-4): what a script's colours change.
            addColour(buffer, widget.look.border);
            addColour(buffer, widget.look.background);
        }
        hashActions(buffer, field.actions);
        addList(buffer, field.inherited);
        addInt(buffer, field.display ? 1 : 0);   // T5: what RawPage drew, or the file's own appearance
        if (field.display) addText(buffer, *field.display);
    }
    addInt(buffer, static_cast<qint64>(calculationOrder_.size()));
    for (const FieldId& id : calculationOrder_) addId(buffer, id);
    addInt(buffer, static_cast<qint64>(tabs_.size()));
    for (std::size_t page = 0; page < tabs_.size(); ++page) {
        addText(buffer, tabs_[page]);
        const std::vector<WidgetRef>& listed = widgetsOn(static_cast<int>(page));
        addInt(buffer, static_cast<qint64>(listed.size()));
        for (const WidgetRef& ref : listed) {
            addInt(buffer, static_cast<qint64>(ref.field));
            addInt(buffer, static_cast<qint64>(ref.widget));
        }
    }
    addInt(buffer, needAppearances_ ? 1 : 0);
    addInt(buffer, hasXfa_ ? 1 : 0);
    addInt(buffer, sigFlags_);
    addText(buffer, da_);
    addInt(buffer, quadding_);
    addList(buffer, resourceFonts_);
    addInt(buffer, openAction_ ? 1 : 0);   // T9 (D9-20)
    if (openAction_) hashAction(buffer, *openAction_);
    return QCryptographicHash::hash(buffer, QCryptographicHash::Sha256);
}

} // namespace rawpage::core
