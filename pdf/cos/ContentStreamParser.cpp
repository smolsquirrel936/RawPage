// pdf/cos/ContentStreamParser -- implementation. Stage 8 T3. See the header for what is tolerated and for how an inline
// image's end is found.

#include "pdf/cos/ContentStreamParser.h"

#include "pdf/cos/filters/Filter.h"
#include "pdf/cos/filters/FlateFilter.h"
#include "pdf/cos/filters/LZWFilter.h"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace rawpage::pdf::cos {
namespace {

// What an operator takes, first to last: n a number, N a name, s a string, a an array, d a name or a dictionary; and
// alone, v one number or more, V the same with a pattern's name last, or only that.
struct Row {
    std::string_view word;
    ContentOp op;
    std::string_view takes;
};

constexpr std::array<Row, 73> kTable{{
    {"q", ContentOp::Save, ""},
    {"Q", ContentOp::Restore, ""},
    {"cm", ContentOp::Concat, "nnnnnn"},
    {"w", ContentOp::LineWidth, "n"},
    {"J", ContentOp::LineCap, "n"},
    {"j", ContentOp::LineJoin, "n"},
    {"M", ContentOp::MiterLimit, "n"},
    {"d", ContentOp::Dash, "an"},
    {"ri", ContentOp::RenderingIntent, "N"},
    {"i", ContentOp::Flatness, "n"},
    {"gs", ContentOp::GraphicsState, "N"},
    {"m", ContentOp::MoveTo, "nn"},
    {"l", ContentOp::LineTo, "nn"},
    {"c", ContentOp::CurveTo, "nnnnnn"},
    {"v", ContentOp::CurveToV, "nnnn"},
    {"y", ContentOp::CurveToY, "nnnn"},
    {"h", ContentOp::ClosePath, ""},
    {"re", ContentOp::Rectangle, "nnnn"},
    {"S", ContentOp::Stroke, ""},
    {"s", ContentOp::CloseStroke, ""},
    {"f", ContentOp::Fill, ""},
    {"F", ContentOp::Fill, ""},
    {"f*", ContentOp::FillEvenOdd, ""},
    {"B", ContentOp::FillStroke, ""},
    {"B*", ContentOp::FillStrokeEvenOdd, ""},
    {"b", ContentOp::CloseFillStroke, ""},
    {"b*", ContentOp::CloseFillStrokeEvenOdd, ""},
    {"n", ContentOp::EndPath, ""},
    {"W", ContentOp::Clip, ""},
    {"W*", ContentOp::ClipEvenOdd, ""},
    {"BT", ContentOp::BeginText, ""},
    {"ET", ContentOp::EndText, ""},
    {"Tc", ContentOp::CharSpace, "n"},
    {"Tw", ContentOp::WordSpace, "n"},
    {"Tz", ContentOp::HorizontalScale, "n"},
    {"TL", ContentOp::Leading, "n"},
    {"Tf", ContentOp::Font, "Nn"},
    {"Tr", ContentOp::RenderMode, "n"},
    {"Ts", ContentOp::Rise, "n"},
    {"Td", ContentOp::MoveText, "nn"},
    {"TD", ContentOp::MoveTextLeading, "nn"},
    {"Tm", ContentOp::TextMatrix, "nnnnnn"},
    {"T*", ContentOp::NextLine, ""},
    {"Tj", ContentOp::ShowText, "s"},
    {"TJ", ContentOp::ShowTextArray, "a"},
    {"'", ContentOp::NextLineShow, "s"},
    {"\"", ContentOp::NextLineSpacingShow, "nns"},
    {"d0", ContentOp::GlyphWidth, "nn"},
    {"d1", ContentOp::GlyphWidthBox, "nnnnnn"},
    {"CS", ContentOp::StrokeSpace, "N"},
    {"cs", ContentOp::FillSpace, "N"},
    {"SC", ContentOp::StrokeColour, "v"},
    {"SCN", ContentOp::StrokeColourN, "V"},
    {"sc", ContentOp::FillColour, "v"},
    {"scn", ContentOp::FillColourN, "V"},
    {"G", ContentOp::StrokeGrey, "n"},
    {"g", ContentOp::FillGrey, "n"},
    {"RG", ContentOp::StrokeRgb, "nnn"},
    {"rg", ContentOp::FillRgb, "nnn"},
    {"K", ContentOp::StrokeCmyk, "nnnn"},
    {"k", ContentOp::FillCmyk, "nnnn"},
    {"sh", ContentOp::Shading, "N"},
    {"Do", ContentOp::XObject, "N"},
    {"MP", ContentOp::MarkPoint, "N"},
    {"DP", ContentOp::MarkPointProperties, "Nd"},
    {"BMC", ContentOp::BeginMarked, "N"},
    {"BDC", ContentOp::BeginMarkedProperties, "Nd"},
    {"EMC", ContentOp::EndMarked, ""},
    {"BX", ContentOp::BeginCompatibility, ""},
    {"EX", ContentOp::EndCompatibility, ""},
    // Not words a stream may hold alone: `next` answers them, and `contentOpName` names the one.
    {"BI", ContentOp::InlineImage, ""},
    {"ID", ContentOp::InlineImage, ""},
    {"EI", ContentOp::InlineImage, ""},
}};

const Row* rowOf(std::string_view word) noexcept
{
    for (const Row& row : kTable) {
        if (row.word == word && row.op != ContentOp::InlineImage) return &row;
    }
    return nullptr;
}

bool isKind(const CosObject& operand, char kind) noexcept
{
    switch (kind) {
    case 'n': return operand.isNumber();
    case 'N': return operand.isName();
    case 's': return operand.isString();
    case 'a': return operand.isArray();
    default: return operand.isName() || operand.isDictionary();
    }
}

// `0.5g` or `12pt`: the lexer reads the number it begins with. Here it is a word, and no operator, as PDFium reads it.
bool isNumberAlone(std::string_view written) noexcept
{
    return written.find_first_not_of("0123456789+-.") == std::string_view::npos;
}

// The first of `names` a dictionary given as keys and values in turn holds; the last wins, as everywhere.
const CosObject* valueOf(const std::vector<CosObject>& pairs, std::string_view name, std::string_view brief) noexcept
{
    const CosObject* found = nullptr;
    for (std::size_t at = 0; at + 1 < pairs.size(); at += 2) {
        if (pairs[at].text() == name || pairs[at].text() == brief) found = &pairs[at + 1];
    }
    return found;
}

// The components of a colour space that says so itself. 0 for any other.
int plainComponents(const CosObject& space) noexcept
{
    const std::string& name = space.isArray() && !space.items().empty() ? space.items().front().text() : space.text();
    if (name == "DeviceGray" || name == "G" || name == "CalGray" || name == "Indexed" || name == "I") return 1;
    if (name == "DeviceRGB" || name == "RGB" || name == "CalRGB" || name == "Lab") return 3;
    if (name == "DeviceCMYK" || name == "CMYK") return 4;
    return 0;
}

// One past a JPEG's end marker: the segments by their lengths, the coded data by its markers (ITU T.81, B.1).
std::optional<std::size_t> jpegEnd(std::string_view data, std::size_t* read)
{
    const auto byte = [&data](std::size_t at) { return static_cast<std::uint8_t>(data[at]); };
    std::size_t at = 0;
    while (at + 1 < data.size()) {
        if (byte(at) != 0xFF) {
            ++at;   // the coded data, or padding no encoder should leave
            continue;
        }
        const std::uint8_t marker = byte(at + 1);
        if (marker == 0xFF) {
            ++at;   // a fill byte
            continue;
        }
        at += 2;
        if (marker == 0xD9) {
            *read = at;
            return at;
        }
        if (marker == 0x00 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) continue;   // stuffed, or alone
        if (at + 1 >= data.size()) break;
        at += (static_cast<std::size_t>(byte(at)) << 8) | byte(at + 1);
    }
    *read = data.size();
    return std::nullopt;
}

} // namespace

