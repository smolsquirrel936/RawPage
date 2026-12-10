// tst_contentstream -- `pdf/cos/ContentStreamParser`. Stage 8 T3, guide case A-20 (`Stage8-SaveExport-Testing-Guide.md` §5.5)
// and the replay half of A-23.
//
// THE ORACLE for A-20 is the code that drew the file: `corpus/make-export.py` writes `operators.pdf`'s streams by joining a
// list, and its label IS the list. It is compared as WRITTEN -- each operand's bytes against the label's spelling -- so
// our own reading of a number or a string is not in the comparison.

#include <catch2/catch_test_macros.hpp>

#include "WalkedCorpus.h"
#include "pdf/cos/ContentStreamParser.h"
#include "pdf/cos/filters/FlateFilter.h"
#include "pdf/cos/filters/LZWFilter.h"
#include "tests/fuzz/ContentStreamFuzzBody.h"

#include <QCryptographicHash>

#include <map>
#include <set>

using namespace rawpage;
using namespace rawpage::pdf;
using namespace rawpage::pdf::cos;

namespace {

// What was read, held whole: the parser's own answers point into its source.
struct Reading {
    std::string source;
    std::vector<ContentOperator> operators;
    std::vector<ContentNoteRecord> notes;

    explicit Reading(std::string bytes, ContentStreamParser::ComponentCount components = {}) : source(std::move(bytes))
    {
        ContentStreamParser parser(source, std::move(components));
        while (auto op = parser.next()) operators.push_back(std::move(*op));
        notes = parser.notes();
    }
    Reading(const Reading&) = delete;
    std::string_view data(std::size_t index) const { return std::string_view(source).substr(operators.at(index).dataOffset, operators.at(index).dataLength); }
    // The operators as words, and the notes by name.
    std::string words() const
    {
        std::string out;
        for (const ContentOperator& op : operators) out += (out.empty() ? "" : " ") + std::string(op.word);
        return out;
    }
    std::string noted() const
    {
        std::string out;
        for (const ContentNoteRecord& note : notes) out += (out.empty() ? "" : " ") + std::string(contentNoteName(note.note));
        return out;
    }
};

std::string streamOf(tests::FirstParty& document, long long number)
{
    auto stream = document.table().fetch(number);
    REQUIRE(stream);
    auto bytes = decodeStream(stream.value().object, document.table().sourceOf(number));
    REQUIRE(bytes);
    return {bytes.value().begin(), bytes.value().end()};
}

void checkTokens(const Reading& read, const QJsonArray& tokens, std::set<std::string>* seen)
{
    REQUIRE(static_cast<int>(read.operators.size()) == tokens.size());
    for (int i = 0; i < tokens.size(); ++i) {
        const ContentOperator& op = read.operators[static_cast<std::size_t>(i)];
        const QJsonObject token = tokens[i].toObject();
        INFO("token " << i << ", " << std::string(op.word));
        CHECK(std::string(op.word) == token.value(QLatin1String("op")).toString().toStdString());
        const QJsonArray operands = token.value(QLatin1String("operands")).toArray();
        REQUIRE(static_cast<int>(op.operands.size()) == operands.size());
        for (int j = 0; j < operands.size(); ++j)
            CHECK(std::string(op.operands[static_cast<std::size_t>(j)].raw(read.source)) == operands[j].toString().toLatin1().toStdString());
        if (token.contains(QLatin1String("dataSha256"))) {
            CHECK(op.op == ContentOp::InlineImage);
            const std::string_view data = read.data(static_cast<std::size_t>(i));
            CHECK(static_cast<int>(data.size()) == token.value(QLatin1String("dataLength")).toInt());
            CHECK(QCryptographicHash::hash(QByteArray(data.data(), static_cast<qsizetype>(data.size())), QCryptographicHash::Sha256).toHex().toStdString()
                  == token.value(QLatin1String("dataSha256")).toString().toStdString());
            seen->insert({"BI", "ID", "EI"});
        } else if (op.op != ContentOp::Unknown) {
            seen->insert(std::string(op.word));
        }
    }
}

// An inline image with `data` after ID, and an operator after it that must still be read.
std::string imageWith(std::string_view dictionary, std::string_view data)
{
    return "q BI " + std::string(dictionary) + " ID " + std::string(data) + "\nEI\nQ 0 g";
}

} // namespace

