// pdf/ops/CodeSpace -- implementation. Stage 8 T3.

#include "pdf/ops/CodeSpace.h"

#include "pdf/cos/Lexer.h"

#include <algorithm>
#include <array>
#include <string>

namespace rawpage::pdf::ops {
namespace {

struct Named {
    std::string_view name;   // without its -H or -V
    struct {
        int bytes;
        std::uint32_t low;
        std::uint32_t high;
    } ranges[5];
};

// ISO 32000-1 Table 118. `H` and `V` are whole names; so is `Identity`'s family, whose suffix is taken off like the rest.
constexpr std::array kNamed{
    Named{"Identity", {{2, 0x0000, 0xFFFF}}},
    // Simplified Chinese
    Named{"GB-EUC", {{1, 0x00, 0x80}, {2, 0xA1A1, 0xFEFE}}},
    Named{"GBpc-EUC", {{1, 0x00, 0x80}, {2, 0xA1A1, 0xFCFE}, {1, 0xFD, 0xFF}}},
    Named{"GBK-EUC", {{1, 0x00, 0x80}, {2, 0x8140, 0xFEFE}}},
    Named{"GBKp-EUC", {{1, 0x00, 0x80}, {2, 0x8140, 0xFEFE}}},
    Named{"GBK2K", {{1, 0x00, 0x7F}, {4, 0x81308130, 0xFE39FE39}, {2, 0x8140, 0xFEFE}}},
    // Traditional Chinese
    Named{"B5pc", {{1, 0x00, 0x80}, {2, 0xA140, 0xFCFE}, {1, 0xFD, 0xFF}}},
    Named{"HKscs-B5", {{1, 0x00, 0x80}, {2, 0x8740, 0xFEFE}}},
    Named{"ETen-B5", {{1, 0x00, 0x80}, {2, 0xA140, 0xFEFE}}},
    Named{"ETenms-B5", {{1, 0x00, 0x80}, {2, 0xA140, 0xFEFE}}},
    Named{"CNS-EUC", {{1, 0x00, 0x80}, {4, 0x8EA1A1A1, 0x8EA1FEFE}, {4, 0x8EA2A1A1, 0x8EA2FEFE}, {4, 0x8EA3A1A1, 0x8EA3FEFE}, {2, 0xA1A1, 0xFEFE}}},
    // Japanese
    Named{"83pv-RKSJ", {{1, 0x00, 0x80}, {2, 0x8140, 0x9FFC}, {1, 0xA0, 0xDF}, {2, 0xE040, 0xFCFC}, {1, 0xFD, 0xFF}}},
    Named{"90ms-RKSJ", {{1, 0x00, 0x80}, {2, 0x8140, 0x9FFC}, {1, 0xA0, 0xDF}, {2, 0xE040, 0xFCFC}}},
    Named{"90msp-RKSJ", {{1, 0x00, 0x80}, {2, 0x8140, 0x9FFC}, {1, 0xA0, 0xDF}, {2, 0xE040, 0xFCFC}}},
    Named{"90pv-RKSJ", {{1, 0x00, 0x80}, {2, 0x8140, 0x9FFC}, {1, 0xA0, 0xDF}, {2, 0xE040, 0xFCFC}, {1, 0xFD, 0xFF}}},
    Named{"Add-RKSJ", {{1, 0x00, 0x80}, {2, 0x8140, 0x9FFC}, {1, 0xA0, 0xDF}, {2, 0xE040, 0xFCFC}}},
    Named{"Ext-RKSJ", {{1, 0x00, 0x80}, {2, 0x8140, 0x9FFC}, {1, 0xA0, 0xDF}, {2, 0xE040, 0xFCFC}}},
    Named{"EUC", {{1, 0x00, 0x80}, {2, 0x8EA0, 0x8EDF}, {2, 0xA1A1, 0xFEFE}}},
    Named{"", {{2, 0x2121, 0x7E7E}}},   // `H` and `V` themselves
    // Korean
    Named{"KSC-EUC", {{1, 0x00, 0x80}, {2, 0xA1A1, 0xFEFE}}},
    Named{"KSCms-UHC", {{1, 0x00, 0x80}, {2, 0x8141, 0xFEFE}}},
    Named{"KSCms-UHC-HW", {{1, 0x00, 0x80}, {2, 0x8141, 0xFEFE}}},
    Named{"KSCpc-EUC", {{1, 0x00, 0x84}, {2, 0xA141, 0xFDFE}, {1, 0xFE, 0xFF}}},
};

std::uint32_t byteOf(std::uint32_t code, int bytes, int index) noexcept
{
    return (code >> (8 * (bytes - 1 - index))) & 0xFF;
}

// A hexadecimal string as a code, or nothing for one no code can be.
std::optional<CharCode> codeFrom(const cos::Token& token)
{
    if (token.type != cos::TokenType::HexString || token.text.empty() || token.text.size() > 4) return std::nullopt;
    CharCode code{0, static_cast<int>(token.text.size())};
    for (const char c : token.text) code.value = (code.value << 8) | static_cast<std::uint8_t>(c);
    return code;
}

} // namespace

void CodeSpace::add(int bytes, std::uint32_t low, std::uint32_t high)
{
    if (ranges_.size() < kMaxRanges) ranges_.push_back({bytes, low, high});
}

CodeSpace CodeSpace::simple()
{
    CodeSpace space;
    space.add(1, 0x00, 0xFF);
    return space;
}

std::optional<CodeSpace> CodeSpace::predefined(std::string_view name)
{
    std::string_view stem = name;
    if (name == "H" || name == "V") {
        stem = {};
    } else if (name.size() > 2 && (name.ends_with("-H") || name.ends_with("-V"))) {
        stem.remove_suffix(2);
    } else {
        return std::nullopt;
    }
    CodeSpace space;
    if (stem.starts_with("Uni") && (stem.ends_with("-UCS2") || stem.ends_with("-UCS2-HW") || stem.ends_with("-UTF16"))) {
        // UniGB, UniCNS, UniJIS, UniJIS2004, UniKS: UTF-16, whose two halves of a pair are one code in the UTF16 ones
        // and cannot occur in the UCS2 ones.
        space.add(2, 0x0000, 0xD7FF);
        space.add(2, 0xE000, 0xFFFF);
        if (stem.ends_with("-UTF16")) space.add(4, 0xD800DC00, 0xDBFFDFFF);
        return space;
    }
    for (const Named& named : kNamed) {
        if (named.name != stem) continue;
        for (const auto& range : named.ranges) {
            if (range.bytes != 0) space.add(range.bytes, range.low, range.high);
        }
        return space;
    }
    return std::nullopt;
}

std::string CodeSpace::usedBy(std::string_view program)
{
    cos::Lexer lexer(program);
    std::string before;
    for (cos::Token token = lexer.nextSignificant(); !token.isEnd(); token = lexer.nextSignificant()) {
        if (token.isKeyword("usecmap")) return before;
        before = token.type == cos::TokenType::Name ? token.text : std::string();
    }
    return {};
}

CodeSpace CodeSpace::fromProgram(std::string_view program, const CodeSpace* base)
{
    CodeSpace space = base == nullptr ? CodeSpace{} : *base;
    cos::Lexer lexer(program);
    bool inRanges = false;
    std::optional<CharCode> low;
    for (cos::Token token = lexer.nextSignificant(); !token.isEnd(); token = lexer.nextSignificant()) {
        if (token.isKeyword("begincodespacerange")) {
            inRanges = true;
            low.reset();
        } else if (token.isKeyword("endcodespacerange")) {
            inRanges = false;
        } else if (inRanges) {
            const std::optional<CharCode> code = codeFrom(token);
            if (!low) {
                low = code;
            } else {
                if (code && code->bytes == low->bytes) space.add(code->bytes, low->value, code->value);
                low.reset();
            }
        }
    }
    return space;
}

CharCode CodeSpace::next(std::string_view shown, std::size_t& at) const noexcept
{
    const int left = static_cast<int>(std::min<std::size_t>(shown.size() - at, 4));
    const auto take = [&](int bytes) {
        CharCode code{0, std::clamp(bytes, 1, left)};
        for (int i = 0; i < code.bytes; ++i) code.value = (code.value << 8) | static_cast<std::uint8_t>(shown[at + static_cast<std::size_t>(i)]);
        at += static_cast<std::size_t>(code.bytes);
        return code;
    };
    if (ranges_.empty()) return take(2);
    int longest = 0;    // how many of the bytes some range's beginning fits
    int shortest = 4;   // the shortest range that fits that many
    for (const Range& range : ranges_) {
        int fits = 0;
        while (fits < range.bytes && fits < left) {
            const std::uint32_t byte = static_cast<std::uint8_t>(shown[at + static_cast<std::size_t>(fits)]);
            if (byte < byteOf(range.low, range.bytes, fits) || byte > byteOf(range.high, range.bytes, fits)) break;
            ++fits;
        }
        if (fits == range.bytes) return take(range.bytes);
        if (fits > longest || (fits == longest && range.bytes < shortest)) {
            longest = fits;
            shortest = range.bytes;
        }
    }
    return take(shortest);
}

} // namespace rawpage::pdf::ops
