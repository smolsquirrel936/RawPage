// tests/unit/tst_acroform.cpp -- Stage 9 T7 (`Stage9-Forms-Plan.md` D9-15): the AF library, first-party and native, with
// no engine. Portable: it runs under portable-asan on Linux too.
//
// Guide cases `Stage9-Forms-Testing-Guide.md` A-47 (§3.3's table: rows 1 to 17 here, rows 18 to 21 and the host's own
// rows in tst_fieldscript) and A-48 (simplified field notation). EVERY EXPECTED VALUE IS WRITTEN BY HAND from the guide's
// table or from Adobe's *JavaScript for Acrobat API Reference*, whose section each row cites -- never computed by the code
// under test. The AF functions themselves are NOT in that reference (searched 2026-12-30: they are Acrobat's AForm.js);
// rows 1 to 17 are the guide's, and the `util` rows quote the reference's own worked examples.
//
// What these do NOT cover (convention 19): the AF functions as a SCRIPT reaches them -- through the host, with `event` and
// `getField` -- which is tst_fieldscript's (the same rows again, from `corpus/labels/forms-formats.json`); and what the
// product does with an answer (a refusal's message bar, a formatted value drawn), which is T8's.

#include <catch2/catch_test_macros.hpp>

#include "core/forms/AcroForm.h"

#include <QDate>
#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QTime>

#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <vector>

using namespace rawpage::core::forms;

namespace {

// The field values a calculation reads: `a` 2 and `b` 3, as the guide's rows 13 and 14 say.
std::optional<QStringList> twoAndThree(const QString& name)
{
    if (name == QLatin1String("a")) return QStringList{QStringLiteral("2")};
    if (name == QLatin1String("b")) return QStringList{QStringLiteral("3")};
    return std::nullopt;
}

struct Outcome {
    AfEvent event;
    std::optional<AfReturn> result;
    QStringList missing;
};

// Calls `function` as a Format, Validate or Calculate action would, with the field's value `value`.
Outcome callOn(const QString& function, const std::vector<AfArg>& args, const QString& value, bool willCommit = true)
{
    Outcome out;
    out.event.value = value;
    out.event.willCommit = willCommit;
    AfContext context{out.event, &twoAndThree, &out.missing};
    out.result = af::call(function, args, context);
    return out;
}

// One keystroke: `change` typed into `value` at its end (or over [selStart, selEnd)).
Outcome keystroke(const QString& function, const std::vector<AfArg>& args, const QString& value, const QString& change)
{
    Outcome out;
    out.event.name = QStringLiteral("Keystroke");
    out.event.value = value;
    out.event.change = change;
    out.event.selStart = static_cast<int>(value.size());
    out.event.selEnd = static_cast<int>(value.size());
    out.event.willCommit = false;
    AfContext context{out.event, &twoAndThree, &out.missing};
    out.result = af::call(function, args, context);
    return out;
}

AfArg n(double v) { return AfArg(v); }
AfArg s(const char* v) { return AfArg(QString::fromUtf8(v)); }
AfArg b(bool v) { return AfArg(v); }
AfArg names(QStringList v) { return AfArg(std::move(v)); }

QDateTime at(int y, int mo, int d, int h = 0, int mi = 0, int sec = 0)
{
    return QDateTime(QDate(y, mo, d), QTime(h, mi, sec));
}

std::optional<double> notation(const QString& expression, QStringList* missing = nullptr, QString* error = nullptr)
{
    AfEvent event;
    QStringList none;
    AfContext context{event, &twoAndThree, missing != nullptr ? missing : &none};
    const af::SfnResult r = af::evaluateNotation(expression, context);
    if (error != nullptr) *error = r.error;
    return r.value;
}

} // namespace

// ---- §3.3 rows 1 to 17 ------------------------------------------------------------------------------------------------

