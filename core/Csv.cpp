// core/Csv -- implementation. The header says what a cell becomes and why.

#include "core/Csv.h"

namespace rawpage::core {

QString csvInert(const QString& value)
{
    if (value.isEmpty()) return value;
    const QChar first = value.front();
    if (first == QLatin1Char('=') || first == QLatin1Char('+') || first == QLatin1Char('-') || first == QLatin1Char('@')
        || first == QLatin1Char('\t') || first == QLatin1Char('\r'))
        return QLatin1Char('\'') + value;
    return value;
}

QByteArray csvField(const QString& value)
{
    const QByteArray utf8 = csvInert(value).toUtf8();
    const bool quote = utf8.contains(',') || utf8.contains('"') || utf8.contains('\n') || utf8.contains('\r');
    if (!quote) return utf8;
    QByteArray out = "\"";
    for (const char c : utf8) {
        if (c == '"') out += '"';
        out += c;
    }
    out += '"';
    return out;
}

QByteArray csvRow(const QStringList& fields)
{
    QByteArray out;
    for (qsizetype i = 0; i < fields.size(); ++i) {
        if (i > 0) out += ',';
        out += csvField(fields.at(i));
    }
    out += "\r\n";
    return out;
}

} // namespace rawpage::core
