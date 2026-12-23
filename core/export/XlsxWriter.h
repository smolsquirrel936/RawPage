// core/export/XlsxWriter -- a flow document's tables as an Excel workbook, `.xlsx` (Office Open XML SpreadsheetML,
// ISO/IEC 29500 transitional). Stage 8 T16 (`Stage8-SaveExport-Plan.md` D8-27, D8-28; guide A-91, A-92). Excel opens no
// PDF (Q7), so this is the ONLY engine for Excel, and guide §3.2's Excel row holds it alone.
//
// THE SHEETS, one of two ways (`convertFrom/excelSheetPerPage`):
//   * PER TABLE (the default): each table the flow found a sheet of its own, the table at `A1`. A document in which no
//     table was found is written PER PAGE instead, and `tablesFound` says so -- an empty workbook is no export.
//   * PER PAGE: each page a sheet, its blocks down column A in reading order, one row each, a heading's text bold, and
//     each table where it falls, at column A, with an empty row after it. A picture is not written.
// A sheet's name is the caller's pattern with `%1` its number (`Names`, translated by the shell -- `core/` holds no
// English), made a name Excel takes: `[ ] : * ? / \` replaced, 31 characters at most, no two alike.
//
// A CELL is its text, or -- when the whole of its text is a number as a person writes one -- a NUMBER (`numberOf`),
// stored as a number with a format that shows it as the page did: `-12`, `0.02`, `64.50` (two places kept), `1,402.5`
// (the thousands kept). A leading zero (`007`), more than fifteen significant digits, an exponent, a currency sign or a
// percent keeps it text: what it shows would change, or Excel would not hold it exactly.
//
// TEXT IS NEVER A FORMULA (guide A-92, S1): every text cell is a shared string, which Excel never evaluates, and one that
// begins with `=`, `+`, `-` or `@` is written with `quotePrefix` -- as Excel itself stores `'=1+1` -- so editing the
// cell does not make it one either.
//
// A SPAN is a merged range (`mergeCells`), its text in the top-left cell; a ruled table's cells carry thin borders, the
// places a span covers too, so the rule is drawn round the merged cell. A bold run's cell is bold. Each column is as
// wide as its longest text not in a span, 8 to 60 characters.
//
// THE PACKAGE (`OpcPackage`, D8-28's deterministic and minimal): `[Content_Types].xml`, `_rels/.rels`, `docProps/core.xml`
// (the title, no date) and `docProps/app.xml`, `xl/workbook.xml`, `xl/styles.xml`, `xl/sharedStrings.xml`,
// `xl/worksheets/sheetN.xml`, and the workbook's relationships. No macro, no external link, no calculation chain -- there
// is no formula.

#ifndef RAWPAGE_CORE_EXPORT_XLSXWRITER_H
#define RAWPAGE_CORE_EXPORT_XLSXWRITER_H

#include "core/Result.h"
#include "core/export/FlowDocument.h"
#include "core/export/OpcPackage.h"

#include <QString>

#include <optional>
#include <string>

namespace rawpage::core {

class XlsxWriter {
public:
    enum class Sheets { PerTable, PerPage };

    // Each a pattern whose `%1` is the sheet's number, 1-based. Empty, or with no `%1`: the number alone.
    struct Names {
        QString table;
        QString page;
    };

    struct Written {
        std::string bytes;
        int sheets = 0;
        bool tablesFound = true;   // false: per table was asked, none was found, and it was written per page
    };

    // Refused only as `OpcPackage::bytes` refuses (`error.export.packageTooLarge`).
    static Result<Written> write(const FlowDocument& flow, Sheets sheets, const Names& names);
    // The parts before they are zipped, and what `write` says of them.
    static OpcPackage package(const FlowDocument& flow, Sheets sheets, const Names& names, Written* said = nullptr);

    // A cell's text as a number Excel holds exactly and shows the same, or nothing. `decimals` is how many places it
    // was written with, `grouped` whether its thousands were marked with commas.
    struct Number {
        double value = 0.0;
        int decimals = 0;
        bool grouped = false;
    };
    static std::optional<Number> numberOf(const QString& text);

    // `A`, `B` ... `Z`, `AA` ...: a 0-based column's letters.
    static QString columnName(int column);
    // A name Excel takes, from `wanted`: its forbidden characters replaced, cut to 31.
    static QString sheetName(const QString& wanted);
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_XLSXWRITER_H
