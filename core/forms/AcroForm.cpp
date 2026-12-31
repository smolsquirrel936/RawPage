// core/forms/AcroForm.cpp -- see the header for what this is and what it is held to. Notes here are about HOW.
//
// NUMBERS print as JavaScript prints them: `numberToString` is ECMAScript's Number::toString over the shortest digits
// that read back to the same double (Qt's `FloatingPointShortest`), and a fixed number of places is the binary value
// rounded correctly (`QString::number(v, 'f', n)`), which is what `toFixed` gives -- so 7.817 shows as 7.82 and 1.005 as
// 1.00, in RawPage as in a browser.
//
// DATES are local, as a script's `new Date(2026, 11, 27)` is: a `QDateTime` in local time.

#include "core/forms/AcroForm.h"

#include <QChar>
#include <QDate>
#include <QLocale>
#include <QRegularExpression>
#include <QTime>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace rawpage::core::forms {

namespace {

const std::array<const char*, 12> kMonths{"January", "February", "March",     "April",   "May",      "June",
                                          "July",    "August",   "September", "October", "November", "December"};
const std::array<const char*, 7> kDays{"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};

// AFDate_Format's and AFTime_Format's indexed formats, as Acrobat's AForm.js numbers them.
const std::array<const char*, 14> kDateFormats{"m/d",       "m/d/yy",       "mm/dd/yy",       "mm/yy",         "d-mmm",
                                               "d-mmm-yy",  "dd-mmm-yy",    "yy-mm-dd",       "mmm-yy",        "mmmm-yy",
                                               "mmm d, yyyy", "mmmm d, yyyy", "m/d/yy h:MM tt", "m/d/yy HH:MM"};
const std::array<const char*, 4> kTimeFormats{"HH:MM", "h:MM tt", "HH:MM:ss", "h:MM:ss tt"};

bool isDigit(QChar c) { return c >= QLatin1Char('0') && c <= QLatin1Char('9'); }
bool isAsciiLetter(QChar c)
{
    return (c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('A') && c <= QLatin1Char('Z'));
}

QString pad2(int n) { return QStringLiteral("%1").arg(n, 2, 10, QLatin1Char('0')); }

// ---- Arguments --------------------------------------------------------------------------------------------------------

double numberArg(const std::vector<AfArg>& args, std::size_t i, double fallback = 0.0)
{
    if (i >= args.size()) return fallback;
    const AfArg& a = args[i];
    if (const double* d = std::get_if<double>(&a)) return *d;
    if (const bool* b = std::get_if<bool>(&a)) return *b ? 1.0 : 0.0;
    if (const QString* s = std::get_if<QString>(&a)) return af::makeNumber(*s).value_or(fallback);
    return fallback;
}

int intArg(const std::vector<AfArg>& args, std::size_t i, int fallback = 0)
{
    const double d = numberArg(args, i, fallback);
    if (!std::isfinite(d)) return fallback;
    return static_cast<int>(std::clamp(std::trunc(d), -1.0e6, 1.0e6));
}

QString textArg(const std::vector<AfArg>& args, std::size_t i)
{
    if (i >= args.size()) return {};
    const AfArg& a = args[i];
    if (const QString* s = std::get_if<QString>(&a)) return *s;
    if (const double* d = std::get_if<double>(&a)) return af::numberToString(*d);
    if (const bool* b = std::get_if<bool>(&a)) return *b ? QStringLiteral("true") : QStringLiteral("false");
    if (const QStringList* l = std::get_if<QStringList>(&a)) return l->join(QLatin1Char(','));
    return {};
}

bool boolArg(const std::vector<AfArg>& args, std::size_t i, bool fallback = false)
{
    if (i >= args.size()) return fallback;
    const AfArg& a = args[i];
    if (const bool* b = std::get_if<bool>(&a)) return *b;
    if (const double* d = std::get_if<double>(&a)) return *d != 0.0 && !std::isnan(*d);
    if (const QString* s = std::get_if<QString>(&a)) return !s->isEmpty();
    if (std::holds_alternative<QStringList>(a)) return true;
    return fallback;
}

// AFMakeArrayFromList: an array as given, or a string split at commas, each name trimmed.
QStringList listArg(const std::vector<AfArg>& args, std::size_t i)
{
    if (i >= args.size()) return {};
    if (const QStringList* l = std::get_if<QStringList>(&args[i])) return *l;
    QStringList out;
    for (const QString& part : textArg(args, i).split(QLatin1Char(','), Qt::SkipEmptyParts)) out.push_back(part.trimmed());
    return out;
}

AfReturn undefinedReturn() { return {}; }

AfReturn errorReturn(const QString& words)
{
    AfReturn r;
    r.error = words;
    return r;
}

// ---- Numbers -----------------------------------------------------------------------------------------------------------

struct Separators {
    QString group;
    QChar decimal;
};

Separators separatorsOf(int sepStyle)
{
    switch (sepStyle) {
    case 0: return {QStringLiteral(","), QLatin1Char('.')};
    case 2: return {QStringLiteral("."), QLatin1Char(',')};
    case 3: return {QString(), QLatin1Char(',')};
    case 4: return {QStringLiteral("'"), QLatin1Char('.')};
    default: return {QString(), QLatin1Char('.')};
    }
}

// AFNumber_Keystroke's test of what the field would hold: live, a prefix of a number; on commit, a number.
bool numberShape(const QString& text, int sepStyle, bool whole)
{
    const QString dec = sepStyle > 1 ? QStringLiteral(",") : QStringLiteral("\\.");
    const QString pattern = whole ? QStringLiteral("^[+-]?(\\d+(%1\\d*)?|%1\\d+)$").arg(dec)
                                  : QStringLiteral("^[+-]?\\d*%1?\\d*$").arg(dec);
    return QRegularExpression(pattern).match(text).hasMatch();
}

void numberKeystroke(AfEvent& event, int sepStyle)
{
    QString value = af::mergeChange(event).trimmed();
    if (value.isEmpty()) return;
    if (!numberShape(value, sepStyle, event.willCommit)) {
        event.rc = false;
        if (event.willCommit) event.messageKey = QStringLiteral("forms.script.notNumber");
        return;
    }
    if (event.willCommit && sepStyle > 1) {
        value.replace(QLatin1Char(','), QLatin1Char('.'));
        if (const std::optional<double> n = af::makeNumber(value)) event.value = af::numberToString(*n);
    }
}

void numberFormat(AfEvent& event, int nDec, int sepStyle, int negStyle, const QString& currency, bool prepend)
{
    const std::optional<double> parsed = af::makeNumber(event.value);
    if (!parsed) {
        event.value.clear();
        return;
    }
    const int places = std::clamp(nDec, 0, 20);
    const int style = std::clamp(sepStyle, 0, 4);
    double value = *parsed;
    // A value that rounds to zero at the places shown is not negative (no "-0.00").
    const bool negative = value < 0 && af::groupedNumber(value, places, style) != af::groupedNumber(0.0, places, style);
    const QString digits = af::groupedNumber(value, places, style);
    const bool parens = negative && (negStyle == 2 || negStyle == 3);
    const bool minus = negative && (negStyle == 0 || negStyle < 0 || negStyle > 3);
    QString out;
    if (parens) out += QLatin1Char('(');
    if (minus) out += QLatin1Char('-');
    if (prepend) out += currency;
    out += digits;
    if (!prepend) out += currency;
    if (parens) out += QLatin1Char(')');
    if (negStyle == 1 || negStyle == 3) event.textRed = negative ? 1 : 0;
    event.value = out;
}

// ---- Dates ------------------------------------------------------------------------------------------------------------

int monthByName(const QString& word)
{
    if (word.size() < 3) return 0;
    for (int m = 0; m < 12; ++m) {
        const QString name = QLatin1String(kMonths[static_cast<std::size_t>(m)]);
        if (name.startsWith(word, Qt::CaseInsensitive)) return m + 1;
    }
    return 0;
}

int twoDigitYear(int yy) { return yy < 50 ? 2000 + yy : 1900 + yy; }   // "util methods > scand": the date horizon

struct DateParts {
    int year = -1, month = -1, day = -1, hour = -1, minute = -1, second = -1;
    int meridian = -1;   // 0 am, 1 pm
};

std::optional<QDateTime> assemble(const DateParts& p)
{
    const QDate today = QDate::currentDate();
    int hour = p.hour < 0 ? 0 : p.hour;
    if (p.meridian >= 0) {
        if (hour < 1 || hour > 12) return std::nullopt;
        hour = hour % 12 + (p.meridian == 1 ? 12 : 0);
    }
    const QDate date(p.year < 0 ? today.year() : p.year, p.month < 0 ? (p.year < 0 ? today.month() : 1) : p.month,
                     p.day < 0 ? (p.month < 0 && p.year < 0 ? today.day() : 1) : p.day);
    const QTime time(hour, p.minute < 0 ? 0 : p.minute, p.second < 0 ? 0 : p.second);
    if (!date.isValid() || !time.isValid()) return std::nullopt;
    return QDateTime(date, time);
}

// One element of a printd/scand pattern: a code, or a literal character.
struct Token {
    QString code;   // empty: a literal
    QChar literal;
};

std::vector<Token> tokenize(const QString& format)
{
    static const QStringList codes{QStringLiteral("mmmm"), QStringLiteral("mmm"), QStringLiteral("mm"), QStringLiteral("m"),
                                   QStringLiteral("dddd"), QStringLiteral("ddd"), QStringLiteral("dd"), QStringLiteral("d"),
                                   QStringLiteral("yyyy"), QStringLiteral("yy"),  QStringLiteral("HH"), QStringLiteral("H"),
                                   QStringLiteral("hh"),   QStringLiteral("h"),   QStringLiteral("MM"), QStringLiteral("M"),
                                   QStringLiteral("ss"),   QStringLiteral("s"),   QStringLiteral("tt"), QStringLiteral("t")};
    std::vector<Token> out;
    for (qsizetype i = 0; i < format.size();) {
        if (format[i] == QLatin1Char('\\') && i + 1 < format.size()) {   // "use \ as an escape character"
            out.push_back({QString(), format[i + 1]});
            i += 2;
            continue;
        }
        bool matched = false;
        for (const QString& code : codes) {
            if (QStringView(format).mid(i).startsWith(code)) {
                out.push_back({code, QChar()});
                i += code.size();
                matched = true;
                break;
            }
        }
        if (!matched) out.push_back({QString(), format[i++]});
    }
    return out;
}

// Reads 1 to `most` digits at `i`.
std::optional<int> readNumber(const QString& text, qsizetype& i, int most)
{
    qsizetype j = i;
    while (j < text.size() && j - i < most && isDigit(text[j])) ++j;
    if (j == i) return std::nullopt;
    const int n = text.mid(i, j - i).toInt();
    i = j;
    return n;
}

} // namespace

namespace af {

// ---- The pieces ---------------------------------------------------------------------------------------------------------

QString mergeChange(const AfEvent& event)
{
    // Adobe's own function, quoted in "event properties > selEnd".
    if (event.willCommit) return event.value;
    const QString& value = event.value;
    const QString prefix = event.selStart >= 0 ? value.left(event.selStart) : QString();
    const QString postfix = event.selEnd >= 0 && event.selEnd <= value.size() ? value.mid(event.selEnd) : QString();
    return prefix + event.change + postfix;
}

std::optional<double> makeNumber(const QString& text)
{
    QString s = text.trimmed();
    const qsizetype comma = s.indexOf(QLatin1Char(','));
    if (comma >= 0) s[comma] = QLatin1Char('.');
    // parseFloat: the longest leading number, sign and exponent included.
    static const QRegularExpression leading(QStringLiteral("^[+-]?(\\d+\\.?\\d*|\\.\\d+)([eE][+-]?\\d+)?"));
    const QRegularExpressionMatch m = leading.match(s);
    if (!m.hasMatch()) return std::nullopt;
    bool ok = false;
    const double value = m.captured(0).toDouble(&ok);
    if (!ok || !std::isfinite(value)) return std::nullopt;
    return value;
}

std::optional<QStringList> extractNums(const QString& text)
{
    QString s = text;
    if (!s.isEmpty() && (s[0] == QLatin1Char('.') || s[0] == QLatin1Char(','))) s.prepend(QLatin1Char('0'));
    QStringList out;
    static const QRegularExpression digits(QStringLiteral("\\d+"));
    QRegularExpressionMatchIterator it = digits.globalMatch(s);
    while (it.hasNext()) out.push_back(it.next().captured(0));
    if (out.isEmpty()) return std::nullopt;
    return out;
}

QString numberToString(double value)
{
    if (std::isnan(value)) return QStringLiteral("NaN");
    if (std::isinf(value)) return value > 0 ? QStringLiteral("Infinity") : QStringLiteral("-Infinity");
    if (value == 0.0) return QStringLiteral("0");
    const bool negative = value < 0;
    const QString e = QString::number(std::fabs(value), 'e', QLocale::FloatingPointShortest);
    const qsizetype at = e.indexOf(QLatin1Char('e'));
    QString digits = e.left(at);
    digits.remove(QLatin1Char('.'));
    const int exponent = e.mid(at + 1).toInt();
    while (digits.size() > 1 && digits.endsWith(QLatin1Char('0'))) digits.chop(1);
    const int k = static_cast<int>(digits.size());
    const int n = exponent + 1;
    QString out;
    if (k <= n && n <= 21) {
        out = digits + QString(n - k, QLatin1Char('0'));
    } else if (0 < n && n <= 21) {
        out = digits.left(n) + QLatin1Char('.') + digits.mid(n);
    } else if (-6 < n && n <= 0) {
        out = QStringLiteral("0.") + QString(-n, QLatin1Char('0')) + digits;
    } else {
        const int shown = n - 1;
        out = digits.left(1);
        if (k > 1) out += QLatin1Char('.') + digits.mid(1);
        out += QLatin1Char('e') + QLatin1String(shown >= 0 ? "+" : "-") + QString::number(std::abs(shown));
    }
    return negative ? QLatin1Char('-') + out : out;
}

QString groupedNumber(double value, int decimals, int sepStyle)
{
    const Separators seps = separatorsOf(sepStyle);
    const QString fixed = QString::number(std::fabs(value), 'f', std::clamp(decimals, 0, 20));
    const qsizetype dot = fixed.indexOf(QLatin1Char('.'));
    const QString whole = dot < 0 ? fixed : fixed.left(dot);
    const QString fraction = dot < 0 ? QString() : fixed.mid(dot + 1);
    QString grouped;
    for (qsizetype i = 0; i < whole.size(); ++i) {
        if (i > 0 && (whole.size() - i) % 3 == 0) grouped += seps.group;
        grouped += whole[i];
    }
    return fraction.isEmpty() ? grouped : grouped + seps.decimal + fraction;
}

QString printd(const QString& format, const QDateTime& date)
{
    const QDate d = date.date();
    const QTime t = date.time();
    QString out;
    for (const Token& token : tokenize(format)) {
        const QString& c = token.code;
        if (c.isEmpty()) out += token.literal;
        else if (c == QLatin1String("mmmm")) out += QLatin1String(kMonths[static_cast<std::size_t>(d.month() - 1)]);
        else if (c == QLatin1String("mmm")) out += QLatin1String(kMonths[static_cast<std::size_t>(d.month() - 1)]).left(3);
        else if (c == QLatin1String("mm")) out += pad2(d.month());
        else if (c == QLatin1String("m")) out += QString::number(d.month());
        else if (c == QLatin1String("dddd")) out += QLatin1String(kDays[static_cast<std::size_t>(d.dayOfWeek() - 1)]);
        else if (c == QLatin1String("ddd")) out += QLatin1String(kDays[static_cast<std::size_t>(d.dayOfWeek() - 1)]).left(3);
        else if (c == QLatin1String("dd")) out += pad2(d.day());
        else if (c == QLatin1String("d")) out += QString::number(d.day());
        else if (c == QLatin1String("yyyy")) out += QStringLiteral("%1").arg(d.year(), 4, 10, QLatin1Char('0'));
        else if (c == QLatin1String("yy")) out += pad2(((d.year() % 100) + 100) % 100);
        else if (c == QLatin1String("HH")) out += pad2(t.hour());
        else if (c == QLatin1String("H")) out += QString::number(t.hour());
        else if (c == QLatin1String("hh")) out += pad2(t.hour() % 12 == 0 ? 12 : t.hour() % 12);
        else if (c == QLatin1String("h")) out += QString::number(t.hour() % 12 == 0 ? 12 : t.hour() % 12);
        else if (c == QLatin1String("MM")) out += pad2(t.minute());
        else if (c == QLatin1String("M")) out += QString::number(t.minute());
        else if (c == QLatin1String("ss")) out += pad2(t.second());
        else if (c == QLatin1String("s")) out += QString::number(t.second());
        else if (c == QLatin1String("tt")) out += QLatin1String(t.hour() < 12 ? "am" : "pm");
        else if (c == QLatin1String("t")) out += QLatin1Char(t.hour() < 12 ? 'a' : 'p');
    }
    return out;
}

QString printd(int format, const QDateTime& date)
{
    if (format == 2) return printd(QStringLiteral("yyyy/mm/dd HH:MM:ss"), date);
    // 0 and 1: the PDF date format, "D:20000801145605+07'00'".
    const int offset = date.offsetFromUtc() / 60;
    const QString zone = offset == 0 ? QStringLiteral("Z")
                                     : QStringLiteral("%1%2'%3'").arg(offset < 0 ? QLatin1Char('-') : QLatin1Char('+'))
                                           .arg(pad2(std::abs(offset) / 60))
                                           .arg(pad2(std::abs(offset) % 60));
    return QStringLiteral("D:") + printd(QStringLiteral("yyyymmddHHMMss"), date) + zone;
}

std::optional<QDateTime> scand(const QString& format, const QString& text)
{
    DateParts p;
    qsizetype i = 0;
    for (const Token& token : tokenize(format)) {
        const QString& c = token.code;
        if (c.isEmpty()) {
            if (i >= text.size() || text[i] != token.literal) return std::nullopt;
            ++i;
            continue;
        }
        if (c == QLatin1String("mmmm") || c == QLatin1String("mmm") || c == QLatin1String("dddd") || c == QLatin1String("ddd")) {
            qsizetype j = i;
            while (j < text.size() && isAsciiLetter(text[j])) ++j;
            const QString word = text.mid(i, j - i);
            if (c.startsWith(QLatin1Char('m'))) {
                const int month = monthByName(word);
                if (month == 0) return std::nullopt;
                p.month = month;
            } else if (word.isEmpty()) {
                return std::nullopt;
            }
            i = j;
            continue;
        }
        if (c == QLatin1String("tt") || c == QLatin1String("t")) {
            const QString rest = text.mid(i, 2).toLower();
            if (rest.startsWith(QLatin1Char('a'))) p.meridian = 0;
            else if (rest.startsWith(QLatin1Char('p'))) p.meridian = 1;
            else return std::nullopt;
            i += rest.size() == 2 && rest[1] == QLatin1Char('m') ? 2 : 1;
            continue;
        }
        const int most = c == QLatin1String("yyyy") ? 4 : 2;
        const std::optional<int> n = readNumber(text, i, most);
        if (!n) return std::nullopt;
        if (c == QLatin1String("yyyy")) p.year = *n;
        else if (c == QLatin1String("yy")) p.year = twoDigitYear(*n);
        else if (c.startsWith(QLatin1Char('m'))) p.month = *n;
        else if (c.startsWith(QLatin1Char('d'))) p.day = *n;
        else if (c.startsWith(QLatin1Char('H')) || c.startsWith(QLatin1Char('h'))) p.hour = *n;
        else if (c.startsWith(QLatin1Char('M'))) p.minute = *n;
        else if (c.startsWith(QLatin1Char('s'))) p.second = *n;
    }
    if (i != text.size()) return std::nullopt;
    return assemble(p);
}

std::optional<QDateTime> parseDateEx(const QString& text, const QString& format)
{
    if (std::optional<QDateTime> strict = scand(format, text.trimmed())) return strict;
    DateParts p;
    QString rest = text;
    // A time: h:mm[:ss] with an optional am or pm.
    static const QRegularExpression time(QStringLiteral("(\\d{1,2}):(\\d{2})(?::(\\d{2}))?\\s*([aApP][mM]?)?"));
    const QRegularExpressionMatch tm = time.match(rest);
    if (tm.hasMatch()) {
        p.hour = tm.captured(1).toInt();
        p.minute = tm.captured(2).toInt();
        if (!tm.captured(3).isEmpty()) p.second = tm.captured(3).toInt();
        if (!tm.captured(4).isEmpty()) p.meridian = tm.captured(4).startsWith(QLatin1Char('a'), Qt::CaseInsensitive) ? 0 : 1;
        rest.remove(tm.capturedStart(0), tm.capturedLength(0));
    }
    // A month by name.
    static const QRegularExpression word(QStringLiteral("[A-Za-z]+"));
    QRegularExpressionMatchIterator words = word.globalMatch(rest);
    while (words.hasNext()) {
        const int month = monthByName(words.next().captured(0));
        if (month != 0) {
            p.month = month;
            break;
        }
    }
    // The numbers left, in the order the format names the parts it still lacks.
    QString order;
    for (const Token& token : tokenize(format)) {
        if (token.code.isEmpty()) continue;
        const QChar c = token.code[0];
        if ((c == QLatin1Char('y') || c == QLatin1Char('m') || c == QLatin1Char('d')) && !order.contains(c)) order += c;
    }
    if (order.isEmpty()) order = QStringLiteral("mdy");
    if (p.month > 0) order.remove(QLatin1Char('m'));
    static const QRegularExpression number(QStringLiteral("\\d+"));
    QStringList numbers;
    QRegularExpressionMatchIterator it = number.globalMatch(rest);
    while (it.hasNext()) numbers.push_back(it.next().captured(0));
    if (numbers.isEmpty() && p.hour < 0 && p.month < 0) return std::nullopt;
    // A four-digit number is the year wherever it stands.
    for (qsizetype k = 0; k < numbers.size(); ++k) {
        if (numbers[k].size() == 4 && order.contains(QLatin1Char('y'))) {
            p.year = numbers[k].toInt();
            numbers.removeAt(k);
            order.remove(QLatin1Char('y'));
            break;
        }
    }
    for (qsizetype k = 0; k < numbers.size() && k < order.size(); ++k) {
        const int n = numbers[k].toInt();
        if (order[k] == QLatin1Char('y')) p.year = numbers[k].size() <= 2 ? twoDigitYear(n) : n;
        else if (order[k] == QLatin1Char('m')) p.month = n;
        else p.day = n;
    }
    return assemble(p);
}

QString printf(const QString& format, const std::vector<PrintfArg>& args)
{
    // "% [, nDecSep ][ cFlags ][ nWidth ][ . nPrecision ] cConvChar", conversions d, f, s, x.
    static const QRegularExpression spec(QStringLiteral("%(?:,([0-4]))?([+ 0#]*)(\\d*)(?:\\.(\\d+))?([dfsx%])"));
    QString out;
    qsizetype at = 0;
    std::size_t next = 0;
    QRegularExpressionMatchIterator it = spec.globalMatch(format);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += format.mid(at, m.capturedStart(0) - at);
        at = m.capturedEnd(0);
        const QChar conv = m.captured(5)[0];
        if (conv == QLatin1Char('%')) {
            out += QLatin1Char('%');
            continue;
        }
        const PrintfArg arg = next < args.size() ? args[next] : PrintfArg(QString());
        ++next;
        const QString flags = m.captured(2);
        const int width = m.captured(3).toInt();
        QString text;
        if (conv == QLatin1Char('s')) {
            // A number as text to FIFTEEN significant digits: the reference's own example prints Math.PI * 100 with
            // "%s" as 314.159265358979, where JavaScript's own conversion would give 314.1592653589793.
            text = std::holds_alternative<QString>(arg) ? std::get<QString>(arg)
                                                        : QString::number(std::get<double>(arg), 'g', 15);
        } else {
            double v = std::holds_alternative<double>(arg) ? std::get<double>(arg)
                                                           : makeNumber(std::get<QString>(arg)).value_or(
                                                                 std::numeric_limits<double>::quiet_NaN());
            if (std::isnan(v)) {
                text = QStringLiteral("NaN");
            } else {
                const int sepStyle = m.captured(1).isEmpty() ? 1 : m.captured(1).toInt();
                QString body;
                if (conv == QLatin1Char('d')) {
                    v = std::trunc(v);
                    body = groupedNumber(v, 0, sepStyle);
                } else if (conv == QLatin1Char('x')) {
                    // The whole part modulo 2^64, a negative one in two's complement (-1 is FFFFFFFFFFFFFFFF): casting a
                    // double past long long's range is undefined, and a script passes any number (Stage 9 guide I-10).
                    // fmod is exact, so the remainder's magnitude is an integer below 2^64 and converts. An infinity
                    // has no whole part to reduce and is written as %d writes it.
                    v = std::trunc(v);
                    if (!std::isfinite(v)) {
                        body = groupedNumber(v, 0, sepStyle);
                    } else {
                        const double remainder = std::fmod(v, 18446744073709551616.0);
                        const auto magnitude = static_cast<qulonglong>(std::fabs(remainder));
                        body = QString::number(remainder < 0 ? qulonglong{0} - magnitude : magnitude, 16).toUpper();
                    }
                } else {
                    const int precision = m.captured(4).isEmpty() ? 6 : m.captured(4).toInt();
                    body = groupedNumber(v, precision, sepStyle);
                    if (precision == 0 && flags.contains(QLatin1Char('#'))) body += separatorsOf(sepStyle).decimal;
                }
                QString sign;
                if (v < 0 && (conv != QLatin1Char('x') || std::isinf(v))) sign = QStringLiteral("-");
                else if (flags.contains(QLatin1Char('+'))) sign = QStringLiteral("+");
                else if (flags.contains(QLatin1Char(' '))) sign = QStringLiteral(" ");
                if (flags.contains(QLatin1Char('0')) && width > sign.size() + body.size())
                    body = QString(width - sign.size() - body.size(), QLatin1Char('0')) + body;
                text = sign + body;
            }
        }
        if (text.size() < width) text = QString(width - text.size(), QLatin1Char(' ')) + text;
        out += text;
    }
    out += format.mid(at);
    return out;
}

QString printx(const QString& format, const QString& source)
{
    enum class Case { Keep, Upper, Lower };
    Case currentCase = Case::Keep;
    const auto apply = [&currentCase](QChar c) {
        return currentCase == Case::Upper ? c.toUpper() : currentCase == Case::Lower ? c.toLower() : c;
    };
    QString out;
    qsizetype i = 0;
    bool escaped = false;
    for (const QChar command : format) {
        if (escaped) {
            out += command;
            escaped = false;
            continue;
        }
        if (i >= source.size()) break;
        const auto copyNext = [&](const std::function<bool(QChar)>& wanted) {
            while (i < source.size()) {
                const QChar c = source[i++];
                if (wanted(c)) {
                    out += apply(c);
                    break;
                }
            }
        };
        switch (command.unicode()) {
        case '?': out += apply(source[i++]); break;
        case 'X': copyNext([](QChar c) { return isAsciiLetter(c) || isDigit(c); }); break;
        case 'A': copyNext([](QChar c) { return isAsciiLetter(c); }); break;
        case '9': copyNext([](QChar c) { return isDigit(c); }); break;
        case '*':
            while (i < source.size()) out += apply(source[i++]);
            break;
        case '\\': escaped = true; break;
        case '>': currentCase = Case::Upper; break;
        case '<': currentCase = Case::Lower; break;
        case '=': currentCase = Case::Keep; break;
        default: out += command;
        }
    }
    return out;
}

QString dateFormatOf(int index)
{
    return index >= 0 && index < static_cast<int>(kDateFormats.size()) ? QLatin1String(kDateFormats[static_cast<std::size_t>(index)])
                                                                        : QString();
}

QString timeFormatOf(int index)
{
    return index >= 0 && index < static_cast<int>(kTimeFormats.size()) ? QLatin1String(kTimeFormats[static_cast<std::size_t>(index)])
                                                                        : QString();
}

// ---- The AF functions --------------------------------------------------------------------------------------------------

namespace {

void dateFormatEx(AfEvent& event, const QString& format)
{
    if (event.value.isEmpty()) return;
    // A value that is no date shows nothing, as AForm's own AFDate_FormatEx does (`if (!date) { event.value = ""; }`):
    // the text typed stays the field's value, and only what is drawn is empty.
    const std::optional<QDateTime> date = parseDateEx(event.value, format);
    event.value = date ? printd(format, *date) : QString();
}

void dateKeystrokeEx(AfEvent& event, const QString& format)
{
    if (!event.willCommit) return;
    const QString value = mergeChange(event);
    if (value.isEmpty()) return;
    if (!parseDateEx(value, format)) {
        event.rc = false;
        event.messageKey = QStringLiteral("forms.script.invalidDate");
        event.messageArgs = QStringList{format};
    }
}

// AFSpecial_KeystrokeEx: `9` a digit, `A` a letter, `O` a letter or digit, `X` anything; every other character itself.
bool maskAccepts(QChar mask, QChar c)
{
    switch (mask.unicode()) {
    case '9': return isDigit(c);
    case 'A': return isAsciiLetter(c);
    case 'O': return isAsciiLetter(c) || isDigit(c);
    case 'X': return true;
    default: return mask == c;
    }
}

void specialKeystrokeEx(AfEvent& event, const QString& mask)
{
    if (mask.isEmpty()) return;
    const QString value = mergeChange(event);
    if (value.isEmpty()) return;
    const auto refuse = [&event, &mask] {
        event.rc = false;
        event.messageKey = QStringLiteral("forms.script.mask");
        event.messageArgs = QStringList{mask};
    };
    if (value.size() > mask.size() || (event.willCommit && value.size() < mask.size())) {
        refuse();
        return;
    }
    for (qsizetype i = 0; i < value.size(); ++i) {
        if (!maskAccepts(mask[i], value[i])) {
            refuse();
            return;
        }
    }
}

QString specialMask(int psf, const QString& value, bool keystroke)
{
    switch (psf) {
    case 0: return QStringLiteral("99999");
    case 1: return QStringLiteral("99999-9999");
    case 2:
        if (keystroke) {
            static const QRegularExpression digits(QStringLiteral("^\\d+$"));
            return value.startsWith(QLatin1Char('(')) || (value.size() > 7 && digits.match(value).hasMatch())
                       ? QStringLiteral("(999) 999-9999")
                       : QStringLiteral("999-9999");
        }
        return printx(QStringLiteral("9999999999"), value).size() >= 10 ? QStringLiteral("(999) 999-9999")
                                                                         : QStringLiteral("999-9999");
    case 3: return QStringLiteral("999-99-9999");
    default: return {};
    }
}

void rangeValidate(AfEvent& event, bool gt, double low, bool lt, double high)
{
    if (event.value.isEmpty()) return;
    const std::optional<double> v = makeNumber(event.value);
    if (!v) return;
    const QString lowText = numberToString(low);
    const QString highText = numberToString(high);
    if (gt && lt) {
        if (*v < low || *v > high) {
            event.messageKey = QStringLiteral("forms.script.rangeBetween");
            event.messageArgs = QStringList{lowText, highText};
        }
    } else if (gt) {
        if (*v < low) {
            event.messageKey = QStringLiteral("forms.script.rangeAtLeast");
            event.messageArgs = QStringList{lowText};
        }
    } else if (lt) {
        if (*v > high) {
            event.messageKey = QStringLiteral("forms.script.rangeAtMost");
            event.messageArgs = QStringList{highText};
        }
    }
    if (!event.messageKey.isEmpty()) event.rc = false;
}

// The numbers a calculation reads under `names`: each field's AFMakeNumber, 0 for an empty or non-number value; a name
// the form lacks counted as nothing and listed.
std::vector<double> readNumbers(const QStringList& names, AfContext& context)
{
    std::vector<double> out;
    for (const QString& name : names) {
        const std::optional<QStringList> values = context.values ? context.values(name) : std::nullopt;
        if (!values) {
            if (context.missing && !context.missing->contains(name)) context.missing->push_back(name);
            continue;
        }
        for (const QString& value : *values) out.push_back(makeNumber(value).value_or(0.0));
    }
    return out;
}

} // namespace

const QStringList& functionNames()
{
    static const QStringList names{
        QStringLiteral("AFNumber_Format"),       QStringLiteral("AFNumber_Keystroke"),  QStringLiteral("AFPercent_Format"),
        QStringLiteral("AFPercent_Keystroke"),   QStringLiteral("AFDate_Format"),       QStringLiteral("AFDate_FormatEx"),
        QStringLiteral("AFDate_Keystroke"),      QStringLiteral("AFDate_KeystrokeEx"),  QStringLiteral("AFTime_Format"),
        QStringLiteral("AFTime_FormatEx"),       QStringLiteral("AFTime_Keystroke"),    QStringLiteral("AFTime_KeystrokeEx"),
        QStringLiteral("AFSpecial_Format"),      QStringLiteral("AFSpecial_Keystroke"), QStringLiteral("AFSpecial_KeystrokeEx"),
        QStringLiteral("AFRange_Validate"),      QStringLiteral("AFSimple_Calculate"),  QStringLiteral("AFMakeNumber"),
        QStringLiteral("AFExtractNums"),         QStringLiteral("AFParseDateEx"),       QStringLiteral("AFMergeChange")};
    return names;
}

std::optional<AfReturn> call(const QString& name, const std::vector<AfArg>& args, AfContext& context)
{
    AfEvent& event = context.event;
    if (name == QLatin1String("AFNumber_Format")) {
        numberFormat(event, intArg(args, 0), intArg(args, 1), intArg(args, 2), textArg(args, 4), boolArg(args, 5, true));
        return undefinedReturn();
    }
    if (name == QLatin1String("AFNumber_Keystroke") || name == QLatin1String("AFPercent_Keystroke")) {
        numberKeystroke(event, intArg(args, 1));
        return undefinedReturn();
    }
    if (name == QLatin1String("AFPercent_Format")) {
        const std::optional<double> v = makeNumber(event.value);
        if (!v) {
            event.value.clear();
            return undefinedReturn();
        }
        const int places = std::clamp(intArg(args, 0), 0, 20);
        const QString digits = groupedNumber(*v * 100.0, places, std::clamp(intArg(args, 1), 0, 4));
        const QString sign = *v * 100.0 < 0 && digits != groupedNumber(0.0, places, 0) ? QStringLiteral("-") : QString();
        event.value = boolArg(args, 2) ? QLatin1Char('%') + sign + digits : sign + digits + QLatin1Char('%');
        return undefinedReturn();
    }
    if (name == QLatin1String("AFDate_FormatEx") || name == QLatin1String("AFTime_FormatEx")) {
        dateFormatEx(event, textArg(args, 0));
        return undefinedReturn();
    }
    if (name == QLatin1String("AFDate_Format") || name == QLatin1String("AFTime_Format")) {
        const bool time = name == QLatin1String("AFTime_Format");
        const QString format = time ? timeFormatOf(intArg(args, 0)) : dateFormatOf(intArg(args, 0));
        if (format.isEmpty()) return errorReturn(QStringLiteral("%1: no format %2").arg(name).arg(intArg(args, 0)));
        dateFormatEx(event, format);
        return undefinedReturn();
    }
    if (name == QLatin1String("AFDate_KeystrokeEx") || name == QLatin1String("AFTime_KeystrokeEx")) {
        dateKeystrokeEx(event, textArg(args, 0));
        return undefinedReturn();
    }
    if (name == QLatin1String("AFDate_Keystroke") || name == QLatin1String("AFTime_Keystroke")) {
        const bool time = name == QLatin1String("AFTime_Keystroke");
        const QString format = time ? timeFormatOf(intArg(args, 0)) : dateFormatOf(intArg(args, 0));
        if (format.isEmpty()) return errorReturn(QStringLiteral("%1: no format %2").arg(name).arg(intArg(args, 0)));
        dateKeystrokeEx(event, format);
        return undefinedReturn();
    }
    if (name == QLatin1String("AFSpecial_Format")) {
        if (event.value.isEmpty()) return undefinedReturn();
        const QString mask = specialMask(intArg(args, 0, -1), event.value, false);
        if (mask.isEmpty()) return errorReturn(QStringLiteral("AFSpecial_Format: no format %1").arg(intArg(args, 0, -1)));
        event.value = printx(mask, event.value);
        return undefinedReturn();
    }
    if (name == QLatin1String("AFSpecial_Keystroke")) {
        const QString mask = specialMask(intArg(args, 0, -1), mergeChange(event), true);
        if (mask.isEmpty()) return errorReturn(QStringLiteral("AFSpecial_Keystroke: no format %1").arg(intArg(args, 0, -1)));
        specialKeystrokeEx(event, mask);
        return undefinedReturn();
    }
    if (name == QLatin1String("AFSpecial_KeystrokeEx")) {
        specialKeystrokeEx(event, textArg(args, 0));
        return undefinedReturn();
    }
    if (name == QLatin1String("AFRange_Validate")) {
        rangeValidate(event, boolArg(args, 0), numberArg(args, 1), boolArg(args, 2), numberArg(args, 3));
        return undefinedReturn();
    }
    if (name == QLatin1String("AFSimple_Calculate")) {
        const QString op = textArg(args, 0).toUpper();
        const std::vector<double> numbers = readNumbers(listArg(args, 1), context);
        double r = 0.0;
        if (op == QLatin1String("SUM") || op == QLatin1String("AVG")) {
            for (const double n : numbers) r += n;
            if (op == QLatin1String("AVG") && !numbers.empty()) r /= static_cast<double>(numbers.size());
        } else if (op == QLatin1String("PRD")) {
            r = numbers.empty() ? 0.0 : 1.0;
            for (const double n : numbers) r *= n;
        } else if (op == QLatin1String("MIN") || op == QLatin1String("MAX")) {
            if (!numbers.empty()) {
                r = numbers.front();
                for (const double n : numbers) r = op == QLatin1String("MIN") ? std::min(r, n) : std::max(r, n);
            }
        } else {
            return errorReturn(QStringLiteral("AFSimple_Calculate: no function %1").arg(op));
        }
        event.value = numberToString(r);
        return undefinedReturn();
    }
    if (name == QLatin1String("AFMakeNumber")) {
        AfReturn r;
        if (!args.empty() && std::holds_alternative<double>(args[0])) {
            r.kind = AfReturn::Kind::Number;
            r.number = std::get<double>(args[0]);
            return r;
        }
        const std::optional<double> n = !args.empty() && std::holds_alternative<QString>(args[0])
                                            ? makeNumber(std::get<QString>(args[0]))
                                            : std::nullopt;
        r.kind = n ? AfReturn::Kind::Number : AfReturn::Kind::Null;
        r.number = n.value_or(0.0);
        return r;
    }
    if (name == QLatin1String("AFExtractNums")) {
        AfReturn r;
        const std::optional<QStringList> nums = extractNums(textArg(args, 0));
        r.kind = nums ? AfReturn::Kind::List : AfReturn::Kind::Null;
        if (nums) r.list = *nums;
        return r;
    }
    if (name == QLatin1String("AFParseDateEx")) {
        AfReturn r;
        const std::optional<QDateTime> date = parseDateEx(textArg(args, 0), textArg(args, 1));
        r.kind = date ? AfReturn::Kind::Date : AfReturn::Kind::Null;
        if (date) r.date = *date;
        return r;
    }
    if (name == QLatin1String("AFMergeChange")) {
        AfReturn r;
        r.kind = AfReturn::Kind::Text;
        r.text = mergeChange(event);
        return r;
    }
    return std::nullopt;
}

// ---- D9-15 -------------------------------------------------------------------------------------------------------------

namespace {

class LiteralReader {
public:
    explicit LiteralReader(const QString& text) : s_(text) {}

