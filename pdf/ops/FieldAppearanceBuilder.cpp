// pdf/ops/FieldAppearanceBuilder -- implementation. Stage 9 T4. The header says what each kind draws and why.

#include "pdf/ops/FieldAppearanceBuilder.h"

#include "pdf/cos/ContentStreamBuilder.h"
#include "pdf/ops/TypedTextWriter.h"

#include <QTextBoundaryFinder>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <tuple>

namespace rawpage::pdf::ops {
namespace {

using cos::CosObject;

constexpr double kBand[3] = {0.6, 0.756866, 0.854904};   // Acrobat's list selection colour
constexpr double kCircle = 0.5523;                       // a quarter circle's cubic handle, as a fraction of its radius

core::Error unsupported(const QString& context)
{
    return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.pdf.appearanceUnsupported"), context};
}

core::Error geometry(const QString& context)
{
    return core::Error{core::ErrorCode::Unsupported, QLatin1String("error.pdf.appearanceGeometry"), context};
}

CosObject numbers(std::initializer_list<double> values)
{
    std::vector<CosObject> items;
    for (const double v : values) items.push_back(CosObject::makeReal(v));
    return CosObject::makeArray(std::move(items));
}

bool deviceColour(const std::vector<double>& colour)
{
    if (colour.size() != 1 && colour.size() != 3 && colour.size() != 4) return false;
    return std::all_of(colour.begin(), colour.end(), [](double v) { return std::isfinite(v); });
}

// ---- The frame -------------------------------------------------------------------------------------

struct Frame {
    double width = 0.0;    // upright
    double height = 0.0;
    int rotation = 0;
    double border = 0.0;   // the border's width; 0 with no /BC
    double inner = 0.0;    // where the inside starts: the border, twice it when beveled or inset
    double inset = 0.0;    // where text starts: the inside and a point
};

std::optional<Frame> frameOf(const core::FieldWidget& widget)
{
    if (!widget.hasRect) return std::nullopt;
    const double w = widget.rect.size.width;
    const double h = widget.rect.size.height;
    if (!std::isfinite(w) || !std::isfinite(h) || w <= 0.0 || h <= 0.0) return std::nullopt;
    Frame f;
    f.rotation = widget.look.rotation;
    const bool quarter = f.rotation == 90 || f.rotation == 270;
    f.width = quarter ? h : w;
    f.height = quarter ? w : h;
    f.border = widget.look.border.empty() ? 0.0 : std::max(0.0, widget.look.borderWidth);
    const QString& style = widget.look.borderStyle;
    const bool bevel = style == QLatin1String("B") || style == QLatin1String("I");
    f.inner = std::min(bevel ? 2.0 * f.border : f.border, std::min(f.width, f.height) / 2.0);
    f.inset = f.inner + 1.0;
    return f;
}

// The form: its `/BBox` the upright frame, its `/Matrix` the turn, its resources.
Appearance formOf(const Frame& f, std::vector<CosObject::Entry> fonts, std::vector<CosObject::Entry> xobjects, std::string data)
{
    std::vector<CosObject::Entry> resources;
    if (!fonts.empty()) resources.push_back({"Font", CosObject::makeDictionary(std::move(fonts))});
    if (!xobjects.empty()) resources.push_back({"XObject", CosObject::makeDictionary(std::move(xobjects))});
    std::vector<CosObject::Entry> entries{
        {"Type", CosObject::makeName("XObject")},
        {"Subtype", CosObject::makeName("Form")},
        {"FormType", CosObject::makeInteger(1)},
        {"BBox", numbers({0.0, 0.0, f.width, f.height})},
    };
    if (f.rotation != 0) {
        static constexpr int kCos[4] = {1, 0, -1, 0};
        static constexpr int kSin[4] = {0, 1, 0, -1};
        const int q = f.rotation / 90;
        entries.push_back({"Matrix", CosObject::makeArray({CosObject::makeInteger(kCos[q]), CosObject::makeInteger(kSin[q]),
                                                           CosObject::makeInteger(-kSin[q]), CosObject::makeInteger(kCos[q]),
                                                           CosObject::makeInteger(0), CosObject::makeInteger(0)})});
    }
    entries.push_back({"Resources", CosObject::makeDictionary(std::move(resources))});
    return Appearance{CosObject::makeStream(std::move(entries), cos::CosStreamData{}), std::move(data)};
}

void circle(cos::ContentStreamBuilder& c, double cx, double cy, double r)
{
    const double k = kCircle * r;
    c.moveTo(cx + r, cy);
    c.curveTo(cx + r, cy + k, cx + k, cy + r, cx, cy + r);
    c.curveTo(cx - k, cy + r, cx - r, cy + k, cx - r, cy);
    c.curveTo(cx - r, cy - k, cx - k, cy - r, cx, cy - r);
    c.curveTo(cx + k, cy - r, cx + r, cy - k, cx + r, cy);
    c.closePath();
}

void fillIn(cos::ContentStreamBuilder& c, const std::vector<double>& colour)
{
    c.fillColor(colour.data(), static_cast<int>(colour.size()));
}

// Behind every kind: the background, and the border in its style. `rounded` draws both as circles (a radio button).
// `pressed` darkens the background and swaps a beveled border for an inset one -- a push button pressed.
void background(cos::ContentStreamBuilder& c, const Frame& f, const core::WidgetLook& look, bool rounded, bool pressed)
{
    std::vector<double> bg = look.background;
    if (pressed && !bg.empty()) {
        for (double& v : bg) v *= 0.75;
    }
    const double r = std::min(f.width, f.height) / 2.0;
    if (!bg.empty()) {
        fillIn(c, bg);
        if (rounded) circle(c, f.width / 2.0, f.height / 2.0, r);
        else c.rectangle(0.0, 0.0, f.width, f.height);
        c.fill();
    }
    const double b = f.border;
    if (b <= 0.0 || look.border.empty()) return;
    QString style = look.borderStyle.isEmpty() ? QStringLiteral("S") : look.borderStyle;
    if (pressed && style == QLatin1String("B")) style = QStringLiteral("I");
    c.strokeColor(look.border.data(), static_cast<int>(look.border.size())).lineWidth(b);
    if (style == QLatin1String("U")) {
        fillIn(c, look.border);
        c.rectangle(0.0, 0.0, f.width, b).fill();
        return;
    }
    if (style == QLatin1String("D")) {
        std::vector<double> dash = look.dash;
        const bool usable = !dash.empty() && std::any_of(dash.begin(), dash.end(), [](double v) { return v > 0.0; });
        if (!usable) dash.assign(1, 3.0);
        c.dash(dash.data(), static_cast<int>(dash.size()), 0.0);
    }
    if (rounded) circle(c, f.width / 2.0, f.height / 2.0, std::max(r - b / 2.0, 0.0));
    else c.rectangle(b / 2.0, b / 2.0, std::max(f.width - b, 0.0), std::max(f.height - b, 0.0));
    c.stroke();
    if (style == QLatin1String("D")) c.dash(nullptr, 0, 0.0);
    if ((style == QLatin1String("B") || style == QLatin1String("I")) && !rounded && f.width > 4.0 * b && f.height > 4.0 * b) {
        const double light[1] = {style == QLatin1String("B") ? 1.0 : 0.5};
        std::vector<double> dark{0.75};
        if (style == QLatin1String("B")) {
            dark = bg.empty() ? std::vector<double>{0.5} : bg;
            for (double& v : dark) v *= 0.5;
        }
        const double w = f.width, h = f.height;
        c.fillColor(light, 1);
        c.moveTo(b, b).lineTo(b, h - b).lineTo(w - b, h - b).lineTo(w - 2 * b, h - 2 * b).lineTo(2 * b, h - 2 * b)
            .lineTo(2 * b, 2 * b).closePath().fill();
        fillIn(c, dark);
        c.moveTo(w - b, h - b).lineTo(w - b, b).lineTo(b, b).lineTo(2 * b, 2 * b).lineTo(w - 2 * b, 2 * b)
            .lineTo(w - 2 * b, h - 2 * b).closePath().fill();
    }
}

// ---- `/DA`, and the faces text is drawn in ----------------------------------------------------------

struct Style {
    double size = 0.0;              // 0: auto
    std::vector<double> colour{0.0};
    std::optional<core::TypedFont> han;
};

std::optional<Style> styleOf(const core::FormField& field, const core::FieldWidget& widget)
{
    Style s;
    const QString& da = widget.look.da.isEmpty() ? field.da : widget.look.da;
    if (const std::optional<core::DefaultAppearance> parsed = core::DefaultAppearance::parse(da)) {
        if (std::isfinite(parsed->size) && parsed->size > 0.0) s.size = parsed->size;
        if (!parsed->colour.empty()) {
            if (!deviceColour(parsed->colour)) return std::nullopt;
            s.colour = parsed->colour;
        }
        if (const std::optional<core::TypedFont> face = core::typedFontByResource(parsed->font); face && core::isCjk(*face))
            s.han = face;
    }
    return s;
}

// The resource a layout's text names in `/DA` (the header).
QString resourceOf(const std::vector<const core::TypedLayout*>& layouts)
{
    for (const core::TypedLayout* layout : layouts) {
        if (!layout->primaryFamily.isEmpty()) return core::embeddedFontResource(layout->primaryFamily);
    }
    for (const core::TypedLayout* layout : layouts) {
        if (layout->hasCjk) return QString::fromLatin1(core::typedFontSpec(layout->primary).resource);
    }
    return QString::fromLatin1(core::typedFontSpec(core::TypedFont::Helvetica).resource);
}

// `/AcroForm /DR`'s font for `resource` (the header): Helvetica or a collection as the appearance writes it, an embedded
// family as a font with no program.
std::optional<CosObject::Entry> resourceFont(const QString& resource, AppearanceObjects& objects)
{
    if (const std::optional<core::TypedFont> face = core::typedFontByResource(resource)) {
        const cos::CosRef at = AppearanceStreamBuilder::fontObject(*face, objects);
        return CosObject::Entry{resource.toStdString(), CosObject::makeReference(at.number, at.generation)};
    }
    if (!core::embeddedFamilyByResource(resource)) return std::nullopt;
    const std::string name = resource.mid(2).toStdString();   // the family's letters and digits
    const std::string key = "fieldDR:" + name;
    const cos::CosRef descriptor = objects.shared(key + ":descriptor", CosObject::makeDictionary({
        {"Type", CosObject::makeName("FontDescriptor")},
        {"FontName", CosObject::makeName(name)},
        {"Flags", CosObject::makeInteger(32)},
        {"FontBBox", CosObject::makeArray({CosObject::makeInteger(0), CosObject::makeInteger(-250), CosObject::makeInteger(1000),
                                           CosObject::makeInteger(1000)})},
        {"ItalicAngle", CosObject::makeInteger(0)},
        {"Ascent", CosObject::makeInteger(900)},
        {"Descent", CosObject::makeInteger(-250)},
        {"CapHeight", CosObject::makeInteger(700)},
        {"StemV", CosObject::makeInteger(80)},
    }));
    const cos::CosRef cid = objects.shared(key + ":cid", CosObject::makeDictionary({
        {"Type", CosObject::makeName("Font")},
        {"Subtype", CosObject::makeName("CIDFontType2")},
        {"BaseFont", CosObject::makeName(name)},
        {"CIDSystemInfo", CosObject::makeDictionary({{"Registry", CosObject::makeString("Adobe")},
                                                     {"Ordering", CosObject::makeString("Identity")},
                                                     {"Supplement", CosObject::makeInteger(0)}})},
        {"FontDescriptor", CosObject::makeReference(descriptor.number, descriptor.generation)},
        {"DW", CosObject::makeInteger(1000)},
    }));
    const cos::CosRef font = objects.shared(key, CosObject::makeDictionary({
        {"Type", CosObject::makeName("Font")},
        {"Subtype", CosObject::makeName("Type0")},
        {"BaseFont", CosObject::makeName(name)},
        {"Encoding", CosObject::makeName("Identity-H")},
        {"DescendantFonts", CosObject::makeArray({CosObject::makeReference(cid.number, cid.generation)})},
    }));
    return CosObject::Entry{resource.toStdString(), CosObject::makeReference(font.number, font.generation)};
}

QString daOf(const QString& resource, double size, const std::vector<double>& colour)
{
    core::DefaultAppearance da;
    da.font = resource;
    da.size = size;
    da.colour = colour;
    return da.toString();
}

// ---- Auto-size (the header) -------------------------------------------------------------------------

std::atomic<long long> gSearches{0};
std::mutex gCacheLock;
using CacheKey = std::tuple<QString, long long, long long, long long, long long, int>;
std::map<CacheKey, double>& cache()
{
    static std::map<CacheKey, double> entries;
    return entries;
}
constexpr std::size_t kCacheLimit = 4096;

long long hundredths(double v) { return std::llround(v * 100.0); }

// The largest size in tenths of a point, from kMinAutoSize to `ceiling`, at which `fits` holds; kMinAutoSize when none.
template <typename Fits>
double searchSize(const CacheKey& key, double ceiling, Fits fits)
{
    {
        std::lock_guard<std::mutex> lock(gCacheLock);
        if (const auto at = cache().find(key); at != cache().end()) return at->second;
    }
    gSearches.fetch_add(1, std::memory_order_relaxed);
    long long lo = std::llround(FieldAppearanceBuilder::kMinAutoSize * 10.0);
    long long hi = static_cast<long long>(std::floor(std::max(ceiling, FieldAppearanceBuilder::kMinAutoSize) * 10.0));
    double found = FieldAppearanceBuilder::kMinAutoSize;
    if (fits(static_cast<double>(lo) / 10.0)) {
        while (lo < hi) {   // invariant: lo fits
            const long long mid = lo + (hi - lo + 1) / 2;
            if (fits(static_cast<double>(mid) / 10.0)) lo = mid;
            else hi = mid - 1;
        }
        found = static_cast<double>(lo) / 10.0;
    }
    std::lock_guard<std::mutex> lock(gCacheLock);
    if (cache().size() >= kCacheLimit) cache().clear();
    cache().emplace(key, found);
    return found;
}

// ---- Text --------------------------------------------------------------------------------------------

QStringList clustersOf(const QString& text)
{
    QStringList out;
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
    qsizetype start = 0;
    while (finder.toNextBoundary() != -1) {
        const qsizetype end = finder.position();
        if (end > start) out << text.mid(start, end - start);
        start = end;
    }
    return out;
}

core::Result<core::TypedLayout> laidOut(const QString& text, double size, std::optional<double> wrap, core::TypedFont han)
{
    return core::layoutTypedText(text, size, wrap, han, core::TypedFaces::Embedded);
}

struct TextResult {
    std::string content;
    std::vector<CosObject::Entry> fonts;
    QString resource;
    double size = 0.0;
};

// A text field's (or a combo box's) variable text inside the frame: `/Tx BMC`, clipped to the inside.
core::Result<TextResult> drawText(const core::FormField& field, const Frame& f, const Style& style, QString display,
                                  AppearanceObjects& objects, core::TypedFont han, bool allowMultiline)
{
    const bool multiline = allowMultiline && (field.flags & core::FieldFlag::Multiline) != 0;
    const bool comb = allowMultiline && !multiline && (field.flags & core::FieldFlag::Comb) != 0 && field.maxLen.value_or(0) > 0
                      && (field.flags & (core::FieldFlag::Password | core::FieldFlag::FileSelect)) == 0;
    if (!multiline) {
        display.replace(QStringLiteral("\r\n"), QStringLiteral(" "));
        display.replace(QLatin1Char('\r'), QLatin1Char(' ')).replace(QLatin1Char('\n'), QLatin1Char(' '));
    }
    const QStringList cells = comb ? clustersOf(display).mid(0, *field.maxLen) : QStringList{};
    const double aw = std::max(f.width - 2.0 * f.inset, 0.0);
    const double ah = std::max(f.height - 2.0 * f.inner, 0.0);
    const double cell = comb ? f.width / static_cast<double>(*field.maxLen) : 0.0;

    double size = style.size;
    if (size <= 0.0) {
        auto fits = [&](double s) {
            if (comb) {
                if (s * core::kTypedLeading > ah) return false;
                for (const QString& c : cells) {
                    core::Result<core::TypedLayout> one = laidOut(c, s, std::nullopt, han);
                    if (!one || one.value().width > cell - 1.0) return false;
                }
                return true;
            }
            core::Result<core::TypedLayout> layout = laidOut(display, s, multiline ? std::optional<double>(aw) : std::nullopt, han);
            if (!layout) return false;
            const double height = static_cast<double>(layout.value().lines.size()) * core::kTypedLeading * s;
            return layout.value().width <= aw && height <= ah;
        };
        const CacheKey key{display, hundredths(f.width), hundredths(f.height), hundredths(f.inner),
                           comb ? static_cast<long long>(*field.maxLen) : -1, multiline ? 1 : 0};
        size = display.isEmpty() ? std::min(12.0, std::max(ah / core::kTypedLeading, FieldAppearanceBuilder::kMinAutoSize))
                                 : searchSize(key, std::min(ah / core::kTypedLeading, 1000.0), fits);
    }

    // The layouts -- one, or a comb's one a cell. A character no face covers is refused here, by name.
    std::vector<core::TypedLayout> layouts;
    if (comb) {
        for (const QString& c : cells) {
            core::Result<core::TypedLayout> one = laidOut(c, size, std::nullopt, han);
            if (!one) return one.error();
            layouts.push_back(std::move(one.value()));
        }
    } else if (!display.isEmpty()) {
        core::Result<core::TypedLayout> layout = laidOut(display, size, multiline ? std::optional<double>(aw) : std::nullopt, han);
        if (!layout) return layout.error();
        layouts.push_back(std::move(layout.value()));
    }
    std::vector<const core::TypedLayout*> pointers;
    for (const core::TypedLayout& layout : layouts) pointers.push_back(&layout);
    TextResult out;
    out.size = size;
    out.resource = resourceOf(pointers);

    TypedTextWriter writer;
    if (const std::optional<core::TypedFont> face = core::typedFontByResource(out.resource)) writer.use(*face, out.resource.toStdString());
    for (const core::TypedLayout& layout : layouts) {
        if (core::Status used = writer.use(layout); !used) return used.error();
    }
    out.fonts = writer.fonts(objects);
    if (writer.error()) return *writer.error();

    cos::ContentStreamBuilder c;
    c.raw("/Tx BMC\n");
    c.save().rectangle(f.inner, f.inner, std::max(f.width - 2.0 * f.inner, 0.0), std::max(f.height - 2.0 * f.inner, 0.0)).clip().endPath();
    c.beginText();
    fillIn(c, style.colour);
    const double single = (f.height - core::kTypedLeading * size) / 2.0 + (core::kTypedLeading - core::kTypedAscent) * size;
    std::string current;
    if (comb) {
        for (std::size_t i = 0; i < layouts.size(); ++i) {
            const core::TypedLayout& layout = layouts[i];
            if (layout.lines.empty() || layout.lines.front().runs.empty()) continue;
            const double x = cell * static_cast<double>(i) + (cell - layout.lines.front().width) / 2.0;
            c.textMatrix(1.0, 0.0, 0.0, 1.0, x, single);
            if (!writer.line(c, layout.lines.front(), size, TypedTextWriter::Empty::Refuse, current)) return geometry(field.name);
        }
    } else if (!layouts.empty()) {
        const core::TypedLayout& layout = layouts.front();
        for (std::size_t i = 0; i < layout.lines.size(); ++i) {
            const core::TypedLine& line = layout.lines[i];
            if (line.runs.empty()) continue;
            double x = f.inset;
            if (field.quadding == 1) x += (aw - line.width) / 2.0;
            else if (field.quadding == 2) x += aw - line.width;
            const double y = multiline ? f.height - f.inset - core::kTypedAscent * size - static_cast<double>(i) * core::kTypedLeading * size
                                       : single;
            c.textMatrix(1.0, 0.0, 0.0, 1.0, x, y);
            if (!writer.line(c, line, size, TypedTextWriter::Empty::Refuse, current)) return geometry(field.name);
        }
    }
    c.endText().restore();
    c.raw("EMC\n");
    out.content = c.bytes();
    return out;
}

// ---- Buttons: ZapfDingbats --------------------------------------------------------------------------

struct Glyph {
    char code;
    double bbox[4];   // the AFM's, in thousandths of an em
};
// ZapfDingbats' AFM boxes for the six styles of Features §6.3.
constexpr Glyph kGlyphs[] = {
    {'4', {36, -14, 811, 705}},   // a20, check
    {'l', {35, -14, 757, 705}},   // a71, circle
    {'8', {36, -13, 642, 705}},   // a24, cross
    {'u', {35, -14, 754, 705}},   // a78, diamond
    {'n', {35, 0, 726, 692}},     // a73, square
    {'H', {35, -14, 782, 705}},   // a35, star
};

Glyph glyphFor(const QString& caption, bool radio)
{
    const char wanted = caption.isEmpty() ? (radio ? 'l' : '4') : static_cast<char>(caption.front().toLatin1());
    for (const Glyph& g : kGlyphs) {
        if (g.code == wanted) return g;
    }
    // Another code ZapfDingbats has: drawn by the box most of its glyphs share.
    if (wanted >= 0x21 && wanted <= 0x7E) return Glyph{wanted, {35, -14, 811, 705}};
    return kGlyphs[radio ? 1 : 0];
}

cos::CosRef zapfObject(AppearanceObjects& objects)
{
    return objects.shared("font:ZapfDingbats", CosObject::makeDictionary({
        {"Type", CosObject::makeName("Font")},
        {"Subtype", CosObject::makeName("Type1")},
        {"BaseFont", CosObject::makeName("ZapfDingbats")},
    }));
}

QString onStateOf(const core::FormField& field, int index)
{
    const core::FieldWidget& widget = field.widgets[static_cast<std::size_t>(index)];
    for (const QString& state : widget.states) {
        if (state != QLatin1String("Off")) return state;
    }
    if (!widget.state.isEmpty() && widget.state != QLatin1String("Off")) return widget.state;
    if (index < static_cast<int>(field.options.size()) && !field.options[static_cast<std::size_t>(index)].exportValue.isEmpty())
        return field.options[static_cast<std::size_t>(index)].exportValue;
    return field.type == core::FieldType::CheckBox ? QStringLiteral("Yes") : QString::number(index);
}

core::Result<FieldAppearances> buttonStates(const core::FormField& field, int index, const Frame& f, const Style& style,
                                            AppearanceObjects& objects)
{
    const core::FieldWidget& widget = field.widgets[static_cast<std::size_t>(index)];
    const bool radio = field.type == core::FieldType::RadioButton;
    const Glyph glyph = glyphFor(widget.look.caption, radio);
    const bool rounded = radio && glyph.code == 'l';
    const double gw = (glyph.bbox[2] - glyph.bbox[0]) / 1000.0;
    const double gh = (glyph.bbox[3] - glyph.bbox[1]) / 1000.0;
    const double inside = std::max(std::min(f.width, f.height) - 2.0 * f.inner, 0.0);
    double size = style.size;
    if (size <= 0.0) size = inside * 0.8 / std::max(gw, gh);

    const cos::CosRef zapf = zapfObject(objects);
    FieldAppearances out;
    out.size = size;
    const QString on = onStateOf(field, index);
    out.state = field.value.first() == on && !on.isEmpty() ? on : QStringLiteral("Off");
    out.da = daOf(QStringLiteral("ZaDb"), style.size, style.colour);
    out.resourceFonts.push_back({"ZaDb", CosObject::makeReference(zapf.number, zapf.generation)});

    for (const bool marked : {true, false}) {
        cos::ContentStreamBuilder c;
        background(c, f, widget.look, rounded, false);
        std::vector<CosObject::Entry> fonts;
        if (marked) {
            const double x = (f.width - gw * size) / 2.0 - glyph.bbox[0] / 1000.0 * size;
            const double y = (f.height - gh * size) / 2.0 - glyph.bbox[1] / 1000.0 * size;
            c.beginText();
            fillIn(c, style.colour);
            c.font("ZaDb", size).textMatrix(1.0, 0.0, 0.0, 1.0, x, y).showText(std::string(1, glyph.code)).endText();
            fonts.push_back({"ZaDb", CosObject::makeReference(zapf.number, zapf.generation)});
        }
        out.states.emplace_back(marked ? on.toStdString() : std::string("Off"), formOf(f, std::move(fonts), {}, c.bytes()));
    }
    return out;
}

// ---- A list box ---------------------------------------------------------------------------------------

std::vector<int> chosenOf(const core::FormField& field)
{
    if (!field.selected.empty()) return field.selected;
    std::vector<int> out;
    for (std::size_t i = 0; i < field.options.size(); ++i) {
        if (field.value.items.contains(field.options[i].exportValue)) out.push_back(static_cast<int>(i));
    }
    return out;
}

core::Result<FieldAppearances> listBox(const core::FormField& field, int index, const Frame& f, const Style& style,
                                       AppearanceObjects& objects, core::TypedFont han)
{
    const core::FieldWidget& widget = field.widgets[static_cast<std::size_t>(index)];
    const double size = style.size > 0.0 ? style.size : FieldAppearanceBuilder::kListAutoSize;
    const double row = core::kTypedLeading * size;
    const std::vector<int> chosen = chosenOf(field);

    struct Row {
        int option;
        double top;
        core::TypedLayout layout;
    };
    std::vector<Row> rows;
    double top = f.height - f.inner;
    for (std::size_t i = static_cast<std::size_t>(std::max(field.topIndex, 0)); i < field.options.size(); ++i) {
        if (top - row < f.inner - 1e-9) break;
        core::Result<core::TypedLayout> layout = laidOut(field.options[i].display, size, std::nullopt, han);
        if (!layout) return layout.error();
        rows.push_back(Row{static_cast<int>(i), top, std::move(layout.value())});
        top -= row;
    }
    std::vector<const core::TypedLayout*> pointers;
    for (const Row& r : rows) pointers.push_back(&r.layout);
    const QString resource = resourceOf(pointers);
    TypedTextWriter writer;
    if (const std::optional<core::TypedFont> face = core::typedFontByResource(resource)) writer.use(*face, resource.toStdString());
    for (const Row& r : rows) {
        if (core::Status used = writer.use(r.layout); !used) return used.error();
    }
    std::vector<CosObject::Entry> fonts = writer.fonts(objects);
    if (writer.error()) return *writer.error();

    cos::ContentStreamBuilder c;
    background(c, f, widget.look, false, false);
    c.raw("/Tx BMC\n");
    c.save().rectangle(f.inner, f.inner, std::max(f.width - 2.0 * f.inner, 0.0), std::max(f.height - 2.0 * f.inner, 0.0)).clip().endPath();
    for (const Row& r : rows) {
        if (std::find(chosen.begin(), chosen.end(), r.option) == chosen.end()) continue;
        c.fillColor(kBand, 3).rectangle(f.inner, r.top - row, std::max(f.width - 2.0 * f.inner, 0.0), row).fill();
    }
    c.beginText();
    fillIn(c, style.colour);
    std::string current;
    for (const Row& r : rows) {
        if (r.layout.lines.empty() || r.layout.lines.front().runs.empty()) continue;
        c.textMatrix(1.0, 0.0, 0.0, 1.0, f.inset, r.top - core::kTypedAscent * size);
        if (!writer.line(c, r.layout.lines.front(), size, TypedTextWriter::Empty::Refuse, current)) return geometry(field.name);
    }
    c.endText().restore();
    c.raw("EMC\n");

    FieldAppearances out;
    out.size = size;
    out.da = daOf(resource, style.size, style.colour);
    if (std::optional<CosObject::Entry> font = resourceFont(resource, objects)) out.resourceFonts.push_back(std::move(*font));
    out.normal = formOf(f, std::move(fonts), {}, c.bytes());
    return out;
}

// ---- A push button ------------------------------------------------------------------------------------

struct Box {
    double x = 0.0, y = 0.0, w = 0.0, h = 0.0;
};

// `icon` placed in `area` by `/IF` (the header): `q a 0 0 d e f cm /I0 Do Q`, clipped to the area.
void placeIcon(cos::ContentStreamBuilder& c, const core::WidgetIcon& icon, const core::WidgetLook& look, const Box& area)
{
    // The icon's box after its own /Matrix -- what `Do` draws.
    const auto& b = icon.bbox;
    const auto& m = icon.matrix;
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const auto& [px, py] : {std::pair{b[0], b[1]}, std::pair{b[2], b[1]}, std::pair{b[0], b[3]}, std::pair{b[2], b[3]}}) {
        const double tx = m[0] * px + m[2] * py + m[4];
        const double ty = m[1] * px + m[3] * py + m[5];
        x0 = std::min(x0, tx), y0 = std::min(y0, ty), x1 = std::max(x1, tx), y1 = std::max(y1, ty);
    }
    const double iw = x1 - x0, ih = y1 - y0;
    if (iw <= 0.0 || ih <= 0.0 || area.w <= 0.0 || area.h <= 0.0) return;
    double kx = area.w / iw, ky = area.h / ih;
    if (look.iconProportional) kx = ky = std::min(kx, ky);
    if (look.iconScale == QLatin1String("N")) kx = ky = 1.0;
    else if (look.iconScale == QLatin1String("B") && kx >= 1.0 && ky >= 1.0) kx = ky = 1.0;
    else if (look.iconScale == QLatin1String("S") && (kx < 1.0 || ky < 1.0)) kx = ky = 1.0;
    const double tx = area.x + (area.w - iw * kx) * look.iconAlign[0] - x0 * kx;
    const double ty = area.y + (area.h - ih * ky) * look.iconAlign[1] - y0 * ky;
    c.save().rectangle(area.x, area.y, area.w, area.h).clip().endPath();
    c.concat(kx, 0.0, 0.0, ky, tx, ty).paintXObject("I0").restore();
}

core::Result<Appearance> pushFace(const core::FormField& field, const core::FieldWidget& widget, const Frame& f,
                                  const Style& style, const QString& caption, const core::WidgetIcon& icon, bool pressed,
                                  AppearanceObjects& objects, core::TypedFont han, QString& resource, double& drawn)
{
    const core::WidgetLook& look = widget.look;
    const int layout = look.layout;
    const bool withIcon = icon.isValid() && layout != 0;
    const bool withCaption = !caption.isEmpty() && layout != 1;
    const Box inside{f.inset, f.inset, std::max(f.width - 2.0 * f.inset, 0.0), std::max(f.height - 2.0 * f.inset, 0.0)};

    double size = style.size;
    std::optional<core::TypedLayout> text;
    auto measure = [&](double s) { return laidOut(caption, s, std::nullopt, han); };
    if (withCaption && size <= 0.0) {
        const double ceiling = (withIcon && (layout == 2 || layout == 3) ? inside.h / 2.0 : inside.h) / core::kTypedLeading;
        const CacheKey key{caption, hundredths(inside.w), hundredths(inside.h), layout, -2, 0};
        size = searchSize(key, std::min(ceiling, 1000.0), [&](double s) {
            core::Result<core::TypedLayout> one = measure(s);
            return one && one.value().width <= (withIcon && (layout == 4 || layout == 5) ? inside.w / 2.0 : inside.w);
        });
    }
    if (size <= 0.0) size = 12.0;
    drawn = size;
    if (withCaption) {
        core::Result<core::TypedLayout> one = measure(size);
        if (!one) return one.error();
        text = std::move(one.value());
    }
    const double ch = withCaption ? core::kTypedLeading * size : 0.0;
    const double cw = text ? text->width + 2.0 : 0.0;

    // The caption's box and the icon's, by /TP.
    Box captionBox = inside, iconBox = inside;
    if (withIcon && withCaption) {
        switch (layout) {
        case 2: captionBox = {inside.x, inside.y, inside.w, ch}; iconBox = {inside.x, inside.y + ch, inside.w, inside.h - ch}; break;
        case 3: captionBox = {inside.x, inside.y + inside.h - ch, inside.w, ch}; iconBox = {inside.x, inside.y, inside.w, inside.h - ch}; break;
        case 4: iconBox = {inside.x, inside.y, inside.w - cw, inside.h}; captionBox = {inside.x + inside.w - cw, inside.y, cw, inside.h}; break;
        case 5: captionBox = {inside.x, inside.y, cw, inside.h}; iconBox = {inside.x + cw, inside.y, inside.w - cw, inside.h}; break;
        default: break;   // 6: the caption over the icon, both the whole inside
        }
    }

    std::vector<const core::TypedLayout*> pointers;
    if (text) pointers.push_back(&*text);
    resource = resourceOf(pointers);
    TypedTextWriter writer;
    if (const std::optional<core::TypedFont> face = core::typedFontByResource(resource)) writer.use(*face, resource.toStdString());
    if (text) {
        if (core::Status used = writer.use(*text); !used) return used.error();
    }
    std::vector<CosObject::Entry> fonts = writer.fonts(objects);
    if (writer.error()) return *writer.error();

    cos::ContentStreamBuilder c;
    background(c, f, look, false, pressed);
    std::vector<CosObject::Entry> xobjects;
    if (withIcon) {
        placeIcon(c, icon, look, iconBox);
        xobjects.push_back({"I0", CosObject::makeReference(icon.object, 0)});
    }
    if (text && !text->lines.empty() && !text->lines.front().runs.empty()) {
        const core::TypedLine& line = text->lines.front();
        const double x = captionBox.x + (captionBox.w - line.width) / 2.0;
        const double y = captionBox.y + (captionBox.h - ch) / 2.0 + (core::kTypedLeading - core::kTypedAscent) * size;
        c.save().rectangle(f.inner, f.inner, std::max(f.width - 2.0 * f.inner, 0.0), std::max(f.height - 2.0 * f.inner, 0.0)).clip().endPath();
        c.beginText();
        fillIn(c, style.colour);
        c.textMatrix(1.0, 0.0, 0.0, 1.0, x, y);
        std::string current;
        if (!writer.line(c, line, size, TypedTextWriter::Empty::Refuse, current)) return geometry(field.name);
        c.endText().restore();
    }
    return formOf(f, std::move(fonts), std::move(xobjects), c.bytes());
}

core::Result<FieldAppearances> pushButton(const core::FormField& field, int index, const Frame& f, const Style& style,
                                          AppearanceObjects& objects, core::TypedFont han)
{
    const core::FieldWidget& widget = field.widgets[static_cast<std::size_t>(index)];
    const core::WidgetLook& look = widget.look;
    FieldAppearances out;
    QString resource;
    double size = 0.0;
    core::Result<Appearance> normal = pushFace(field, widget, f, style, look.caption, look.icon, false, objects, han, resource, size);
    if (!normal) return normal.error();
    out.normal = std::move(normal.value());
    out.size = size;
    if (look.highlight == QLatin1String("P")) {
        QString ignored;
        double unused = 0.0;
        core::Result<Appearance> rollover = pushFace(field, widget, f, style, look.rolloverCaption.isEmpty() ? look.caption : look.rolloverCaption,
                                                     look.rolloverIcon.isValid() ? look.rolloverIcon : look.icon, false, objects, han, ignored, unused);
        if (!rollover) return rollover.error();
        out.rollover = std::move(rollover.value());
        core::Result<Appearance> down = pushFace(field, widget, f, style, look.downCaption.isEmpty() ? look.caption : look.downCaption,
                                                 look.downIcon.isValid() ? look.downIcon : look.icon, true, objects, han, ignored, unused);
        if (!down) return down.error();
        out.down = std::move(down.value());
    }
    out.da = daOf(resource, style.size, style.colour);
    if (std::optional<CosObject::Entry> font = resourceFont(resource, objects)) out.resourceFonts.push_back(std::move(*font));
    return out;
}

} // namespace

