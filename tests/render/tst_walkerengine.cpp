// tst_walkerengine -- what `pdf/ops/ContentWalker` reads of a page, against what the ENGINE reads of it. Stage 8 T3,
// guide cases A-21 and A-22.
//
// WHY THE ENGINE. The font subsetter (T8) will delete every glyph this walk did not see, so the walk must not be judged by
// another reading of ours. PDFium has its own parser, its own CMaps and its own graphics state, and shares none of them
// with `pdf/cos/`. It gives characters and no codes, so each code the walker saw is turned into characters here -- by the
// font's /ToUnicode, else by its encoding -- and the two are compared as MULTISETS, page by page: every character PDFium
// extracted must be one the walker saw there, as many times.
//
// WHAT IT DOES NOT COVER (convention 19). PDFium extracts a page's content and the forms drawn in it, and nothing of its
// patterns, its annotations' appearances, its Type 3 procedures or its masks: those are held to the labels
// (`tests/unit/tst_contentwalker.cpp`). And the corpus has one composite font whose codes are not all two bytes: none.

#include <catch2/catch_test_macros.hpp>

#include "TextOracle.h"
#include "pdf/cos/Lexer.h"
#include "pdf/render/PdfiumDocument.h"
#include "tests/unit/WalkedCorpus.h"

#include <map>
#include <set>

using namespace rawpage;
using namespace rawpage::pdf;
using ops::CharCode;
using ops::ContentWalker;
using ops::PageUse;

namespace {

// A code's text. UTF-16, as /ToUnicode writes it.
class Decoder {
public:
    Decoder(const cos::CosObject& font, cos::XrefTable& table)
    {
        const auto follow = [&table](const cos::CosObject& value) {
            if (!value.isReference()) return value;
            auto read = table.fetch(value.reference().number);
            return read ? read.value().object : cos::CosObject{};
        };
        composite_ = font.get("Subtype").text() == "Type0";
        const cos::CosObject encoding = follow(font.get("Encoding"));
        const std::string name = encoding.isName() ? encoding.text() : follow(encoding.get("BaseEncoding")).text();
        utf16_ = composite_ && name.find("-UCS2-") != std::string::npos;
        standard_ = !composite_ && name.empty();
        drawings_ = font.get("Subtype").text() == "Type3";
        if (font.get("ToUnicode").isReference()) {
            const long long number = font.get("ToUnicode").reference().number;
            auto stream = table.fetch(number);
            REQUIRE(stream);
            auto program = cos::decodeStream(stream.value().object, table.sourceOf(number));
            REQUIRE(program);
            readToUnicode({reinterpret_cast<const char*>(program.value().data()), program.value().size()});
        }
    }

    // Empty where no reader could tell: a code the font gives no character.
    std::u16string text(CharCode code) const
    {
        const auto found = map_.find(code.value);
        if (found != map_.end()) return found->second;
        if (utf16_) return {static_cast<char16_t>(code.value)};
        if (composite_ || drawings_) return {};   // a Type 3 glyph here is called `red`, and is no character's
        if (standard_) {   // StandardEncoding, as far as it is not ASCII among what the corpus shows
            if (code.value == 0x27) return u"’";
            if (code.value == 0x60) return u"‘";
        }
        // WinAnsi's one block that is not Latin-1.
        static constexpr char16_t kHigh[32] = {0x20AC, 0x2022, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
                                               0x2039, 0x0152, 0x2022, 0x017D, 0x2022, 0x2022, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                                               0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x2022, 0x017E, 0x0178};
        if (code.value >= 0x80 && code.value < 0xA0) return {kHigh[code.value - 0x80]};
        return {static_cast<char16_t>(code.value)};
    }

private:
    static std::uint32_t number(const std::string& bytes)
    {
        std::uint32_t out = 0;
        for (const char c : bytes) out = (out << 8) | static_cast<std::uint8_t>(c);
        return out;
    }
    static std::u16string utf16(const std::string& bytes)
    {
        std::u16string out;
        for (std::size_t i = 0; i + 1 < bytes.size(); i += 2)
            out += static_cast<char16_t>((static_cast<std::uint8_t>(bytes[i]) << 8) | static_cast<std::uint8_t>(bytes[i + 1]));
        return out;
    }
    void readToUnicode(std::string_view program)
    {
        cos::Lexer lexer(program);
        std::vector<std::string> held;
        enum { None, Char, Range } in = None;
        for (cos::Token token = lexer.nextSignificant(); !token.isEnd(); token = lexer.nextSignificant()) {
            if (token.isKeyword("beginbfchar")) in = Char;
            else if (token.isKeyword("beginbfrange")) in = Range;
            else if (token.type == cos::TokenType::Keyword) in = None;
            else if (in == None) continue;
            else if (token.type == cos::TokenType::ArrayOpen) {
                REQUIRE(held.size() == 2);
                for (std::uint32_t code = number(held[0]); (token = lexer.nextSignificant()).type != cos::TokenType::ArrayClose; ++code)
                    map_[code] = utf16(token.text);
                held.clear();
                continue;
            } else {
                held.push_back(token.text);
                if (in == Char && held.size() == 2) {
                    map_[number(held[0])] = utf16(held[1]);
                } else if (in == Range && held.size() == 3) {
                    std::u16string text = utf16(held[2]);
                    for (std::uint32_t code = number(held[0]); code <= number(held[1]); ++code) {
                        map_[code] = text;
                        ++text.back();
                    }
                } else {
                    continue;
                }
            }
            held.clear();
        }
    }

