// pdf/ops/ContentWalker -- implementation. Stage 8 T3. See the header for what is followed, what "complete" means and
// how much work a page may be.

#include "pdf/ops/ContentWalker.h"

#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/ops/PageOps.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

namespace rawpage::pdf::ops {
namespace {

using cos::ContentNote;
using cos::ContentOp;
using cos::ContentOperator;
using cos::CosObject;
using Matrix = std::array<double, 6>;

constexpr Matrix kIdentity{1, 0, 0, 1, 0, 0};

// `first`, then `second` -- ISO 32000-1 8.3.4's product.
Matrix times(const Matrix& first, const Matrix& second) noexcept
{
    return {first[0] * second[0] + first[1] * second[2],
            first[0] * second[1] + first[1] * second[3],
            first[2] * second[0] + first[3] * second[2],
            first[2] * second[1] + first[3] * second[3],
            first[4] * second[0] + first[5] * second[2] + second[4],
            first[4] * second[1] + first[5] * second[3] + second[5]};
}

// The box around the four corners of x0 y0 x1 y1 through `matrix`: left, bottom, right, top.
std::array<double, 4> around(const std::array<double, 4>& box, const Matrix& matrix) noexcept
{
    constexpr double kBig = std::numeric_limits<double>::infinity();
    std::array<double, 4> out{kBig, kBig, -kBig, -kBig};
    for (const double x : {box[0], box[2]}) {
        for (const double y : {box[1], box[3]}) {
            const double px = x * matrix[0] + y * matrix[2] + matrix[4];
            const double py = x * matrix[1] + y * matrix[3] + matrix[5];
            out = {std::min(out[0], px), std::min(out[1], py), std::max(out[2], px), std::max(out[3], py)};
        }
    }
    return out;
}

Matrix matrixFrom(const std::vector<CosObject>& operands) noexcept
{
    Matrix out = kIdentity;
    for (std::size_t i = 0; i < out.size() && i < operands.size(); ++i) out[i] = operands[i].numberValue();
    return out;
}

// What an inline image's brief spellings stand for (8.9.7, Tables 93 and 94).
std::string_view inlineKey(std::string_view key) noexcept
{
    constexpr std::array<std::pair<std::string_view, std::string_view>, 9> kBrief{{{"BPC", "BitsPerComponent"},
                                                                                  {"CS", "ColorSpace"},
                                                                                  {"D", "Decode"},
                                                                                  {"DP", "DecodeParms"},
                                                                                  {"F", "Filter"},
                                                                                  {"H", "Height"},
                                                                                  {"IM", "ImageMask"},
                                                                                  {"I", "Interpolate"},
                                                                                  {"W", "Width"}}};
    for (const auto& [brief, whole] : kBrief) {
        if (key == brief) return whole;
    }
    return key;
}

std::string_view inlineSpace(std::string_view name) noexcept
{
    if (name == "G") return "DeviceGray";
    if (name == "RGB") return "DeviceRGB";
    if (name == "CMYK") return "DeviceCMYK";
    if (name == "I") return "Indexed";
    return name;
}

CosObject inlineValue(std::string_view key, const CosObject& value)
{
    const auto named = [key](const CosObject& name) {
        if (key == "ColorSpace") return CosObject::makeName(std::string(inlineSpace(name.text())));
        const std::optional<cos::FilterKind> kind = cos::filterKindFromName(name.text());
        return CosObject::makeName(kind ? std::string(cos::filterName(*kind)) : name.text());
    };
    if (key != "ColorSpace" && key != "Filter") return value;
    if (value.isName()) return named(value);
    if (!value.isArray()) return value;
    std::vector<CosObject> items;
    for (std::size_t i = 0; i < value.items().size(); ++i) {
        const CosObject& item = value.items()[i];
        // An Indexed space's first two items are names of this kind; every item of a filter array is.
        items.push_back(item.isName() && (key == "Filter" || i < 2) ? named(item) : item);
    }
    return CosObject::makeArray(std::move(items));
}

bool hasReference(const CosObject& value) noexcept
{
    if (value.isReference()) return true;
    const auto& items = value.items();
    if (std::any_of(items.begin(), items.end(), [](const CosObject& item) { return hasReference(item); })) return true;
    const auto& entries = value.entries();
    return std::any_of(entries.begin(), entries.end(), [](const CosObject::Entry& entry) { return hasReference(entry.value); });
}

} // namespace

double ImagePlacement::width() const noexcept { return std::hypot(matrix[0], matrix[1]); }
double ImagePlacement::height() const noexcept { return std::hypot(matrix[2], matrix[3]); }

bool ContentUse::complete() const noexcept
{
    return std::all_of(pages.begin(), pages.end(), [](const auto& page) { return page.second.complete; });
}

class ContentWalker::Walk {
public:
    Walk(cos::XrefTable& table, ContentUse& use) : table_(table), use_(use) {}

    void page(long long object, int index);
    bool declaresTilingPattern(long long object);

private:
    // A value reached through references, and the last object it was in.
    struct At {
        const CosObject* value = nullptr;
        long long object = 0;   // 0: written where it is used
    };
    struct FontInfo {
        UseKey key;
        FontUse* use = nullptr;
        CodeSpace codes;
        bool type3 = false;
        Matrix matrix = kIdentity;
        At resources;
        std::map<std::uint32_t, long long> procedures;   // by code
        std::vector<long long> anyCode;                  // where a code's procedure cannot be told: all of them
        int countedPage = -1;
        std::map<CharCode, ShownCount>* counts = nullptr;
    };
    // What is painted with: the space and those it is over, and a pattern where there is one.
    struct Paint {
        std::vector<ColourSpaceUse> spaces;
        At pattern;
        UseKey patternKey;
        unsigned recorded = 0;
    };
    struct State {
        Matrix matrix = kIdentity;
        FontInfo* font = nullptr;
        double size = 0.0;
        double scale = 1.0;
        double rise = 0.0;
        long long mode = 0;
        Paint fill;
        Paint stroke;
    };
    // Where a stream is being read: its resources, the space its patterns are in, the object it is.
    struct Frame {
        At resources;
        Matrix base = kIdentity;
        long long owner = 0;
        bool inContent = true;
        int depth = 0;
    };
    struct Memo {
        bool walked = false;
        bool sized = false;
        std::set<std::array<long long, 10>> sizes;
    };

    At resourcesOf(At page);
    const CosObject* fetch(long long number);
    At follow(const CosObject& value);
    At entry(const At& dictionary, std::string_view key);
    const cos::Bytes* decoded(long long number, const CosObject& stream);
    CosObject whole(const CosObject& value, int depth);