bool FieldAppearanceBuilder::draws(core::FieldType type) noexcept
{
    return type != core::FieldType::Signature && type != core::FieldType::Unknown;
}

QString FieldAppearanceBuilder::displayText(const core::FormField& field)
{
    switch (field.type) {
    case core::FieldType::Text:
        return field.isPassword() ? QString() : field.value.items.join(QLatin1Char('\r'));
    case core::FieldType::ComboBox: {
        const QString value = field.value.first();
        for (const core::FieldOption& option : field.options) {
            if (option.exportValue == value) return option.display;
        }
        return value;
    }
    default:
        return QString();
    }
}

core::Result<FieldAppearances> FieldAppearanceBuilder::build(const core::FormField& field, int widget, const QString& display,
                                                             AppearanceObjects& objects, const FieldAppearanceOptions& options)
{
    if (!draws(field.type)) return unsupported(field.name);
    if (widget < 0 || widget >= static_cast<int>(field.widgets.size())) return geometry(field.name);
    const core::FieldWidget& w = field.widgets[static_cast<std::size_t>(widget)];
    const std::optional<Frame> frame = frameOf(w);
    if (!frame) return geometry(field.name);
    if ((!w.look.border.empty() && !deviceColour(w.look.border)) || (!w.look.background.empty() && !deviceColour(w.look.background)))
        return geometry(field.name);
    const std::optional<Style> style = styleOf(field, w);
    if (!style) return geometry(field.name);
    const core::TypedFont han = style->han.value_or(options.han);

    switch (field.type) {
    case core::FieldType::CheckBox:
    case core::FieldType::RadioButton:
        return buttonStates(field, widget, *frame, *style, objects);
    case core::FieldType::ListBox:
        return listBox(field, widget, *frame, *style, objects, han);
    case core::FieldType::PushButton:
        return pushButton(field, widget, *frame, *style, objects, han);
    default:
        break;
    }
    // A text field, or a combo box's value.
    const bool text = field.type == core::FieldType::Text;
    core::Result<TextResult> drawn = drawText(field, *frame, *style, text && field.isPassword() ? QString() : display, objects, han, text);
    if (!drawn) return drawn.error();
    cos::ContentStreamBuilder c;
    background(c, *frame, w.look, false, false);
    // A comb's cells, divided in the border's colour.
    const bool comb = text && (field.flags & core::FieldFlag::Comb) != 0 && field.maxLen.value_or(0) > 1
                      && (field.flags & (core::FieldFlag::Multiline | core::FieldFlag::Password | core::FieldFlag::FileSelect)) == 0;
    if (comb && frame->border > 0.0 && !w.look.border.empty()) {
        const double cell = frame->width / static_cast<double>(*field.maxLen);
        c.strokeColor(w.look.border.data(), static_cast<int>(w.look.border.size())).lineWidth(frame->border);
        for (int i = 1; i < *field.maxLen; ++i) c.moveTo(cell * i, 0.0).lineTo(cell * i, frame->height);
        c.stroke();
    }
    std::string data = c.bytes() + drawn.value().content;
    FieldAppearances out;
    out.size = drawn.value().size;
    out.da = daOf(drawn.value().resource, style->size, style->colour);
    if (std::optional<CosObject::Entry> font = resourceFont(drawn.value().resource, objects)) out.resourceFonts.push_back(std::move(*font));
    out.normal = formOf(*frame, std::move(drawn.value().fonts), {}, std::move(data));
    return out;
}