    void skip()
    {
        for (;;) {
            while (i_ < s_.size() && s_[i_].isSpace()) ++i_;
            if (QStringView(s_).mid(i_).startsWith(QLatin1String("//"))) {
                while (i_ < s_.size() && s_[i_] != QLatin1Char('\n')) ++i_;
                continue;
            }
            if (QStringView(s_).mid(i_).startsWith(QLatin1String("/*"))) {
                const qsizetype end = s_.indexOf(QLatin1String("*/"), i_ + 2);
                if (end < 0) {
                    i_ = s_.size();
                    ok_ = false;
                    return;
                }
                i_ = end + 2;
                continue;
            }
            return;
        }
    }
    bool eat(QChar c)
    {
        skip();
        if (i_ < s_.size() && s_[i_] == c) {
            ++i_;
            return true;
        }
        return false;
    }
    QString identifier()
    {
        skip();
        const qsizetype start = i_;
        while (i_ < s_.size() && (isAsciiLetter(s_[i_]) || isDigit(s_[i_]) || s_[i_] == QLatin1Char('_'))) ++i_;
        return s_.mid(start, i_ - start);
    }
    bool atEnd()
    {
        skip();
        return i_ >= s_.size();
    }
    bool ok() const { return ok_; }

    std::optional<QString> string()
    {
        skip();
        if (i_ >= s_.size() || (s_[i_] != QLatin1Char('"') && s_[i_] != QLatin1Char('\''))) return std::nullopt;
        const QChar quote = s_[i_++];
        QString out;
        while (i_ < s_.size() && s_[i_] != quote) {
            QChar c = s_[i_++];
            if (c == QLatin1Char('\\')) {
                if (i_ >= s_.size()) return std::nullopt;
                const QChar e = s_[i_++];
                switch (e.unicode()) {
                case 'n': c = QLatin1Char('\n'); break;
                case 't': c = QLatin1Char('\t'); break;
                case 'r': c = QLatin1Char('\r'); break;
                case 'u': {
                    bool hex = false;
                    const uint code = s_.mid(i_, 4).toUInt(&hex, 16);
                    if (!hex || s_.mid(i_, 4).size() != 4) return std::nullopt;
                    c = QChar(static_cast<char16_t>(code));
                    i_ += 4;
                    break;
                }
                default: c = e;
                }
            }
            out += c;
        }
        if (i_ >= s_.size()) return std::nullopt;
        ++i_;
        return out;
    }