ContentOp contentOpFrom(std::string_view word) noexcept
{
    const Row* row = rowOf(word);
    return row == nullptr ? ContentOp::Unknown : row->op;
}

std::string_view contentOpName(ContentOp op) noexcept
{
    for (const Row& row : kTable) {
        if (row.op == op) return row.word;
    }
    return {};
}

const char* contentNoteName(ContentNote note) noexcept
{
    switch (note) {
    case ContentNote::UnknownOperator:          return "UnknownOperator";
    case ContentNote::TooFewOperands:           return "TooFewOperands";
    case ContentNote::ExtraOperands:            return "ExtraOperands";
    case ContentNote::WrongOperandType:         return "WrongOperandType";
    case ContentNote::OperandsLeftOver:         return "OperandsLeftOver";
    case ContentNote::UnterminatedString:       return "UnterminatedString";
    case ContentNote::DamagedToken:             return "DamagedToken";
    case ContentNote::DamagedObject:            return "DamagedObject";
    case ContentNote::UnbalancedRestore:        return "UnbalancedRestore";
    case ContentNote::UnclosedSave:             return "UnclosedSave";
    case ContentNote::UnbalancedText:           return "UnbalancedText";
    case ContentNote::UnbalancedMarked:         return "UnbalancedMarked";
    case ContentNote::InlineImageDictionary:    return "InlineImageDictionary";
    case ContentNote::InlineImageLengthGuessed: return "InlineImageLengthGuessed";
    case ContentNote::InlineImageNoEnd:         return "InlineImageNoEnd";
    }
    return "?";
}

