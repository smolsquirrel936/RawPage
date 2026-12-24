// core/export/FlowExport -- one TEXT, HTML, RTF, WORD, EXCEL OR POWERPOINT EXPORT, from pages read to a file written.
// Stage 8 T14 (`Stage8-SaveExport-Plan.md` D8-26; guide A-83 ... A-86); Word's first-party `.docx` at T15 (D8-27, A-87);
// Excel's `.xlsx` and PowerPoint's `.pptx` at T16 (D8-27; A-92, A-93).
//
// EXCEL reads the flow's tables and asks for no picture (`XlsxWriter`); POWERPOINT asks, instead of the pictures the
// pages draw, each page drawn WITHOUT ITS TEXT (`RewriteSource::pageBackdrops`, at `backdropDpi`), which its slides are
// laid on (`PptxWriter`). A document no snapshot is taken of is exported without them, and said, as the pictures are.
//
// THE RUN, ON A WORKER: the pictures the pages draw, from the document as a save would write it
// (`RewriteSource::flowPictures`); the flow document built from the pages' text and those pictures (`FlowBuilder`); the
// format written from it (`TextWriter`, `HtmlWriter`, `RtfWriter`, `DocxWriter`); and the bytes put on disk by whoever may write a file
// (`IDocumentBackend::writeFlowFiles` -- `core/` writes none). The PAGES' TEXT is read before, on the engine thread, by
// the caller -- the window through `PageWorkRunner`, a case from the engine -- because the text extractor is the
// engine's, and so are its threads.
//
// FIGURES (Stage 8 guide I-62): in HTML, RTF and Word, each part of a page `FlowBuilder::figuresOf` finds drawn as vector
// graphics is placed as a picture of itself (`RewriteSource::pageRegions`, at `figureDpi`), the pictures inside it and its
// own text left to that picture. A figure that could not be drawn keeps its text, and is counted in `picturesLeft`.
//
// WITHOUT PICTURES, AND SAID: a document no snapshot is taken of -- an encrypted one (`error.pdf.encrypted`, D8-35), one
// whose two readings disagree -- is still exported, its text whole, and the report names why its pictures are not there
// (`picturesRefused`). Plain text carries no picture, so it asks for none.
//
// Nothing here knows a widget or a path's owner: the batch runner (flow K) calls `run` as the window does.

#ifndef RAWPAGE_CORE_EXPORT_FLOWEXPORT_H
#define RAWPAGE_CORE_EXPORT_FLOWEXPORT_H

#include "core/Result.h"
#include "core/export/FlowDocument.h"
#include "core/export/HtmlWriter.h"
#include "core/export/OfficeEngine.h"
#include "core/export/TextWriter.h"
#include "core/export/XlsxWriter.h"

#include <QString>

#include <atomic>
#include <functional>
#include <vector>

namespace rawpage::core {

class RewriteSource;

enum class FlowFormat { Text, Html, Rtf, Docx, Xlsx, Pptx };

struct FlowExportRequest {
    FlowFormat format = FlowFormat::Text;
    TextWriter::Mode textMode = TextWriter::Mode::ReadingOrder;   // `convertFrom/textLayoutPreserving`
    HtmlWriter::Pictures pictures = HtmlWriter::Pictures::Inside;
    QString path;                 // the file; for HTML beside, its folder is `<stem>_files` next to it
    bool overwrite = false;
    QString title;                // the document's, for HTML's <title>
    std::vector<FlowPage> pages;  // their text read; their pictures empty -- `run` fills them
    // Stage 8 T15 (D8-27): set for Word or RTF through Word's own conversion (`convertFrom/officeEngine` `officeBridge`)
    // -- then the WHOLE document is converted, `pages` unread, by `IDocumentBackend::convertThroughOffice`
    // (`CopyRunner::exportFlow`), and nothing here builds a flow.
    OfficeConversion office;
    // Stage 8 T16: Excel's sheets (`convertFrom/excelSheetPerPage`) and their names, translated by the caller.
    XlsxWriter::Sheets sheets = XlsxWriter::Sheets::PerTable;
    XlsxWriter::Names sheetNames;
    // Stage 8 T16: PowerPoint's pictures without text, in dots per inch.
    int backdropDpi = 150;
    // Stage 8 guide I-62: a figure drawn as vector graphics, placed as a picture in HTML, RTF and Word, in dots per inch.
    int figureDpi = 200;
};

struct FlowExportReport {
    QString path;
    qint64 bytes = 0;
    int pages = 0;
    int blocks = 0;               // headings, paragraphs, list items, tables and pictures
    int pictures = 0;             // PowerPoint: the pages drawn behind its slides
    int picturesLeft = 0;         // placements whose image could not be read, and figures not drawn; PowerPoint: pages not drawn
    int figures = 0;              // Stage 8 guide I-62: figures drawn as vector graphics, placed as pictures
    QString picturesRefused;      // the key the snapshot was refused by; empty when pictures were read or not asked
    int unmapped = 0;
    int furnitureLeftOut = 0;
    int pagesUnread = 0;
    OfficeEngine engine = OfficeEngine::FirstParty;   // which engine wrote it
    // Stage 8 T16.
    int sheets = 0;               // Excel: sheets written
    bool tablesFound = true;      // Excel: false -- a sheet per table asked, none found, a sheet per page written
    int slides = 0;               // PowerPoint: slides written
    int boxes = 0;                // PowerPoint: text boxes
};

class FlowExport {
public:
    // Puts the bytes at the request's path; `IDocumentBackend::writeFlowFiles` in the product.
    using WriteFiles = std::function<Result<qint64>(const FlowFiles& files, const QString& path, bool overwrite)>;

    // `source` may be null -- or `sourceRefusal` set -- for a document no snapshot was taken of: no pictures, said.
    // `cancelled` (Stage 8 guide I-60), when given, is read between the steps -- the pictures, the figures, the build,
    // the write -- and true answers `error.export.cancelled` with nothing written; once the write has begun it finishes.
    static Result<FlowExportReport> run(FlowExportRequest request, RewriteSource* source, const QString& sourceRefusal,
                                        const WriteFiles& write, const std::atomic<bool>* cancelled = nullptr);

    // The bytes alone: what `run` writes, and what a case reads without a disk. Refused only as a package is
    // (`OpcPackage::bytes`).
    static Result<FlowFiles> render(const FlowDocument& flow, const FlowExportRequest& request);
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_FLOWEXPORT_H
