// core/Csv -- one CSV row as every export of this product writes it. Stage 8 T17 (`Stage8-SaveExport-Plan.md` D8-29), which
// moved Stage 5's quoting here (`core/text/SearchResults`, D5-13) so the search export and the comments summary write cells
// by ONE function -- and Stage 8 guide I-51, the formula that function did not stop.
//
// RFC 4180: a field holding a comma, a quote or a line break is quoted, a quote inside it doubled; fields are joined by
// commas and the row ends CRLF. The FILE is UTF-8 with a byte-order mark, so Excel reads it as UTF-8 (Stage 5 guide A-86) --
// `kCsvByteOrderMark`, written once, first.
//
// A CELL A SPREADSHEET WOULD RUN IS WRITTEN SO IT SHOWS IT. A field beginning `=`, `+`, `-` or `@` -- or a tab or a carriage
// return, which Excel strips before looking -- is a FORMULA to Excel, LibreOffice and Sheets when the file is opened, and the
// text in these files is somebody else's: a snippet of a searched PDF, a comment a reviewer wrote. `=HYPERLINK(...)` in a
// comment would be a live link in the reader's spreadsheet, and a DDE formula worse. Such a field is written with an
// apostrophe before it -- OWASP's *CSV injection* advice -- which every one of the three shows as text, the apostrophe with
// it: what was written is still all there to read, and nothing runs. A case reading the file back therefore sees the text
// with one apostrophe more exactly where it began with one of those six characters, and nowhere else.
//
// Pure: QtCore only.

#ifndef RAWPAGE_CORE_CSV_H
#define RAWPAGE_CORE_CSV_H

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace rawpage::core {

inline constexpr char kCsvByteOrderMark[] = "\xEF\xBB\xBF";

// `value` as a spreadsheet will show rather than run it: an apostrophe before a leading `=`, `+`, `-`, `@`, tab or CR.
QString csvInert(const QString& value);
// One field: `csvInert`, then RFC 4180's quoting, as UTF-8.
QByteArray csvField(const QString& value);
// The fields joined by commas, CRLF after.
QByteArray csvRow(const QStringList& fields);

} // namespace rawpage::core

#endif // RAWPAGE_CORE_CSV_H