TEST_CASE("acroform number formats - guide 3.3 rows 1 to 5", "[9][acroform][9-A-47]")
{
    CHECK(callOn("AFNumber_Format", {n(2), n(0), n(0), n(0), s(""), b(true)}, "1234.5").event.value == "1,234.50");   // row 1
    CHECK(callOn("AFNumber_Format", {n(2), n(1), n(0), n(0), s(""), b(true)}, "1234.5").event.value == "1234.50");    // row 2
    CHECK(callOn("AFNumber_Format", {n(2), n(2), n(0), n(0), s(""), b(true)}, "1234.5").event.value == "1.234,50");   // row 3
    CHECK(callOn("AFNumber_Format", {n(2), n(0), n(2), n(0), s(""), b(true)}, "-3").event.value == "(3.00)");         // row 4
    CHECK(callOn("AFNumber_Format", {n(2), n(0), n(0), n(0), s("\u20ac"), b(false)}, "5").event.value
          == QStringLiteral("5.00\u20ac"));                                                                                  // row 5
}

TEST_CASE("acroform number formats - the other negative styles and a currency before", "[9][acroform][9-A-47]")
{
    // negStyle 0 a minus; 1 red, no minus; 3 red in parentheses. The colour is the field's text (`textRed`).
    const Outcome minus = callOn("AFNumber_Format", {n(2), n(0), n(0), n(0), s("$"), b(true)}, "-1234.5");
    CHECK(minus.event.value == "-$1,234.50");
    CHECK(minus.event.textRed == -1);   // style 0 leaves the colour alone; only 1 and 3 set it
    const Outcome red = callOn("AFNumber_Format", {n(2), n(0), n(1), n(0), s(""), b(true)}, "-3");
    CHECK(red.event.value == "3.00");
    CHECK(red.event.textRed == 1);
    const Outcome both = callOn("AFNumber_Format", {n(0), n(0), n(3), n(0), s(""), b(true)}, "-3");
    CHECK(both.event.value == "(3)");
    CHECK(both.event.textRed == 1);
    // An empty value stays empty; a value that is no number is not formatted into one.
    CHECK(callOn("AFNumber_Format", {n(2), n(0), n(0), n(0), s(""), b(true)}, "").event.value.isEmpty());
}

TEST_CASE("acroform percent - guide 3.3 row 6", "[9][acroform][9-A-47]")
{
    CHECK(callOn("AFPercent_Format", {n(1), n(0)}, "0.256").event.value == "25.6%");   // row 6
}

TEST_CASE("acroform date and time formats - guide 3.3 rows 7 and 8", "[9][acroform][9-A-47]")
{
    CHECK(callOn("AFDate_FormatEx", {s("yyyy-mm-dd")}, "December 27, 2026").event.value == "2026-12-27");   // row 7
    // Row 8 AS AMENDED BY T7: `tt` is "am/pm indication", example "am" -- LOWER case ("util methods > printd", cFormat
    // String Patterns). The guide had "2:05 PM" before the reference was read.
    CHECK(callOn("AFTime_Format", {n(1)}, "14:05").event.value == "2:05 pm");                                  // row 8
    CHECK(callOn("AFTime_Format", {n(0)}, "14:05").event.value == "14:05");
    CHECK(callOn("AFTime_Format", {n(2)}, "2:05:09 pm").event.value == "14:05:09");
    // A value that is no date: the format leaves nothing to show rather than inventing one.
    CHECK(callOn("AFDate_FormatEx", {s("yyyy-mm-dd")}, "no date at all").event.value.isEmpty());
}

TEST_CASE("acroform special formats - guide 3.3 rows 9 to 11", "[9][acroform][9-A-47]")
{
    CHECK(callOn("AFSpecial_Format", {n(1)}, "123456789").event.value == "12345-6789");       // row 9
    CHECK(callOn("AFSpecial_Format", {n(2)}, "5551234567").event.value == "(555) 123-4567");  // row 10
    CHECK(callOn("AFSpecial_Format", {n(3)}, "123456789").event.value == "123-45-6789");      // row 11
    CHECK(callOn("AFSpecial_Format", {n(0)}, "12345").event.value == "12345");
    CHECK_FALSE(callOn("AFSpecial_Format", {n(9)}, "1").result->error.isEmpty());   // no format 9: the script's own error
}