ContentStreamParser::ContentStreamParser(std::string_view source, ComponentCount components)
    : source_(source), components_(std::move(components)), lexer_(source), objects_(source)
    , searchLeft_(source.size() > std::numeric_limits<std::size_t>::max() / 8 ? source.size() : source.size() * 4 + 65536)
{
}

std::string ContentStreamParser::join(const std::vector<std::string_view>& streams)
{
    std::string out;
    for (const std::string_view stream : streams) {
        if (!out.empty()) out += ' ';
        out += stream;
    }
    return out;
}

void ContentStreamParser::note(ContentNote which, std::size_t offset, std::string_view what)
{
    ++noteCount_;
    // A hostile stream's word may be as long as the stream.
    if (notes_.size() < kMaxNotes) notes_.push_back({which, offset, std::string(what.substr(0, 64))});
}

void ContentStreamParser::noteToken(const Token& token)
{
    if (token.note == LexNote::None) return;
    const bool unterminated = token.note == LexNote::UnterminatedLiteralString || token.note == LexNote::UnterminatedHexString;
    note(unterminated ? ContentNote::UnterminatedString : ContentNote::DamagedToken, token.offset);
}

CosObject ContentStreamParser::operandFrom(const Token& token)
{
    CosObject object;
    switch (token.type) {
    case TokenType::Integer: object = CosObject::makeInteger(token.integer); break;
    case TokenType::Real: object = CosObject::makeReal(token.real); break;
    case TokenType::LiteralString: object = CosObject::makeString(token.text, StringForm::Literal); break;
    case TokenType::HexString: object = CosObject::makeString(token.text, StringForm::Hex); break;
    case TokenType::Name: object = CosObject::makeName(token.text); break;
    case TokenType::ArrayOpen:
    case TokenType::DictOpen: {
        const std::size_t before = objects_.notes().size();
        objects_.seek(token.offset);
        object = objects_.parseObject();
        lexer_.seek(objects_.position());
        if (objects_.notes().size() > before) note(ContentNote::DamagedObject, token.offset);
        return object;
    }
    default:   // `true`, `false`, `null`: the caller saw to it
        if (token.text != "null") object = CosObject::makeBoolean(token.text == "true");
        break;
    }
    noteToken(token);
    object.setSpan(token.offset, token.length);
    return object;
}

// The operands against what the operator takes.
void ContentStreamParser::finish(ContentOperator& done, const Token& word)
{
    const Row* row = rowOf(done.word);
    if (row == nullptr) {
        if (compatibility_ == 0) note(ContentNote::UnknownOperator, word.offset, done.word);
        return;
    }
    done.op = row->op;
    if (row->takes == "v" || row->takes == "V") {
        if (done.operands.empty()) {
            done.usable = false;
            note(ContentNote::TooFewOperands, word.offset, done.word);
            return;
        }
        for (std::size_t at = 0; at < done.operands.size(); ++at) {
            const bool last = at + 1 == done.operands.size();
            if (done.operands[at].isNumber() || (row->takes == "V" && last && done.operands[at].isName())) continue;
            note(ContentNote::WrongOperandType, word.offset, done.word);
            break;
        }
        return;
    }
    if (done.operands.size() < row->takes.size()) {
        done.usable = false;
        note(ContentNote::TooFewOperands, word.offset, done.word);
        return;
    }
    if (done.operands.size() > row->takes.size()) {
        note(ContentNote::ExtraOperands, word.offset, done.word);
        done.operands.erase(done.operands.begin(), done.operands.end() - static_cast<std::ptrdiff_t>(row->takes.size()));
    }
    for (std::size_t at = 0; at < row->takes.size(); ++at) {
        if (isKind(done.operands[at], row->takes[at])) continue;
        note(ContentNote::WrongOperandType, word.offset, done.word);
        break;
    }
}