TEST_CASE("content stream is the label's list of operators", "[contentstream][A-20]")
{
    auto document = tests::FirstParty::ofCorpus(QStringLiteral("export/operators.pdf"));
    REQUIRE(document != nullptr);
    const QJsonObject label = tests::corpusLabel(QStringLiteral("export-operators"));
    const QJsonArray pages = label.value(QLatin1String("pages")).toArray();
    REQUIRE(pages.size() == 3);
    std::set<std::string> seen;
    const std::vector<long long> order = document->pages();
    REQUIRE(order.size() == 3);

    // Page 1: two streams, cut between two operands of one operator.
    {
        std::vector<std::string> parts;
        for (const QJsonValue& stream : pages[0].toObject().value(QLatin1String("streams")).toArray())
            parts.push_back(streamOf(*document, stream.toInt()));
        REQUIRE(parts.size() == 2);
        const Reading read(ContentStreamParser::join({parts.begin(), parts.end()}));
        checkTokens(read, pages[0].toObject().value(QLatin1String("tokens")).toArray(), &seen);
        CHECK(read.noted().empty());
        for (const ContentOperator& op : read.operators) CHECK(op.usable);
        // Convention 7: read one at a time, the streams are not that list.
        const Reading first(parts[0]);
        CHECK(first.noted().find("OperandsLeftOver") != std::string::npos);
    }
    // Page 2: what is damaged is noted, in order, and what comes after it is read.
    {
        const Reading read(streamOf(*document, pages[1].toObject().value(QLatin1String("streams")).toArray()[0].toInt()));
        checkTokens(read, pages[1].toObject().value(QLatin1String("tokens")).toArray(), &seen);
        CHECK(read.noted() == "UnbalancedRestore UnbalancedRestore UnknownOperator TooFewOperands UnterminatedString OperandsLeftOver UnbalancedText");
        for (const ContentOperator& op : read.operators) CHECK(op.usable == !(op.word == "rg" && op.operands.size() == 1));
    }
    // Page 3, the form and the two glyph procedures.
    const auto whole = [&](int number, const QJsonObject& holder) {
        const Reading read(streamOf(*document, number));
        checkTokens(read, holder.value(QLatin1String("tokens")).toArray(), &seen);
        CHECK(read.noted().empty());
    };
    auto page = document->table().fetch(order[2]);
    REQUIRE(page);
    whole(static_cast<int>(page.value().object.get("Contents").reference().number), pages[2].toObject());
    for (const QJsonValue& form : label.value(QLatin1String("forms")).toArray()) whole(form.toObject().value(QLatin1String("object")).toInt(), form.toObject());
    for (const QJsonValue& proc : label.value(QLatin1String("type3")).toObject().value(QLatin1String("procs")).toArray())
        whole(proc.toObject().value(QLatin1String("object")).toInt(), proc.toObject());

    // Every operator of Table A.1 was among them, and this reader knows no other.
    std::set<std::string> covered;
    for (const QJsonValue& word : label.value(QLatin1String("operatorsCovered")).toArray()) covered.insert(word.toString().toStdString());
    CHECK(covered.size() == 73);
    CHECK(seen == covered);
    for (const std::string& word : covered) {
        INFO(word);
        const bool image = word == "BI" || word == "ID" || word == "EI";
        CHECK((contentOpFrom(word) == ContentOp::Unknown) == image);
        if (!image && word != "F") CHECK(contentOpName(contentOpFrom(word)) == word);   // F is f, written another way
    }
    CHECK(contentOpName(ContentOp::InlineImage) == "BI");
    CHECK(contentOpFrom("") == ContentOp::Unknown);
}