TEST_CASE("acroform range validation - guide 3.3 row 12", "[9][acroform][9-A-47]")
{
    const Outcome over = callOn("AFRange_Validate", {b(true), n(0), b(true), n(100)}, "101");   // row 12
    CHECK_FALSE(over.event.rc);
    CHECK(over.event.messageKey == "forms.script.rangeBetween");
    CHECK(over.event.messageArgs == QStringList{"0", "100"});
    CHECK(callOn("AFRange_Validate", {b(true), n(0), b(true), n(100)}, "100").event.rc);
    const Outcome low = callOn("AFRange_Validate", {b(true), n(5), b(false), n(0)}, "4");
    CHECK_FALSE(low.event.rc);
    CHECK(low.event.messageKey == "forms.script.rangeAtLeast");
    const Outcome high = callOn("AFRange_Validate", {b(false), n(0), b(true), n(5)}, "6");
    CHECK_FALSE(high.event.rc);
    CHECK(high.event.messageKey == "forms.script.rangeAtMost");
}

TEST_CASE("acroform simple calculate - guide 3.3 row 13", "[9][acroform][9-A-47]")
{
    const QStringList ab{"a", "b"};
    CHECK(callOn("AFSimple_Calculate", {s("SUM"), names(ab)}, "").event.value == "5");     // row 13
    CHECK(callOn("AFSimple_Calculate", {s("PRD"), names(ab)}, "").event.value == "6");
    CHECK(callOn("AFSimple_Calculate", {s("AVG"), names(ab)}, "").event.value == "2.5");
    CHECK(callOn("AFSimple_Calculate", {s("MIN"), names(ab)}, "").event.value == "2");
    CHECK(callOn("AFSimple_Calculate", {s("MAX"), names(ab)}, "").event.value == "3");
    // A name the form lacks is said (D9-18), and counts as nothing.
    const Outcome lacking = callOn("AFSimple_Calculate", {s("SUM"), names({"a", "nowhere"})}, "");
    CHECK(lacking.event.value == "2");
    CHECK(lacking.missing == QStringList{"nowhere"});
}

TEST_CASE("acroform number keystrokes - guide 3.3 row 16", "[9][acroform][9-A-47]")
{
    CHECK_FALSE(keystroke("AFNumber_Keystroke", {n(2), n(0), n(0), n(0), s(""), b(true)}, "12", "a").event.rc);   // row 16
    CHECK(keystroke("AFNumber_Keystroke", {n(2), n(0), n(0), n(0), s(""), b(true)}, "12", ".3").event.rc);
    // sepStyle 2 takes a comma as its decimal point.
    CHECK(keystroke("AFNumber_Keystroke", {n(2), n(2), n(0), n(0), s(""), b(true)}, "12", ",3").event.rc);
    CHECK(keystroke("AFNumber_Keystroke", {n(2), n(0), n(0), n(0), s(""), b(true)}, "", "-").event.rc);   // on the way
    // On commit, what is not a number is refused with words.
    Outcome commit = callOn("AFNumber_Keystroke", {n(2), n(0), n(0), n(0), s(""), b(true)}, "12abc", false);
    commit.event.willCommit = true;
    AfContext context{commit.event, &twoAndThree, &commit.missing};
    (void)af::call("AFNumber_Keystroke", {n(2), n(0), n(0), n(0), s(""), b(true)}, context);
    CHECK_FALSE(commit.event.rc);
    CHECK(commit.event.messageKey == "forms.script.notNumber");
}

TEST_CASE("acroform mask keystrokes - guide 3.3 row 17", "[9][acroform][9-A-47]")
{
    CHECK(keystroke("AFSpecial_KeystrokeEx", {s("999-AAA")}, "", "123-abc").event.rc);         // row 17
    CHECK_FALSE(keystroke("AFSpecial_KeystrokeEx", {s("999-AAA")}, "", "12a-abc").event.rc);
    CHECK(keystroke("AFSpecial_KeystrokeEx", {s("999-AAA")}, "12", "3").event.rc);   // a prefix of the mask
}

// ---- §3.3 rows 14 and 15 --------------------------------------------------------------------------------------------

TEST_CASE("acroform simplified field notation - guide 3.3 row 14", "[9][acroform][9-A-47][9-A-48]")
{
    const QString script = QStringLiteral("/** BVCALC a * (b + 1) EVCALC **/ event.value = AFMakeNumber(getField(\"a\").value) * "
                                          "(AFMakeNumber(getField(\"b\").value) + 1)");
    const std::optional<QString> expression = af::simplifiedNotation(script);
    REQUIRE(expression);
    CHECK(*expression == "a * (b + 1)");
    CHECK(notation(*expression) == 8.0);   // row 14
}

