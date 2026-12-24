#include "core/export/FlowExport.h"

#include "core/doc/Rewrite.h"
#include "core/export/DocxWriter.h"
#include "core/export/PptxWriter.h"
#include "core/export/RtfWriter.h"

#include <QFileInfo>

#include <map>

namespace rawpage::core {

Result<FlowFiles> FlowExport::render(const FlowDocument& flow, const FlowExportRequest& request)
{
    switch (request.format) {
    case FlowFormat::Text: {
        FlowFiles files;
        files.main = TextWriter::write(flow, request.textMode);
        return files;
    }
    case FlowFormat::Html:
        return HtmlWriter::write(flow, request.pictures, HtmlWriter::folderFor(QFileInfo(request.path).completeBaseName()));
    case FlowFormat::Rtf: {
        FlowFiles files;
        files.main = RtfWriter::write(flow);
        return files;
    }
    case FlowFormat::Docx: {
        Result<std::string> package = DocxWriter::write(flow);
        if (!package) return package.error();
        FlowFiles files;
        files.main = std::move(package.value());
        return files;
    }
    case FlowFormat::Xlsx: {
        Result<XlsxWriter::Written> package = XlsxWriter::write(flow, request.sheets, request.sheetNames);
        if (!package) return package.error();
        FlowFiles files;
        files.main = std::move(package.value().bytes);
        return files;
    }
    case FlowFormat::Pptx: {
        Result<PptxWriter::Written> package = PptxWriter::write(flow);
        if (!package) return package.error();
        FlowFiles files;
        files.main = std::move(package.value().bytes);
        return files;
    }
    }
    return FlowFiles{};
}

Result<FlowExportReport> FlowExport::run(FlowExportRequest request, RewriteSource* source, const QString& sourceRefusal,
                                         const WriteFiles& write, const std::atomic<bool>* cancelled)
{
    const auto stopped = [cancelled] { return cancelled != nullptr && cancelled->load(); };
    const Error stop{ErrorCode::Cancelled, QLatin1String("error.export.cancelled"), QString()};
    FlowExportReport report;
    int left = 0;
    // Plain text and Excel hold no picture; PowerPoint holds each page's own, without its text.
    if (request.format != FlowFormat::Text && request.format != FlowFormat::Xlsx) {
        if (source == nullptr || !sourceRefusal.isEmpty()) {
            report.picturesRefused = sourceRefusal.isEmpty() ? QStringLiteral("error.pdf.encrypted") : sourceRefusal;
        } else if (request.format == FlowFormat::Pptx) {
            std::vector<int> pages;
            for (const FlowPage& page : request.pages) pages.push_back(page.page);
            Result<FlowPictures> backdrops = source->pageBackdrops(pages, request.backdropDpi);
            if (!backdrops) {
                report.picturesRefused = QString(backdrops.error().messageKey);
            } else {
                std::map<int, FlowPage*> byPage;
                for (FlowPage& page : request.pages) byPage[page.page] = &page;
                for (FlowPicture& picture : backdrops.value().pictures)
                    if (const auto at = byPage.find(picture.page); at != byPage.end()) at->second->backdrop = std::move(picture);
                left = backdrops.value().left;
            }
        } else {
            std::vector<int> pages;
            for (const FlowPage& page : request.pages) pages.push_back(page.page);
            Result<FlowPictures> pictures = source->flowPictures(pages);
            if (!pictures) {
                report.picturesRefused = QString(pictures.error().messageKey);
            } else {
                std::map<int, FlowPage*> byPage;
                for (FlowPage& page : request.pages) byPage[page.page] = &page;
                for (FlowPicture& picture : pictures.value().pictures)
                    if (const auto at = byPage.find(picture.page); at != byPage.end()) at->second->pictures.push_back(std::move(picture));
                left = pictures.value().left;
                // FIGURES (Stage 8 guide I-62).
                std::vector<FlowRegion> regions;
                for (const FlowPage& page : request.pages)
                    for (const PdfRect& box : FlowBuilder::figuresOf(page)) regions.push_back(FlowRegion{page.page, box});
                if (stopped()) return stop;
                if (!regions.empty()) {
                    Result<FlowPictures> drawn = source->pageRegions(regions, request.figureDpi);
                    if (!drawn) {
                        left += static_cast<int>(regions.size());
                    } else {
                        left += drawn.value().left;
                        for (FlowPicture& figure : drawn.value().pictures) {
                            const auto at = byPage.find(figure.page);
                            if (at == byPage.end()) continue;
                            FlowPage& page = *at->second;
                            const PdfRect box = figure.box;
                            std::erase_if(page.pictures, [&box](const FlowPicture& inside) {
                                return box.contains(PdfPoint{inside.box.left() + inside.box.size.width / 2.0,
                                                             inside.box.bottom() + inside.box.size.height / 2.0});
                            });
                            page.figures.push_back(box);
                            page.pictures.push_back(std::move(figure));
                            ++report.figures;
                        }
                    }
                }
            }
        }
    }
    if (stopped()) return stop;
    FlowDocument flow = FlowBuilder::build(request.pages, request.title);
    flow.picturesLeft = left;
    Result<FlowFiles> files = FlowFiles{};
    int backdrops = -1;   // PowerPoint: the pictures behind its slides, which are its pictures
    if (request.format == FlowFormat::Xlsx) {
        Result<XlsxWriter::Written> book = XlsxWriter::write(flow, request.sheets, request.sheetNames);
        if (!book) return book.error();
        report.sheets = book.value().sheets;
        report.tablesFound = book.value().tablesFound;
        files.value().main = std::move(book.value().bytes);
    } else if (request.format == FlowFormat::Pptx) {
        Result<PptxWriter::Written> deck = PptxWriter::write(flow);
        if (!deck) return deck.error();
        report.slides = deck.value().slides;
        report.boxes = deck.value().boxes;
        backdrops = deck.value().backdrops;
        files.value().main = std::move(deck.value().bytes);
    } else {
        files = render(flow, request);
    }
    if (!files) return files.error();
    if (stopped()) return stop;
    Result<qint64> written = write(files.value(), request.path, request.overwrite);
    if (!written) return written.error();
    report.path = request.path;
    report.bytes = written.value();
    report.pages = flow.pages;
    for (const FlowBlock& block : flow.blocks)
        if (block.kind != FlowKind::PageBreak) ++report.blocks;
    report.pictures = backdrops >= 0 ? backdrops : static_cast<int>(flow.pictures.size());
    report.picturesLeft = flow.picturesLeft;
    report.unmapped = flow.unmapped;
    report.furnitureLeftOut = flow.furnitureLeftOut;
    report.pagesUnread = flow.pagesUnread;
    return report;
}

} // namespace rawpage::core