    std::optional<AfArg> literal()
    {
        skip();
        if (i_ >= s_.size()) return std::nullopt;
        if (std::optional<QString> text = string()) return AfArg(*text);
        if (eat(QLatin1Char('['))) return list(QLatin1Char(']'));
        const qsizetype mark = i_;
        const QString word = identifier();
        if (word == QLatin1String("true")) return AfArg(true);
        if (word == QLatin1String("false")) return AfArg(false);
        if (word == QLatin1String("new")) {
            if (identifier() != QLatin1String("Array") || !eat(QLatin1Char('('))) return std::nullopt;
            return list(QLatin1Char(')'));
        }
        i_ = mark;
        static const QRegularExpression number(QStringLiteral("^[+-]?(\\d+\\.?\\d*|\\.\\d+)([eE][+-]?\\d+)?"));
        const QRegularExpressionMatch m = number.match(s_.mid(i_));
        if (!m.hasMatch()) return std::nullopt;
        i_ += m.capturedLength(0);
        return AfArg(m.captured(0).toDouble());
    }

private:
    std::optional<AfArg> list(QChar close)
    {
        QStringList items;
        if (eat(close)) return AfArg(items);
        for (;;) {
            const std::optional<QString> item = string();
            if (!item) return std::nullopt;
            items.push_back(*item);
            if (eat(close)) return AfArg(items);
            if (!eat(QLatin1Char(','))) return std::nullopt;
        }
    }

