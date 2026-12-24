#include "core/text/PageTextModel.h"

#include <algorithm>

namespace rawpage::core::text {

namespace {

// The part of a font name that says its style: after a subset tag (`ABCDEF+`) and after the last
// `-` or `,` -- `Helvetica-BoldOblique`, `Arial,Bold`. Empty for a name with no style part, so a
// family whose NAME contains "Bold" (a face called `Boldface`) is not mistaken for one.
QString styleOf(const QString& name)
{
    QString base = name;
    const qsizetype plus = base.indexOf(QLatin1Char('+'));
    if (plus == 6) base = base.mid(plus + 1);
    const qsizetype cut = std::max(base.lastIndexOf(QLatin1Char('-')), base.lastIndexOf(QLatin1Char(',')));
    return cut < 0 ? QString() : base.mid(cut + 1);
}

} // namespace

bool FontIdentity::isBold() const
{
    if (weight > 0) return weight >= 600;
    if ((flags & (1 << 18)) != 0) return true;   // ISO 32000-1 Table 123: ForceBold, bit 19
    const QString style = styleOf(name);
    return style.contains(QLatin1String("Bold"), Qt::CaseInsensitive)
           || style.contains(QLatin1String("Black"), Qt::CaseInsensitive)
           || style.contains(QLatin1String("Heavy"), Qt::CaseInsensitive);
}

bool FontIdentity::isItalic() const
{
    if ((flags & (1 << 6)) != 0) return true;    // Table 123: Italic, bit 7
    const QString style = styleOf(name);
    return style.contains(QLatin1String("Italic"), Qt::CaseInsensitive)
           || style.contains(QLatin1String("Oblique"), Qt::CaseInsensitive);
}

PageTextModel::PageTextModel(const PageTextModel& other)
    : pageIndex_(other.pageIndex()), chars_(other.chars_), fonts_(other.fonts_), rules_(other.rules_),
      fills_(other.fills_), drawings_(other.drawings_)
{
}

PageTextModel::PageTextModel(PageTextModel&& other) noexcept
    : pageIndex_(other.pageIndex()), chars_(std::move(other.chars_)), fonts_(std::move(other.fonts_)),
      rules_(std::move(other.rules_)), fills_(std::move(other.fills_)), drawings_(std::move(other.drawings_))
{
}

PageTextModel& PageTextModel::operator=(const PageTextModel& other)
{
    if (this == &other) return *this;
    movedTo(other.pageIndex());
    chars_ = other.chars_;
    fonts_ = other.fonts_;
    rules_ = other.rules_;
    fills_ = other.fills_;
    drawings_ = other.drawings_;
    return *this;
}

PageTextModel& PageTextModel::operator=(PageTextModel&& other) noexcept
{
    movedTo(other.pageIndex());
    chars_ = std::move(other.chars_);
    fonts_ = std::move(other.fonts_);
    rules_ = std::move(other.rules_);
    fills_ = std::move(other.fills_);
    drawings_ = std::move(other.drawings_);
    return *this;
}

int PageTextModel::addFont(const FontIdentity& font)
{
    // A linear search: a page names a handful of fonts, and a map keyed on three fields would be
    // more code than the loop it replaces.
    const auto found = std::find(fonts_.begin(), fonts_.end(), font);
    if (found != fonts_.end()) return static_cast<int>(found - fonts_.begin());
    fonts_.push_back(font);
    return static_cast<int>(fonts_.size()) - 1;
}

void PageTextModel::append(TextChar character)
{
    // THE HEADER'S RULE, ENFORCED WHERE EVERY PRODUCER PASSES. An unmapped glyph's codepoint is the
    // engine's guess -- usually its character CODE -- and a guess stored here would reach a
    // clipboard as a character the document does not contain.
    if (character.isUnmapped()) character.codepoint = kReplacementCharacter;
    if (character.font < -1 || character.font >= static_cast<int>(fonts_.size()))
        character.font = -1;
    chars_.push_back(character);
}

void PageTextModel::addRule(const PdfRect& rule)
{
    const double w = rule.size.width;
    const double h = rule.size.height;
    // `!(x >= y)` rather than `x < y`, so a NaN is refused rather than let through by a comparison
    // that is false both ways.
    if (!(w >= 0.0) || !(h >= 0.0)) return;
    const bool horizontal = h <= kRuleMaxThickness && w >= kRuleMinLength;
    const bool vertical = w <= kRuleMaxThickness && h >= kRuleMinLength;
    if (horizontal || vertical) rules_.push_back(rule);
}

void PageTextModel::addFill(const PageFill& fill)
{
    const double w = fill.box.size.width;
    const double h = fill.box.size.height;
    if (!(w >= kFillMinSide) || !(h >= kFillMinSide) || fills_.size() >= kMaxGraphics) return;
    // Near white: every channel at 0xF0 or more. An export's page is white already.
    const auto channel = [&fill](int shift) { return (fill.argb >> shift) & 0xFFu; };
    if (channel(16) >= 0xF0u && channel(8) >= 0xF0u && channel(0) >= 0xF0u) return;
    if (channel(24) == 0u) return;   // fully transparent
    fills_.push_back(fill);
}

void PageTextModel::addDrawing(const PageDrawing& drawing)
{
    if (drawing.paths <= 0 || !(drawing.box.size.width > 0.0) || !(drawing.box.size.height > 0.0)) return;
    if (drawings_.size() >= kMaxGraphics) return;
    drawings_.push_back(drawing);
}

const FontIdentity* PageTextModel::fontOf(const TextChar& character) const noexcept
{
    if (character.font < 0 || character.font >= static_cast<int>(fonts_.size())) return nullptr;
    return &fonts_[static_cast<std::size_t>(character.font)];
}

std::size_t PageTextModel::shownCount() const noexcept
{
    return static_cast<std::size_t>(std::count_if(
        chars_.begin(), chars_.end(), [](const TextChar& c) { return !c.isGenerated(); }));
}

std::size_t PageTextModel::unmappedCount() const noexcept
{
    return static_cast<std::size_t>(std::count_if(chars_.begin(), chars_.end(), [](const TextChar& c) {
        return !c.isGenerated() && c.isUnmapped();
    }));
}

bool PageTextModel::hasExtractableText() const noexcept
{
    return std::any_of(chars_.begin(), chars_.end(), [](const TextChar& c) {
        return !c.isGenerated() && !c.isUnmapped();
    });
}

QString PageTextModel::text(Whitespace whitespace) const
{
    QString out;
    out.reserve(static_cast<qsizetype>(chars_.size()));
    for (const TextChar& c : chars_) {
        if (whitespace == Whitespace::ShownOnly && c.isGenerated()) continue;
        // `char32_t` through `fromUcs4`'s one-character form: a scalar above U+FFFF becomes the
        // surrogate pair a QString holds, which appending the value as a QChar would truncate.
        const char32_t scalar = c.codepoint;
        out.append(QString::fromUcs4(&scalar, 1));
    }
    return out;
}

} // namespace rawpage::core::text