    void note(WalkProblem problem, const Frame& frame, std::string_view what);
    void incomplete(WalkProblem problem, const Frame& frame, std::string_view what);
    // Stage 8 T10: the page uses transparency in this way, first by `object` (`PageUse::transparencyAt`).
    void transparent(TransparencyUse use, long long object);
    At resource(const Frame& frame, std::string_view category, std::string_view name, UseKey* key);

    std::vector<ColourSpaceUse> colourSpace(const CosObject& value, UseKey key, const Frame& frame, int depth, bool remap);
    int components(const CosObject& value, const Frame& frame, int depth);
    Paint plain(std::string_view name, const Frame& frame);   // a device space, or one the resources name
    void setColour(Paint& paint, const ContentOperator& op, const Frame& frame);

    FontInfo* font(const CosObject& value, const UseKey& key, const Frame& frame);
    void readProcedures(FontInfo& info, const CosObject& dictionary);
    CodeSpace codeSpaceOf(const CosObject& encoding, int depth);
    bool show(std::string_view bytes, const State& state, const Matrix& text, const Frame& frame);

    void graphicsState(const At& dictionary, State& state, const Frame& frame, bool* sized);
    bool painted(Paint& paint, unsigned how, const Frame& frame);
    void shading(const At& shading, const UseKey& key, const Frame& frame);
    bool external(std::string_view name, const State& state, const Frame& frame);
    void image(const CosObject& dictionary, const UseKey& key, const Matrix& matrix, const Frame& frame, const std::string* data);
    bool inlineImage(const ContentOperator& op, std::string_view source, State& state, const Frame& frame);
    void appearances(const CosObject& page, const Frame& frame);

    // Reads `number`'s stream as a form is read. True where something in it depends on the size it is drawn at.
    bool enter(long long number, const CosObject& stream, Frame frame, const State& state);
    bool read(std::string_view source, const Frame& frame, State state);
    static std::string signature(const State& state);
    static std::array<long long, 10> sizeOf(const State& state) noexcept;

    cos::XrefTable& table_;
    ContentUse& use_;
    std::map<long long, std::unique_ptr<CosObject>> objects_;
    std::map<long long, std::unique_ptr<cos::Bytes>> streams_;
    std::unique_ptr<cos::Bytes> uncached_;   // the last one too large to keep
    std::size_t kept_ = 0;
    std::map<UseKey, std::unique_ptr<FontInfo>> fonts_;