    bool composite_ = false;
    bool utf16_ = false;
    bool standard_ = false;
    bool drawings_ = false;
    std::map<std::uint32_t, std::u16string> map_;
};

std::string named(char32_t c)
{
    char out[16];
    std::snprintf(out, sizeof out, "U+%04X", static_cast<unsigned>(c));
    return out;
}

} // namespace

TEST_CASE("walker sees every character the engine extracts from every page of the corpus", "[render][walker][A-21]")
{
    int files = 0, pages = 0;
    long long characters = 0, dropped = 0;
    std::map<std::string, std::string> unaccounted;   // the page -> what the walker did not see
    std::map<std::string, long long> droppedIn;       // the font -> how many codes the engine gave no character for
    for (const QString& file : tests::corpusFiles()) {
        auto mine = tests::FirstParty::ofCorpus(file);
        if (mine == nullptr) continue;   // encrypted, or past repair: no page of it is walked, and nothing is done to it
        DocumentBackendImpl backend;
        auto handle = backend.open(test_oracle::corpusPath(file.toStdString()), nullptr);
        if (!handle) continue;
        INFO(file.toStdString());
        const std::vector<long long> order = mine->pages();
        ContentWalker walker(mine->table());
        for (std::size_t i = 0; i < order.size(); ++i) walker.page(order[i], static_cast<int>(i));
        std::map<ops::UseKey, Decoder> decoders;
        for (const auto& [key, font] : walker.use().fonts) decoders.emplace(key, Decoder(font.dictionary, mine->table()));
        ++files;
        // A 900-page file is the same page 900 times over, and its first hundred say all of it.
        const int count = std::min({static_cast<int>(order.size()), backend.pages(handle.value())->count(), 100});
        for (int index = 0; index < count; ++index) {
            core::text::PageTextModel model;
            REQUIRE(backend.textExtractor(handle.value())->extractPage(handle.value(), index, model));
            ++pages;
            std::map<char32_t, long long> seen;
            long long codeless = 0;
            const PageUse& page = walker.use().pages.at(index);
            for (const auto& [key, codes] : page.shown) {
                for (const auto& [code, shown] : codes) {
                    const std::u16string text = decoders.at(key).text(code);
                    QString whole = QString::fromStdU16String(text);
                    // PDFium gives a Latin ligature as its letters, whichever way the font maps it.
                    if (text.size() == 1 && text[0] >= 0xFB00 && text[0] <= 0xFB06) whole = whole.normalized(QString::NormalizationForm_KC);
                    for (const char32_t c : whole.toUcs4()) seen[c] += shown.inContent;
                    if (text.empty()) codeless += shown.inContent;
                    if (text.empty()) droppedIn[file.toStdString() + " " + walker.use().fonts.at(key).dictionary.get("BaseFont").text()] += shown.inContent;
                }
            }
            std::string missing;
            std::map<char32_t, long long> given;
            long long unmapped = 0;
            for (const core::text::TextChar& c : model.chars()) {
                // What PDFium adds between words and lines is not on the page, and what it could not map it says so.
                if (!c.isGenerated()) ++(c.isUnmapped() ? unmapped : given[c.codepoint]);
            }
            if (unmapped > codeless) missing += " unmapped x" + std::to_string(unmapped - codeless);
            for (const auto& [c, times] : given) {
                characters += times;
                // A hyphen ending a line is given as U+0002 and stands for itself.
                const long long mineHere = seen[c] + (c == 2 ? seen[U'-'] : 0);
                if (mineHere < times) missing += ' ' + named(c) + " x" + std::to_string(times - mineHere);
            }
            // A FONT THAT IS NOT THERE: this page inherits resources that hold /F2 and shows its words in /F1, and PDFium
            // shows them in Helvetica. No font's codes are in question, and the walker says so instead.
            const std::string where = file.toStdString() + " page " + std::to_string(index + 1);
            const bool fontless = std::any_of(page.notes.begin(), page.notes.end(), [](const ops::WalkNote& one) {
                return one.problem == ops::WalkProblem::NoSuchResource && one.what == "Tf";
            });
            CHECK(fontless == (where == "assembly/inherit-resources.pdf page 3"));
            if (fontless) CHECK_FALSE(missing.empty());
            else if (!missing.empty()) unaccounted[where] = missing;
        }
        REQUIRE(backend.close(handle.value()));
    }
    for (const auto& [font, times] : droppedIn) dropped += times;
    // Every file but the encrypted ones (six since S8 T12), the three past repair, and what is no PDF at all. `cjk-embedded.pdf`'s font
    // says what its glyphs look like and not what they mean, and a Type 3 font has no name.
    CHECK(files > 140);
    CHECK(characters > 1'000'000);
    CHECK(droppedIn == std::map<std::string, long long>{{"export/operators.pdf ", 2}, {"ordinary/cjk-embedded.pdf RawPageCorpusCJK", 90}});
    for (const auto& [where, what] : unaccounted) UNSCOPED_INFO(where << ":" << what);
    CHECK(unaccounted.empty());
    std::string fonts;
    for (const auto& [font, times] : droppedIn) fonts += "\n  " + font + " x" + std::to_string(times);
    WARN(files << " files, " << pages << " pages, " << characters << " characters; codes with no character: " << dropped << fonts);
}

