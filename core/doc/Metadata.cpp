#include "core/doc/Metadata.h"

#include <QCryptographicHash>
#include <QRegularExpression>
#include <QTimeZone>

#include <cstdlib>

namespace rawpage::core {

bool Metadata::isEmpty() const noexcept
{
    return title.isEmpty() && author.isEmpty() && subject.isEmpty() && keywords.isEmpty()
           && creator.isEmpty() && producer.isEmpty() && creationDate.isEmpty()
           && modificationDate.isEmpty() && custom.empty() && xmp.isAbsent();
}

QString Metadata::info(Field field) const
{
    switch (field) {
    case Field::Title: return title;
    case Field::Author: return author;
    case Field::Subject: return subject;
    case Field::Keywords: return keywords;
    case Field::Creator: return creator;
    case Field::Producer: return producer;
    case Field::Created: return creationDate;
    case Field::Modified: return modificationDate;
    }
    return QString();
}

void Metadata::setInfo(Field field, const QString& value)
{
    switch (field) {
    case Field::Title: title = value; break;
    case Field::Author: author = value; break;
    case Field::Subject: subject = value; break;
    case Field::Keywords: keywords = value; break;
    case Field::Creator: creator = value; break;
    case Field::Producer: producer = value; break;
    case Field::Created: creationDate = value; break;
    case Field::Modified: modificationDate = value; break;
    }
}

const char* Metadata::infoKey(Field field)
{
    switch (field) {
    case Field::Title: return "Title";
    case Field::Author: return "Author";
    case Field::Subject: return "Subject";
    case Field::Keywords: return "Keywords";
    case Field::Creator: return "Creator";
    case Field::Producer: return "Producer";
    case Field::Created: return "CreationDate";
    case Field::Modified: return "ModDate";
    }
    return "";
}

XmpField Metadata::xmpField(Field field)
{
    switch (field) {
    case Field::Title: return XmpField::Title;
    case Field::Author: return XmpField::Author;
    case Field::Subject: return XmpField::Subject;
    case Field::Keywords: return XmpField::Keywords;
    case Field::Creator: return XmpField::CreatorTool;
    case Field::Producer: return XmpField::Producer;
    case Field::Created: return XmpField::CreateDate;
    case Field::Modified: return XmpField::ModifyDate;
    }
    return XmpField::Title;
}

std::optional<QString> Metadata::fromXmp(Field field) const
{
    return xmp.value(xmpField(field));
}

bool Metadata::disagrees(Field field) const
{
    const QString ours = info(field);
    const std::optional<QString> theirs = fromXmp(field);
    if (!theirs || ours.isEmpty() || !hasInfo) return false;   // one half says nothing: nothing to disagree with
    if (field == Field::Created || field == Field::Modified) {
        const std::optional<QDateTime> a = parseDate(ours);
        const std::optional<QDateTime> b = parseXmpDate(*theirs);
        if (a && b) return a->toMSecsSinceEpoch() != b->toMSecsSinceEpoch();
    }
    return ours != *theirs;
}

std::vector<Metadata::Field> Metadata::disagreements() const
{
    std::vector<Field> out;
    for (int i = 0; i < kFieldCount; ++i) {
        const Field field = static_cast<Field>(i);
        if (disagrees(field)) out.push_back(field);
    }
    return out;
}

QByteArray Metadata::digest() const
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const auto text = [&hash](const QString& value) {
        const QByteArray bytes = value.toUtf8();
        const qint64 size = bytes.size();
        hash.addData(QByteArrayView(reinterpret_cast<const char*>(&size), sizeof size));
        hash.addData(bytes);
    };
    text(title);
    text(author);
    text(subject);
    text(keywords);
    text(creator);
    text(producer);
    hash.addData(QByteArrayView(hasInfo ? "I" : "-"));
    for (const InfoEntry& entry : custom) {
        text(entry.key);
        text(entry.value);
    }
    hash.addData(QByteArrayView(xmp.isParsed() ? "P" : (xmp.isAbsent() ? "-" : "M")));
    text(QString::fromLatin1(xmp.bytes().toBase64()));
    hash.addData(QByteArrayView(refusal ? "R" : "E"));
    return hash.result();
}