    // This page's.
    PageUse* page_ = nullptr;
    int index_ = 0;
    At pageResources_;
    std::map<std::pair<long long, std::string>, Memo> memo_;
    std::set<long long> walked_;
    std::map<long long, int> active_;   // the streams being read, and how deep each is
    int lowestMet_ = std::numeric_limits<int>::max();
    int repeating_ = 0;
    long long repeated_ = 0;
};

// ---------------------------------------------------------------------------------------------
// Objects
// ---------------------------------------------------------------------------------------------

const CosObject* ContentWalker::Walk::fetch(long long number)
{
    const auto found = objects_.find(number);
    if (found != objects_.end()) return found->second.get();
    std::unique_ptr<CosObject> object;
    if (auto read = table_.fetch(number)) object = std::make_unique<CosObject>(std::move(read).value().object);
    return objects_.emplace(number, std::move(object)).first->second.get();
}

ContentWalker::Walk::At ContentWalker::Walk::follow(const CosObject& value)
{
    At at{&value, 0};
    for (int steps = 0; at.value != nullptr && at.value->isReference(); ++steps) {
        if (steps == 16) return {};
        at.object = at.value->reference().number;
        at.value = fetch(at.object);
    }
    return at;
}

// The value of `key`, and the innermost object that holds it.
ContentWalker::Walk::At ContentWalker::Walk::entry(const At& dictionary, std::string_view key)
{
    if (dictionary.value == nullptr) return {};
    const CosObject* value = dictionary.value->find(key);
    if (value == nullptr) return {};
    At at = follow(*value);
    if (at.object == 0) at.object = dictionary.object;
    return at;
}

// `value` with every reference in it resolved: a filter's name and parameters, which `decodeStream` reads as they stand.
CosObject ContentWalker::Walk::whole(const CosObject& value, int depth)
{
    const At at = follow(value);
    if (at.value == nullptr || depth > 4 || at.value->isStream()) return CosObject::makeNull();
    if (at.value->isArray()) {
        std::vector<CosObject> items;
        for (const CosObject& item : at.value->items()) items.push_back(whole(item, depth + 1));
        return CosObject::makeArray(std::move(items));
    }
    if (at.value->isDictionary()) {
        std::vector<CosObject::Entry> entries;
        for (const CosObject::Entry& one : at.value->entries()) entries.push_back({one.key, whole(one.value, depth + 1)});
        return CosObject::makeDictionary(std::move(entries));
    }
    return *at.value;
}

const cos::Bytes* ContentWalker::Walk::decoded(long long number, const CosObject& stream)
{
    const auto found = streams_.find(number);
    if (found != streams_.end()) return found->second.get();
    const CosObject* filter = stream.find("Filter");
    const CosObject* parms = stream.find("DecodeParms");
    const bool indirect = (filter != nullptr && hasReference(*filter)) || (parms != nullptr && hasReference(*parms));
    CosObject resolved;
    if (indirect) {
        std::vector<CosObject::Entry> entries;
        if (filter != nullptr) entries.push_back({"Filter", whole(*filter, 0)});
        if (parms != nullptr) entries.push_back({"DecodeParms", whole(*parms, 0)});
        resolved = CosObject::makeStream(std::move(entries), stream.streamData());
    }
    auto bytes = cos::decodeStream(indirect ? resolved : stream, table_.sourceOf(number));
    std::unique_ptr<cos::Bytes> data;
    if (bytes) data = std::make_unique<cos::Bytes>(std::move(bytes).value());
    // Kept for the next time, up to 32 MB in all: a logo on 900 pages is decoded once.
    constexpr std::size_t kKept = std::size_t{32} << 20;
    if (data != nullptr && kept_ + data->size() > kKept) {
        uncached_ = std::move(data);
        return uncached_.get();
    }
    kept_ += data == nullptr ? 0 : data->size();
    return streams_.emplace(number, std::move(data)).first->second.get();
}

void ContentWalker::Walk::note(WalkProblem problem, const Frame& frame, std::string_view what)
{
    if (page_->notes.size() < kMaxNotes) page_->notes.push_back({problem, ContentNote::UnknownOperator, frame.owner, std::string(what.substr(0, 64))});
}

void ContentWalker::Walk::transparent(TransparencyUse use, long long object)
{
    page_->transparency |= use;
    page_->transparencyAt.emplace(static_cast<unsigned>(use), object);
}

void ContentWalker::Walk::incomplete(WalkProblem problem, const Frame& frame, std::string_view what)
{
    page_->complete = false;
    note(problem, frame, what);
}

// The stream's own resources, then the page's: what the standard says for a form with none, and what PDFium does for a
// name the form's do not hold.
ContentWalker::Walk::At ContentWalker::Walk::resource(const Frame& frame, std::string_view category, std::string_view name, UseKey* key)
{
    for (const At& from : {frame.resources, pageResources_}) {
        const At dictionary = entry(from, category);
        if (dictionary.value == nullptr) continue;
        const CosObject* written = dictionary.value->find(name);
        if (written == nullptr) continue;
        const At at = follow(*written);
        if (at.value == nullptr || at.value->isNull()) continue;
        if (key != nullptr) {
            *key = at.object != 0 ? UseKey{at.object, {}}
                                  : UseKey{dictionary.object != 0 ? dictionary.object : frame.owner,
                                           '/' + std::string(category) + '/' + std::string(name)};
        }
        return {at.value, at.object != 0 ? at.object : dictionary.object};
    }
    return {};
}

// ---------------------------------------------------------------------------------------------
// Colour
// ---------------------------------------------------------------------------------------------

// The space, and after it those it is over. Empty for what is none.
std::vector<ColourSpaceUse> ContentWalker::Walk::colourSpace(const CosObject& value, UseKey key, const Frame& frame, int depth, bool remap)
{
    const At at = follow(value);
    if (at.value == nullptr || depth > 8) return {};
    if (at.object != 0) key = {at.object, {}};
    const bool isArray = at.value->isArray() && !at.value->items().empty();
    const At first = isArray ? follow(at.value->items().front()) : at;
    if (first.value == nullptr || !first.value->isName()) return {};
    const std::string& name = first.value->text();
    const auto item = [&](std::size_t index) { return isArray && at.value->items().size() > index ? &at.value->items()[index] : nullptr; };

    const bool device = name == "DeviceGray" || name == "DeviceRGB" || name == "DeviceCMYK";
    if (device) {
        if (remap) {
            const std::string remapped = "Default" + name.substr(6);   // 8.6.5.6
            UseKey definedAt;
            const At defined = resource(frame, "ColorSpace", remapped, &definedAt);
            if (defined.value != nullptr) {
                std::vector<ColourSpaceUse> spaces = colourSpace(*defined.value, definedAt, frame, depth + 1, false);
                if (!spaces.empty()) return spaces;
            }
        }
        return {{name, {}, {}}};
    }
    if (name == "ICCBased") {
        const CosObject* profile = item(1);
        return {{name, {}, profile != nullptr && profile->isReference() ? UseKey{profile->reference().number, {}} : key}};
    }
    if (name == "CalGray" || name == "CalRGB" || name == "Lab") return {{name, {}, key}};
    const bool over = name == "Indexed" || name == "Pattern";
    if (over || name == "Separation" || name == "DeviceN") {
        const CosObject* base = item(over ? 1 : 2);
        std::vector<ColourSpaceUse> under;
        if (base != nullptr) under = colourSpace(*base, {key.object, key.place + "/base"}, frame, depth + 1, remap);
        std::vector<ColourSpaceUse> spaces{{name, under.empty() ? std::string() : under.front().family, name == "Pattern" ? UseKey{} : key}};
        spaces.insert(spaces.end(), under.begin(), under.end());
        return spaces;
    }
    if (isArray) return {};
    UseKey definedAt;
    const At defined = resource(frame, "ColorSpace", name, &definedAt);
    if (defined.value == nullptr) {
        note(WalkProblem::NoSuchResource, frame, name);
        return {};
    }
    return colourSpace(*defined.value, definedAt, frame, depth + 1, remap);
}

int ContentWalker::Walk::components(const CosObject& value, const Frame& frame, int depth)
{
    const At at = follow(value);
    if (at.value == nullptr || depth > 8) return 0;
    const bool isArray = at.value->isArray() && !at.value->items().empty();
    const At first = isArray ? follow(at.value->items().front()) : at;
    if (first.value == nullptr || !first.value->isName()) return 0;
    const std::string& name = first.value->text();
    const auto& items = at.value->items();
    if (name == "DeviceGray" || name == "CalGray" || name == "Indexed" || name == "Separation") return 1;
    if (name == "DeviceRGB" || name == "CalRGB" || name == "Lab") return 3;
    if (name == "DeviceCMYK") return 4;
    if (name == "ICCBased" && items.size() > 1) {
        const At profile = follow(items[1]);
        return profile.value == nullptr ? 0 : static_cast<int>(std::clamp(entry(profile, "N").value == nullptr ? 0.0 : entry(profile, "N").value->numberValue(), 0.0, 32.0));
    }
    if (name == "DeviceN" && items.size() > 1) {
        const At names = follow(items[1]);
        return names.value == nullptr ? 0 : static_cast<int>(std::min<std::size_t>(names.value->items().size(), 64));
    }
    if (isArray) return 0;
    const At defined = resource(frame, "ColorSpace", name, nullptr);
    return defined.value == nullptr ? 0 : components(*defined.value, frame, depth + 1);
}

ContentWalker::Walk::Paint ContentWalker::Walk::plain(std::string_view name, const Frame& frame)
{
    Paint paint;
    paint.spaces = colourSpace(CosObject::makeName(std::string(name)), {}, frame, 0, true);
    return paint;
}

void ContentWalker::Walk::setColour(Paint& paint, const ContentOperator& op, const Frame& frame)
{
    paint.pattern = {};
    if (op.operands.empty() || !op.operands.back().isName()) return;
    const std::string& name = op.operands.back().text();
    paint.pattern = resource(frame, "Pattern", name, &paint.patternKey);
    paint.recorded = 0;
    if (paint.pattern.value == nullptr) note(WalkProblem::NoSuchResource, frame, name);
    if (paint.spaces.empty() || paint.spaces.front().family != "Pattern") paint.spaces = {{"Pattern", {}, {}}};
}

// The current paint was used. A pattern is read where it is painted with: one only declared shows nothing.
bool ContentWalker::Walk::painted(Paint& paint, unsigned how, const Frame& frame)
{
    if ((paint.recorded & how) == 0) {
        for (const ColourSpaceUse& space : paint.spaces) page_->colourSpaces[space] |= how;
        paint.recorded |= how;
    }
    const CosObject* pattern = paint.pattern.value;
    if (pattern == nullptr || !pattern->isDictionary()) return false;
    const At at = paint.pattern;
    const At written = entry(at, "Matrix");
    const Matrix own = written.value == nullptr ? kIdentity : matrixFrom(written.value->items());
    const Matrix matrix = times(own, frame.base);
    if (entry(at, "PatternType").value != nullptr && entry(at, "PatternType").value->integerValue() == 2) {
        State unused;
        bool sized = false;
        if (const At gs = entry(at, "ExtGState"); gs.value != nullptr) graphicsState(gs, unused, frame, &sized);
        if (const At shaded = entry(at, "Shading"); shaded.value != nullptr && shaded.value->isDictionary())
            shading(shaded, {shaded.object, paint.patternKey.place}, frame);
        return sized;
    }
    if (!pattern->isStream() || paint.patternKey.object == 0 || !paint.patternKey.place.empty()) return false;

    if (const At box = entry(at, "BBox"); box.value != nullptr && box.value->items().size() == 4) {
        const auto& items = box.value->items();
        const std::array<double, 4> cell = around({items[0].numberValue(), items[1].numberValue(), items[2].numberValue(), items[3].numberValue()}, matrix);
        const double width = cell[2] - cell[0];
        const double height = cell[3] - cell[1];
        if (std::isfinite(width)) page_->cellWidth = std::max(page_->cellWidth, width);
        if (std::isfinite(height)) page_->cellHeight = std::max(page_->cellHeight, height);
    }
    Frame inside = frame;
    inside.inContent = false;
    inside.base = matrix;
    State state;
    state.matrix = matrix;
    // An uncoloured pattern is drawn in the colour given with its name; a coloured one begins in black, as a page does.
    const At type = entry(at, "PaintType");
    if (type.value != nullptr && type.value->integerValue() == 2 && paint.spaces.size() > 1)
        state.fill.spaces.assign(paint.spaces.begin() + 1, paint.spaces.end());
    else
        state.fill = plain("DeviceGray", frame);
    state.stroke.spaces = state.fill.spaces;
    (void)enter(paint.patternKey.object, *pattern, inside, state);
    return true;   // its cell's size is asked for, whatever is in it
}

void ContentWalker::Walk::shading(const At& shading, const UseKey& key, const Frame& frame)
{
    const CosObject* space = shading.value->find("ColorSpace");
    if (space == nullptr) return;
    for (const ColourSpaceUse& used : colourSpace(*space, {key.object, key.place + "/ColorSpace"}, frame, 0, true))
        page_->colourSpaces[used] |= ShadedWith;
}

// ---------------------------------------------------------------------------------------------
// Fonts and text
// ---------------------------------------------------------------------------------------------

// A composite font's /Encoding: a predefined CMap's name, or a CMap.
CodeSpace ContentWalker::Walk::codeSpaceOf(const CosObject& encoding, int depth)
{
    const At at = follow(encoding);
    if (at.value == nullptr || depth > 4) return {};
    if (at.value->isName()) return CodeSpace::predefined(at.value->text()).value_or(CodeSpace{});
    if (!at.value->isStream() || at.object == 0) return {};
    const cos::Bytes* bytes = decoded(at.object, *at.value);
    if (bytes == nullptr) return {};
    const std::string_view program(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    const std::string used = CodeSpace::usedBy(program);
    const CosObject* based = at.value->find("UseCMap");
    CodeSpace base;
    // `program` is a view of bytes the next `decoded` may let go, so it is read first where nothing is under it.
    if (based == nullptr && used.empty()) return CodeSpace::fromProgram(program, nullptr);
    const std::string kept(program);
    base = codeSpaceOf(based != nullptr ? *based : CosObject::makeName(used), depth + 1);
    return CodeSpace::fromProgram(kept, &base);
}

void ContentWalker::Walk::readProcedures(FontInfo& info, const CosObject& dictionary)
{
    const At font{&dictionary, info.key.object};
    info.type3 = true;
    info.resources = entry(font, "Resources");
    if (const At matrix = entry(font, "FontMatrix"); matrix.value != nullptr) info.matrix = matrixFrom(matrix.value->items());
    const At procedures = entry(font, "CharProcs");
    if (procedures.value == nullptr) return;
    const auto procedureOf = [&](std::string_view glyph) -> long long {
        const CosObject* written = procedures.value->find(glyph);
        return written != nullptr && written->isReference() ? written->reference().number : 0;
    };
    const At encoding = entry(font, "Encoding");
    const At differences = encoding.value == nullptr ? At{} : entry(encoding, "Differences");
    if (differences.value == nullptr || encoding.value->has("BaseEncoding")) {
        // Which glyph a code names is then in an encoding this does not carry. All of them may be shown.
        for (const CosObject::Entry& one : procedures.value->entries()) {
            if (one.value.isReference()) info.anyCode.push_back(one.value.reference().number);
        }
        return;
    }
    long long code = 0;
    for (const CosObject& written : differences.value->items()) {
        const At item = follow(written);
        if (item.value == nullptr) continue;
        if (item.value->isNumber()) {
            code = item.value->integerValue();
        } else if (item.value->isName()) {
            if (const long long number = procedureOf(item.value->text()); number > 0 && code >= 0 && code <= 255)
                info.procedures[static_cast<std::uint32_t>(code)] = number;
            ++code;
        }
    }
}

ContentWalker::Walk::FontInfo* ContentWalker::Walk::font(const CosObject& value, const UseKey& key, const Frame& frame)
{
    if (!value.isDictionary()) return nullptr;
    auto& info = fonts_[key];
    if (info == nullptr) {
        info = std::make_unique<FontInfo>();
        info->key = key;
        info->use = &use_.fonts[key];
        info->use->dictionary = value;
        const At subtype = entry({&value, key.object}, "Subtype");
        const std::string kind = subtype.value == nullptr ? std::string() : subtype.value->text();
        if (kind == "Type0") {
            const CosObject* encoding = value.find("Encoding");
            if (encoding != nullptr) info->codes = codeSpaceOf(*encoding, 0);
            info->use->codesKnown = !info->codes.isEmpty();
            if (!info->use->codesKnown) note(WalkProblem::CodesUnknown, frame, key.place);
        } else {
            info->codes = CodeSpace::simple();
            if (kind == "Type3") readProcedures(*info, value);
        }
    }
    return info.get();
}

bool ContentWalker::Walk::show(std::string_view bytes, const State& state, const Matrix& text, const Frame& frame)
{
    FontInfo* font = state.font;
    if (font == nullptr) {
        if (!bytes.empty()) note(WalkProblem::NoSuchResource, frame, "Tf");
        return false;
    }
    if (font->countedPage != index_) {
        font->countedPage = index_;
        font->counts = &page_->shown[font->key];
    }
    bool sized = false;
    for (std::size_t at = 0; at < bytes.size();) {
        const CharCode code = font->codes.next(bytes, at);
        ShownCount& count = (*font->counts)[code];
        if (count.inContent + count.elsewhere == 0) font->use->codes.insert(code);
        if (state.mode != 3) font->use->rendered = true;
        ++(frame.inContent ? count.inContent : count.elsewhere);
        if (!font->type3) continue;

        const auto glyph = [&](long long number) {
            const CosObject* procedure = fetch(number);
            if (procedure == nullptr || !procedure->isStream()) {
                note(WalkProblem::NoSuchResource, frame, "CharProcs");
                return;
            }
            Frame inside = frame;
            inside.inContent = false;
            if (font->resources.value != nullptr) inside.resources = font->resources;
            State drawn = state;
            const Matrix sizing{state.size * state.scale, 0, 0, state.size, 0, state.rise};
            drawn.matrix = times(times(times(font->matrix, sizing), text), state.matrix);
            inside.base = drawn.matrix;
            sized = enter(number, *procedure, inside, drawn) || sized;
        };
        for (const long long number : font->anyCode) glyph(number);
        if (const auto found = font->procedures.find(code.value); found != font->procedures.end()) glyph(found->second);
    }
    return sized;
}

// ---------------------------------------------------------------------------------------------
// Graphics state parameters, images, forms
// ---------------------------------------------------------------------------------------------

void ContentWalker::Walk::graphicsState(const At& dictionary, State& state, const Frame& frame, bool* sized)
{
    for (const CosObject::Entry& one : dictionary.value->entries()) {
        const At at = follow(one.value);
        if (at.value == nullptr) continue;
        if (one.key == "Font" && at.value->items().size() == 2) {
            const At written = follow(at.value->items()[0]);
            if (written.value != nullptr) {
                state.font = font(*written.value, written.object != 0 ? UseKey{written.object, {}} : UseKey{dictionary.object, "/Font"}, frame);
                state.size = follow(at.value->items()[1]).value == nullptr ? 0.0 : follow(at.value->items()[1]).value->numberValue();
            }
        } else if (one.key == "BM") {
            // A name, or an array of them whose first the reader knows; the table of those is the reader's.
            const CosObject& mode = at.value->isArray() && !at.value->items().empty() ? at.value->items().front() : *at.value;
            if (mode.isName() && mode.text() != "Normal" && mode.text() != "Compatible")
                transparent(BlendsOver, dictionary.object != 0 ? dictionary.object : frame.owner);
        } else if (one.key == "CA" || one.key == "ca") {
            if (at.value->isNumber() && at.value->numberValue() < 1.0)
                transparent(ConstantAlpha, dictionary.object != 0 ? dictionary.object : frame.owner);
        } else if (one.key == "SMask" && at.value->isDictionary()) {
            transparent(SoftMasked, dictionary.object != 0 ? dictionary.object : frame.owner);
            const At group = follow(at.value->get("G"));
            if (group.value == nullptr || !group.value->isStream() || group.object == 0) {
                note(WalkProblem::NoSuchResource, frame, "SMask");
                continue;
            }
            Frame inside = frame;
            inside.inContent = false;
            State fresh;
            const At matrix = entry(group, "Matrix");
            fresh.matrix = times(matrix.value == nullptr ? kIdentity : matrixFrom(matrix.value->items()), state.matrix);
            inside.base = fresh.matrix;
            fresh.fill = plain("DeviceGray", frame);
            fresh.stroke = fresh.fill;
            *sized = enter(group.object, *group.value, inside, fresh) || *sized;
        }
    }
}

void ContentWalker::Walk::image(const CosObject& dictionary, const UseKey& key, const Matrix& matrix, const Frame& frame, const std::string* data)
{
    ImageUse& use = use_.images[key];
    const At at{&dictionary, key.object};
    if (use.drawn == 0) {
        use.dictionary = dictionary;
        use.isInline = data != nullptr;
        if (data != nullptr) use.inlineData = *data;
        const auto number = [&](std::string_view name) {
            const At value = entry(at, name);
            return value.value == nullptr ? 0LL : value.value->integerValue();
        };
        use.width = number("Width");
        use.height = number("Height");
        const At mask = entry(at, "ImageMask");
        use.stencil = mask.value != nullptr && mask.value->booleanValue();
    }
    ++use.drawn;
    const ImagePlacement placed{index_, matrix};
    if (std::isfinite(placed.width())) use.widest = std::max(use.widest, placed.width());
    if (std::isfinite(placed.height())) use.tallest = std::max(use.tallest, placed.height());
    if (use.placements.size() < kMaxPlacements) use.placements.push_back(placed);

    if (!use.stencil) {
        if (const CosObject* written = dictionary.find("ColorSpace"); written != nullptr) {
            const std::vector<ColourSpaceUse> spaces = colourSpace(*written, {key.object, key.place + "/ColorSpace"}, frame, 0, true);
            if (!spaces.empty()) use.colourSpace = spaces.front();
            for (const ColourSpaceUse& space : spaces) page_->colourSpaces[space] |= ImageIn;
        }
    }
    const At soft = entry(at, "SMask");
    const At inData = entry(at, "SMaskInData");
    if ((soft.value != nullptr && soft.value->isStream()) || (inData.value != nullptr && inData.value->integerValue() != 0))
        transparent(ImageMasked, key.object != 0 ? key.object : frame.owner);
}

bool ContentWalker::Walk::inlineImage(const ContentOperator& op, std::string_view source, State& state, const Frame& frame)
{
    std::vector<CosObject::Entry> entries;
    for (std::size_t i = 0; i + 1 < op.operands.size(); i += 2) {
        const std::string key(inlineKey(op.operands[i].text()));
        entries.push_back({key, inlineValue(key, op.operands[i + 1])});
    }
    const CosObject dictionary = CosObject::makeDictionary(std::move(entries));
    const std::string data(source.substr(op.dataOffset, op.dataLength));
    const UseKey key{frame.owner, '@' + std::to_string(op.offset)};
    image(dictionary, key, state.matrix, frame, &data);
    if (use_.images[key].stencil) (void)painted(state.fill, FilledWith, frame);
    return true;
}

bool ContentWalker::Walk::external(std::string_view name, const State& state, const Frame& frame)
{
    UseKey key;
    const At at = resource(frame, "XObject", name, &key);
    if (at.value == nullptr || !at.value->isStream() || !key.place.empty()) {
        note(WalkProblem::NoSuchResource, frame, name);
        return false;
    }
    const At subtype = entry(at, "Subtype");
    const std::string kind = subtype.value == nullptr ? std::string() : subtype.value->text();
    if (kind == "Image") {
        image(*at.value, key, state.matrix, frame, nullptr);
        return true;
    }
    if (kind != "Form") return false;   // PostScript, which no reader draws
    const At group = entry(at, "Group");
    if (group.value != nullptr && entry(group, "S").value != nullptr && entry(group, "S").value->text() == "Transparency")
        transparent(Grouped, key.object);
    Frame inside = frame;
    State drawn = state;
    const At matrix = entry(at, "Matrix");
    drawn.matrix = times(matrix.value == nullptr ? kIdentity : matrixFrom(matrix.value->items()), state.matrix);
    inside.base = drawn.matrix;
    return enter(key.object, *at.value, inside, drawn);
}

// ---------------------------------------------------------------------------------------------
// Reading a stream
// ---------------------------------------------------------------------------------------------

// What a stream inherits that changes what it shows, but for sizes.
std::string ContentWalker::Walk::signature(const State& state)
{
    std::string out;
    const auto add = [&out](const UseKey& key) { out += std::to_string(key.object) + key.place + ';'; };
    if (state.font != nullptr) add(state.font->key);
    out += '|' + std::to_string(state.mode);
    for (const Paint* paint : {&state.fill, &state.stroke}) {
        out += '|';
        for (const ColourSpaceUse& space : paint->spaces) {
            out += space.family;
            add(space.key);
        }
        if (paint->pattern.value != nullptr) add(paint->patternKey);
    }
    return out;
}

std::array<long long, 10> ContentWalker::Walk::sizeOf(const State& state) noexcept
{
    std::array<long long, 10> out{};
    const std::array<double, 10> values{state.matrix[0], state.matrix[1], state.matrix[2], state.matrix[3], state.matrix[4],
                                        state.matrix[5], state.size, state.scale, state.rise, 0.0};
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double thousandths = values[i] * 1000.0;
        out[i] = std::isfinite(thousandths) && std::abs(thousandths) < 9e15 ? std::llround(thousandths) : std::numeric_limits<long long>::min();
    }
    // Where it stands changes no size.
    out[4] = out[5] = 0;
    return out;
}

bool ContentWalker::Walk::enter(long long number, const CosObject& stream, Frame frame, const State& state)
{
    if (const auto met = active_.find(number); met != active_.end()) {
        lowestMet_ = std::min(lowestMet_, met->second);
        note(WalkProblem::DrawsItself, frame, std::to_string(number));
        return false;
    }
    if (frame.depth >= kMaxDepth) {
        incomplete(WalkProblem::TooDeep, frame, std::to_string(number));
        return false;
    }
    Memo& memo = memo_[{number, signature(state) + (frame.inContent ? "c" : "")}];
    const bool again = walked_.count(number) != 0;
    repeated_ += again ? 1 : 0;   // what is skipped is asked about all the same, once for each letter of a Type 3 font
    const std::array<long long, 10> size = sizeOf(state);
    if (again && repeated_ > kExactWork) {
        if (memo.walked && (!memo.sized || memo.sizes.count(size) != 0)) {
            page_->countsExact = false;
            return memo.sized;
        }
        if (repeated_ > kMaxRepeatedWork) {
            incomplete(WalkProblem::TooMuch, frame, std::to_string(number));
            return false;
        }
    }

    const cos::Bytes* bytes = decoded(number, stream);
    if (bytes == nullptr) {
        incomplete(WalkProblem::NotDecoded, frame, std::to_string(number));
        return false;
    }
    const At own = entry({&stream, number}, "Resources");
    if (own.value != nullptr && own.value->isDictionary()) frame.resources = own;
    frame.owner = number;
    const int depth = ++frame.depth;
    active_[number] = depth;
    walked_.insert(number);
    repeating_ += again ? 1 : 0;
    const int metBefore = std::exchange(lowestMet_, std::numeric_limits<int>::max());
    // A copy where the next stream decoded may take its place.
    const bool passing = bytes == uncached_.get();
    const std::string held = passing ? std::string(reinterpret_cast<const char*>(bytes->data()), bytes->size()) : std::string();
    const bool sized = read(passing ? std::string_view(held) : std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()), frame, state);
    repeating_ -= again ? 1 : 0;
    active_.erase(number);
    // Read inside a stream that it draws itself, it stopped where it met that one, and may show more when it is drawn
    // from somewhere else. That reading does not stand for the others.
    const bool cut = lowestMet_ < depth;
    memo.walked = memo.walked || !cut;
    memo.sized = memo.sized || sized;
    if (sized && !cut) memo.sizes.insert(size);
    lowestMet_ = std::min(metBefore, cut ? lowestMet_ : std::numeric_limits<int>::max());
    return sized;
}

