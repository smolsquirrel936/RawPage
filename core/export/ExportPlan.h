// core/export/ExportPlan -- which pages a picture export draws, into which files, under which names. Stage 8 T12
// (`Stage8-SaveExport-Plan.md` D8-22; guide A-71, A-73).
//
// PURE: the page count, the pages' labels and what the person asked, and nothing else -- `core/export/ExportRunner`
// draws and writes, the dialog asks. So every rule is graded here with no engine and no file (`tst_exportplan`).
//
// -------------------------------------------------------------------------------------------
// WHAT IS DRAWN
// -------------------------------------------------------------------------------------------
// A list of pages, in the order asked -- a range, the current page, the thumbnails selected -- each a file of its own,
// or all of them ONE multi-page TIFF; or ONE REGION of one page -- a text selection's box, the snapshot tool's band --
// as one picture. A region is in the page's points AS SHOWN, its rotation applied, from its top left: what the person
// saw and dragged, whatever the file's `/Rotate` is.
//
// -------------------------------------------------------------------------------------------
// NAMES -- AND A PATTERN THAT COLLIDES WITH ITSELF IS REFUSED BEFORE ANYTHING IS WRITTEN (D8-22, Stage 7 D7-5's rule)
// -------------------------------------------------------------------------------------------
// The pattern's three fields: `{name}` the document's name without its suffix, `{page}` the page's number zero-padded
// to the page count's width so the files sort as the pages do, `{label}` the page's label (its number where it has
// none). The format's suffix follows. A label's `/`, `\` and `:` -- a folder and a drive to Windows -- become `_`, and
// the whole name is made a legal file name (`core::safeFileName`: no reserved character, no device name, no trailing
// dot). Then the names are compared AS WINDOWS COMPARES THEM, case folded: two pages whose names meet -- a pattern with
// no page field, two pages labelled alike -- refuse the export by `error.export.namesCollide`, naming both pages, and
// nothing is written. A multi-page TIFF has one name, its `{page}` and `{label}` the first page's.
//
// `existing` answers which of the names a folder already holds -- the dialog asks the person about those, and the
// runner is told whether to replace them; it never decides that itself.
//
// Pure: QtCore and the standard library -- `rawpage_tests`.

#ifndef RAWPAGE_CORE_EXPORT_EXPORTPLAN_H
#define RAWPAGE_CORE_EXPORT_EXPORTPLAN_H

#include "core/Result.h"
#include "core/export/ImageExport.h"

#include <QString>

#include <functional>
#include <optional>
#include <vector>

namespace rawpage::core {

// A rectangle of a page AS SHOWN, in points from its top left.
struct ShownRect {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    bool operator==(const ShownRect&) const = default;
};

struct PictureRequest {
    std::vector<int> pages;               // 0-based, in the order to write; one page when `region` is set
    std::optional<ShownRect> region;      // one page's region, as one picture
    ImageEncoding encoding;
    bool antialias = true;                // off: text, images and line art drawn without smoothing
    bool multiPage = false;               // every page in one TIFF; TIFF only
    QString folder;
    QString pattern;                      // `{name}`, `{page}`, `{label}` -- the caller's, from the catalog by default
    QString stem;                         // the document's name without its suffix
    bool overwrite = false;               // replace what `existing` named -- the person was asked
};

struct PlannedPicture {
    QString name;                         // the file's name in the folder, its suffix included
    std::vector<int> pages;               // in the order written; more than one only in a multi-page TIFF
};

namespace exporting {

// `labels[i]` is page i's label, empty where it has none; its size is the page count.
Result<std::vector<PlannedPicture>> plan(const PictureRequest& request, const std::vector<QString>& labels);

// One name from the pattern: `number` is 1-based, padded to `width` digits.
QString expandName(const QString& pattern, const QString& stem, int number, int width, const QString& label);

// The planned names `exists` says the folder holds, in plan order.
std::vector<QString> existing(const std::vector<PlannedPicture>& files, const std::function<bool(const QString& name)>& exists);

} // namespace exporting

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_EXPORTPLAN_H