    const QString& s_;
    qsizetype i_ = 0;
    bool ok_ = true;
};

} // namespace

std::optional<AfCall> singleCall(const QString& script)
{
    LiteralReader reader(script);
    AfCall call;
    call.function = reader.identifier();
    if (!functionNames().contains(call.function) || !reader.eat(QLatin1Char('('))) return std::nullopt;
    if (!reader.eat(QLatin1Char(')'))) {
        for (;;) {
            std::optional<AfArg> arg = reader.literal();
            if (!arg) return std::nullopt;
            call.args.push_back(std::move(*arg));
            if (reader.eat(QLatin1Char(')'))) break;
            if (!reader.eat(QLatin1Char(','))) return std::nullopt;
        }
    }
    (void)reader.eat(QLatin1Char(';'));
    if (!reader.atEnd() || !reader.ok()) return std::nullopt;
    return call;
}

// ---- Simplified field notation -------------------------------------------------------------------------------------------

std::optional<QString> simplifiedNotation(const QString& script)
{
    const qsizetype begin = script.indexOf(QLatin1String("BVCALC"));
    if (begin < 0) return std::nullopt;
    const qsizetype end = script.indexOf(QLatin1String("EVCALC"), begin + 6);
    if (end < 0) return std::nullopt;
    return script.mid(begin + 6, end - begin - 6).trimmed();
}

namespace {

class NotationParser {
public:
    NotationParser(const QString& text, AfContext& context, SfnResult& result) : s_(text), context_(context), result_(result) {}