bool ContentWalker::Walk::read(std::string_view source, const Frame& frame, State state)
{
    cos::ContentStreamParser parser(source, [this, &frame](const CosObject& space) { return components(space, frame, 0); });
    std::vector<State> saved;
    long long unsaved = 0;   // `q`s past what is kept
    Matrix text = kIdentity;
    bool sized = false;
    constexpr std::size_t kMaxSaves = 4096;

    const auto number = [](const ContentOperator& op, std::size_t index) { return op.operands[index].numberValue(); };
    const auto fills = [&] { sized = painted(state.fill, FilledWith, frame) || sized; };
    const auto strokes = [&] { sized = painted(state.stroke, StrokedWith, frame) || sized; };
    const auto shows = [&](std::string_view bytes) {
        sized = show(bytes, state, text, frame) || sized;
        if (bytes.empty() || (state.font != nullptr && state.font->type3)) return;   // a glyph procedure paints for itself
        const long long mode = state.mode & 3;
        if (mode == 0 || mode == 2) fills();
        if (mode == 1 || mode == 2) strokes();
    };

    while (std::optional<ContentOperator> op = parser.next()) {
        // By its length too: one operator may be all of a stream.
        if (repeating_ > 0 && (repeated_ += 1 + static_cast<long long>(op->length / 16)) > kMaxRepeatedWork) {
            incomplete(WalkProblem::TooMuch, frame, op->word);
            break;
        }
        if (op->op == ContentOp::Unknown && page_->unknownOperators.size() < kMaxNotes)
            page_->unknownOperators.emplace_back(frame.owner, std::string(op->word.substr(0, 64)));
        if (!op->usable) continue;
        switch (op->op) {
        case ContentOp::RenderingIntent:
            if (!op->operands.empty() && op->operands[0].isName() && page_->renderingIntents.size() < kMaxNotes)
                page_->renderingIntents.emplace_back(frame.owner, op->operands[0].text());
            break;
        case ContentOp::Save:
            if (saved.size() < kMaxSaves) {
                saved.push_back(state);
            } else if (unsaved++ == 0) {
                incomplete(WalkProblem::TooDeep, frame, "q");   // what `Q` brings back is then no longer known
            }
            break;
        case ContentOp::Restore:
            if (unsaved > 0) {
                --unsaved;
            } else if (!saved.empty()) {
                state = std::move(saved.back());
                saved.pop_back();
            }
            break;
        case ContentOp::Concat: state.matrix = times(matrixFrom(op->operands), state.matrix); break;
        case ContentOp::GraphicsState: {
            const At at = resource(frame, "ExtGState", op->operands[0].text(), nullptr);
            if (at.value != nullptr && at.value->isDictionary()) graphicsState(at, state, frame, &sized);
            else note(WalkProblem::NoSuchResource, frame, op->operands[0].text());
            break;
        }

        case ContentOp::Stroke:
        case ContentOp::CloseStroke: strokes(); break;
        case ContentOp::Fill:
        case ContentOp::FillEvenOdd: fills(); break;
        case ContentOp::FillStroke:
        case ContentOp::FillStrokeEvenOdd:
        case ContentOp::CloseFillStroke:
        case ContentOp::CloseFillStrokeEvenOdd:
            fills();
            strokes();
            break;

        case ContentOp::BeginText: text = kIdentity; break;
        case ContentOp::TextMatrix: text = matrixFrom(op->operands); break;
        case ContentOp::HorizontalScale: state.scale = number(*op, 0) / 100.0; break;
        case ContentOp::Rise: state.rise = number(*op, 0); break;
        case ContentOp::RenderMode: state.mode = op->operands[0].integerValue(); break;
        case ContentOp::Font: {
            UseKey key;
            const At at = resource(frame, "Font", op->operands[0].text(), &key);
            state.font = at.value == nullptr ? nullptr : font(*at.value, key, frame);
            state.size = number(*op, 1);
            if (state.font == nullptr) note(WalkProblem::NoSuchResource, frame, op->operands[0].text());
            break;
        }
        case ContentOp::ShowText:
        case ContentOp::NextLineShow: shows(op->operands[0].text()); break;
        case ContentOp::NextLineSpacingShow: shows(op->operands[2].text()); break;
        case ContentOp::ShowTextArray:
            for (const CosObject& item : op->operands[0].items()) {
                if (item.isString()) shows(item.text());
            }
            break;

        case ContentOp::StrokeSpace: state.stroke = plain(op->operands[0].text(), frame); break;
        case ContentOp::FillSpace: state.fill = plain(op->operands[0].text(), frame); break;
        case ContentOp::StrokeColour:
        case ContentOp::StrokeColourN: setColour(state.stroke, *op, frame); break;
        case ContentOp::FillColour:
        case ContentOp::FillColourN: setColour(state.fill, *op, frame); break;
        case ContentOp::StrokeGrey: state.stroke = plain("DeviceGray", frame); break;
        case ContentOp::FillGrey: state.fill = plain("DeviceGray", frame); break;
        case ContentOp::StrokeRgb: state.stroke = plain("DeviceRGB", frame); break;
        case ContentOp::FillRgb: state.fill = plain("DeviceRGB", frame); break;
        case ContentOp::StrokeCmyk: state.stroke = plain("DeviceCMYK", frame); break;
        case ContentOp::FillCmyk: state.fill = plain("DeviceCMYK", frame); break;

        case ContentOp::Shading: {
            UseKey key;
            const At at = resource(frame, "Shading", op->operands[0].text(), &key);
            if (at.value != nullptr && at.value->isDictionary()) shading(at, key, frame);
            else note(WalkProblem::NoSuchResource, frame, op->operands[0].text());
            break;
        }
        case ContentOp::XObject: sized = external(op->operands[0].text(), state, frame) || sized; break;
        case ContentOp::InlineImage: sized = inlineImage(*op, source, state, frame) || sized; break;
        default: break;   // paths, line styles, positions, marks: they change nothing that is asked
        }
    }
    for (const cos::ContentNoteRecord& record : parser.notes()) {
        if (page_->notes.size() >= kMaxNotes) break;
        page_->notes.push_back({WalkProblem::Content, record.note, frame.owner, record.what});
    }
    return sized;
}

