// pdf/ops/OptimizeOps -- implementation. Stage 8 T7, D8-14 and D8-16. The header says what each pass does and when it
// leaves a thing as it was.

#include "pdf/ops/OptimizeOps.h"

#include "pdf/cos/FullWriter.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/CcittFilter.h"
#include "pdf/cos/filters/DctFilter.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/cos/filters/FlateFilter.h"
#include "pdf/cos/filters/JpxFilter.h"
#include "pdf/ops/ContentWalker.h"
#include "pdf/ops/FontSubsetter.h"
#include "pdf/ops/PageOps.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace rawpage::pdf::ops {
namespace {

using cos::CosObject;

bool isName(const CosObject& value, std::string_view name) { return value.isName() && value.text() == name; }

QString text(const std::string& value) { return QString::fromStdString(value); }

// A dictionary -- or a stream's dictionary, kept a stream -- without `keys`.
CosObject without(const CosObject& value, std::initializer_list<std::string_view> keys)
{
    std::vector<CosObject::Entry> entries;
    for (const CosObject::Entry& entry : value.entries())
        if (std::find(keys.begin(), keys.end(), entry.key) == keys.end()) entries.push_back(entry);
    return value.isStream() ? CosObject::makeStream(std::move(entries), cos::CosStreamData{}) : CosObject::makeDictionary(std::move(entries));
}

CosObject with(const CosObject& value, const std::string& key, CosObject item)
{
    CosObject out = without(value, {key});
    out.insert(key, std::move(item));
    return out;
}

CosObject name(const char* value) { return CosObject::makeName(value); }
CosObject integer(long long value) { return CosObject::makeInteger(value); }

// ---------------------------------------------------------------------------------------------
// Samples
// ---------------------------------------------------------------------------------------------
using Bytes = cos::Bytes;

std::size_t rowBytes(long long width, int components, int bits)
{
    return static_cast<std::size_t>((width * components * bits + 7) / 8);
}

// Samples of any depth as one byte each, scaled to 0 ... 255; 16 bits keep the high byte.
Bytes toEight(const Bytes& in, long long width, long long height, int components, int bits)
{
    if (bits == 8) return Bytes(in.begin(), in.begin() + static_cast<std::ptrdiff_t>(std::min(in.size(), rowBytes(width, components, 8) * static_cast<std::size_t>(height))));
    Bytes out;
    out.reserve(static_cast<std::size_t>(width * height * components));
    const std::size_t stride = rowBytes(width, components, bits);
    const int maximum = (1 << std::min(bits, 8)) - 1;
    for (long long y = 0; y < height; ++y) {
        const std::uint8_t* row = in.data() + stride * static_cast<std::size_t>(y);
        for (long long i = 0; i < width * components; ++i) {
            if (bits == 16) {
                out.push_back(row[i * 2]);
                continue;
            }
            const long long bit = i * bits;
            const int value = (row[bit / 8] >> (8 - bits - static_cast<int>(bit % 8))) & maximum;
            out.push_back(static_cast<std::uint8_t>(value * 255 / maximum));
        }
    }
    return out;
}

// Indices of `bits` each through a palette of `base` components: one byte each.
Bytes expandIndexed(const Bytes& in, long long width, long long height, int bits, const std::string& palette, int base, long long hival)
{
    Bytes out;
    out.reserve(static_cast<std::size_t>(width * height * base));
    const std::size_t stride = rowBytes(width, 1, bits);
    const int maximum = (1 << std::min(bits, 8)) - 1;
    for (long long y = 0; y < height; ++y) {
        const std::uint8_t* row = in.data() + stride * static_cast<std::size_t>(y);
        for (long long x = 0; x < width; ++x) {
            int index = 0;
            if (bits == 8) index = row[x];
            else if (bits == 16) index = row[x * 2];
            else index = (row[x * bits / 8] >> (8 - bits - static_cast<int>(x * bits % 8))) & maximum;
            index = std::min<long long>(index, hival);
            for (int c = 0; c < base; ++c) {
                const std::size_t at = static_cast<std::size_t>(index) * static_cast<std::size_t>(base) + static_cast<std::size_t>(c);
                out.push_back(at < palette.size() ? static_cast<std::uint8_t>(palette[at]) : 0);
            }
        }
    }
    return out;
}

// An Indexed image's INDICES resampled by the nearest sample -- a mean of indices means nothing -- and packed again at
// `bits`, so the palette and the `/Decode` stay as they were.
Bytes nearestIndices(const Bytes& in, long long width, long long height, int bits, long long toWidth, long long toHeight)
{
    const std::size_t stride = rowBytes(width, 1, bits);
    const std::size_t toStride = rowBytes(toWidth, 1, bits);
    const int maximum = (1 << std::min(bits, 8)) - 1;
    Bytes out(toStride * static_cast<std::size_t>(toHeight), 0);
    for (long long y = 0; y < toHeight; ++y) {
        const long long sy = std::min(height - 1, (2 * y + 1) * height / (2 * toHeight));
        const std::uint8_t* row = in.data() + stride * static_cast<std::size_t>(sy);
        std::uint8_t* to = out.data() + toStride * static_cast<std::size_t>(y);
        for (long long x = 0; x < toWidth; ++x) {
            const long long sx = std::min(width - 1, (2 * x + 1) * width / (2 * toWidth));
            if (bits == 8) {
                to[x] = row[sx];
            } else if (bits == 16) {
                to[x * 2] = row[sx * 2];
                to[x * 2 + 1] = row[sx * 2 + 1];
            } else {
                const int index = (row[sx * bits / 8] >> (8 - bits - static_cast<int>(sx * bits % 8))) & maximum;
                to[x * bits / 8] = static_cast<std::uint8_t>(to[x * bits / 8] | (index << (8 - bits - static_cast<int>(x * bits % 8))));
            }
        }
    }
    return out;
}

// By area: each new sample the mean of the old ones under it.
Bytes resample(const Bytes& in, long long width, long long height, int components, long long toWidth, long long toHeight)
{
    Bytes out(static_cast<std::size_t>(toWidth * toHeight * components));
    for (long long y = 0; y < toHeight; ++y) {
        const long long y0 = y * height / toHeight;
        const long long y1 = std::max(y0 + 1, (y + 1) * height / toHeight);
        for (long long x = 0; x < toWidth; ++x) {
            const long long x0 = x * width / toWidth;
            const long long x1 = std::max(x0 + 1, (x + 1) * width / toWidth);
            for (int c = 0; c < components; ++c) {
                unsigned long long sum = 0;
                for (long long sy = y0; sy < y1; ++sy)
                    for (long long sx = x0; sx < x1; ++sx)
                        sum += in[static_cast<std::size_t>((sy * width + sx) * components + c)];
                const unsigned long long count = static_cast<unsigned long long>((y1 - y0) * (x1 - x0));
                out[static_cast<std::size_t>((y * toWidth + x) * components + c)] = static_cast<std::uint8_t>((sum + count / 2) / count);
            }
        }
    }
    return out;
}

// One-bit samples, padded rows, from bytes of 0 ... 255: at least half way is a 1.
Bytes packBits(const Bytes& in, long long width, long long height)
{
    const std::size_t stride = rowBytes(width, 1, 1);
    Bytes out(stride * static_cast<std::size_t>(height), 0);
    for (long long y = 0; y < height; ++y)
        for (long long x = 0; x < width; ++x)
            if (in[static_cast<std::size_t>(y * width + x)] >= 128)
                out[stride * static_cast<std::size_t>(y) + static_cast<std::size_t>(x / 8)] |= static_cast<std::uint8_t>(0x80u >> (x % 8));
    return out;
}

std::optional<std::string> flatePredicted(const Bytes& samples, int components, int bits, long long width)
{
    const Bytes predicted = cos::applyPngPredictor(samples, components, bits, width);
    auto flated = cos::filters::flateEncode(std::string_view(reinterpret_cast<const char*>(predicted.data()), predicted.size()));
    if (!flated) return std::nullopt;
    return std::string(flated.value().begin(), flated.value().end());
}

CosObject predictorParms(int components, int bits, long long width)
{
    return CosObject::makeDictionary({{"Predictor", integer(15)}, {"Colors", integer(components)},
                                      {"BitsPerComponent", integer(bits)}, {"Columns", integer(width)}});
}

// ---------------------------------------------------------------------------------------------
// The passes
// ---------------------------------------------------------------------------------------------
struct Edit {
    CosObject value;
    std::optional<std::string> data;
    bool fresh = false;
};

class Optimizer {
public:
    Optimizer(cos::XrefTable& table, const core::OptimizeOptions& options, const core::RewriteEngine& engine,
              cos::ObjectDelta& delta, std::vector<core::RewriteEntry>& entries, const std::function<bool()>& stop)
        : table_(table), options_(options), engine_(engine), delta_(delta), entries_(entries), stop_(stop)
    {
    }

    // False when it was stopped (`OptimizeOps::run`'s `stop`): nothing is put in the delta.
    bool run()
    {
        if (options_.discard != 0) discard();
        if (options_.images.enabled && !stopped()) images();
        if (options_.fonts.any() && !stopped()) fonts();
        if ((options_.flateWasteful || options_.lzwAlways) && !stopped()) flateWasteful();
        if (options_.balancePageTree && !stopped()) balance();
        if (stopped()) return false;
        for (auto& [number, edit] : edits_) {
            if (edit.fresh) delta_.define(number, std::move(edit.value), std::move(edit.data));
            else delta_.replace(number, std::move(edit.value), std::move(edit.data));
        }
        return true;
    }

private:
    // Asked between units of work; once true, true for the rest of the run.
    bool stopped()
    {
        if (!halted_ && stop_ && stop_()) halted_ = true;
        return halted_;
    }