TEST_CASE("acroform simplified field notation - precedence, names and refusals", "[9][acroform][9-A-48]")
{
    CHECK(notation("a + b * 2") == 8.0);        // * before +
    CHECK(notation("(a + b) * 2") == 10.0);
    CHECK(notation("b - a - 1") == 0.0);        // left to right
    CHECK(notation("b / a") == 1.5);
    CHECK(notation("-a + b") == 1.0);
    // A name the form lacks reads as nothing and is said, once (D9-18).
    QStringList missing;
    CHECK(notation("a + lost + lost", &missing) == 2.0);
    CHECK(missing == QStringList{"lost"});
    // Dotted names, and names escaped as the notation writes them.
    const auto dotted = [](const QString& name) -> std::optional<QStringList> {
        if (name == QLatin1String("order.qty")) return QStringList{"4"};
        if (name == QLatin1String("unit price")) return QStringList{"2.5"};
        return std::nullopt;
    };
    AfEvent event;
    QStringList none;
    AfContext context{event, dotted, &none};
    const af::SfnResult r = af::evaluateNotation(QStringLiteral("order.qty * unit\\ price"), context);
    CHECK(r.value == 10.0);
    CHECK(r.names == QStringList{"order.qty", "unit price"});
    // What does not parse is refused with its reason -- never a partial answer.
    QString error;
    CHECK_FALSE(notation("a +", nullptr, &error));
    CHECK_FALSE(error.isEmpty());
    CHECK_FALSE(notation("a * (b + 1", nullptr, &error));
    CHECK_FALSE(notation(QString(200, QLatin1Char('(')) + "a" + QString(200, QLatin1Char(')')), nullptr, &error));   // deeper than 64
    CHECK_FALSE(af::simplifiedNotation("event.value = 1"));
}

TEST_CASE("acroform util - guide 3.3 row 15 and the reference's examples", "[9][acroform][9-A-47]")
{
    CHECK(af::printf("%.2f", {3.14159}) == "3.14");                                         // row 15
    CHECK(af::printd("yyyy-mm-dd", at(2026, 12, 27)) == "2026-12-27");                     // row 15
    // "util methods > printf", the reference's example over Math.PI * 100.
    const double pi100 = 3.141592653589793 * 100;
    CHECK(af::printf("Decimal format: %d", {pi100}) == "Decimal format: 314");
    CHECK(af::printf("Hex format: %x", {pi100}) == "Hex format: 13A");
    CHECK(af::printf("Float format: %.2f", {pi100}) == "Float format: 314.16");
    CHECK(af::printf("String format: %s", {pi100}) == "String format: 314.159265358979");
    // "util methods > printf": nDecSep 0 commas and a period; 1 none; 2 periods and a comma; 3 none and a comma.
    CHECK(af::printf("%,0.2f", {1234567.891}) == "1,234,567.89");
    CHECK(af::printf("%,1.2f", {1234567.891}) == "1234567.89");
    CHECK(af::printf("%,2.2f", {1234567.891}) == "1.234.567,89");
    CHECK(af::printf("%,3.2f", {1234567.891}) == "1234567,89");
    CHECK(af::printf("%+d and %05d and 100%%", {5.0, 42.0}) == "+5 and 00042 and 100%");
    // Stage 9 guide I-10: %x writes the whole part modulo 2^64, a negative one in two's complement, past long long's
    // range as within it (the soak's 3.99e35 reached an undefined cast); an infinity as %d writes it.
    CHECK(af::printf("%x %x %x", {-1.0, 1e19, -1e19}) == "FFFFFFFFFFFFFFFF 8AC7230489E80000 7538DCFB76180000");
    CHECK(af::printf("%x %x", {18446744073709551616.0, 3.999999999999999e35}) == "0 0");
    CHECK(af::printf("%x %x %d", {std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(),
                                  -std::numeric_limits<double>::infinity()})
          == "inf -inf -inf");
    // "util methods > printx", the reference's example.
    CHECK(af::printx("9 (999) 999-9999", "aaa14159697489zzz") == "1 (415) 969-7489");
    CHECK(af::printx(">?<*", "fred") == "Fred");
    CHECK(af::printx("AAA-*", "a1b2c3") == "abc-3");   // A skips what is no letter; * copies the rest
    // "util methods > printd": the cFormat string patterns, one each, over the reference's own Wednesday.
    const QDateTime wednesday = at(1997, 9, 3, 9, 8, 5);
    CHECK(af::printd("mmmm mmm mm m", wednesday) == "September Sep 09 9");
    CHECK(af::printd("dddd ddd dd d", wednesday) == "Wednesday Wed 03 3");
    CHECK(af::printd("yyyy yy", wednesday) == "1997 97");
    CHECK(af::printd("HH H hh h MM M ss s tt", wednesday) == "09 9 09 9 08 8 05 5 am");
    // Its numeric formats: 2 "Localized string. Example: 2000/08/01 14:56:05"; 0 and 1 the PDF date.
    CHECK(af::printd(2, at(2000, 8, 1, 14, 56, 5)) == "2000/08/01 14:56:05");
    CHECK(af::printd(0, at(2000, 8, 1, 14, 56, 5)).startsWith("D:20000801145605"));
    // "util methods > scand": null when it cannot; a two-digit year below 50 is this century, 50 and above the last.
    CHECK(af::scand("yyyy-mm-dd", "2026-12-27") == at(2026, 12, 27));
    CHECK(af::scand("mm/dd/yy", "12/27/26") == at(2026, 12, 27));
    CHECK(af::scand("mm/dd/yy", "12/27/76") == at(1976, 12, 27));
    CHECK_FALSE(af::scand("yyyy-mm-dd", "not a date"));
}