void ContentStreamParser::balance(const ContentOperator& done)
{
    switch (done.op) {
    case ContentOp::Save: ++saves_; break;
    case ContentOp::Restore:
        if (saves_ == 0) note(ContentNote::UnbalancedRestore, done.offset, done.word);
        else --saves_;
        break;
    case ContentOp::BeginText:
        if (inText_) note(ContentNote::UnbalancedText, done.offset, done.word);
        inText_ = true;
        break;
    case ContentOp::EndText:
        if (!inText_) note(ContentNote::UnbalancedText, done.offset, done.word);
        inText_ = false;
        break;
    case ContentOp::BeginMarked:
    case ContentOp::BeginMarkedProperties: ++marks_; break;
    case ContentOp::EndMarked:
        if (marks_ == 0) note(ContentNote::UnbalancedMarked, done.offset, done.word);
        else --marks_;
        break;
    case ContentOp::BeginCompatibility: ++compatibility_; break;
    case ContentOp::EndCompatibility: compatibility_ = std::max(0, compatibility_ - 1); break;
    default: break;
    }
}

std::optional<ContentOperator> ContentStreamParser::next()
{
    std::vector<CosObject> operands;
    std::size_t start = 0;
    const auto take = [&](CosObject operand, std::size_t offset) {
        if (operands.empty()) start = offset;
        operands.push_back(std::move(operand));
        // Let go by halves, so that a stream of nothing but numbers is not moved along once for each.
        if (operands.size() > 2 * kMaxOperands) {
            operands.erase(operands.begin(), operands.end() - static_cast<std::ptrdiff_t>(kMaxOperands));
            start = operands.front().span().offset;
        }
    };
    for (;;) {
        Token token = lexer_.nextSignificant();
        switch (token.type) {
        case TokenType::End: {
            if (ended_) return std::nullopt;
            ended_ = true;
            if (!operands.empty()) note(ContentNote::OperandsLeftOver, start);
            if (saves_ > 0) note(ContentNote::UnclosedSave, source_.size());
            if (inText_) note(ContentNote::UnbalancedText, source_.size());
            if (marks_ > 0) note(ContentNote::UnbalancedMarked, source_.size());
            return std::nullopt;
        }
        case TokenType::Integer:
        case TokenType::Real:
            if (!isNumberAlone(source_.substr(token.offset, token.length))) {
                token.type = TokenType::Keyword;
                token.note = LexNote::None;
                break;
            }
            take(operandFrom(token), token.offset);
            continue;
        case TokenType::LiteralString:
        case TokenType::HexString:
        case TokenType::Name:
        case TokenType::ArrayOpen:
        case TokenType::DictOpen:
            take(operandFrom(token), token.offset);
            continue;
        case TokenType::Keyword:
            if (token.text == "true" || token.text == "false" || token.text == "null") {
                take(operandFrom(token), token.offset);
                continue;
            }
            break;
        default:   // a bracket or a brace that closes nothing, or a byte that begins nothing
            note(ContentNote::DamagedToken, token.offset);
            continue;
        }

        if (token.text == "BI" && token.type == TokenType::Keyword) {
            if (!operands.empty()) note(ContentNote::ExtraOperands, token.offset, "BI");
            return inlineImage(token);
        }
        ContentOperator done;
        done.word = source_.substr(token.offset, token.length);
        done.operands = std::move(operands);
        done.offset = done.operands.empty() ? token.offset : start;
        done.length = token.offset + token.length - done.offset;
        finish(done, token);
        balance(done);
        return done;
    }
}