    // --- What an object is now: this pass's value, or the file's --------------------------------
    const CosObject* current(long long number)
    {
        if (const auto edited = edits_.find(number); edited != edits_.end()) return &edited->second.value;
        if (const auto cached = cache_.find(number); cached != cache_.end()) return cached->second ? &*cached->second : nullptr;
        auto fetched = table_.fetch(number);
        auto& slot = cache_[number];
        if (fetched) {
            slot = std::move(fetched).value().object;
            slot->clearSpansRecursively();
        }
        return slot ? &*slot : nullptr;
    }
    // The file's value with its spans, for a stream's encoded data and decoding.
    std::optional<CosObject> original(long long number)
    {
        auto fetched = table_.fetch(number);
        if (!fetched) return std::nullopt;
        return std::move(fetched).value().object;
    }
    std::string rawData(long long number)
    {
        if (const auto edited = edits_.find(number); edited != edits_.end() && edited->second.data) return *edited->second.data;
        const std::optional<CosObject> value = original(number);
        if (!value || !value->isStream()) return {};
        return std::string(value->rawStreamData(table_.sourceOf(number)));
    }
    void set(long long number, CosObject value)
    {
        value.clearSpansRecursively();
        std::optional<std::string> data;
        if (value.isStream()) data = rawData(number);
        auto& edit = edits_[number];
        edit.value = std::move(value);
        if (data) edit.data = std::move(data);
    }
    void setStream(long long number, CosObject value, std::string data)
    {
        auto& edit = edits_[number];
        edit.value = std::move(value);
        edit.data = std::move(data);
    }
    const CosObject* resolve(const CosObject& value) { return value.isReference() ? current(value.reference().number) : &value; }
    void note(const char* key, long long object, QString context) { entries_.push_back({QLatin1String(key), object, std::move(context)}); }

    // A dictionary held under `key` of `holder` -- direct, or an object of its own -- changed by `change`. Answers
    // whether anything was changed.
    template <typename Change>
    bool editHeld(long long holder, const char* key, Change change)
    {
        const CosObject* owner = current(holder);
        if (owner == nullptr || !owner->isDictionary()) return false;
        const CosObject* held = owner->find(key);
        if (held == nullptr) return false;
        if (held->isReference()) {
            const long long number = held->reference().number;
            const CosObject* value = current(number);
            if (value == nullptr) return false;
            std::optional<CosObject> changed = change(*value);
            if (!changed) return false;
            set(number, std::move(*changed));
            return true;
        }
        std::optional<CosObject> changed = change(*held);
        if (!changed) return false;
        set(holder, with(*owner, key, std::move(*changed)));
        return true;
    }

    bool dropKeys(long long number, std::initializer_list<std::string_view> keys)
    {
        const CosObject* value = current(number);
        if (value == nullptr || !value->isDictionary()) return false;
        bool any = false;
        for (const std::string_view key : keys) any = any || value->has(key);
        if (!any) return false;
        set(number, without(*value, keys));
        return true;
    }

    long long root()
    {
        const CosObject& value = table_.trailer().get("Root");
        return value.isReference() ? value.reference().number : -1;
    }

    std::vector<long long> pages()
    {
        std::vector<long long> out;
        if (auto walk = PageOps::walk(table_))
            for (const PageEntry& page : walk.value().pages) out.push_back(page.number);
        return out;
    }

    // --- D8-16: discards ----------------------------------------------------------------------
    void discard()
    {
        const unsigned flags = options_.discard;
        const long long catalog = root();
        if (catalog < 0 || current(catalog) == nullptr) return;
        std::map<std::string, int> counts;
        auto count = [&counts](const char* category, bool did) {
            if (did) ++counts[category];
        };
        const std::vector<long long> pageList = pages();

        if (flags & core::DiscardScripts) {
            count("scripts", dropKeys(catalog, {"AA"}));
            const CosObject* open = current(catalog) ? current(catalog)->find("OpenAction") : nullptr;
            if (open != nullptr) {
                const CosObject* action = resolve(*open);
                if (action != nullptr && action->isDictionary() && isName(action->get("S"), "JavaScript"))
                    count("scripts", dropKeys(catalog, {"OpenAction"}));
            }
            count("scripts", editNames(catalog, "JavaScript"));
            for (const long long page : pageList) count("scripts", dropKeys(page, {"AA"}));
            fields([&](long long field) { count("scripts", dropKeys(field, {"AA"})); });
        }
        if (flags & core::DiscardThumbnails)
            for (const long long page : pageList) count("thumbnails", dropKeys(page, {"Thumb"}));
        if (flags & core::DiscardBookmarks) {
            const CosObject* value = current(catalog);
            if (value->has("Outlines") || isName(value->get("PageMode"), "UseOutlines")) {
                CosObject next = without(*value, {"Outlines"});
                if (isName(next.get("PageMode"), "UseOutlines")) next = without(next, {"PageMode"});
                set(catalog, std::move(next));
                count("bookmarks", true);
            }
        }
        if (flags & core::DiscardMetadata) {
            count("metadata", dropKeys(catalog, {"Metadata"}));
            for (const long long page : pageList) count("metadata", dropKeys(page, {"Metadata"}));
            if (table_.trailer().has("Info")) {
                delta_.dropInfo();
                count("metadata", true);
            }
        }
        if (flags & core::DiscardAttachments) {
            count("attachments", editNames(catalog, "EmbeddedFiles"));
            count("attachments", dropKeys(catalog, {"AF"}));
            for (const long long page : pageList) count("attachments", dropKeys(page, {"AF"}));
        }
        if (flags & core::DiscardPrivateData) {
            count("privateData", dropKeys(catalog, {"PieceInfo"}));
            for (const long long page : pageList) count("privateData", dropKeys(page, {"PieceInfo"}));
        }
        if (flags & core::DiscardStructureTree) {
            count("structureTree", dropKeys(catalog, {"StructTreeRoot", "MarkInfo"}));
            for (const long long page : pageList) count("structureTree", dropKeys(page, {"StructParents"}));
        }
        if (flags & core::DiscardFormFields) count("formFields", dropKeys(catalog, {"AcroForm", "NeedsRendering"}));
        if (flags & core::DiscardAlternateImages)
            for (const long long image : imageObjects()) count("alternateImages", dropKeys(image, {"Alternates"}));

        // The annotations every page lists: those a box names leave the list; those that stay lose what a box names.
        for (const long long page : pageList) {
            const CosObject* value = current(page);
            if (value == nullptr || !value->has("Annots")) continue;
            const CosObject* list = resolve(value->get("Annots"));
            if (list == nullptr || !list->isArray()) continue;
            std::vector<CosObject> kept;
            bool changed = false;
            for (const CosObject& item : list->items()) {
                const CosObject* annotation = resolve(item);
                const std::string subtype = annotation != nullptr && annotation->isDictionary() ? annotation->get("Subtype").text() : std::string();
                const char* category = nullptr;
                if (subtype == "Link" && (flags & core::DiscardLinks)) category = "links";
                else if (subtype == "Widget" && (flags & core::DiscardFormFields)) category = "formFields";
                else if (subtype == "FileAttachment" && (flags & core::DiscardAttachments)) category = "attachments";
                else if (subtype != "Link" && subtype != "Widget" && !subtype.empty() && (flags & core::DiscardComments)) category = "comments";
                if (category != nullptr) {
                    ++counts[category];
                    changed = true;
                    continue;
                }
                kept.push_back(item);
                if (!item.isReference() || annotation == nullptr) continue;
                const long long number = item.reference().number;
                if (flags & core::DiscardScripts) {
                    count("scripts", dropKeys(number, {"AA"}));
                    const CosObject* now = current(number);
                    if (const CosObject* action = now->find("A")) {
                        const CosObject* resolved = resolve(*action);
                        if (resolved != nullptr && resolved->isDictionary() && isName(resolved->get("S"), "JavaScript"))
                            count("scripts", dropKeys(number, {"A"}));
                    }
                }
                if (flags & core::DiscardStructureTree) count("structureTree", dropKeys(number, {"StructParent"}));
            }
            if (!changed) continue;
            const CosObject& held = value->get("Annots");
            if (kept.empty()) {
                set(page, without(*current(page), {"Annots"}));
            } else if (held.isReference()) {
                set(held.reference().number, CosObject::makeArray(std::move(kept)));
            } else {
                set(page, with(*current(page), "Annots", CosObject::makeArray(std::move(kept))));
            }
        }
        for (const auto& [category, how] : counts)
            note("optimize.discarded", -1, QStringLiteral("%1 %2").arg(text(category)).arg(how));
    }

    // The catalog's `/Names` without `key`; and without `/Names` when nothing is left.
    bool editNames(long long catalog, const char* key)
    {
        const CosObject* value = current(catalog);
        const CosObject* names = value->find("Names");
        if (names == nullptr) return false;
        const CosObject* resolved = resolve(*names);
        if (resolved == nullptr || !resolved->isDictionary() || !resolved->has(key)) return false;
        CosObject next = without(*resolved, {key});
        if (next.entries().empty()) {
            set(catalog, without(*value, {"Names"}));
        } else if (names->isReference()) {
            set(names->reference().number, std::move(next));
        } else {
            set(catalog, with(*value, "Names", std::move(next)));
        }
        return true;
    }

    // Every field dictionary the form's `/Fields` tree holds, by number.
    template <typename Visit>
    void fields(Visit visit)
    {
        const CosObject* catalog = current(root());
        if (catalog == nullptr) return;
        const CosObject* form = resolve(catalog->get("AcroForm"));
        if (form == nullptr || !form->isDictionary()) return;
        std::vector<std::pair<CosObject, int>> todo;
        if (const CosObject* list = resolve(form->get("Fields")); list != nullptr && list->isArray())
            for (const CosObject& item : list->items()) todo.push_back({item, 0});
        std::set<long long> met;
        while (!todo.empty()) {
            auto [item, depth] = todo.back();
            todo.pop_back();
            if (!item.isReference() || depth > 64 || !met.insert(item.reference().number).second) continue;
            visit(item.reference().number);
            const CosObject* field = current(item.reference().number);
            if (field == nullptr) continue;
            if (const CosObject* kids = resolve(field->get("Kids")); kids != nullptr && kids->isArray())
                for (const CosObject& kid : kids->items()) todo.push_back({kid, depth + 1});
        }
    }

    // Every image XObject the trailer reaches.
    std::vector<long long> imageObjects()
    {
        if (!images_) {
            images_.emplace();
            for (const long long number : cos::FullWriter::reachable(table_)) {
                const CosObject* value = current(number);
                if (value != nullptr && value->isStream() && isName(value->get("Subtype"), "Image")) images_->push_back(number);
            }
        }
        return *images_;
    }