TEST_CASE("walker and the engine on which pages are transparent", "[render][walker][A-22]")
{
    int both = 0, neither = 0;
    std::map<unsigned, std::vector<std::string>> walkerAlone;
    std::vector<std::string> engineAlone;
    for (const QString& file : tests::corpusFiles()) {
        auto mine = tests::FirstParty::ofCorpus(file);
        if (mine == nullptr) continue;
        auto engine = render::PdfiumDocument::open(test_oracle::corpusPath(file.toStdString()), nullptr);
        if (!engine) continue;
        const std::vector<long long> order = mine->pages();
        ContentWalker walker(mine->table());
        const int count = std::min({static_cast<int>(order.size()), engine.value()->pageCount(), 20});
        for (int index = 0; index < count; ++index) {
            walker.page(order[static_cast<std::size_t>(index)], index);
            const auto said = engine.value()->hasTransparency(index);
            REQUIRE(said);
            const unsigned mineSays = walker.use().pages.at(index).transparency & ~static_cast<unsigned>(ops::PageGrouped);
            const std::string where = file.toStdString() + " p" + std::to_string(index + 1);
            if (said.value() && mineSays != 0) ++both;
            else if (!said.value() && mineSays == 0) ++neither;
            else if (said.value()) engineAlone.push_back(where);
            else walkerAlone[mineSays].push_back(where);
        }
    }
    std::string list;
    for (const auto& [flags, where] : walkerAlone) {
        list += "\n  " + std::to_string(flags) + ": ";
        for (const std::string& one : where) list += one + ", ";
    }
    for (const std::string& one : engineAlone) UNSCOPED_INFO(one);
    CHECK(engineAlone.empty());
    // THE ENGINE'S ANSWER IS NARROWER THAN ITS NAME: it is whether a page uses a blend mode past Multiply, and one page
    // of the corpus does. A soft mask, a constant alpha, an image's mask and every highlight's Multiply are the walker's
    // alone, so D8-12's two readers agree only where the engine says yes.
    CHECK(both == 1);
    CHECK(neither > 400);
    CHECK(walkerAlone[ops::ConstantAlpha | ops::BlendsOver | ops::SoftMasked] == std::vector<std::string>{"export/transparent-page.pdf p2"});
    CHECK(walkerAlone.count(ops::ImageMasked) == 1);
    WARN(both << " both, " << neither << " neither; the walker alone:" << list);
}