// ---------------------------------------------------------------------------------------------
// A page
// ---------------------------------------------------------------------------------------------

// Every state of every appearance, drawn or not: the one a person has not clicked yet is still shown one day.
void ContentWalker::Walk::appearances(const CosObject& page, const Frame& frame)
{
    const At list = entry({&page, frame.owner}, "Annots");
    if (list.value == nullptr) return;
    for (const CosObject& written : list.value->items()) {
        const At annotation = follow(written);
        const At all = entry(annotation, "AP");
        if (all.value == nullptr || !all.value->isDictionary()) continue;
        std::array<double, 4> rect{};
        if (const At box = entry(annotation, "Rect"); box.value != nullptr && box.value->items().size() == 4) {
            for (std::size_t i = 0; i < 4; ++i) rect[i] = box.value->items()[i].numberValue();
        }
        const auto draw = [&](const At& at) {
            if (at.value == nullptr || !at.value->isStream() || at.object == 0) return;
            // The box it is drawn in is fitted to the annotation's rectangle (12.5.5, Algorithm 8.1).
            const At written2 = entry(at, "Matrix");
            const Matrix own = written2.value == nullptr ? kIdentity : matrixFrom(written2.value->items());
            Matrix fit = kIdentity;
            if (const At box = entry(at, "BBox"); box.value != nullptr && box.value->items().size() == 4) {
                const auto& items = box.value->items();
                const std::array<double, 4> drawn = around({items[0].numberValue(), items[1].numberValue(), items[2].numberValue(), items[3].numberValue()}, own);
                const double width = drawn[2] - drawn[0];
                const double height = drawn[3] - drawn[1];
                if (width > 0.0 && height > 0.0) {
                    const double across = std::abs(rect[2] - rect[0]) / width;
                    const double up = std::abs(rect[3] - rect[1]) / height;
                    fit = {across, 0, 0, up, std::min(rect[0], rect[2]) - drawn[0] * across, std::min(rect[1], rect[3]) - drawn[1] * up};
                }
            }
            Frame inside = frame;
            inside.inContent = false;
            State state;
            state.matrix = times(own, fit);
            inside.base = state.matrix;
            state.fill = plain("DeviceGray", frame);
            state.stroke = state.fill;
            const At group = entry(at, "Group");
            if (group.value != nullptr && entry(group, "S").value != nullptr && entry(group, "S").value->text() == "Transparency")
                transparent(Grouped, at.object);
            (void)enter(at.object, *at.value, inside, state);
        };
        for (const char* when : {"N", "R", "D"}) {
            const At at = entry(all, when);
            if (at.value == nullptr) continue;
            if (at.value->isStream()) {
                draw(at);
            } else {
                for (const CosObject::Entry& state : at.value->entries()) draw(follow(state.value));
            }
        }
    }
}