TEST_CASE("acroform the helpers a script calls", "[9][acroform][9-A-47]")
{
    // AFMergeChange, Adobe's own, quoted in "event properties > selEnd".
    AfEvent typing;
    typing.value = "12345";
    typing.change = "x";
    typing.selStart = 1;
    typing.selEnd = 3;
    CHECK(af::mergeChange(typing) == "1x45");
    typing.willCommit = true;
    CHECK(af::mergeChange(typing) == "12345");
    CHECK(af::makeNumber("1,5") == 1.5);   // a decimal comma
    CHECK(af::makeNumber(" 12abc") == 12.0);
    CHECK_FALSE(af::makeNumber("abc"));
    CHECK(af::extractNums("a12b3.5") == QStringList{"12", "3", "5"});   // runs of digits, as AForm matches them
    CHECK_FALSE(af::extractNums("none"));
    CHECK(af::numberToString(0.1 + 0.2) == "0.30000000000000004");   // as JavaScript prints it
    CHECK(af::numberToString(1e21) == "1e+21");
    CHECK(af::numberToString(2.5) == "2.5");
    CHECK(af::functionNames().size() == 21);
}

TEST_CASE("acroform one AF call with literal arguments is a declaration", "[9][acroform][9-A-52]")
{
    // D9-15: what a form with scripts off still honours -- and nothing that is more than that one call.
    const std::optional<af::AfCall> call = af::singleCall(QStringLiteral("AFNumber_Format(2, 0, 0, 0, \"\\u20ac\", true);"));
    REQUIRE(call);
    CHECK(call->function == "AFNumber_Format");
    REQUIRE(call->args.size() == 6);
    CHECK(std::get<QString>(call->args[4]) == QStringLiteral("\u20ac"));
    CHECK(std::get<bool>(call->args[5]));
    CHECK(af::singleCall(QStringLiteral("AFSimple_Calculate(\"SUM\", new Array (\"a\", \"b\"));")));
    CHECK(af::singleCall(QStringLiteral("  /* a comment */ AFDate_FormatEx('yyyy-mm-dd')  ")));
    CHECK_FALSE(af::singleCall(QStringLiteral("AFNumber_Format(2, 0, 0, 0, \"\", true); app.alert(1);")));
    CHECK_FALSE(af::singleCall(QStringLiteral("AFNumber_Format(x, 0, 0, 0, \"\", true);")));   // not a literal
    CHECK_FALSE(af::singleCall(QStringLiteral("app.launchURL(\"https://example.com\")")));
    CHECK_FALSE(af::singleCall(QStringLiteral("eval(\"AFNumber_Format(2)\")")));
    CHECK_FALSE(af::singleCall(QStringLiteral("AFNumber_Format(2, 0, 0, 0, \"\", true)(1)")));
}