    // --- D8-14: images ------------------------------------------------------------------------
    struct Space {
        bool ok = false;
        std::string family;          // what to say when it is not
        int components = 0;          // of the samples as they will be written
        bool indexed = false;
        int base = 0;                // an Indexed space's base components
        long long hival = 0;
        std::string palette;
        CosObject baseSpace;         // an Indexed space's base, to write once it is expanded
    };

    Space spaceOf(const CosObject* value, int depth = 0)
    {
        Space out;
        if (value == nullptr || depth > 4) return out;
        if (value->isReference()) return spaceOf(current(value->reference().number), depth + 1);
        std::string family = value->isName() ? value->text() : value->isArray() && !value->items().empty() && value->items()[0].isName() ? value->items()[0].text() : std::string();
        out.family = family;
        if (family == "DeviceGray" || family == "CalGray" || family == "G") out.components = 1;
        else if (family == "DeviceRGB" || family == "CalRGB" || family == "RGB") out.components = 3;
        else if (family == "DeviceCMYK" || family == "CMYK") out.components = 4;
        else if (family == "ICCBased" && value->isArray() && value->items().size() > 1) {
            const CosObject* profile = resolve(value->items()[1]);
            if (profile != nullptr) out.components = static_cast<int>(profile->get("N").integerValue(0));
            if (out.components != 1 && out.components != 3 && out.components != 4) out.components = 0;
        } else if ((family == "Indexed" || family == "I") && value->isArray() && value->items().size() >= 4) {
            Space base = spaceOf(&value->items()[1], depth + 1);
            if (!base.ok || base.indexed) {
                out.family = "Indexed/" + base.family;
                return out;
            }
            out.indexed = true;
            out.base = base.components;
            out.components = 1;
            out.hival = std::clamp<long long>(value->items()[2].integerValue(0), 0, 255);
            out.baseSpace = value->items()[1];
            const CosObject& lookup = value->items()[3];
            if (lookup.isString()) {
                out.palette = lookup.text();
            } else if (lookup.isReference()) {
                std::optional<CosObject> stream = original(lookup.reference().number);
                if (stream && stream->isStream())
                    if (auto decoded = cos::decodeStream(*stream, table_.sourceOf(lookup.reference().number)))
                        out.palette.assign(decoded.value().begin(), decoded.value().end());
            }
            out.ok = true;
            return out;
        }
        out.ok = out.components > 0;
        return out;
    }

    std::string lastFilter(const CosObject& dict)
    {
        const CosObject& filter = dict.get("Filter");
        if (filter.isName()) return filter.text();
        if (filter.isArray() && !filter.items().empty() && filter.items().back().isName()) return filter.items().back().text();
        return {};
    }

    void left(long long number, const QString& why) { note("optimize.imageLeft", number, why); }

    void images()
    {
        // What each image is drawn at, at its largest -- trusted only where every page was read whole.
        std::map<long long, std::pair<double, double>> drawn;
        bool whole = false;
        if (const ContentUse* use = walked()) {
            whole = use->complete();
            for (const auto& [key, image] : use->images)
                if (key.place.empty() && !image.isInline) drawn[key.object] = {image.widest, image.tallest};
        }
        // Masks follow their image.
        std::set<long long> masks;
        for (const long long number : imageObjects()) {
            const CosObject* value = current(number);
            for (const char* key : {"SMask", "Mask"})
                if (const CosObject* mask = value->find(key); mask != nullptr && mask->isReference()) masks.insert(mask->reference().number);
        }
        for (const long long number : imageObjects()) {
            if (stopped()) return;
            if (masks.count(number) != 0) continue;
            const auto found = drawn.find(number);
            double ppi = 0.0;
            const CosObject* value = current(number);
            const long long width = value->get("Width").integerValue(0);
            const long long height = value->get("Height").integerValue(0);
            if (whole && found != drawn.end() && found->second.first > 0 && found->second.second > 0 && width > 0 && height > 0)
                ppi = std::min(static_cast<double>(width) * 72.0 / found->second.first, static_cast<double>(height) * 72.0 / found->second.second);
            image(number, ppi);
        }
    }

    // One image, drawn at most at `ppi` (0: not known).
    void image(long long number, double ppi)
    {
        const CosObject dict = *current(number);
        const long long width = dict.get("Width").integerValue(0);
        const long long height = dict.get("Height").integerValue(0);
        if (width <= 0 || height <= 0 || width > 65535 || height > 65535) return left(number, QStringLiteral("notDecoded"));
        if (dict.get("Mask").isArray()) return left(number, QStringLiteral("colourKey"));
        if (dict.has("Alternates")) return left(number, QStringLiteral("alternates"));
        if (dict.get("SMaskInData").integerValue(0) != 0) return left(number, QStringLiteral("mask"));
        const std::string filter = lastFilter(dict);
        const bool stencil = dict.get("ImageMask").booleanValue(false);
        const bool jpx = filter == "JPXDecode";
        const bool jbig2 = filter == "JBIG2Decode";
        Space space;
        if (stencil) {
            space.ok = true;
            space.components = 1;
        } else if (dict.has("ColorSpace")) {
            space = spaceOf(&dict.get("ColorSpace"));
            if (!space.ok) return left(number, QStringLiteral("colourSpace %1").arg(text(space.family.empty() ? "?" : space.family)));
        } else if (!jpx) {
            return left(number, QStringLiteral("colourSpace ?"));
        }
        if (space.indexed && dict.has("Decode")) return left(number, QStringLiteral("decode"));
        int bits = stencil ? 1 : static_cast<int>(dict.get("BitsPerComponent").integerValue(jpx ? 8 : 0));
        const core::ImageOptions& images = options_.images;
        const bool lossy = images.colour.jpegQuality > 0 || images.grey.jpegQuality > 0;

        // The samples.
        Bytes samples;
        std::optional<CosObject> source = original(number);
        if (!source || !source->isStream()) return left(number, QStringLiteral("notDecoded"));
        if (jbig2) {
            if (stencil || space.components != 1 || bits != 1 || space.indexed || dict.has("Decode")) return left(number, QStringLiteral("notDecoded"));
            if (!engine_.images) return left(number, QStringLiteral("notDecoded"));
            auto pixels = engine_.images(OptimizeOps::onePagePdf(table_, number));
            if (!pixels || pixels.value().width != width || pixels.value().height != height
                || pixels.value().grey.size() != static_cast<std::size_t>(width * height))
                return left(number, QStringLiteral("notDecoded"));
            samples = packBits(Bytes(pixels.value().grey.begin(), pixels.value().grey.end()), width, height);
        } else {
            if ((filter == "DCTDecode" || jpx) && !lossy) return;   // nothing lossless to do (the header)
            if (filter == "DCTDecode") {
                auto inspected = cos::filters::dctInspect(rawData(number));
                if (!inspected) return left(number, QStringLiteral("notDecoded"));
                if (inspected.value().adobeInverted) return left(number, QStringLiteral("inverted"));
                if (inspected.value().components != (space.indexed ? 1 : space.components) || inspected.value().width != width
                    || inspected.value().height != height)
                    return left(number, QStringLiteral("notDecoded"));
            }
            auto decoded = cos::decodeStream(*source, table_.sourceOf(number));
            if (!decoded) return left(number, QStringLiteral("notDecoded"));
            samples = std::move(decoded).value();
            if (jpx) {
                cos::filters::JpxInfo info;
                auto again = cos::filters::jpxDecode(rawData(number), info);
                if (!again || info.width != width || info.height != height) return left(number, QStringLiteral("notDecoded"));
                if (!dict.has("ColorSpace")) {
                    space.ok = true;
                    space.components = info.components;
                    space.family = info.components == 1 ? "DeviceGray" : info.components == 3 ? "DeviceRGB" : info.components == 4 ? "DeviceCMYK" : "";
                    if (space.family.empty()) return left(number, QStringLiteral("notDecoded"));
                }
                bits = 8;
            }
        }
        if (bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16) return left(number, QStringLiteral("notDecoded"));
        const int sampleComponents = space.indexed ? 1 : space.components;
        if (samples.size() < rowBytes(width, sampleComponents, bits) * static_cast<std::size_t>(height))
            return left(number, QStringLiteral("notDecoded"));

        const bool mono = !space.indexed && space.components == 1 && bits == 1;
        const core::ImageClassOptions& klass = mono ? images.monochrome : space.indexed ? (space.base == 1 ? images.grey : images.colour)
                                                : space.components == 1 ? images.grey : images.colour;
        long long toWidth = width;
        long long toHeight = height;
        if (klass.targetPpi > 0 && ppi > std::max(klass.thresholdPpi, klass.targetPpi)) {
            const double scale = klass.targetPpi / ppi;
            toWidth = std::max<long long>(1, std::llround(static_cast<double>(width) * scale));
            toHeight = std::max<long long>(1, std::llround(static_cast<double>(height) * scale));
        }
        const bool resampled = toWidth != width || toHeight != height;
        const std::string before = rawData(number);

        // The candidates, each a dictionary and its data; the smallest is written, if it is smaller than the image was.
        const CosObject base = without(dict, {"Filter", "DecodeParms", "Length", "DL", "Width", "Height", "BitsPerComponent"});
        struct Candidate {
            CosObject value;
            std::string data;
            QString codec;
        };
        std::vector<Candidate> candidates;
        auto offer = [&](CosObject value, std::optional<std::string> data, const char* codec) {
            if (data) candidates.push_back({std::move(value), std::move(*data), QLatin1String(codec)});
        };
        auto shaped = [&](long long w, long long h, int bpc) {
            CosObject value = base;
            value.insert("Width", integer(w));
            value.insert("Height", integer(h));
            value.insert("BitsPerComponent", integer(bpc));
            if ((jpx || jbig2) && !value.has("ColorSpace") && !stencil)
                value.insert("ColorSpace", name(jbig2 ? "DeviceGray" : space.family.c_str()));
            return value;
        };
        if (mono) {
            Bytes bitsOut = samples;
            if (resampled) bitsOut = packBits(resample(toEight(samples, width, height, 1, 1), width, height, 1, toWidth, toHeight), toWidth, toHeight);
            if (auto g4 = cos::filters::ccittEncodeG4(std::string_view(reinterpret_cast<const char*>(bitsOut.data()), bitsOut.size()),
                                                      static_cast<int>(toWidth), static_cast<int>(toHeight), false)) {
                CosObject value = shaped(toWidth, toHeight, 1);
                value.insert("Filter", name("CCITTFaxDecode"));
                value.insert("DecodeParms", CosObject::makeDictionary({{"K", integer(-1)}, {"Columns", integer(toWidth)}, {"Rows", integer(toHeight)}}));
                offer(std::move(value), std::string(g4.value().begin(), g4.value().end()), "CCITTFax");
            }
        } else {
            if (!resampled) {
                // Lossless: the samples as they are, in their own space and depth, Flate with the predictor.
                CosObject value = shaped(width, height, bits);
                value.insert("Filter", name("FlateDecode"));
                value.insert("DecodeParms", predictorParms(sampleComponents, bits, width));
                offer(std::move(value), flatePredicted(samples, sampleComponents, bits, width), "Flate");
            } else if (space.indexed) {
                // Resampled and still Indexed: its indices by the nearest sample, the palette kept.
                CosObject value = shaped(toWidth, toHeight, bits);
                value.insert("Filter", name("FlateDecode"));
                value.insert("DecodeParms", predictorParms(1, bits, toWidth));
                offer(std::move(value), flatePredicted(nearestIndices(samples, width, height, bits, toWidth, toHeight), 1, bits, toWidth), "Flate");
            }
            if (klass.jpegQuality > 0 || resampled) {
                // Eight bits, an Indexed space expanded to its base, resampled; then Flate, and JPEG where lossy is asked.
                int components = space.components;
                Bytes eight;
                CosObject value = shaped(toWidth, toHeight, 8);
                if (space.indexed) {
                    eight = expandIndexed(samples, width, height, bits, space.palette, space.base, space.hival);
                    components = space.base;
                    value = with(without(value, {"Decode"}), "ColorSpace", space.baseSpace);
                } else {
                    eight = toEight(samples, width, height, components, bits);
                }
                if (resampled) eight = resample(eight, width, height, components, toWidth, toHeight);
                CosObject flate = value;
                flate.insert("Filter", name("FlateDecode"));
                flate.insert("DecodeParms", predictorParms(components, 8, toWidth));
                offer(std::move(flate), flatePredicted(eight, components, 8, toWidth), "Flate");
                if (klass.jpegQuality > 0) {
                    auto encoded = cos::filters::dctEncode(std::string_view(reinterpret_cast<const char*>(eight.data()), eight.size()),
                                                           static_cast<int>(toWidth), static_cast<int>(toHeight), components, klass.jpegQuality);
                    if (encoded) {
                        CosObject jpeg = value;
                        jpeg.insert("Filter", name("DCTDecode"));
                        offer(std::move(jpeg), std::string(encoded.value().begin(), encoded.value().end()), "DCT");
                    }
                }
            }
        }
        if (candidates.empty()) return left(number, QStringLiteral("notDecoded"));
        Candidate& best = *std::min_element(candidates.begin(), candidates.end(),
                                            [](const Candidate& a, const Candidate& b) { return a.data.size() < b.data.size(); });
        if (best.data.size() >= before.size()) {
            note("optimize.imageKept", number, QStringLiteral("%1x%2 %3").arg(width).arg(height).arg(before.size()));
            return;
        }
        // Its masks, the same ratio -- all of them, or the image is left as it was.
        std::vector<std::pair<long long, Candidate>> masks;
        if (resampled) {
            for (const char* key : {"SMask", "Mask"}) {
                const CosObject* mask = dict.find(key);
                if (mask == nullptr || !mask->isReference()) continue;
                auto followed = followMask(mask->reference().number, std::string(key) == "SMask", width, height, toWidth, toHeight);
                if (!followed) return left(number, QStringLiteral("mask"));
                masks.push_back({mask->reference().number, {std::move(followed->first), std::move(followed->second), {}}});
            }
        }
        for (auto& [mask, written] : masks) setStream(mask, std::move(written.value), std::move(written.data));
        note("optimize.imageWritten", number,
             QStringLiteral("%1 %2x%3 %4 %5").arg(best.codec).arg(toWidth).arg(toHeight).arg(before.size()).arg(best.data.size()));
        setStream(number, std::move(best.value), std::move(best.data));
    }