ContentOperator ContentStreamParser::inlineImage(const Token& begin)
{
    ContentOperator image;
    image.op = ContentOp::InlineImage;
    image.word = source_.substr(begin.offset, begin.length);
    image.offset = begin.offset;
    const auto broken = [&](std::size_t end) {
        note(ContentNote::InlineImageDictionary, begin.offset, "BI");
        image.usable = false;
        image.dataOffset = end;
        image.length = end - image.offset;
        return image;
    };
    bool sound = true;
    for (;;) {
        const Token key = lexer_.nextSignificant();
        if (key.type == TokenType::End) return broken(source_.size());
        if (key.isKeyword("ID")) break;
        // An image that ended before its data began: nothing to look for an end of.
        if (key.isKeyword("EI")) return broken(key.offset + key.length);
        if (key.type != TokenType::Name) {
            sound = false;
            continue;
        }
        const Token value = lexer_.peekSignificant();
        if (value.type == TokenType::End || value.isKeyword("ID") || value.isKeyword("EI")) {
            sound = false;
            continue;
        }
        const bool word = value.type == TokenType::Keyword && value.text != "true" && value.text != "false" && value.text != "null";
        const bool opens = value.type != TokenType::ArrayClose && value.type != TokenType::DictClose && value.type != TokenType::BraceOpen
                           && value.type != TokenType::BraceClose && value.type != TokenType::Junk;
        (void)lexer_.nextSignificant();
        if (word || !opens) {
            sound = false;
            continue;
        }
        image.operands.push_back(operandFrom(key));
        image.operands.push_back(operandFrom(value));
    }
    if (!sound) note(ContentNote::InlineImageDictionary, begin.offset, "BI");
    // ONE white space after ID, and the data is everything after it (8.9.7).
    std::size_t data = lexer_.position();
    if (data < source_.size() && Lexer::isWhitespace(static_cast<std::uint8_t>(source_[data]))) ++data;
    image.dataOffset = data;
    placeInlineData(image);
    return image;
}

// `EI` at `position`, white space before it or none, and nothing after it that would make it another word.
bool ContentStreamParser::endsAt(std::size_t position, std::size_t* after) const
{
    const auto byte = [this](std::size_t at) { return static_cast<std::uint8_t>(source_[at]); };
    while (position < source_.size() && Lexer::isWhitespace(byte(position))) ++position;
    if (position + 2 > source_.size() || source_[position] != 'E' || source_[position + 1] != 'I') return false;
    if (position + 2 < source_.size() && Lexer::isRegular(byte(position + 2))) return false;
    *after = position + 2;
    return true;
}