// A page's own /Resources, or those inherited up `/Parent`, as the engine resolves them.
ContentWalker::Walk::At ContentWalker::Walk::resourcesOf(At node)
{
    for (int steps = 0; node.value != nullptr && steps < PageOps::kMaxDepth; ++steps) {
        const At own = entry(node, "Resources");
        if (own.value != nullptr && own.value->isDictionary()) return own;
        node = entry(node, "Parent");
    }
    return {};
}

bool ContentWalker::Walk::declaresTilingPattern(long long object)
{
    const CosObject* page = fetch(object);
    if (page == nullptr || !page->isDictionary()) return false;
    std::vector<At> waiting{resourcesOf({page, object})};
    std::set<const CosObject*> seen;
    const auto ofStream = [&](const At& at) {
        if (at.value != nullptr && at.value->isStream()) waiting.push_back(entry(at, "Resources"));
    };
    if (const At annotations = entry({page, object}, "Annots"); annotations.value != nullptr) {
        for (const CosObject& written : annotations.value->items()) {
            const At all = entry(follow(written), "AP");
            if (all.value == nullptr) continue;
            for (const CosObject::Entry& when : all.value->entries()) {
                const At at = follow(when.value);
                ofStream(at);
                if (at.value == nullptr || at.value->isStream()) continue;
                for (const CosObject::Entry& state : at.value->entries()) ofStream(follow(state.value));
            }
        }
    }
    while (!waiting.empty()) {
        const At resources = waiting.back();
        waiting.pop_back();
        if (resources.value == nullptr || !seen.insert(resources.value).second) continue;
        const auto each = [&](std::string_view category, const auto& use) {
            const At dictionary = entry(resources, category);
            if (dictionary.value == nullptr) return;
            for (const CosObject::Entry& one : dictionary.value->entries()) use(follow(one.value));
        };
        bool tiled = false;
        each("Pattern", [&tiled](const At& at) { tiled = tiled || (at.value != nullptr && at.value->isStream()); });   // a shading one is a dictionary
        if (tiled) return true;
        each("XObject", ofStream);
        each("Font", [&](const At& at) {
            if (at.value != nullptr && at.value->isDictionary() && at.value->has("CharProcs")) waiting.push_back(entry(at, "Resources"));
        });
        each("ExtGState", [&](const At& at) { ofStream(entry(entry(at, "SMask"), "G")); });
    }
    return false;
}