CosObject FieldAppearanceBuilder::applied(const CosObject& widget, const FieldAppearances& built, AppearanceObjects& objects,
                                          const std::string& key)
{
    auto written = [&](const Appearance& appearance, const std::string& slot) {
        const cos::CosRef at = objects.sharedStream(key + ":" + slot, appearance.dictionary, appearance.data);
        return CosObject::makeReference(at.number, at.generation);
    };
    std::vector<CosObject::Entry> ap;
    if (!built.states.empty()) {
        std::vector<CosObject::Entry> states;
        for (const auto& [name, appearance] : built.states) states.push_back({name, written(appearance, "N:" + name)});
        ap.push_back({"N", CosObject::makeDictionary(std::move(states))});
    } else if (built.normal) {
        ap.push_back({"N", written(*built.normal, "N")});
    }
    if (built.rollover) ap.push_back({"R", written(*built.rollover, "R")});
    if (built.down) ap.push_back({"D", written(*built.down, "D")});

    std::vector<CosObject::Entry> entries;
    bool placedAp = false, placedAs = false;
    for (const cos::CosDictEntry& entry : widget.entries()) {
        if (entry.key == "AP") {
            entries.push_back({"AP", CosObject::makeDictionary(ap)});
            placedAp = true;
        } else if (entry.key == "AS") {
            if (!built.state.isEmpty()) entries.push_back({"AS", CosObject::makeName(built.state.toStdString())});
            placedAs = true;
        } else {
            entries.push_back({entry.key, entry.value});
        }
    }
    if (!placedAp) entries.push_back({"AP", CosObject::makeDictionary(std::move(ap))});
    if (!placedAs && !built.state.isEmpty()) entries.push_back({"AS", CosObject::makeName(built.state.toStdString())});
    return CosObject::makeDictionary(std::move(entries));
}

long long FieldAppearanceBuilder::autoSizeSearches() noexcept
{
    return gSearches.load(std::memory_order_relaxed);
}

void FieldAppearanceBuilder::clearAutoSizeCache()
{
    std::lock_guard<std::mutex> lock(gCacheLock);
    cache().clear();
}

} // namespace rawpage::pdf::ops