// Where the data ends by its own account, or nothing.
std::optional<std::size_t> ContentStreamParser::computedEnd(const ContentOperator& image, std::size_t from)
{
    const std::string_view rest = source_.substr(from);
    const CosObject* filter = valueOf(image.operands, "Filter", "F");
    if (filter != nullptr && filter->isArray()) filter = filter->items().empty() ? nullptr : &filter->items().front();
    if (filter == nullptr || filter->isNull()) {
        const auto whole = [&image](std::string_view name, std::string_view brief, long long fallback) {
            const CosObject* value = valueOf(image.operands, name, brief);
            return value == nullptr ? fallback : static_cast<long long>(std::clamp(value->numberValue(0.0), 0.0, 1e9));
        };
        const CosObject* mask = valueOf(image.operands, "ImageMask", "IM");
        const bool stencil = mask != nullptr && mask->booleanValue();
        const long long width = whole("Width", "W", 0);
        const long long height = whole("Height", "H", 0);
        const long long bits = stencil ? 1 : whole("BitsPerComponent", "BPC", 0);
        long long components = 1;
        if (!stencil) {
            const CosObject* space = valueOf(image.operands, "ColorSpace", "CS");
            components = space == nullptr ? 0 : plainComponents(*space);
            if (components == 0 && space != nullptr && components_) components = std::max(0, components_(*space));
        }
        if (width == 0 || height == 0 || bits == 0 || bits > 16 || components == 0 || components > 64) return std::nullopt;
        const long long row = (width * components * bits + 7) / 8;
        if (row > static_cast<long long>(rest.size()) || height > static_cast<long long>(rest.size()) / row) return std::nullopt;
        return from + static_cast<std::size_t>(row * height);
    }

    const std::optional<FilterKind> kind = filter->isName() ? filterKindFromName(filter->text()) : std::nullopt;
    if (!kind) return std::nullopt;
    // Every search below may read to the end of the stream for each image in it, so they share what they may read.
    std::size_t read = 0;
    std::optional<std::size_t> end;
    const std::string_view within = rest.substr(0, searchLeft_);
    switch (*kind) {
    case FilterKind::AsciiHex: {
        const std::size_t at = within.find('>');
        read = std::min(at, within.size());
        if (at != std::string_view::npos) end = at + 1;
        break;
    }
    case FilterKind::Ascii85: {
        const std::size_t at = within.find("~>");
        read = std::min(at, within.size());
        if (at != std::string_view::npos) end = at + 2;
        break;
    }
    case FilterKind::RunLength: {
        while (read < within.size()) {
            const auto length = static_cast<std::uint8_t>(within[read]);
            if (length == 128) {
                end = read + 1;
                break;
            }
            read += length < 128 ? static_cast<std::size_t>(length) + 2 : 2;
        }
        read = std::min(read, within.size());
        break;
    }
    case FilterKind::Flate:
        end = filters::flateEncodedSize(within, &read);
        break;
    case FilterKind::LZW: {
        const CosObject* parms = valueOf(image.operands, "DecodeParms", "DP");
        if (parms != nullptr && parms->isArray()) parms = parms->items().empty() ? nullptr : &parms->items().front();
        const bool early = parms == nullptr || !parms->isDictionary() || parms->get("EarlyChange").integerValue(1) != 0;
        end = filters::lzwEncodedSize(within, early ? 1 : 0, &read);
        break;
    }
    case FilterKind::Dct:
        end = jpegEnd(within, &read);
        break;
    case FilterKind::Ccitt:
    case FilterKind::Jpx:
    case FilterKind::Jbig2:
        return std::nullopt;   // no end a reader can find without decoding, and the last two may not stand here at all
    }
    searchLeft_ -= std::min(searchLeft_, read);
    if (end && *end <= rest.size()) return from + *end;
    return std::nullopt;
}

void ContentStreamParser::placeInlineData(ContentOperator& image)
{
    const std::size_t from = image.dataOffset;
    std::size_t after = 0;
    const auto done = [&](std::size_t end, std::size_t next) {
        image.dataLength = end - from;
        image.length = next - image.offset;
        lexer_.seek(next);
    };
    if (const std::optional<std::size_t> end = computedEnd(image, from); end && endsAt(*end, &after)) {
        done(*end, after);
        return;
    }
    // LOOKED FOR: the first `EI` that stands alone with text after it -- binary data that happens to hold the letters is
    // rarely followed by sixteen printable bytes -- and the first of any kind where none has.
    note(ContentNote::InlineImageLengthGuessed, image.offset, "BI");
    std::optional<std::pair<std::size_t, std::size_t>> first;
    std::size_t at = from;
    const std::size_t stop = from + std::min(searchLeft_, source_.size() - from);
    while (at < stop) {
        at = source_.find("EI", at);
        if (at == std::string_view::npos || at >= stop) break;
        const bool alone = at == from || Lexer::isWhitespace(static_cast<std::uint8_t>(source_[at - 1]));
        if (alone && endsAt(at, &after)) {
            const std::size_t end = at == from ? at : at - 1;
            if (!first) first = {end, after};
            const std::string_view next = source_.substr(after, 16);
            if (std::all_of(next.begin(), next.end(), [](char c) {
                    const auto byte = static_cast<std::uint8_t>(c);
                    return Lexer::isWhitespace(byte) ? byte != 0 : byte > 0x20 && byte < 0x7F;
                })) {
                searchLeft_ -= std::min(searchLeft_, after - from);
                done(end, after);
                return;
            }
        }
        at += 2;
    }
    searchLeft_ -= std::min(searchLeft_, stop - from);
    if (first) {
        done(first->first, first->second);
        return;
    }
    // The search may have stopped at its allowance rather than at the end; what comes after is then read as content.
    note(ContentNote::InlineImageNoEnd, image.offset, "BI");
    done(stop, stop);
}

} // namespace rawpage::pdf::cos