void ContentWalker::Walk::page(long long object, int index)
{
    page_ = &use_.pages[index];
    *page_ = PageUse{};
    page_->object = object;
    index_ = index;
    pageResources_ = {};
    memo_.clear();
    walked_.clear();
    active_.clear();
    lowestMet_ = std::numeric_limits<int>::max();
    repeating_ = 0;
    repeated_ = 0;
    for (auto& [key, info] : fonts_) info->countedPage = -1;

    Frame frame;
    frame.owner = object;
    const CosObject* page = fetch(object);
    if (page == nullptr || !page->isDictionary()) {
        incomplete(WalkProblem::NoSuchResource, frame, "Page");
        return;
    }
    pageResources_ = resourcesOf({page, object});
    frame.resources = pageResources_;
    if (const At group = entry({page, object}, "Group"); group.value != nullptr && entry(group, "S").value != nullptr
                                                        && entry(group, "S").value->text() == "Transparency")
        transparent(PageGrouped, object);

    std::vector<std::string> parts;
    const At contents = entry({page, object}, "Contents");
    const auto add = [&](const At& at) {
        if (at.value == nullptr || at.value->isNull()) return;   // a stream that is not there draws nothing, in any reader
        if (!at.value->isStream() || at.object == 0) {
            note(WalkProblem::NoSuchResource, frame, "Contents");
            return;
        }
        const cos::Bytes* bytes = decoded(at.object, *at.value);
        if (bytes == nullptr) {
            incomplete(WalkProblem::NotDecoded, frame, std::to_string(at.object));
            return;
        }
        parts.emplace_back(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    };
    if (contents.value != nullptr && contents.value->isArray()) {
        for (const CosObject& item : contents.value->items()) add(follow(item));
    } else {
        add(contents);
    }
    State state;
    state.fill = plain("DeviceGray", frame);
    state.stroke = state.fill;
    (void)read(cos::ContentStreamParser::join({parts.begin(), parts.end()}), frame, state);
    appearances(*page, frame);
}

ContentWalker::ContentWalker(cos::XrefTable& table) : table_(table), walk_(std::make_unique<Walk>(table_, use_)) {}
ContentWalker::~ContentWalker() = default;

void ContentWalker::page(long long object, int index) { walk_->page(object, index); }

bool ContentWalker::declaresTilingPattern(cos::XrefTable& table, long long page)
{
    ContentUse unused;
    return Walk(table, unused).declaresTilingPattern(page);
}

core::Result<ContentUse> ContentWalker::document(cos::XrefTable& table)
{
    const core::Result<PageWalk> pages = PageOps::walk(table);
    if (!pages) return pages.error();
    ContentWalker walker(table);
    int index = 0;
    for (const PageEntry& page : pages.value().pages) walker.page(page.number, index++);
    return walker.take();
}

} // namespace rawpage::pdf::ops