    // A soft mask (grey, Flate) or a stencil mask (Group 4) resampled as its image was.
    std::optional<std::pair<CosObject, std::string>> followMask(long long number, bool soft, long long imageWidth, long long imageHeight,
                                                                long long toWidth, long long toHeight)
    {
        const CosObject* value = current(number);
        std::optional<CosObject> source = original(number);
        if (value == nullptr || !source || !source->isStream()) return std::nullopt;
        const long long width = value->get("Width").integerValue(0);
        const long long height = value->get("Height").integerValue(0);
        const int bits = soft ? static_cast<int>(value->get("BitsPerComponent").integerValue(8)) : 1;
        if (width <= 0 || height <= 0 || (bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16)) return std::nullopt;
        auto decoded = cos::decodeStream(*source, table_.sourceOf(number));
        if (!decoded || decoded.value().size() < rowBytes(width, 1, bits) * static_cast<std::size_t>(height)) return std::nullopt;
        const long long w = std::max<long long>(1, std::llround(static_cast<double>(width) * static_cast<double>(toWidth) / static_cast<double>(imageWidth)));
        const long long h = std::max<long long>(1, std::llround(static_cast<double>(height) * static_cast<double>(toHeight) / static_cast<double>(imageHeight)));
        const Bytes eight = resample(toEight(decoded.value(), width, height, 1, bits), width, height, 1, w, h);
        CosObject next = without(*value, {"Filter", "DecodeParms", "Length", "DL", "Width", "Height", "BitsPerComponent"});
        next.insert("Width", integer(w));
        next.insert("Height", integer(h));
        next.insert("BitsPerComponent", integer(soft ? 8 : 1));
        std::string data;
        if (soft) {
            std::optional<std::string> flate = flatePredicted(eight, 1, 8, w);
            if (!flate) return std::nullopt;
            data = std::move(*flate);
            next.insert("Filter", name("FlateDecode"));
            next.insert("DecodeParms", predictorParms(1, 8, w));
        } else {
            const Bytes packed = packBits(eight, w, h);
            auto g4 = cos::filters::ccittEncodeG4(std::string_view(reinterpret_cast<const char*>(packed.data()), packed.size()),
                                                  static_cast<int>(w), static_cast<int>(h), false);
            if (!g4) return std::nullopt;
            data.assign(g4.value().begin(), g4.value().end());
            next.insert("Filter", name("CCITTFaxDecode"));
            next.insert("DecodeParms", CosObject::makeDictionary({{"K", integer(-1)}, {"Columns", integer(w)}, {"Rows", integer(h)}}));
        }
        return std::make_pair(std::move(next), std::move(data));
    }