    std::optional<double> parse()
    {
        std::optional<double> v = expression(0);
        skip();
        if (v && i_ < s_.size()) return fail(QStringLiteral("unexpected '%1' at %2").arg(s_[i_]).arg(i_));
        return v;
    }

private:
    static constexpr int kMaxDepth = 64;

    void skip()
    {
        while (i_ < s_.size() && s_[i_].isSpace()) ++i_;
    }
    std::optional<double> fail(const QString& why)
    {
        if (result_.error.isEmpty()) result_.error = why;
        return std::nullopt;
    }

    std::optional<double> expression(int depth)
    {
        std::optional<double> left = term(depth);
        for (;;) {
            if (!left) return std::nullopt;
            skip();
            if (i_ >= s_.size() || (s_[i_] != QLatin1Char('+') && s_[i_] != QLatin1Char('-'))) return left;
            const QChar op = s_[i_++];
            const std::optional<double> right = term(depth);
            if (!right) return std::nullopt;
            left = op == QLatin1Char('+') ? *left + *right : *left - *right;
        }
    }

    std::optional<double> term(int depth)
    {
        std::optional<double> left = factor(depth);
        for (;;) {
            if (!left) return std::nullopt;
            skip();
            if (i_ >= s_.size() || (s_[i_] != QLatin1Char('*') && s_[i_] != QLatin1Char('/'))) return left;
            const QChar op = s_[i_++];
            const std::optional<double> right = factor(depth);
            if (!right) return std::nullopt;
            left = op == QLatin1Char('*') ? *left * *right : *left / *right;
        }
    }