TEST_CASE("content stream reading leaves nothing between its operators over the corpus", "[contentstream][A-20]")
{
    // Every byte of every page's content is an operator's, white space, or what a note says: nothing is stepped over in
    // silence. And every file but the ones named is read without a note.
    const std::map<std::string, std::string> noted{
        {"export/operators.pdf", "its second page is damaged on purpose"},
        {"export/conform/bad-unknownOperator.pdf", "an operator nobody defines, on purpose (Stage 8 T10's conformance fixture)"},
        {"malformed/truncated-mid-stream.pdf", "cut"},
    };
    int streams = 0;
    long long operators = 0;
    for (const QString& file : tests::corpusFiles()) {
        auto document = tests::FirstParty::ofCorpus(file);
        if (document == nullptr) continue;
        INFO(file.toStdString());
        std::size_t done = 0;
        for (const long long number : document->pages()) {
            if (++done > 20) break;   // the 900-page files repeat one page
            auto page = document->table().fetch(number);
            if (!page) continue;
            const CosObject contents = page.value().object.get("Contents");
            if (!contents.isReference()) continue;   // the one array is A-20's own file
            auto stream = document->table().fetch(contents.reference().number);
            if (!stream || !stream.value().object.isStream()) continue;
            auto bytes = decodeStream(stream.value().object, document->table().source());
            if (!bytes) continue;
            const Reading read(std::string(bytes.value().begin(), bytes.value().end()));
            ++streams;
            operators += static_cast<long long>(read.operators.size());
            if (noted.count(file.toStdString()) != 0) continue;
            CHECK(read.noted().empty());
            std::size_t end = 0;
            const auto blank = [&read](std::size_t from, std::size_t to) {
                return std::all_of(read.source.begin() + static_cast<std::ptrdiff_t>(from), read.source.begin() + static_cast<std::ptrdiff_t>(to),
                                   [](char c) { return Lexer::isWhitespace(static_cast<std::uint8_t>(c)); });
            };
            for (const ContentOperator& op : read.operators) {
                if (!blank(end, op.offset)) FAIL_CHECK("bytes skipped before " << std::string(op.word) << " at " << op.offset);
                end = op.offset + op.length;
            }
            CHECK(blank(end, read.source.size()));
        }
    }
    CHECK(streams > 400);
    CHECK(operators > 30'000);
}

TEST_CASE("content stream finds an inline image's end where it ends", "[contentstream][A-20]")
{
    // A trap in each: ` EI ` among the data with sixteen bytes of text after it, which is where anybody who looks for the
    // letters stops, the search this parser falls back on among them.
    const std::string trap("\x01 EI 0 0 m 9 9 l S 1 2\xFF\xFE");
    REQUIRE(trap.size() == 24);
    const auto held = [](const Reading& read, std::string_view data) {
        REQUIRE(read.words() == "q BI Q g");
        CHECK(read.data(1) == data);
        CHECK(read.noted().empty());
    };
    SECTION("not encoded: its own size says")
    {
        held(Reading(imageWith("/W 8 /H 3 /BPC 8 /CS /G", trap)), trap);
        held(Reading(imageWith("/Width 8 /Height 1 /BitsPerComponent 8 /ColorSpace /DeviceRGB", trap)), trap);
        held(Reading(imageWith("/W 57 /H 3 /IM true", trap)), trap);   // 57 bits are eight bytes a row
        held(Reading(imageWith("/W 3 /H 2 /BPC 8 /CS /CMYK", trap)), trap);
        held(Reading(imageWith("/W 47 /H 1 /BPC 4 /CS [ /I /RGB 1 <000000FFFFFF> ]", trap)), trap);
    }
    SECTION("not encoded, in a space the resources name")
    {
        const std::string image = imageWith("/W 8 /H 1 /BPC 8 /CS /Cs7", trap);
        held(Reading(image, [](const CosObject& space) { return space.text() == "Cs7" ? 3 : 0; }), trap);
        // Convention 7: with nobody to ask, the length is guessed, and said to be.
        const Reading guessed(image);
        CHECK(guessed.noted().find("InlineImageLengthGuessed") == 0);
        CHECK(guessed.data(1) != trap);
    }
    SECTION("in the two spelled-out encodings")
    {
        held(Reading(imageWith("/W 2 /H 1 /BPC 8 /CS /G /F /AHx", "4 1 EI 42>")), "4 1 EI 42>");
        held(Reading(imageWith("/W 2 /H 1 /BPC 8 /CS /G /F [ /A85 /Fl ]", "87cUR EI ~D]>~>")), "87cUR EI ~D]>~>");
    }
    SECTION("run lengths")
    {
        const std::string data = std::string(1, char(23)) + trap + std::string("\xFE\x41\x80", 3);
        held(Reading(imageWith("/W 27 /H 1 /BPC 8 /CS /G /F /RL", data)), data);
    }
    SECTION("Flate and LZW")
    {
        // Bytes that do not compress are stored, so the letters are there in the encoded data too.
        std::string noise;
        for (unsigned i = 0, x = 7; i < 4000; ++i) {
            x = x * 1103515245u + 12345u;
            noise += static_cast<char>(x >> 16);
        }
        noise.replace(2000, trap.size(), trap);
        const auto flate = filters::flateEncode(noise);
        REQUIRE(flate);
        const std::string stored(flate.value().begin(), flate.value().end());
        REQUIRE(stored.find(" EI 0 0 m") != std::string::npos);
        held(Reading(imageWith("/W 4000 /H 1 /BPC 8 /CS /G /F /Fl", stored)), stored);
        for (const int early : {0, 1}) {
            // Long enough to pass every code width and a clear, whichever way the width is changed.
            for (const std::size_t size : {std::size_t{0}, std::size_t{1}, std::size_t{300}, std::size_t{4000}}) {
                INFO(early << ' ' << size);
                const auto lzw = filters::lzwEncode(std::string_view(noise).substr(0, size), early);
                REQUIRE(lzw);
                const std::string coded(lzw.value().begin(), lzw.value().end());
                std::size_t read = 0;
                CHECK(filters::lzwEncodedSize(coded + trap, early, &read) == coded.size());
                CHECK_FALSE(filters::lzwEncodedSize(std::string_view(coded).substr(0, coded.size() - 1), early, &read));
                held(Reading(imageWith("/W 4000 /H 1 /BPC 8 /CS /G /F /LZW /DP << /EarlyChange " + std::to_string(early) + " >>", coded)), coded);
            }
        }
    }
    SECTION("a JPEG")
    {
        auto document = tests::FirstParty::ofCorpus(QStringLiteral("export/images-every-kind.pdf"));
        REQUIRE(document != nullptr);
        auto image = document->table().fetch(4);
        REQUIRE(image);
        REQUIRE(image.value().object.get("Filter").items().empty() == image.value().object.get("Filter").isName());
        std::string jpeg(image.value().object.rawStreamData(document->table().source()));
        // A comment segment with the letters in it, after SOI.
        const std::string comment = std::string("\xFF\xFE", 2) + std::string(1, '\0') + static_cast<char>(trap.size() + 2) + trap;
        jpeg.insert(2, comment);
        held(Reading(imageWith("/W 240 /H 180 /BPC 8 /CS /RGB /F /DCT", jpeg)), jpeg);
    }
    SECTION("where nothing says, the next EI that has text after it")
    {
        const std::string fax = std::string("\x12\x34 EI \x80\x99\x01\x02", 10);
        const Reading read(imageWith("/W 9 /H 9 /IM true /F /CCF", fax));
        CHECK(read.words() == "q BI Q g");
        CHECK(read.data(1) == fax);
        CHECK(read.noted() == "InlineImageLengthGuessed");
    }
    SECTION("a dictionary that lies")
    {
        // Twice as many rows as there are: the size runs past the EI, and what follows is read all the same.
        const Reading read(imageWith("/W 4 /H 2 /BPC 8 /CS /G", "abcd"));
        CHECK(read.words() == "q BI Q g");
        CHECK(read.data(1) == "abcd");
        CHECK(read.noted() == "InlineImageLengthGuessed");
    }
    SECTION("broken off")
    {
        const Reading noEnd("q BI /W 4 /H 1 /BPC 8 /CS /G ID abcd Q 0 g");
        CHECK(noEnd.words() == "q BI");
        CHECK(noEnd.noted() == "InlineImageLengthGuessed InlineImageNoEnd UnclosedSave");
        const Reading noData("q BI /W 4 EI Q 0 g");
        CHECK(noData.words() == "q BI Q g");
        CHECK_FALSE(noData.operators[1].usable);
        CHECK(noData.noted() == "InlineImageDictionary");
        const Reading cut("q BI /W 4 /H");
        CHECK(cut.words() == "q BI");
        CHECK_FALSE(cut.operators[1].usable);
        const Reading keys("BI /W 2 7 /H 1 /BPC 8 /CS /G /X ID ab EI");
        CHECK(keys.words() == "BI");
        CHECK(keys.data(0) == "ab");
        CHECK(keys.noted() == "InlineImageDictionary");
    }
}

TEST_CASE("content stream takes what an operator takes and says what it was not given", "[contentstream][A-20]")
{
    SECTION("more than it takes: the last of them")
    {
        const Reading read("9 8 1 2 3 rg (x) /F1 12 Tf");
        REQUIRE(read.words() == "rg Tf");
        CHECK(read.operators[0].operands.size() == 3);
        CHECK(read.operators[0].operands[0].integerValue() == 1);
        CHECK(read.operators[1].operands[0].text() == "F1");
        CHECK(read.noted() == "ExtraOperands ExtraOperands");
    }
    SECTION("of another type: noted, and usable")
    {
        const Reading read("(F1) 12 Tf /N Tj 1 [ 2 ] m");
        CHECK(read.words() == "Tf Tj m");
        for (const ContentOperator& op : read.operators) CHECK(op.usable);
        CHECK(read.noted() == "WrongOperandType WrongOperandType WrongOperandType");
    }
    SECTION("the colour operators that take any number")
    {
        const Reading read("0.1 0.2 0.3 0.4 0.5 sc /P1 scn 1 2 /P1 SCN /P1 sc SCN");
        CHECK(read.words() == "sc scn SCN sc SCN");
        CHECK(read.operators[0].operands.size() == 5);
        CHECK(read.operators[2].operands.size() == 3);
        CHECK_FALSE(read.operators[4].usable);
        CHECK(read.noted() == "WrongOperandType TooFewOperands");
    }
    SECTION("words that are none")
    {
        // A number with a letter in it is a word, and none of its neighbours' operands.
        const Reading read("0.5g 1 0 0 rg BX 1 2 future EX 3 past EI ID");
        CHECK(read.words() == "0.5g rg BX future EX past EI ID");
        CHECK(read.operators[1].usable);
        CHECK(read.noted() == "UnknownOperator UnknownOperator UnknownOperator UnknownOperator");   // and not `future`
    }
    SECTION("true, false and null are operands, and brackets that close nothing are nothing")
    {
        const Reading read("/P << /A true /B [ null false ] >> BDC EMC ] >> } ) 1 w true null w");
        CHECK(read.words() == "BDC EMC w w");
        CHECK(read.operators[0].operands.size() == 2);
        CHECK(read.operators[0].operands[1].get("A").booleanValue());
        CHECK(read.noted() == "DamagedToken DamagedToken DamagedToken DamagedToken ExtraOperands WrongOperandType");
    }
    SECTION("balance")
    {
        CHECK(Reading("q BT BT ET ET EMC /A BMC").noted() == "UnbalancedText UnbalancedText UnbalancedMarked UnclosedSave UnbalancedMarked");
        CHECK(Reading("q q Q Q BT ET /A BMC EMC").noted().empty());
    }
    SECTION("two streams are two words, however each ends")
    {
        CHECK(Reading(ContentStreamParser::join({"0 0 m", "9 9 l", "", "S"})).words() == "m l S");
    }
    SECTION("nothing, comments, and words with no space between")
    {
        CHECK(Reading("").operators.empty());
        CHECK(Reading(" % only this\n").operators.empty());
        const Reading read("BT/F1 12 Tf(a)Tj[(b)-3(c)]TJ(d)' ET%x\nq");
        CHECK(read.words() == "BT Tf Tj TJ ' ET q");
        CHECK(read.operators[3].operands[0].items().size() == 3);
    }
    SECTION("more operands than anyone may give are let go, the last ones kept")
    {
        std::string many;
        for (int i = 0; i < 100'000; ++i) many += std::to_string(i) + ' ';
        const Reading read(many + "m");
        REQUIRE(read.words() == "m");
        CHECK(read.operators[0].operands[1].integerValue() == 99'999);
        CHECK(read.operators[0].operands.size() == 2);
    }
}

TEST_CASE("content stream fuzz body holds over the corpus's own streams", "[contentstream][A-23]")
{
    // What `fuzz_content_stream` runs on Linux, here over what it starts from: every content stream and form of the
    // corpus, whole and cut, and the files themselves as bytes.
    std::size_t ran = 0, operators = 0, codes = 0;
    const auto run = [&](std::string_view bytes, const std::string& what) {
        const fuzz::ContentVerdict verdict = fuzz::contentStreamFuzzOnce(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
        ++ran;
        operators += verdict.operators;
        codes += verdict.codes;
        INFO(what << ": " << verdict.failure);
        CHECK(verdict.ok);
    };
    run({}, "nothing");
    // The synthetic resources, every one of them used.
    run("/F1 9 Tf (ab) Tj /F2 9 Tf (ab\x81\x41) Tj /F3 20 Tf (ABC) Tj /X1 Do /X2 Do /X3 Do /Pattern cs /P1 scn 0 0 9 9 re f"
        " /C3 cs 0.5 /P2 scn 0 0 9 9 re f /G1 gs /G2 gs (A) Tj /C4 cs f /S1 sh BI /W 1 /H 1 /CS /C2 /BPC 8 ID x EI", "every resource");
    CHECK(codes > 4);
    for (const QString& file : tests::corpusFiles()) {
        const std::string name = file.toStdString();
        if (name.find("-900") != std::string::npos) continue;
        QFile raw(QDir(QStringLiteral(RAWPAGE_CORPUS_DIR)).filePath(file));
        REQUIRE(raw.open(QIODevice::ReadOnly));
        if (name.rfind("malformed/", 0) == 0 || name.rfind("export/", 0) == 0) run(raw.read(50'000).toStdString(), name);
        auto document = tests::FirstParty::ofCorpus(file);
        if (document == nullptr) continue;
        int streams = 0;
        for (const auto& [number, entry] : document->table().entries()) {
            auto object = document->table().fetch(number);
            if (!object || !object.value().object.isStream()) continue;
            const std::string kind = object.value().object.get("Subtype").text();
            if (kind == "Image" || object.value().object.has("Length1") || ++streams > 40) continue;
            auto bytes = decodeStream(object.value().object, document->table().sourceOf(number));
            if (!bytes || bytes.value().size() > 20'000) continue;
            const std::string whole(bytes.value().begin(), bytes.value().end());
            run(whole, name + " object " + std::to_string(number));
            run(std::string_view(whole).substr(0, whole.size() * 2 / 3), name + " object " + std::to_string(number) + ", cut");
        }
    }
    CHECK(ran > 1500);
    WARN(ran << " inputs, " << operators << " operators, " << codes << " codes");
}