    // --- D8-16: clean-up ----------------------------------------------------------------------
    void flateWasteful()
    {
        for (const long long number : cos::FullWriter::reachable(table_)) {
            if (edits_.count(number) != 0 && edits_.at(number).data) continue;   // written already
            const CosObject* value = current(number);
            if (value == nullptr || !value->isStream()) continue;
            const CosObject& filter = value->get("Filter");
            std::vector<CosObject> filters = filter.isArray() ? filter.items() : filter.isName() ? std::vector<CosObject>{filter} : std::vector<CosObject>{};
            const CosObject& parms = value->get("DecodeParms");
            std::vector<CosObject> parmList = parms.isArray() ? parms.items() : std::vector<CosObject>(filters.size(), parms);
            parmList.resize(filters.size(), CosObject::makeNull());
            // The leading structural filters, and whether a wasteful one is among them.
            std::size_t lead = 0;
            bool wasteful = false;
            bool lzw = false;   // Stage 8 T11: what PDF/A forbids, written with Flate whatever its size (`lzwAlways`)
            for (; lead < filters.size(); ++lead) {
                const auto kind = filters[lead].isName() ? cos::filterKindFromName(filters[lead].text()) : std::nullopt;
                if (!kind || !cos::isLossless(*kind)) break;
                wasteful = wasteful || *kind == cos::FilterKind::AsciiHex || *kind == cos::FilterKind::Ascii85 || *kind == cos::FilterKind::LZW;
                lzw = lzw || *kind == cos::FilterKind::LZW;
            }
            const bool always = lzw && options_.lzwAlways;
            if (!(options_.flateWasteful ? wasteful : always)) continue;
            const std::string raw = rawData(number);
            Bytes data(raw.begin(), raw.end());
            bool ok = true;
            for (std::size_t i = 0; i < lead && ok; ++i) {
                const CosObject* p = resolve(parmList[i]);
                auto decoded = cos::decodeFilter(*cos::filterKindFromName(filters[i].text()),
                                                 std::string_view(reinterpret_cast<const char*>(data.data()), data.size()),
                                                 cos::decodeParmsFrom(p != nullptr ? *p : CosObject::makeNull()));
                if (!decoded) ok = false;
                else data = std::move(decoded).value();
            }
            if (!ok) continue;
            auto flated = cos::filters::flateEncode(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
            if (!flated || (flated.value().size() > raw.size() && !always)) continue;
            std::vector<CosObject> nextFilters{name("FlateDecode")};
            std::vector<CosObject> nextParms{CosObject::makeNull()};
            bool anyParms = false;
            for (std::size_t i = lead; i < filters.size(); ++i) {
                nextFilters.push_back(filters[i]);
                nextParms.push_back(parmList[i]);
                anyParms = anyParms || !parmList[i].isNull();
            }
            CosObject next = without(*value, {"Filter", "DecodeParms", "Length", "DL"});
            next.insert("Filter", nextFilters.size() == 1 ? nextFilters[0] : CosObject::makeArray(nextFilters));
            if (anyParms) next.insert("DecodeParms", CosObject::makeArray(nextParms));
            note("optimize.flated", number, QStringLiteral("%1 %2").arg(raw.size()).arg(flated.value().size()));
            setStream(number, std::move(next), std::string(flated.value().begin(), flated.value().end()));
        }
    }

    void balance()
    {
        auto shape = PageOps::shape(table_);
        if (!shape || shape.value().nodes.empty()) return;
        const PageTreeShape& tree = shape.value();
        std::vector<long long> order;
        std::vector<int> depthOf;   // of each node
        depthOf.assign(tree.nodes.size(), 0);
        bool tooWide = false;
        int deepest = 0;
        std::set<int> pageDepths;
        for (std::size_t at = 0; at < tree.nodes.size(); ++at) {
            const PageTreeNode& node = tree.nodes[at];
            if (node.parent >= 0) depthOf[at] = depthOf[static_cast<std::size_t>(node.parent)] + 1;
            tooWide = tooWide || static_cast<int>(node.kids.size()) > OptimizeOps::kMaxKids;
            for (const PageTreeNode::Kid& kid : node.kids)
                if (kid.leaf) pageDepths.insert(depthOf[at] + 1), deepest = std::max(deepest, depthOf[at] + 1);
        }
        if (!tooWide && pageDepths.size() <= 1) return;
        if (auto walk = PageOps::walk(table_))
            for (const PageEntry& page : walk.value().pages) order.push_back(page.number);
        if (order.empty()) return;
        const std::vector<std::map<std::string, CosObject>> inherited = PageOps::inheritedValues(table_, tree);
        const long long rootNode = tree.nodes[0].number;

        // Each page with what it inherited written on it.
        for (const long long page : order) {
            const auto parent = tree.parentOf.find(page);
            if (parent == tree.parentOf.end()) return;   // a page the shape does not hold: leave the tree
            const CosObject* value = current(page);
            if (value == nullptr) return;
            CosObject next = *value;
            for (const auto& [key, held] : inherited[static_cast<std::size_t>(parent->second)])
                if (!next.has(key)) next.insert(key, held);
            pageValues_[page] = std::move(next);
        }
        // Levels of at most `kMaxKids`, as evenly as they divide, until one holds them all.
        std::vector<long long> members(order.begin(), order.end());
        std::vector<long long> memberCounts(order.size(), 1);
        bool leaves = true;
        while (static_cast<int>(members.size()) > OptimizeOps::kMaxKids) {
            const std::size_t groups = (members.size() + OptimizeOps::kMaxKids - 1) / OptimizeOps::kMaxKids;
            std::vector<long long> nextMembers;
            std::vector<long long> nextCounts;
            std::size_t at = 0;
            for (std::size_t g = 0; g < groups; ++g) {
                const std::size_t take = members.size() / groups + (g < members.size() % groups ? 1 : 0);
                const long long node = delta_.reserve();
                std::vector<CosObject> kids;
                long long count = 0;
                for (std::size_t k = 0; k < take; ++k, ++at) {
                    kids.push_back(CosObject::makeReference(members[at], 0));
                    count += memberCounts[at];
                    setParent(members[at], node, leaves);
                }
                newNodes_[node] = {std::move(kids), count};
                nextMembers.push_back(node);
                nextCounts.push_back(count);
            }
            members = std::move(nextMembers);
            memberCounts = std::move(nextCounts);
            leaves = false;
        }
        std::vector<CosObject> kids;
        long long count = 0;
        for (std::size_t at = 0; at < members.size(); ++at) {
            kids.push_back(CosObject::makeReference(members[at], 0));
            count += memberCounts[at];
            setParent(members[at], rootNode, leaves);
        }
        const CosObject* rootValue = current(rootNode);
        if (rootValue == nullptr) return;
        CosObject nextRoot = without(*rootValue, {"Kids", "Count"});
        nextRoot.insert("Kids", CosObject::makeArray(std::move(kids)));
        nextRoot.insert("Count", integer(count));
        set(rootNode, std::move(nextRoot));
        for (auto& [page, value] : pageValues_) set(page, std::move(value));
        for (auto& [node, held] : newNodes_) {
            CosObject value = CosObject::makeDictionary({{"Type", name("Pages")}, {"Parent", CosObject::makeReference(parents_.at(node), 0)},
                                                         {"Kids", CosObject::makeArray(std::move(held.first))}, {"Count", integer(held.second)}});
            auto& edit = edits_[node];
            edit.value = std::move(value);
            edit.fresh = true;
        }
        note("optimize.pageTreeBalanced", rootNode, QString::number(deepest));
    }

    // --- D8-15: fonts ------------------------------------------------------------------------------
    const ContentUse* walked()
    {
        if (!walkedOnce_) {
            walkedOnce_ = true;
            if (auto use = ContentWalker::document(table_)) use_ = std::move(use).value();
        }
        return use_ ? &*use_ : nullptr;
    }

    // A dictionary held directly or by reference: the dictionary and its number (-1 when direct).
    std::pair<const CosObject*, long long> held(const CosObject* owner, std::string_view key)
    {
        if (owner == nullptr) return {nullptr, -1};
        const CosObject* value = owner->find(key);
        if (value == nullptr) return {nullptr, -1};
        if (value->isReference()) return {current(value->reference().number), value->reference().number};
        return {value, -1};
    }

    // The fonts a person will type more letters in: every one `/AcroForm /DR` holds, and every one a `/DA` names --
    // through the form's `/DR`, the annotation's own, and the resources of each state of its normal appearance.
    std::set<long long> typedFonts()
    {
        std::set<long long> out;
        auto addAll = [&out, this](const CosObject* fontDict) {
            const CosObject* fonts = fontDict != nullptr ? resolve(*fontDict) : nullptr;
            if (fonts == nullptr || !fonts->isDictionary()) return;
            for (const CosObject::Entry& entry : fonts->entries())
                if (entry.value.isReference()) out.insert(entry.value.reference().number);
        };
        const long long catalog = root();
        const CosObject* form = held(current(catalog), "AcroForm").first;
        const CosObject* formFonts = nullptr;
        if (form != nullptr) {
            if (const CosObject* dr = held(form, "DR").first; dr != nullptr) formFonts = resolve(dr->get("Font"));
            addAll(formFonts);
        }
        auto named = [&](const CosObject* fonts, const std::string& key) {
            if (fonts == nullptr || !fonts->isDictionary()) return;
            if (const CosObject* font = fonts->find(key); font != nullptr && font->isReference()) out.insert(font->reference().number);
        };
        for (const long long page : pages()) {
            const CosObject* annots = held(current(page), "Annots").first;
            if (annots == nullptr || !annots->isArray()) continue;
            for (const CosObject& item : annots->items()) {
                const CosObject* annot = resolve(item);
                if (annot == nullptr || !annot->isDictionary()) continue;
                const CosObject& da = annot->get("DA");
                if (!da.isString()) continue;
                // `/Name size Tf`: the name before the last `Tf`'s size.
                const std::string& text = da.text();
                const std::size_t tf = text.rfind("Tf");
                const std::size_t slash = tf == std::string::npos ? std::string::npos : text.rfind('/', tf);
                if (slash == std::string::npos) continue;
                std::size_t end = slash + 1;
                while (end < tf && std::string_view(" \t\r\n").find(text[end]) == std::string_view::npos) ++end;
                const std::string key = text.substr(slash + 1, end - slash - 1);
                named(formFonts, key);
                if (const CosObject* dr = held(annot, "DR").first; dr != nullptr) named(resolve(dr->get("Font")), key);
                const CosObject* ap = held(annot, "AP").first;
                const CosObject* normal = ap != nullptr ? resolve(ap->get("N")) : nullptr;
                std::vector<const CosObject*> states;
                if (normal != nullptr && normal->isStream()) states.push_back(normal);
                else if (normal != nullptr && normal->isDictionary())
                    for (const CosObject::Entry& state : normal->entries()) states.push_back(resolve(state.value));
                for (const CosObject* state : states) {
                    if (state == nullptr || !state->isStream()) continue;
                    const CosObject* resources = resolve(state->get("Resources"));
                    if (resources != nullptr && resources->isDictionary()) named(resolve(resources->get("Font")), key);
                }
            }
        }
        return out;
    }

    // A simple font's encoding, as the subsetter reads it (`pdf/ops/FontSubsetter`, shared with the conformance checker).
    SimpleEncoding simpleEncoding(const CosObject& font)
    {
        return simpleEncodingOf(font, [this](const CosObject& value) { return resolve(value); });
    }

    struct FontFacts {
        long long font = -1;
        bool composite = false;
        std::string subtype;
        std::string baseFont;
        long long descendant = -1;        // a Type0's
        long long descriptor = -1;
        long long program = -1;
        std::string programKey;           // FontFile, FontFile2 or FontFile3
        std::optional<ProgramKind> kind;  // none: a program this does not cut (Type 1, a FontFile3 of another subtype)
    };

    std::optional<FontFacts> factsOf(long long number)
    {
        const CosObject* font = current(number);
        if (font == nullptr || !font->isDictionary()) return std::nullopt;
        FontFacts out;
        out.font = number;
        out.subtype = font->get("Subtype").isName() ? font->get("Subtype").text() : std::string();
        out.baseFont = font->get("BaseFont").isName() ? font->get("BaseFont").text() : std::string();
        const CosObject* described = font;
        if (out.subtype == "Type0") {
            out.composite = true;
            const CosObject* descendants = resolve(font->get("DescendantFonts"));
            if (descendants == nullptr || !descendants->isArray() || descendants->items().empty()
                || !descendants->items()[0].isReference())
                return out;
            out.descendant = descendants->items()[0].reference().number;
            described = current(out.descendant);
            if (described == nullptr) return out;
        }
        const CosObject& descriptor = described->get("FontDescriptor");
        if (!descriptor.isReference()) return out;
        out.descriptor = descriptor.reference().number;
        const CosObject* desc = current(out.descriptor);
        if (desc == nullptr || !desc->isDictionary()) return out;
        for (const char* key : {"FontFile", "FontFile2", "FontFile3"}) {
            const CosObject& file = desc->get(key);
            if (!file.isReference()) continue;
            out.program = file.reference().number;
            out.programKey = key;
            const CosObject* stream = current(out.program);
            const std::string sub = stream != nullptr && stream->get("Subtype").isName() ? stream->get("Subtype").text() : std::string();
            if (out.programKey == "FontFile2" || (out.programKey == "FontFile3" && sub == "OpenType")) out.kind = ProgramKind::Sfnt;
            else if (out.programKey == "FontFile3" && (sub == "Type1C" || sub == "CIDFontType0C")) out.kind = ProgramKind::Cff;
            break;
        }
        return out;
    }

    std::optional<std::string> decoded(long long number)
    {
        const std::optional<CosObject> value = original(number);
        if (!value || !value->isStream()) return std::nullopt;
        auto bytes = cos::decodeStream(*value, table_.sourceOf(number));
        if (!bytes) return std::nullopt;
        return std::string(bytes.value().begin(), bytes.value().end());
    }

    QString fontText(const FontFacts& facts, const char* why) { return QStringLiteral("%1 %2").arg(text(facts.baseFont), QLatin1String(why)); }

    // Unembedding (D8-15): a standard-14 name, and that face's widths code by code. Answers whether it was done.
    bool unembed(const FontFacts& facts, const std::map<long long, int>& descriptorUsers)
    {
        if (facts.composite || facts.subtype == "Type3" || facts.program < 0 || !isStandardName(facts.baseFont)) return false;
        const CosObject* font = current(facts.font);
        auto kept = [&](const char* why) {
            note("optimize.fontStandardKept", facts.font, fontText(facts, why));
            return false;
        };
        const SimpleEncoding encoding = simpleEncoding(*font);
        if (!encoding.known || encoding.base != SimpleEncoding::Base::WinAnsi || !encoding.differences.empty()) return kept("encoding");
        const CosObject* widths = resolve(font->get("Widths"));
        const long long first = font->get("FirstChar").integerValue(-1);
        if (widths == nullptr || !widths->isArray() || first < 0) return kept("widths");
        for (std::size_t i = 0; i < widths->items().size(); ++i) {
            const CosObject* width = resolve(widths->items()[i]);
            const double w = width != nullptr ? width->numberValue(0.0) : 0.0;
            const auto standard = standardWidth(facts.baseFont, static_cast<unsigned>(first + static_cast<long long>(i)));
            if (!standard) {
                if (w != 0.0) return kept(isStandardName(facts.baseFont) && facts.baseFont != "Helvetica" && facts.baseFont.rfind("Courier", 0) != 0 ? "metrics" : "widths");
                continue;
            }
            if (w != 0.0 && std::fabs(w - *standard) > 1.0) return kept("widths");
        }
        if (const auto users = descriptorUsers.find(facts.descriptor); users != descriptorUsers.end() && users->second > 1) return kept("shared");
        set(facts.descriptor, without(*current(facts.descriptor), {"FontFile", "FontFile2", "FontFile3", "CharSet", "CIDSet"}));
        note("optimize.fontUnembedded", facts.font, text(facts.baseFont));
        return true;
    }

    void fonts()
    {
        const core::FontOptions& options = options_.fonts;
        const ContentUse* use = walked();
        if (use == nullptr) return;
        const std::set<long long> typed = typedFonts();

        // Every font shown, and how many fonts share each descriptor.
        std::vector<std::pair<FontFacts, const FontUse*>> shown;
        std::map<long long, int> descriptorUsers;
        for (const auto& [key, fontUse] : use->fonts) {
            if (!key.place.empty()) {
                const CosObject& descriptor = fontUse.dictionary.get("FontDescriptor");
                if (options.subset && descriptor.isReference()) note("optimize.fontKept", -1, QStringLiteral("%1 direct").arg(text(
                    fontUse.dictionary.get("BaseFont").isName() ? fontUse.dictionary.get("BaseFont").text() : std::string("?"))));
                continue;
            }
            auto facts = factsOf(key.object);
            if (!facts) continue;
            if (facts->descriptor >= 0) ++descriptorUsers[facts->descriptor];
            shown.push_back({std::move(*facts), &fontUse});
        }

        struct Program {
            ProgramKind kind = ProgramKind::Sfnt;
            std::string key;
            std::vector<FontFacts> fonts;
            std::set<unsigned> glyphs;
            std::map<long long, std::set<unsigned>> cids;            // by descriptor
            std::map<long long, std::set<std::string>> names;        // by descriptor
            const char* why = nullptr;                               // a reason it stays whole
            std::optional<FontProgram> read;
        };
        std::map<long long, Program> programs;

        for (auto& [facts, fontUse] : shown) {
            if (facts.subtype == "Type3") {
                if (options.subset) note("optimize.fontKept", facts.font, fontText(facts, "type3"));
                continue;
            }
            if (facts.program < 0) {
                // A font only ever shown invisibly (render mode 3, an OCR layer) needs no program (Stage 8 T11).
                if (options.embedMissing && fontUse->rendered) embed(facts, *fontUse);
                continue;
            }
            if (options.unembedStandard && typed.count(facts.font) == 0 && unembed(facts, descriptorUsers)) continue;
            if (!options.subset) continue;
            Program& program = programs[facts.program];
            program.fonts.push_back(facts);
            auto whole = [&program](const char* why) {
                if (program.why == nullptr) program.why = why;
            };
            if (!facts.kind) { whole("kind"); continue; }
            program.kind = *facts.kind;
            program.key = facts.programKey;
            if (typed.count(facts.font) != 0) { whole("form"); continue; }
            if (!use->complete()) { whole("incomplete"); continue; }
            if (!fontUse->codesKnown) { whole("codes"); continue; }
            if (!program.read) {
                std::optional<std::string> bytes = decoded(facts.program);
                if (!bytes) { whole("refused"); continue; }
                auto read = FontProgram::read(std::move(*bytes), *facts.kind);
                if (!read) { whole("refused"); continue; }
                program.read = std::move(read).value();
            }
            const FontProgram& read = *program.read;
            std::optional<GlyphsShown> glyphs;
            const CosObject* font = current(facts.font);
            if (facts.composite) {
                const CosObject* encoding = resolve(font->get("Encoding"));
                std::optional<CidMapping> mapping;
                if (encoding != nullptr && encoding->isName() && (encoding->text() == "Identity-H" || encoding->text() == "Identity-V"))
                    mapping = CidMapping::identity();
                else if (encoding != nullptr && encoding->isStream() && font->get("Encoding").isReference())
                    if (auto cmap = decoded(font->get("Encoding").reference().number)) mapping = CidMapping::fromProgram(*cmap);
                if (!mapping) { whole("glyphs"); continue; }
                const CosObject* descendant = current(facts.descendant);
                const std::string descendantType = descendant != nullptr && descendant->get("Subtype").isName() ? descendant->get("Subtype").text() : std::string();
                std::optional<std::string> cidToGid;
                const CosObject& map = descendant != nullptr ? descendant->get("CIDToGIDMap") : CosObject::makeNull();
                if (map.isReference()) {
                    cidToGid = decoded(map.reference().number);
                    if (!cidToGid) { whole("glyphs"); continue; }
                } else if (!map.isNull() && !(map.isName() && map.text() == "Identity")) {
                    whole("glyphs");
                    continue;
                }
                glyphs = compositeGlyphs(read, descendantType == "CIDFontType2", *mapping, cidToGid, fontUse->codes);
            } else {
                const CosObject* descriptor = current(facts.descriptor);
                const bool symbolic = (descriptor->get("Flags").integerValue(0) & 4) != 0;
                glyphs = simpleGlyphs(read, facts.subtype == "TrueType" || facts.kind == ProgramKind::Sfnt, symbolic, simpleEncoding(*font), fontUse->codes);
            }
            if (!glyphs) { whole("glyphs"); continue; }
            program.glyphs.insert(glyphs->glyphs.begin(), glyphs->glyphs.end());
            const long long cidHolder = facts.descriptor;
            program.cids[cidHolder].insert(glyphs->cids.begin(), glyphs->cids.end());
            program.names[cidHolder].insert(glyphs->names.begin(), glyphs->names.end());
        }

        for (auto& [number, program] : programs) {
            if (stopped()) return;
            auto keptAll = [&](const char* why) {
                for (const FontFacts& facts : program.fonts) note("optimize.fontKept", facts.font, fontText(facts, why));
            };
            if (program.why != nullptr) { keptAll(program.why); continue; }
            if (!program.read) continue;
            auto cut = program.read->subset(program.glyphs);
            if (!cut) { keptAll("refused"); continue; }
            // It must read back, as a program of the same glyphs.
            auto reread = FontProgram::read(cut.value(), program.kind);
            if (!reread || reread.value().glyphCount() <= *program.glyphs.rbegin()) { keptAll("refused"); continue; }
            auto flated = cos::filters::flateEncode(cut.value());
            const std::string before = rawData(number);
            if (!flated || flated.value().size() >= before.size()) { keptAll("notSmaller"); continue; }
            const CosObject* stream = current(number);
            CosObject next = without(*stream, {"Filter", "DecodeParms", "Length", "Length1", "Length2", "Length3", "DL"});
            next.insert("Filter", name("FlateDecode"));
            if (program.key == "FontFile2") next.insert("Length1", integer(static_cast<long long>(cut.value().size())));
            setStream(number, std::move(next), std::string(flated.value().begin(), flated.value().end()));
            const std::string tag = subsetTag(number, program.glyphs);
            for (const FontFacts& facts : program.fonts) {
                const std::string tagged = tag + "+" + std::string(withoutTag(facts.baseFont));
                const CosObject* font = current(facts.font);
                if (font != nullptr && font->get("BaseFont").isName()) set(facts.font, with(*font, "BaseFont", CosObject::makeName(tagged)));
                if (facts.descendant >= 0)
                    if (const CosObject* descendant = current(facts.descendant); descendant != nullptr && descendant->get("BaseFont").isName())
                        set(facts.descendant, with(*descendant, "BaseFont", CosObject::makeName(tag + "+" + std::string(withoutTag(descendant->get("BaseFont").text())))));
                if (const CosObject* descriptor = current(facts.descriptor); descriptor != nullptr) {
                    CosObject nextDescriptor = *descriptor;
                    if (nextDescriptor.get("FontName").isName())
                        nextDescriptor = with(nextDescriptor, "FontName", CosObject::makeName(tag + "+" + std::string(withoutTag(nextDescriptor.get("FontName").text()))));
                    if (nextDescriptor.get("CharSet").isString() && program.kind == ProgramKind::Cff && !facts.composite) {
                        std::string charSet;
                        for (const std::string& glyphName : program.names[facts.descriptor]) charSet += "/" + glyphName;
                        nextDescriptor = with(nextDescriptor, "CharSet", CosObject::makeString(charSet));
                    }
                    set(facts.descriptor, std::move(nextDescriptor));
                    // `/CIDSet`: a bit for each CID the subset holds.
                    if (const CosObject& cidSet = current(facts.descriptor)->get("CIDSet"); facts.composite && cidSet.isReference()) {
                        const std::set<unsigned>& cids = program.cids[facts.descriptor];
                        std::string bits(cids.empty() ? 1 : (*cids.rbegin() / 8 + 1), '\0');
                        for (const unsigned cid : cids) bits[cid / 8] = static_cast<char>(static_cast<unsigned char>(bits[cid / 8]) | (0x80u >> (cid % 8)));
                        if (auto bitsFlated = cos::filters::flateEncode(bits)) {
                            const CosObject* setObject = current(cidSet.reference().number);
                            if (setObject != nullptr && setObject->isStream()) {
                                CosObject nextSet = without(*setObject, {"Filter", "DecodeParms", "Length", "DL"});
                                nextSet.insert("Filter", name("FlateDecode"));
                                setStream(cidSet.reference().number, std::move(nextSet), std::string(bitsFlated.value().begin(), bitsFlated.value().end()));
                            }
                        }
                    }
                }
                note("optimize.fontSubset", facts.font, QStringLiteral("%1 %2 %3 %4 %5").arg(text(tagged)).arg(program.glyphs.size())
                                                                .arg(program.read->glyphCount()).arg(before.size()).arg(flated.value().size()));
            }
        }
    }

    // Embedding (D8-15, PDF/A): the face the backend answers, if it permits embedding and its advances are the
    // document's widths; cut to what is shown unless it forbids subsetting.
    void embed(const FontFacts& facts, const FontUse& fontUse)
    {
        auto refuse = [&](const char* why) { note("optimize.fontRefused", facts.font, fontText(facts, why)); };
        if (!facts.composite && facts.subtype == "Type1" && facts.descriptor < 0 && facts.program < 0) return embedStandard(facts, fontUse);
        if (facts.composite || (facts.subtype != "TrueType" && facts.subtype != "Type1") || facts.descriptor < 0) return refuse("kind");
        if (!engine_.fonts) return refuse("none");
        const CosObject* font = current(facts.font);
        const CosObject* descriptor = current(facts.descriptor);
        if (font == nullptr || descriptor == nullptr) return refuse("kind");
        const long long flags = descriptor->get("Flags").integerValue(0);
        core::FontFaceRequest request;
        std::string family(withoutTag(facts.baseFont));
        const std::size_t comma = family.find(',');
        const bool boldName = family.find("Bold") != std::string::npos;
        if (comma != std::string::npos) family = family.substr(0, comma);
        request.family = text(family);
        request.weight = static_cast<int>(descriptor->get("FontWeight").numberValue(boldName ? 700 : 400));
        request.italic = (flags & 64) != 0 || descriptor->get("ItalicAngle").numberValue(0.0) != 0.0;
        request.serif = (flags & 2) != 0;
        request.fixedPitch = (flags & 1) != 0;
        request.symbolic = (flags & 4) != 0;
        auto bytes = engine_.fonts(request);
        if (!bytes || bytes.value().empty()) return refuse("none");
        auto read = FontProgram::read(std::move(bytes).value(), ProgramKind::Sfnt);
        if (!read) return refuse("refused");
        const FontProgram& face = read.value();
        const unsigned fsType = face.fsType().value_or(0);
        if ((fsType & 0x000f) == 0x0002 || (fsType & 0x0200) != 0) return refuse("fsType");
        if (!face.hasGlyf()) return refuse("kind");
        if (!fontUse.codesKnown) return refuse("glyphs");
        const SimpleEncoding encoding = simpleEncoding(*font);
        const bool symbolic = (flags & 4) != 0;
        auto glyphs = simpleGlyphs(face, true, symbolic, encoding, fontUse.codes);
        if (!glyphs) return refuse("glyphs");
        // Each code's glyphs advance as the document says, to a thousandth of an em.
        const CosObject* widths = resolve(font->get("Widths"));
        const long long first = font->get("FirstChar").integerValue(-1);
        if (widths == nullptr || !widths->isArray() || first < 0) return refuse("widths");
        for (const CharCode& code : fontUse.codes) {
            const long long at = static_cast<long long>(code.value) - first;
            if (at < 0 || at >= static_cast<long long>(widths->items().size())) return refuse("widths");
            const CosObject* width = resolve(widths->items()[static_cast<std::size_t>(at)]);
            const double w = width != nullptr ? width->numberValue(0.0) : 0.0;
            auto one = simpleGlyphs(face, true, symbolic, encoding, {code});
            if (!one) return refuse("glyphs");
            for (const unsigned glyph : one->glyphs) {
                if (glyph == 0) continue;
                const auto advance = face.advance(glyph);
                if (!advance || std::fabs(*advance * 1000.0 / face.unitsPerEm() - w) > 1.0) return refuse("widths");
            }
        }
        // A face that forbids subsetting (bit 8) is refused too: D8-15 embeds a face cut to what is shown, and a
        // whole system face in every conforming copy is not what a person asked for.
        if ((fsType & 0x0100) != 0) return refuse("fsType");
        auto cut = face.subset(glyphs->glyphs);
        if (!cut) return refuse("refused");
        const std::string program = std::move(cut).value();
        auto flated = cos::filters::flateEncode(program);
        if (!flated) return refuse("refused");
        const long long stream = delta_.reserve();
        auto& edit = edits_[stream];
        edit.value = CosObject::makeStream(std::vector<CosObject::Entry>{{"Filter", name("FlateDecode")}, {"Length1", integer(static_cast<long long>(program.size()))}},
                                           cos::CosStreamData{});
        edit.data = std::string(flated.value().begin(), flated.value().end());
        edit.fresh = true;
        const std::string tag = subsetTag(stream, glyphs->glyphs);
        const std::string tagged = tag + "+" + family;
        CosObject nextDescriptor = without(*descriptor, {"FontFile", "FontFile2", "FontFile3", "CharSet", "CIDSet"});
        nextDescriptor.insert("FontFile2", CosObject::makeReference(stream, 0));
        nextDescriptor = with(nextDescriptor, "FontName", CosObject::makeName(tagged));
        set(facts.descriptor, std::move(nextDescriptor));
        CosObject nextFont = with(*font, "BaseFont", CosObject::makeName(tagged));
        if (facts.subtype == "Type1") nextFont = with(nextFont, "Subtype", name("TrueType"));
        set(facts.font, std::move(nextFont));
        note("optimize.fontEmbedded", facts.font, QStringLiteral("%1 %2").arg(text(tagged)).arg(flated.value().size()));
    }

    // STAGE 8 T11: A STANDARD FONT WITH NO DESCRIPTOR -- `/Helvetica` as nearly every producer writes it, and what PDF/A
    // needs embedded whenever it is drawn. The face the backend answers for its family (Arial for Helvetica on Windows:
    // `core/render/FontSubstitution`) becomes a TrueType font: a descriptor built from the face, `/Widths` for the codes
    // from the first shown to the last -- the standard metrics where they are held (Helvetica's, the Couriers'), and the
    // face is refused when its advances are not those to a thousandth of an em (`widths`); the face's own advances where
    // they are not (`metrics` in the report's context) -- and `/WinAnsiEncoding`. A font written with no `/Encoding` reads
    // StandardEncoding, which WinAnsi agrees with on the printable ASCII codes but the two quotes; a code outside those,
    // or any other encoding, is refused (`encoding`): written as WinAnsi it would draw another glyph. Symbol and
    // ZapfDingbats are symbolic, and refused (`kind`).
    void embedStandard(const FontFacts& facts, const FontUse& fontUse)
    {
        auto refuse = [&](const char* why) { note("optimize.fontRefused", facts.font, fontText(facts, why)); };
        const std::string base(withoutTag(facts.baseFont));
        if (!isStandardName(base) || base == "Symbol" || base == "ZapfDingbats") return refuse("kind");
        if (!engine_.fonts) return refuse("none");
        const CosObject* font = current(facts.font);
        if (font == nullptr || !fontUse.codesKnown || fontUse.codes.empty()) return refuse(font == nullptr ? "kind" : "glyphs");
        const CosObject* encodingValue = resolve(font->get("Encoding"));
        const bool winAnsi = encodingValue != nullptr && encodingValue->isName() && encodingValue->text() == "WinAnsiEncoding";
        const bool standard = encodingValue == nullptr || encodingValue->isNull();
        if (!winAnsi && !standard) return refuse("encoding");
        for (const CharCode& code : fontUse.codes) {
            if (code.bytes != 1 || code.value > 255) return refuse("encoding");
            if (standard && (code.value < 32 || code.value > 126 || code.value == 0x27 || code.value == 0x60)) return refuse("encoding");
        }
        core::FontFaceRequest request;
        const std::size_t dash = base.find('-');
        const std::string family = dash == std::string::npos ? base : base.substr(0, dash);
        const std::string style = dash == std::string::npos ? std::string() : base.substr(dash + 1);
        request.family = text(family == "Times" ? std::string("Times") : family);
        request.weight = style.find("Bold") != std::string::npos ? 700 : 400;
        request.italic = style.find("Oblique") != std::string::npos || style.find("Italic") != std::string::npos;
        request.serif = family == "Times";
        request.fixedPitch = family == "Courier";
        auto bytes = engine_.fonts(request);
        if (!bytes || bytes.value().empty()) return refuse("none");
        auto read = FontProgram::read(std::move(bytes).value(), ProgramKind::Sfnt);
        if (!read) return refuse("refused");
        const FontProgram& face = read.value();
        const unsigned fsType = face.fsType().value_or(0);
        if ((fsType & 0x000f) == 0x0002 || (fsType & 0x0200) != 0 || (fsType & 0x0100) != 0) return refuse("fsType");
        if (!face.hasGlyf() || face.unitsPerEm() == 0) return refuse("kind");
        SimpleEncoding encoding;
        encoding.base = SimpleEncoding::Base::WinAnsi;
        auto glyphs = simpleGlyphs(face, true, false, encoding, fontUse.codes);
        if (!glyphs) return refuse("glyphs");
        const unsigned first = fontUse.codes.begin()->value;
        const unsigned last = fontUse.codes.rbegin()->value;
        std::vector<CosObject> widths;
        bool faceWidths = false;
        const double scale = 1000.0 / face.unitsPerEm();
        for (unsigned code = first; code <= last; ++code) {
            std::optional<double> advance;
            if (auto one = simpleGlyphs(face, true, false, encoding, {CharCode{code, 1}})) {
                for (const unsigned glyph : one->glyphs) {
                    if (glyph == 0) continue;
                    if (const auto a = face.advance(glyph)) advance = *a * scale;
                    break;
                }
            }
            const bool shown = fontUse.codes.count(CharCode{code, 1}) != 0;
            if (shown && !advance) return refuse("glyphs");
            if (const auto held = standardWidth(base, code)) {
                if (shown && std::fabs(*advance - *held) > 1.0) return refuse("widths");
                widths.push_back(integer(*held));
            } else {
                faceWidths = faceWidths || shown;
                widths.push_back(integer(advance ? static_cast<long long>(std::lround(*advance)) : 0));
            }
        }
        auto cut = face.subset(glyphs->glyphs);
        if (!cut) return refuse("refused");
        const std::string program = std::move(cut).value();
        auto flated = cos::filters::flateEncode(program);
        if (!flated) return refuse("refused");
        const long long stream = delta_.reserve();
        auto& file = edits_[stream];
        file.value = CosObject::makeStream(std::vector<CosObject::Entry>{{"Filter", name("FlateDecode")}, {"Length1", integer(static_cast<long long>(program.size()))}},
                                           cos::CosStreamData{});
        file.data = std::string(flated.value().begin(), flated.value().end());
        file.fresh = true;
        const std::string tagged = subsetTag(stream, glyphs->glyphs) + "+" + base;
        const FontProgram::Metrics m = face.metrics();
        const auto units = [scale](int value) { return integer(static_cast<long long>(std::lround(value * scale))); };
        long long flags = 32;   // non-symbolic
        if (request.fixedPitch) flags |= 1;
        if (request.serif) flags |= 2;
        if (request.italic) flags |= 64;
        const long long descriptor = delta_.reserve();
        auto& described = edits_[descriptor];
        described.value = CosObject::makeDictionary(
            {{"Type", name("FontDescriptor")}, {"FontName", CosObject::makeName(tagged)}, {"Flags", integer(flags)},
             {"FontBBox", CosObject::makeArray({units(m.xMin), units(m.yMin), units(m.xMax), units(m.yMax)})},
             {"ItalicAngle", CosObject::makeReal(m.italicAngle)}, {"Ascent", units(m.ascent)}, {"Descent", units(m.descent)},
             {"CapHeight", units(m.capHeight)}, {"StemV", integer(m.weight >= 600 ? 140 : 80)},
             {"FontFile2", CosObject::makeReference(stream, 0)}});
        described.fresh = true;
        CosObject next = without(*font, {"Subtype", "BaseFont", "FirstChar", "LastChar", "Widths", "FontDescriptor", "Encoding"});
        next.insert("Subtype", name("TrueType"));
        next.insert("BaseFont", CosObject::makeName(tagged));
        next.insert("FirstChar", integer(first));
        next.insert("LastChar", integer(last));
        next.insert("Widths", CosObject::makeArray(std::move(widths)));
        next.insert("FontDescriptor", CosObject::makeReference(descriptor, 0));
        next.insert("Encoding", name("WinAnsiEncoding"));
        set(facts.font, std::move(next));
        note("optimize.fontEmbedded", facts.font, QStringLiteral("%1 %2%3").arg(text(tagged)).arg(flated.value().size())
                                                      .arg(faceWidths ? QStringLiteral(" metrics") : QString()));
    }

    void setParent(long long member, long long parent, bool isPage)
    {
        if (isPage) pageValues_[member] = with(pageValues_.at(member), "Parent", CosObject::makeReference(parent, 0));
        else parents_[member] = parent;
    }

    cos::XrefTable& table_;
    const core::OptimizeOptions& options_;
    const core::RewriteEngine& engine_;
    cos::ObjectDelta& delta_;
    bool walkedOnce_ = false;
    std::optional<ContentUse> use_;
    std::vector<core::RewriteEntry>& entries_;
    const std::function<bool()>& stop_;
    bool halted_ = false;
    std::map<long long, Edit> edits_;
    std::map<long long, std::optional<CosObject>> cache_;
    std::optional<std::vector<long long>> images_;
    std::map<long long, CosObject> pageValues_;
    std::map<long long, std::pair<std::vector<CosObject>, long long>> newNodes_;
    std::map<long long, long long> parents_;
};

} // namespace

core::Status OptimizeOps::run(cos::XrefTable& table, const core::OptimizeOptions& options, const core::RewriteEngine& engine,
                              cos::ObjectDelta& delta, std::vector<core::RewriteEntry>& entries, const std::function<bool()>& stop)
{
    if (!delta.isEmpty())
        return core::Error{core::ErrorCode::InvalidArgument, QLatin1String("error.rewrite.verifyFailed"), QStringLiteral("optimize: delta")};
    if (!options.any()) return core::Status{};
    // New page-tree nodes are numbered above every number the file names, dangling ones too (Stage 3 guide I-12).
    delta.reserveNumbersThrough(cos::IncrementalWriter::largestReference(table));
    if (!Optimizer(table, options, engine, delta, entries, stop).run())
        return core::Error{core::ErrorCode::Cancelled, QLatin1String("error.rewrite.cancelled"), QString()};
    return core::Status{};
}

std::optional<std::pair<CosObject, std::string>> OptimizeOps::rgbImage(const std::vector<unsigned char>& rgb, int width, int height,
                                                                       int jpegQuality)
{
    if (width <= 0 || height <= 0 || rgb.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3u) return std::nullopt;
    CosObject value = CosObject::makeStream(std::vector<CosObject::Entry>{{"Type", name("XObject")}, {"Subtype", name("Image")},
                                                                          {"Width", integer(width)}, {"Height", integer(height)},
                                                                          {"ColorSpace", name("DeviceRGB")}, {"BitsPerComponent", integer(8)}},
                                            cos::CosStreamData{});
    std::optional<std::pair<CosObject, std::string>> best;
    const Bytes samples(rgb.begin(), rgb.end());
    if (auto flate = flatePredicted(samples, 3, 8, width)) {
        CosObject dictionary = value;
        dictionary.insert("Filter", name("FlateDecode"));
        dictionary.insert("DecodeParms", predictorParms(3, 8, width));
        best.emplace(std::move(dictionary), std::move(*flate));
    }
    if (jpegQuality > 0) {
        auto encoded = cos::filters::dctEncode(std::string_view(reinterpret_cast<const char*>(rgb.data()), rgb.size()), width, height, 3, jpegQuality);
        if (encoded && (!best || encoded.value().size() < best->second.size())) {
            CosObject dictionary = value;
            dictionary.insert("Filter", name("DCTDecode"));
            best.emplace(std::move(dictionary), std::string(encoded.value().begin(), encoded.value().end()));
        }
    }
    return best;
}

std::string OptimizeOps::onePagePdf(cos::XrefTable& table, long long number)
{
    auto fetched = table.fetch(number);
    if (!fetched || !fetched.value().object.isStream() || !isName(fetched.value().object.get("Subtype"), "Image")) return {};
    CosObject image = fetched.value().object;
    const std::string data(image.rawStreamData(table.sourceOf(number)));
    image.clearSpansRecursively();
    const long long width = std::max<long long>(1, image.get("Width").integerValue(1));
    const long long height = std::max<long long>(1, image.get("Height").integerValue(1));
    // Its `/JBIG2Globals`, object 6; nothing else it names is copied, and a colour space or a mask named by reference is
    // left out -- the engine is asked for the samples' grey, which is the image's own.
    std::optional<std::pair<CosObject, std::string>> globals;
    CosObject parms = image.get("DecodeParms");
    if (parms.isArray() && !parms.items().empty()) parms = parms.items().back();
    if (parms.isDictionary() && parms.get("JBIG2Globals").isReference()) {
        const long long g = parms.get("JBIG2Globals").reference().number;
        if (auto stream = table.fetch(g); stream && stream.value().object.isStream()) {
            CosObject value = stream.value().object;
            const std::string bytes(value.rawStreamData(table.sourceOf(g)));
            value.clearSpansRecursively();
            globals.emplace(std::move(value), bytes);
        }
    }
    CosObject drawn = without(image, {"SMask", "Mask", "Alternates", "Metadata", "OC", "DecodeParms", "Length"});
    if (drawn.get("ColorSpace").isReference()) drawn = with(drawn, "ColorSpace", name("DeviceGray"));
    if (globals) drawn.insert("DecodeParms", CosObject::makeDictionary({{"JBIG2Globals", CosObject::makeReference(6, 0)}}));
    else if (parms.isDictionary()) drawn.insert("DecodeParms", parms);
    const std::string content = "q " + std::to_string(width) + " 0 0 " + std::to_string(height) + " 0 0 cm /Im Do Q\n";

    std::string out = "%PDF-1.7\n";
    std::vector<std::size_t> offsets;
    auto add = [&](long long n, const CosObject& value, const std::optional<std::string>& stream) {
        offsets.push_back(out.size());
        out += cos::serializeIndirect(n, 0, value, stream);
    };
    add(1, CosObject::makeDictionary({{"Type", name("Catalog")}, {"Pages", CosObject::makeReference(2, 0)}}), std::nullopt);
    add(2, CosObject::makeDictionary({{"Type", name("Pages")}, {"Kids", CosObject::makeArray({CosObject::makeReference(3, 0)})}, {"Count", integer(1)}}),
        std::nullopt);
    add(3,
        CosObject::makeDictionary(
            {{"Type", name("Page")}, {"Parent", CosObject::makeReference(2, 0)},
             {"MediaBox", CosObject::makeArray({integer(0), integer(0), integer(width), integer(height)})},
             {"Resources", CosObject::makeDictionary({{"XObject", CosObject::makeDictionary({{"Im", CosObject::makeReference(4, 0)}})}})},
             {"Contents", CosObject::makeReference(5, 0)}}),
        std::nullopt);
    add(4, drawn, data);
    add(5, CosObject::makeStream(std::vector<CosObject::Entry>{}, cos::CosStreamData{}), content);
    if (globals) add(6, globals->first, globals->second);
    const std::size_t xref = out.size();
    out += "xref\n0 " + std::to_string(offsets.size() + 1) + "\n0000000000 65535 f \n";
    for (const std::size_t at : offsets) {
        const std::string digits = std::to_string(at);
        out += std::string(digits.size() < 10 ? 10 - digits.size() : 0, '0') + digits + " 00000 n \n";
    }
    out += "trailer\n<< /Size " + std::to_string(offsets.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return out;
}

} // namespace rawpage::pdf::ops