    std::optional<double> factor(int depth)
    {
        if (depth > kMaxDepth) return fail(QStringLiteral("nested past %1 levels").arg(kMaxDepth));
        skip();
        if (i_ >= s_.size()) return fail(QStringLiteral("an operand is missing at the end"));
        const QChar c = s_[i_];
        if (c == QLatin1Char('+') || c == QLatin1Char('-')) {
            ++i_;
            const std::optional<double> v = factor(depth + 1);
            if (!v) return std::nullopt;
            return c == QLatin1Char('-') ? -*v : *v;
        }
        if (c == QLatin1Char('(')) {
            ++i_;
            const std::optional<double> v = expression(depth + 1);
            skip();
            if (!v) return std::nullopt;
            if (i_ >= s_.size() || s_[i_] != QLatin1Char(')')) return fail(QStringLiteral("a ')' is missing at %1").arg(i_));
            ++i_;
            return v;
        }
        if (isDigit(c) || c == QLatin1Char('.')) {
            static const QRegularExpression number(QStringLiteral("^(\\d+\\.?\\d*|\\.\\d+)([eE][+-]?\\d+)?"));
            const QRegularExpressionMatch m = number.match(s_.mid(i_));
            if (!m.hasMatch()) return fail(QStringLiteral("a number is malformed at %1").arg(i_));
            i_ += m.capturedLength(0);
            return m.captured(0).toDouble();
        }
        QString name;
        while (i_ < s_.size()) {
            const QChar n = s_[i_];
            if (n == QLatin1Char('\\') && i_ + 1 < s_.size()) {
                name += s_[i_ + 1];
                i_ += 2;
            } else if (isAsciiLetter(n) || isDigit(n) || n == QLatin1Char('_') || n == QLatin1Char('.') || n.unicode() > 127) {
                name += n;
                ++i_;
            } else {
                break;
            }
        }
        if (name.isEmpty()) return fail(QStringLiteral("unexpected '%1' at %2").arg(c).arg(i_));
        if (!result_.names.contains(name)) result_.names.push_back(name);
        const std::vector<double> values = readNumbers(QStringList{name}, context_);
        double sum = 0.0;
        for (const double v : values) sum += v;
        return sum;
    }

    const QString& s_;
    AfContext& context_;
    SfnResult& result_;
    qsizetype i_ = 0;
};

} // namespace

SfnResult evaluateNotation(const QString& expression, AfContext& context)
{
    SfnResult result;
    NotationParser parser(expression, context, result);
    result.value = parser.parse();
    if (!result.value && result.error.isEmpty()) result.error = QStringLiteral("does not parse");
    return result;
}

} // namespace af

} // namespace rawpage::core::forms