std::optional<QDateTime> Metadata::parseDate(const QString& stored)
{
    // ISO 32000-1 §7.9.4: D:YYYYMMDDHHmmSSOHH'mm', where everything after the year may be omitted
    // and O is +, - or Z. Written as one expression rather than as a chain of `mid()` calls because
    // the whole point is which parts are OPTIONAL, and a regular expression says that in one line
    // where index arithmetic says it in twenty.
    //
    // NOT `QDateTime::fromString`: its format strings have no notion of an optional tail, so a
    // producer that wrote only `D:2026` would parse as invalid and a caller would show nothing
    // where the file plainly says something.
    static const QRegularExpression pattern(
        QStringLiteral("^(?:D:)?(\\d{4})(\\d{2})?(\\d{2})?(\\d{2})?(\\d{2})?(\\d{2})?"
                       "(?:([Zz+\\-])(\\d{2})?'?(\\d{2})?'?)?$"));

    const QString trimmed = stored.trimmed();
    const QRegularExpressionMatch match = pattern.match(trimmed);
    if (!match.hasMatch()) return std::nullopt;

    const auto part = [&match](int index, int fallback) {
        const QString captured = match.captured(index);
        return captured.isEmpty() ? fallback : captured.toInt();
    };

    const QDate date(part(1, 0), part(2, 1), part(3, 1));
    if (!date.isValid()) return std::nullopt;
    const QTime time(part(4, 0), part(5, 0), part(6, 0));
    if (!time.isValid()) return std::nullopt;

    const QString sign = match.captured(7);
    if (sign.isEmpty()) {
        // No offset is not the same as UTC: the file did not say. Local time is what every reader
        // shows for such a date, and saying so here keeps the guess in one place.
        return QDateTime(date, time);
    }
    if (sign.compare(QStringLiteral("Z"), Qt::CaseInsensitive) == 0)
        return QDateTime(date, time, QTimeZone::utc());

    const int offsetSeconds = (part(8, 0) * 3600 + part(9, 0) * 60) * (sign == QLatin1String("-") ? -1 : 1);
    // `QTimeZone(int)`, NOT `QTimeZone::fromSecondsAheadOfUtc`. The two do the same thing, and the
    // second is Qt 6.5+: `core/` is portable BY RULE and its CI builds it against the distro QtCore
    // on ubuntu-latest, which is 6.4 (convention 24, `Implementation-Plan.md` section 1.5). The
    // newer spelling compiled here against the pinned 6.11 and broke both Linux jobs.
    return QDateTime(date, time, QTimeZone(offsetSeconds));
}

std::optional<QDateTime> Metadata::parseXmpDate(const QString& stored)
{
    // XMP's Date (ISO 8601 as the W3C profile writes it): YYYY[-MM[-DD[THH:mm[:SS[.s]]TZD]]].
    static const QRegularExpression pattern(QStringLiteral(
        "^(\\d{4})(?:-(\\d{2})(?:-(\\d{2})(?:T(\\d{2}):(\\d{2})(?::(\\d{2})(?:\\.\\d+)?)?"
        "(?:(Z|z)|([+\\-])(\\d{2}):?(\\d{2}))?)?)?)?$"));
    const QRegularExpressionMatch match = pattern.match(stored.trimmed());
    if (!match.hasMatch()) return std::nullopt;
    const auto part = [&match](int index, int fallback) {
        const QString captured = match.captured(index);
        return captured.isEmpty() ? fallback : captured.toInt();
    };
    const QDate date(part(1, 0), part(2, 1), part(3, 1));
    if (!date.isValid()) return std::nullopt;
    const QTime time(part(4, 0), part(5, 0), part(6, 0));
    if (!time.isValid()) return std::nullopt;
    if (!match.captured(7).isEmpty()) return QDateTime(date, time, QTimeZone::utc());
    const QString sign = match.captured(8);
    if (sign.isEmpty()) return QDateTime(date, time);
    const int offsetSeconds = (part(9, 0) * 3600 + part(10, 0) * 60) * (sign == QLatin1String("-") ? -1 : 1);
    return QDateTime(date, time, QTimeZone(offsetSeconds));   // QTimeZone(int): convention 24, as above
}

namespace {

QString offsetText(const QDateTime& when, QLatin1String separator, QLatin1String trailer)
{
    const int offset = when.offsetFromUtc();
    if (offset == 0) return QStringLiteral("Z");
    const int minutes = std::abs(offset) / 60;
    return QStringLiteral("%1%2%3%4%5")
        .arg(offset < 0 ? QLatin1Char('-') : QLatin1Char('+'))
        .arg(minutes / 60, 2, 10, QLatin1Char('0'))
        .arg(separator)
        .arg(minutes % 60, 2, 10, QLatin1Char('0'))
        .arg(trailer);
}

} // namespace

QString Metadata::pdfDate(const QDateTime& when)
{
    return QStringLiteral("D:") + when.toString(QStringLiteral("yyyyMMddHHmmss"))
           + offsetText(when, QLatin1String("'"), QLatin1String("'"));
}

QString Metadata::xmpDate(const QDateTime& when)
{
    return when.toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss")) + offsetText(when, QLatin1String(":"), QLatin1String(""));
}

} // namespace rawpage::core
